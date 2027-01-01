#!/usr/bin/env python3
"""Build a notarized Developer ID app and DMG in the current CMake build tree."""
import json
import os
from pathlib import Path
import plistlib
import re
import subprocess
import sys
import tempfile
import time

from verify_dependencies import read_macho, verify


def run(*args, **kwargs):
    subprocess.run(args, check=True, **kwargs)


def signing_identity():
    path = Path.home() / '.appstoreconnect/far2l/signing-identity'
    identity = os.environ.get('FAR2L_CODESIGN_CERT') or (
        path.read_text().strip() if path.is_file() else '')
    if not re.fullmatch('[a-fA-F0-9]{40}', identity):
        raise RuntimeError(f'Set FAR2L_CODESIGN_CERT or {path} to a Developer ID Application fingerprint')
    available = subprocess.check_output(
        ['/usr/bin/security', 'find-identity', '-v', '-p', 'codesigning'], text=True)
    identity = identity.upper()
    if f'{identity} "Developer ID Application:' not in available:
        raise RuntimeError('Developer ID Application identity unavailable in the keychain')
    return identity


def relocate_resources(app):
    # macOS treats files in Contents/MacOS as nested code. Keep the paths
    # expected by far2l, without signing data files through extended attributes.
    macos = app / 'Contents/MacOS'
    resources = app / 'Contents/Resources'
    code = set()
    for path in macos.rglob('*'):
        if path.is_symlink() or (path.is_file() and read_macho(path)):
            code.add(path)
            code.update(path.parents)

    def move_data(directory):
        for path in list(directory.iterdir()):
            if path not in code:
                target = resources / path.relative_to(macos)
                target.parent.mkdir(parents=True, exist_ok=True)
                path.rename(target)
                path.symlink_to(os.path.relpath(target, path.parent))
            elif not path.is_symlink() and path.is_dir():
                move_data(path)

    move_data(macos)


def signing_order(app):
    # Sign a bundle as one unit, after everything nested in it. The framework
    # symlinks point to its real executable in Versions/Current.
    bundles = [app] + [p for p in app.rglob('*') if not p.is_symlink()
                       and p.is_dir() and p.suffix in ('.app', '.framework')]
    mains = set()
    for bundle in bundles:
        if bundle.suffix == '.framework':
            executable = bundle / bundle.stem
        else:
            info = plistlib.loads((bundle / 'Contents/Info.plist').read_bytes())
            executable = bundle / 'Contents/MacOS' / info['CFBundleExecutable']
        mains.add(executable.resolve(strict=True))
    for path in sorted(app.rglob('*')):
        if path.is_symlink() or not path.is_file() or path in mains:
            continue
        if read_macho(path):
            yield path
    yield from sorted(bundles, key=lambda p: len(p.parts), reverse=True)


def sign(path, identity, *options):
    for delay in (1, 3, 10, 0):
        result = subprocess.run(['/usr/bin/codesign', '--force', '--timestamp',
                                 '--sign', identity, *options, path],
                                stderr=subprocess.PIPE, text=True)
        if result.returncode == 0:
            return
        if not delay or 'timestamp service is not available' not in result.stderr.lower():
            raise RuntimeError(result.stderr.strip())
        print(f'Apple timestamp service unavailable, retrying {path.name} in {delay}s', flush=True)
        time.sleep(delay)


def check_signature(path, identity):
    run('/usr/bin/codesign', '--verify', '--strict', '--deep', '--all-architectures',
        '-R=certificate leaf = H"' + identity + '"', path)


def sign_app(app, identity):
    app = app.resolve(strict=True)
    relocate_resources(app)
    verify(app)
    targets = list(signing_order(app))
    print(f'Signing {len(targets)} code items with Developer ID and hardened runtime', flush=True)
    for target in targets:
        sign(target, identity, '--options', 'runtime')
        check_signature(target, identity)


def notarize(upload, product, profile):
    def notary(*args):
        return json.loads(subprocess.check_output([
            '/usr/bin/xcrun', 'notarytool', *args, '--keychain-profile', profile,
            '--output-format', 'json']))

    submission = notary('submit', upload)['id']
    print(f'Apple submission for {product.name}: {submission}', flush=True)
    result = notary('wait', submission, '--timeout', '45m')
    if result['status'] != 'Accepted':
        raise RuntimeError(f"Apple returned {result['status']} for {submission}. "
                           "Use xcrun notarytool log with this ID and your Keychain profile.")
    print(f'Apple accepted {product.name}', flush=True)
    run('/usr/bin/xcrun', 'stapler', 'staple', product)
    run('/usr/bin/xcrun', 'stapler', 'validate', product)


def release():
    identity = signing_identity()
    profile = os.environ.get('FAR2L_NOTARY_PROFILE', 'far2l-notary')
    run('/usr/bin/xcrun', 'notarytool', 'history', '--keychain-profile', profile,
        '--output-format', 'json', stdout=subprocess.DEVNULL)
    with tempfile.TemporaryDirectory(prefix='.sign-', dir=Path.cwd()) as temp:
        work = Path(temp)
        payload = work / 'payload'
        app = payload / 'far2l.app'
        # Install once. The normal install hook relocates dependencies and
        # archives symbols, then we sign each code item explicitly.
        run('cmake', '--install', '.', '--component', 'app', '--prefix', payload,
            '--config', 'Release', env=dict(os.environ, FAR2L_CODESIGN_CERT=''))
        if (app / 'Contents/MacOS/Plugins/python').exists():
            raise RuntimeError('Unexpected Python plugin in the release build')
        sign_app(app, identity)
        archive = work / 'far2l.zip'
        run('/usr/bin/ditto', '-c', '-k', '--keepParent', app, archive)
        notarize(archive, app, profile)
        check_signature(app, identity)
        run('/usr/sbin/spctl', '--assess', '--type', 'execute', '--verbose=2', app)

        # CPack must copy the stapled app without rebuilding or re-signing it.
        output = work / 'output'
        run('cpack', '-G', 'DragNDrop', '-C', 'Release', '-B', output,
            '-D', 'CPACK_INSTALL_CMAKE_PROJECTS=',
            '-D', f'CPACK_INSTALLED_DIRECTORIES={payload};/')
        dmg, = output.glob('*.dmg')
        sign(dmg, identity, '--identifier', 'com.far2l.dmg')
        notarize(dmg, dmg, profile)
        check_signature(dmg, identity)
        run('/usr/sbin/spctl', '--assess', '--type', 'open', '--context',
            'context:primary-signature', '--verbose=2', dmg)
        package = Path('package')
        package.mkdir(exist_ok=True)
        published = package / app.name
        previous = work / 'previous.app'
        destination = Path.cwd() / dmg.name
        if published.exists():
            published.rename(previous)
        try:
            app.rename(published)
            dmg.replace(destination)
        except OSError:
            if published.exists():
                published.rename(app)
            if previous.exists():
                previous.rename(published)
            raise
        print(f'Notarized disk image: {destination}')


if __name__ == '__main__':
    try:
        release()
    except (OSError, RuntimeError, subprocess.CalledProcessError, ValueError, KeyError) as error:
        sys.exit(f'macOS release failed: {error}')
