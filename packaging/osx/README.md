# macOS application and DMG builds

From the repository root, with the Homebrew dependencies installed:

```sh
./build.sh release       # standalone _release/package/far2l.app
./build.sh release dmg   # Developer ID app and DMG, both notarized and stapled
./build.sh debug         # standalone _debug/package/far2l.app, without stripping
```

The standard `build.sh` builds omit the optional Python plugin and interpreter.
Python 3 is still a build tool for preparing symbols and checking the package.

### Developer ID distribution

On macOS, `./build.sh release dmg` requires a Developer ID Application identity
with its private key in Keychain. Select its 40-character fingerprint from
`security find-identity -v -p codesigning`. Store the fingerprint alone in
`~/.appstoreconnect/far2l/signing-identity` or set `FAR2L_CODESIGN_CERT`.
Run `xcrun notarytool store-credentials far2l-notary` once to configure the
Keychain profile. Set `FAR2L_NOTARY_PROFILE` to use another profile. Keep all
credentials and local settings outside the checkout.

The release command signs nested code first with hardened runtime and secure
timestamps. Data files live in `Contents/Resources` with relative links from
their original locations. The command submits a ZIP of the app to Apple,
staples the accepted ticket to the app, and packages that same app using CPack.
It then signs, submits and staples the DMG. Both products must pass signature,
ticket and Gatekeeper checks. The command prints each Apple submission ID.
Use `xcrun notarytool log ID --keychain-profile far2l-notary` for rejection details.

### Local builds

The `install/far2l.app` inside each build directory is the working build output.
The `package/far2l.app` is the distributable copy with its bundled dependencies
and signature. Packaging does not strip or rewrite the working build output.

Release keeps optimization and compiles with `-g`. Before signing, packaging
generates dSYMs for the executable, GUI backend, plugins and broker executables.
It checks their UUIDs and DWARF compile units, then uses only `strip -S` on the
packaged Release copies. Local/global function names, UUIDs and unwind data stay
in the binaries so the built-in `crash.log` can resolve names with `dladdr()`.
Debug packages retain the complete symbol tables and debug maps. Third-party
libraries are copied without additional stripping.

dSYMs and JSON manifests are archived under `.symbols/`, outside the application
and DMG. The directory is ignored by Git and preserved by `build.sh clean/clear`.
Keep a backup of it for every distributed version. Each manifest records the
configuration, Git revision/dirty state, relative image paths, architecture UUIDs
and matching dSYM paths. UUID directories retain earlier builds instead of
replacing them when a new release is compiled.

For a different archive location:

```sh
FAR2L_SYMBOLS_DIR=/path/to/symbol-archive ./build.sh release dmg
```

To build and prepare an app directly with CMake:

```sh
cmake -S . -B _release -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/opt/homebrew
cmake --build _release
FAR2L_CODESIGN_CERT=- cmake --install _release --component app --prefix "$PWD/_release/package"
```

For local builds without a release DMG, `FAR2L_CODESIGN_CERT` selects the signing
identity and `build.sh` defaults to ad-hoc signing (`-`). Signature errors stop
packaging. Do not use `cmake --install --strip`
or `CPACK_STRIP_FILES`; they can remove local names needed by the crash logger.

For offline symbolication, locate the image in the manifest and check the UUID:

```sh
dwarfdump --uuid /path/to/binary
dwarfdump --uuid /path/to/matching.dSYM
atos -arch arm64 -o /path/to/matching.dSYM/Contents/Resources/DWARF/binary -l LOAD_ADDRESS FRAME_ADDRESS
```

Use the load address from the crash report; module-relative offsets must first
be converted to the image's linked address space. A dSYM is useful only for the
matching build UUID. The built-in logger does not load dSYMs itself.

On the native macOS printing path, wxWidgets HTML/rich-text libraries are not
linked or bundled. The GCC fallback and non-macOS printing paths retain them.
Colorer HRC files remain unpacked and editable.
Python imports do not write bytecode caches inside the signed macOS bundle.

Private Mach-O references (including NetRocks brokers and bundled libraries)
use `@loader_path` relative to the image containing the reference. Plugins do
not need `Frameworks` symlinks. CMake's BundleUtilities collects and copies the
dependency graph; its per-item API relocates each image before signing.
Each app install regenerates `Contents/Frameworks` from the current dependency
graph, so reinstalling also removes obsolete bundled libraries.
Packaging checks every Mach-O file and every architecture slice after symbol
preparation. It rejects missing libraries, CPU architecture mismatches, paths
or symlinks escaping the app, and references or rpaths pointing to the build
machine. Only `/usr/lib` and `/System/Library` dependencies remain external.

Run the packaging regression checks (the relocation and symbol tests require macOS):

```sh
python3 -B testing/macos/test_bundle_dependencies.py
python3 -B testing/macos/test_package_symbols.py
```

The dependency verifier itself uses only Python's standard library. It can
inspect a prepared `.app` on macOS, Linux or BSD without running its binaries:

```sh
python3 -B packaging/osx/verify_dependencies.py --app /path/to/far2l.app
```

This validates the packager's contract: private references must be relative
to `@loader_path`, and the referenced Mach-O must contain the required CPU
architecture. It does not test OS/API compatibility or libraries opened by
name at runtime. App relocation/signing remains a macOS installation step;
the Linux and BSD ELF build/install paths do not invoke it.
