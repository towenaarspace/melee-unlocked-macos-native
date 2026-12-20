"""Check, sign and notarize the Mac release.

    python3 -B port/mac/sign_notarize.py --check-only
    python3 -B port/mac/sign_notarize.py --import-cert <developerID_application.cer> [--signing-dir <dir>]
    python3 -B port/mac/sign_notarize.py [--app build-mac-universal/MeleeUnlocked.app] [--profile notary]

The offline check reads the bundle without signing, opening the keychain or submitting anything.
For import, --signing-dir can point at the original worktree's build-mac-signing directory.
The owner stores a local profile with xcrun notarytool store-credentials.
The default operation submits a signed ZIP to Apple, staples the app and verifies the extracted release.
"""
from pathlib import Path
import argparse, hashlib, json, os, plistlib, re, struct, subprocess, tempfile

ROOT = Path(__file__).resolve().parents[2]
SIGNING = ROOT/'build-mac-signing'
ENTITLEMENTS = ROOT/'port/mac/MeleeUnlocked.entitlements'
ARCHES = ('arm64', 'x86_64')
PROGRAMS = ('MeleeUnlocked', 'MeleeUnlockedLauncher')

def run(*command, capture=False):
    # Keep the signing identity and profile out of command logs.
    result = subprocess.run([str(c) for c in command], check=True, text=True, capture_output=capture)
    return result.stdout if capture else None

def identity(team=None):
    found = run('/usr/bin/security', 'find-identity', '-v', '-p', 'codesigning', capture=True)
    rows = re.findall(r'([A-Fa-f0-9]{40})\s+"Developer ID Application: [^"]+ \(([A-Z0-9]{10})\)"', found)
    choices = [(fingerprint, issuer) for fingerprint, issuer in rows if not team or issuer == team]
    if not choices:
        raise SystemExit('No matching Developer ID Application identity. Import the certificate first.')
    if len({issuer for _, issuer in choices}) != 1:
        raise SystemExit('Multiple Developer ID teams are available. Select the team with --team-id.')
    return choices[0][0]

def import_cert(cer, signing, team):
    key = signing/'developer_id.key'
    if not key.is_file() or not cer.is_file():
        raise SystemExit('Import requires the certificate and the original signing directory.')
    keychain = Path.home()/'Library/Keychains/login.keychain-db'
    run('/usr/bin/security', 'import', key, '-k', keychain, '-T', '/usr/bin/codesign')
    run('/usr/bin/security', 'import', cer, '-k', keychain, '-T', '/usr/bin/codesign')
    identity(team)
    print('Developer ID Application identity available.')

def nested_code(contents):
    return (sorted((contents/'Frameworks').glob('*.dylib')) + sorted((contents/'PlugIns').rglob('*.dylib')) +
            sorted((contents/'Resources/bin').glob('*')) + sorted((contents/'Resources/tools').glob('*')))

def check_game(resources, arch, digest):
    # Match elf_loader.cpp. Packaging computes digests from its input files, so a
    # game copied into the wrong architecture folder can have a matching digest.
    game = resources/f'melee_game-{arch}.so'
    snapshot = game.with_suffix('.snapexcl')
    if (not snapshot.is_file() or not snapshot.stat().st_size or not game.is_file()
            or not 64 <= game.stat().st_size < 64*1024*1024):
        raise SystemExit(f'Missing or invalid game files for {arch}')
    data = game.read_bytes()
    machine = {'arm64': 183, 'x86_64': 62}[arch]
    if not data.startswith(b'\x7fELF\x02\x01\x01') or struct.unpack_from('<HHI', data, 16) != (3, machine, 1):
        raise SystemExit(f'Incorrect game architecture for {arch}')
    if hashlib.sha256(data).hexdigest() != digest:
        raise SystemExit(f'Mismatched game files for {arch}')

def check_architectures(path):
    # Xcode and the Command Line Tools disagree about how many arguments
    # -verify_arch accepts. Both print the same list with -archs.
    found = run('/usr/bin/lipo', path, '-archs', capture=True).split()
    if sorted(found) != sorted(ARCHES):
        raise SystemExit(f'Expected arm64 and x86_64 in {path.name}')


def preflight(app):
    """Reject stale, single-architecture or staging builds before any signing operation."""
    contents = app/'Contents'
    resources = contents/'Resources'
    if app.name != 'MeleeUnlocked.app' or not (contents/'Info.plist').is_file():
        raise SystemExit('Package MeleeUnlocked.app first with python3 -B port/mac/package_full.py --universal')
    for path in app.rglob('*'):
        if path.is_symlink():
            raise SystemExit('Unexpected link in release bundle')
        if (path.name.lower() in {'launcher.ini', 'port-settings.ini', 'user.json', 'agent-test.json'}
                or path.suffix.lower() in {'.iso', '.gcm', '.slp', '.key', '.pem', '.p12'}):
            raise SystemExit('Unexpected personal or test file in release bundle')
    info = plistlib.loads((contents/'Info.plist').read_bytes())
    version = (ROOT/'VERSION').read_text().strip()
    if (info.get('CFBundleIdentifier') != 'co.yougame.meleeunlocked' or info.get('CFBundleExecutable') != 'MeleeUnlockedLauncher'
            or info.get('CFBundleShortVersionString') != version or info.get('CFBundleVersion') != version):
        raise SystemExit('Release name, launcher or version does not match the current build')
    mic = info.get('NSMicrophoneUsageDescription')
    if not isinstance(mic, str) or not mic.strip() or plistlib.loads(ENTITLEMENTS.read_bytes()).get('com.apple.security.device.audio-input') is not True:
        raise SystemExit('Voice chat requires the microphone usage description and audio input entitlement')
    urls = info.get('CFBundleURLTypes')
    if not isinstance(urls, list) or not any(isinstance(u, dict) and u.get('CFBundleURLSchemes') == ['meleeunlocked'] for u in urls):
        raise SystemExit('Missing meleeunlocked play link registration')
    if not (resources/'update.sh').is_file() or (resources/'update.sh').read_bytes() != (ROOT/'port/mac/update.sh').read_bytes():
        raise SystemExit('The packaged update helper is stale')
    try:
        manifest = json.loads((resources/'build-manifest.json').read_text())
    except (OSError, ValueError) as exc:
        raise SystemExit('Missing or malformed release manifest') from exc
    if not isinstance(manifest, dict):
        raise SystemExit('Invalid release manifest')
    for arch in ARCHES:
        row = manifest.get(arch, {})
        if (not isinstance(row, dict) or row.get('agent_test_hook') is not False or row.get('channel') != 'release'
                or row.get('arch') != arch or row.get('version') != version
                or row.get('host_entry') != 'port/app/main.cpp' or row.get('build_script') != 'port/mac/build_full.py'):
            raise SystemExit(f'Invalid release manifest for {arch}')
        check_game(resources, arch, row.get('game_sha256'))
    for entry in ['Frameworks/libSDL2-2.0.0.dylib',
                  'Resources/bin/glslangValidator', 'Resources/bin/spirv-cross', 'Resources/tools/xdelta3']:
        if not (contents/entry).is_file():
            raise SystemExit(f'Missing {entry}')
    extras = {path.name for path in (contents/'MacOS').iterdir()} - set(PROGRAMS)
    if extras or (contents/'PlugIns').exists() or any((contents/'Frameworks').glob('Qt*')) or (resources/'qt.conf').exists():
        raise SystemExit('Expected only the game and Swift launcher without extra launcher components')
    binaries = nested_code(contents) + [contents/'MacOS'/name for name in PROGRAMS]
    for path in binaries:
        if not path.is_file() or not os.access(path, os.X_OK):
            raise SystemExit(f'Missing executable for {path.name}')
        check_architectures(path)
    loads = run('/usr/bin/otool', '-arch', 'all', '-l', *binaries, capture=True)
    for path in re.findall(r'^\s+(?:path|name) (/.*?) \(offset \d+\)$', loads, re.MULTILINE):
        if not path.startswith(('/System/Library/', '/usr/lib/')):
            raise SystemExit('Release contains a build-machine library path. Rebuild the host and Swift launcher.')
    run('/bin/sh', ROOT/'port/tests/agent_test_hook_absent.sh', contents/'MacOS/MeleeUnlocked', capture=True)
    print(f'Bundle check passed for {version}, both game libraries and {len(binaries)} universal binaries.')
    return version

def sign(app, who):
    def codesign(path, entitlements=False):
        command = ['/usr/bin/codesign', '--force', '--timestamp', '--options', 'runtime', '--sign', who]
        if entitlements:
            command += ['--entitlements', ENTITLEMENTS]
        run(*command, path)
    contents = app/'Contents'
    for path in nested_code(contents):
        codesign(path)
    # Only the game host maps the ELF into executable memory and captures
    # voice chat. Signing the bundle signs its principal executable.
    codesign(contents/'MacOS/MeleeUnlocked', entitlements=True)
    codesign(app)
    run('/usr/bin/codesign', '--verify', '--deep', '--strict', '--verbose=2', app)

def notarize(app, version, profile, dist):
    dist.mkdir(exist_ok=True)
    final = dist/f'MeleeUnlocked-{version}-macos-universal.zip'
    with tempfile.TemporaryDirectory(dir=dist) as scratch:
        work = Path(scratch)
        upload = work/'submission.zip'
        run('/usr/bin/ditto', '-c', '-k', '--keepParent', app, upload)
        print('Submitting the signed app to Apple for notarization.', flush=True)
        response = run('/usr/bin/xcrun', 'notarytool', 'submit', upload, '--keychain-profile', profile,
                       '--wait', '--output-format', 'json', capture=True)
        result = json.loads(response)
        if result.get('status') != 'Accepted':
            raise SystemExit(f'Notarization was not accepted. Check the submission log for {result.get("id", "this run")}.')
        run('/usr/bin/xcrun', 'stapler', 'staple', app)
        candidate = work/final.name
        run('/usr/bin/ditto', '-c', '-k', '--norsrc', '--keepParent', app, candidate)
        # Check what a player would extract before replacing an existing release.
        unpacked = work/'unpacked'
        run('/usr/bin/ditto', '-x', '-k', candidate, unpacked)
        restored = unpacked/app.name
        run('/usr/bin/codesign', '--verify', '--deep', '--strict', '--verbose=2', restored)
        run('/usr/bin/xcrun', 'stapler', 'validate', restored)
        run('/usr/sbin/spctl', '--assess', '--type', 'execute', '--verbose', restored)
        candidate.replace(final)
    print('Notarized and stapled', final)

def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--import-cert', type=Path, help='install the downloaded Developer ID Application certificate')
    mode.add_argument('--check-only', action='store_true', help='offline structural checks only')
    mode.add_argument('--sign-only', action='store_true', help='sign and verify without notarizing')
    parser.add_argument('--signing-dir', type=Path, default=SIGNING, help='original certificate request directory')
    parser.add_argument('--team-id', help='select the signing team if multiple identities are installed')
    parser.add_argument('--app', type=Path, default=ROOT/'build-mac-universal/MeleeUnlocked.app')
    parser.add_argument('--profile', default='notary', help='notarytool keychain profile')
    args = parser.parse_args()
    if args.import_cert:
        return import_cert(args.import_cert.resolve(), args.signing_dir.resolve(), args.team_id)
    app = args.app.resolve()
    version = preflight(app)
    if args.check_only:
        return
    sign(app, identity(args.team_id))
    if not args.sign_only:
        notarize(app, version, args.profile, ROOT/'dist')

if __name__ == '__main__':
    main()
