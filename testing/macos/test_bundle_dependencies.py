"""Check portable dependency validation and real macOS bundle relocation."""

import importlib.util
from pathlib import Path
import plistlib
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("verify_dependencies", ROOT / "packaging/osx/verify_dependencies.py")
dependencies = importlib.util.module_from_spec(spec)
spec.loader.exec_module(dependencies)


def macho(references=(), rpaths=(), cpu=0x100000C, endian="<", bits=64):
    """Minimal load-command fixtures; executable behaviour is tested separately."""
    commands = []
    for command, name in [(0xC, name) for name in references] + [(0x8000001C, name) for name in rpaths]:
        prefix = 12 if command == 0x8000001C else 24
        length = (prefix + len(name.encode()) + 1 + 7) & ~7
        commands.append(struct.pack(endian + "III", command, length, prefix)
                        + bytes(prefix - 12) + name.encode() + bytes(length - prefix - len(name.encode())))
    header = struct.pack(endian + "IiiIIII", 0xFEEDFACF if bits == 64 else 0xFEEDFACE,
                         cpu, 0, 2, len(commands), sum(map(len, commands)), 0)
    return header + (bytes(4) if bits == 64 else b"") + b"".join(commands)


def universal(*slices):
    offset = 8 + 20 * len(slices)
    entries = []
    for cpu, data in slices:
        entries.append(struct.pack(">iiIII", cpu, 0, offset, len(data), 0))
        offset += len(data)
    return struct.pack(">II", 0xCAFEBABE, len(slices)) + b"".join(entries) + b"".join(data for _, data in slices)


class DependencyValidationTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="far2l-dependencies-")
        self.addCleanup(self.temporary.cleanup)
        self.app = Path(self.temporary.name) / "far2l.app"
        self.binary = self.write("Contents/MacOS/far2l", macho(["@loader_path/../Frameworks/libprobe.dylib"]))
        self.library = self.write("Contents/Frameworks/libprobe.dylib", macho(["/usr/lib/libSystem.B.dylib"]))

    def write(self, name, data):
        path = self.app / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        return path

    def test_system_libraries_need_not_exist_on_the_host(self):
        dependencies.verify(self.app)

    def test_missing_transitive_dependency_is_rejected(self):
        self.library.write_bytes(macho(["@loader_path/libmissing.dylib"]))
        with self.assertRaisesRegex(RuntimeError, "Missing bundled Mach-O"):
            dependencies.verify(self.app)

    def test_plugins_without_execute_permission_are_checked(self):
        self.write("Contents/MacOS/Plugins/probe/plug/probe.far-plug-wide", macho(["/opt/homebrew/lib/libprobe.dylib"]))
        with self.assertRaisesRegex(RuntimeError, "Expected a bundled @loader_path"):
            dependencies.verify(self.app)

    def test_loader_path_cannot_escape_the_app(self):
        self.binary.write_bytes(macho(["@loader_path/../../../external.dylib"]))
        with self.assertRaisesRegex(RuntimeError, "Dependency leaves the bundle"):
            dependencies.verify(self.app)

    def test_library_symlink_cannot_escape_the_app(self):
        external = self.app.parent / "external.dylib"
        self.library.rename(external)
        self.library.symlink_to(external)
        with self.assertRaisesRegex(RuntimeError, "Symlink leaves the bundle"):
            dependencies.verify(self.app)

    def test_external_rpath_is_rejected_even_if_unused(self):
        self.library.write_bytes(macho(rpaths=["/opt/homebrew/lib"]))
        with self.assertRaisesRegex(RuntimeError, "rpath"):
            dependencies.verify(self.app)

    def test_system_prefix_cannot_hide_an_external_path(self):
        self.library.write_bytes(macho(["/usr/lib/../../opt/homebrew/lib/libprobe.dylib"]))
        with self.assertRaisesRegex(RuntimeError, "Expected a bundled @loader_path"):
            dependencies.verify(self.app)

    def test_universal_binary_requires_every_dependency_architecture(self):
        arm = macho(["@loader_path/../Frameworks/libprobe.dylib"])
        intel = macho(["@loader_path/../Frameworks/libprobe.dylib"], cpu=0x1000007)
        self.binary.write_bytes(universal((0x100000C, arm), (0x1000007, intel)))
        with self.assertRaisesRegex(RuntimeError, "architecture mismatch"):
            dependencies.verify(self.app)
        self.library.write_bytes(universal((0x100000C, macho()), (0x1000007, macho(cpu=0x1000007))))
        dependencies.verify(self.app)

    def test_32_bit_and_big_endian_load_commands(self):
        for endian in ("<", ">"):
            for bits in (32, 64):
                self.library.write_bytes(macho(["/usr/lib/libSystem.B.dylib"], endian=endian, bits=bits))
                dependencies.verify(self.app)

    def test_truncated_load_command_is_rejected(self):
        self.library.write_bytes(macho(["/usr/lib/libSystem.B.dylib"])[:-1])
        with self.assertRaisesRegex(RuntimeError, "Invalid Mach-O"):
            dependencies.verify(self.app)


@unittest.skipUnless(sys.platform == "darwin", "requires the macOS compiler and codesign")
class BundleRelocationTest(unittest.TestCase):
    def test_reinstall_replaces_old_frameworks_with_current_dependencies(self):
        with tempfile.TemporaryDirectory(prefix="far2l-reinstall-") as temporary:
            root = Path(temporary)
            app = root / "package/far2l.app"
            frameworks = app / "Contents/Frameworks"
            frameworks.mkdir(parents=True)
            executable = app / "Contents/MacOS/far2l"
            executable.parent.mkdir()
            (app / "Contents/Info.plist").write_bytes(plistlib.dumps({
                "CFBundleExecutable": "far2l", "CFBundleIdentifier": "org.far2l.test"}))

            library_source = root / "probe.c"
            library_source.write_text("int probe(void) { return 0; }\n")
            obsolete = frameworks / "libobsolete.dylib"
            self.run_command("clang", "-dynamiclib", str(library_source), "-o", str(obsolete),
                             "-Wl,-install_name,@executable_path/../Frameworks/libobsolete.dylib")
            current = root / "libcurrent.dylib"
            self.run_command("clang", "-dynamiclib", str(library_source), "-o", str(current),
                             "-Wl,-headerpad_max_install_names", "-Wl,-install_name," + str(current))
            main_source = root / "main.c"
            main_source.write_text("extern int probe(void); int main(void) { return probe(); }\n")
            objects = []
            for arch in ("arm64", "x86_64"):
                obj = root / f"main-{arch}.o"
                self.run_command("/usr/bin/clang", "-arch", arch, "-g", "-c", str(main_source), "-o", str(obj))
                objects.append(str(obj))
            main_obj = root / "main.o"
            self.run_command("lipo", "-create", *objects, "-output", str(main_obj))
            self.run_command("clang", "-g", str(main_obj), str(current), "-Wl,-headerpad_max_install_names",
                             "-o", str(executable))

            script = root / "reinstall.cmake"
            script.write_text(f'''set(CMAKE_SOURCE_DIR "{ROOT}")
set(APP_DIR "{root}/build")
set(APP_NAME far2l)
set(Python3_EXECUTABLE "{sys.executable}")
set(FAR2L_SYMBOLS_DIR "{root}/symbols")
set(CMAKE_INSTALL_PREFIX "{app.parent}")
set(CMAKE_INSTALL_CONFIG_NAME Debug)
set(ENV{{FAR2L_CODESIGN_CERT}} -)
configure_file("{ROOT}/packaging/osx/FixupBundle.cmake.in" "{root}/FixupBundle.cmake" @ONLY)
include("{root}/FixupBundle.cmake")
''')
            self.run_command("cmake", "-P", str(script))
            self.assertFalse(obsolete.exists())
            self.assertTrue((frameworks / current.name).is_file())
            current.unlink()
            dependencies.verify(app)
            self.run_command(str(executable))

    def test_main_plugin_and_nested_broker_use_relocated_dependencies(self):
        with tempfile.TemporaryDirectory(prefix="far2l-bundle-") as temporary:
            root = Path(temporary)
            external = root / "build libraries"
            external.mkdir()
            app = root / "package/far2l.app"
            macos = app / "Contents/MacOS"
            macos.mkdir(parents=True)
            brokers = macos / "Plugins/NetRocks/plug"
            brokers.mkdir(parents=True)
            (app / "Contents/Info.plist").write_bytes(plistlib.dumps({
                "CFBundleExecutable": "far2l", "CFBundleIdentifier": "org.far2l.test"}))
            leaf = root / "leaf.c"
            leaf.write_text("int leaf(void) { return 42; }\n")
            middle = root / "middle.c"
            middle.write_text("extern int leaf(void); int middle(void) { return leaf(); }\n")
            main = root / "main.c"
            main.write_text('''#include <stdio.h>
#include <dlfcn.h>
extern int middle(void);
int main(int argc, char **argv) {
    if (argc == 1) { printf("%d\\n", middle()); return 0; }
    void *plugin = dlopen(argv[1], RTLD_NOW);
    if (!plugin) { fprintf(stderr, "%s\\n", dlerror()); return 1; }
    int (*function)(void) = (int (*)(void))dlsym(plugin, "middle");
    if (!function) return 2;
    printf("%d\\n", function());
    dlclose(plugin);
    return 0;
}
''')
            lib_leaf = external / "libleaf.dylib"
            lib_middle = external / "libmiddle.dylib"
            self.run_command("clang", "-dynamiclib", str(leaf), "-Wl,-headerpad_max_install_names",
                             "-Wl,-install_name," + str(lib_leaf), "-o", str(lib_leaf))
            self.run_command("clang", "-dynamiclib", str(middle), str(lib_leaf),
                             "-Wl,-headerpad_max_install_names", "-Wl,-install_name," + str(lib_middle), "-o", str(lib_middle))
            broker = brokers / "NetRocks-SFTP.broker"
            for binary in (macos / "far2l", broker):
                self.run_command("clang", str(main), str(lib_middle), "-Wl,-headerpad_max_install_names", "-o", str(binary))
            plugin = brokers / "NetRocks.far-plug-wide"
            self.run_command("clang", "-bundle", str(middle), str(lib_leaf),
                             "-Wl,-headerpad_max_install_names", "-o", str(plugin))
            script = root / "bundle.cmake"
            script.write_text(f'''include("{ROOT}/packaging/osx/BundleDependencies.cmake")
set(BU_CHMOD_BUNDLE_ITEMS TRUE)
far2l_fixup_bundle("{app}" "{plugin}")
''')
            self.run_command("cmake", "-P", str(script))
            dependencies.verify(app)
            self.assertEqual(len(dependencies.read_macho(macos / "far2l")), 2)
            self.assertFalse(list((macos / "Plugins").glob("*/Frameworks")))
            # The packaged binaries must run without any build-machine copies.
            shutil.rmtree(external)
            relocated = root / "moved folder with spaces/far2l.app"
            relocated.parent.mkdir()
            app.rename(relocated)
            for path in relocated.rglob("*"):
                if (path != relocated / "Contents/MacOS/far2l" and path.is_file()
                        and not path.is_symlink() and dependencies.read_macho(path)):
                    self.run_command("/usr/bin/codesign", "--force", "--sign", "-", str(path))
            self.run_command("/usr/bin/codesign", "--force", "--sign", "-", str(relocated))
            dependencies.verify(relocated)
            for relative in ("far2l", "Plugins/NetRocks/plug/NetRocks-SFTP.broker"):
                output = self.run_command(str(relocated / "Contents/MacOS" / relative))
                self.assertEqual(output.strip(), "42")
            output = self.run_command(str(relocated / "Contents/MacOS/far2l"),
                                      str(relocated / "Contents/MacOS/Plugins/NetRocks/plug/NetRocks.far-plug-wide"))
            self.assertEqual(output.strip(), "42")

    def run_command(self, *args):
        if args[0] == "clang":
            args = ("clang", "-arch", "arm64", "-arch", "x86_64", *args[1:])
        result = subprocess.run(args, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout


if __name__ == "__main__":
    unittest.main()
