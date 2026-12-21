"""Package one Mac slice or a universal app from existing local build inputs."""
from pathlib import Path
import bundle_icon, prepare_content
from build_full import ARCH, GAME_LIBRARY, SDL, TOOLS, SHADER_SEED, build_dir, mac_build_version
import argparse, hashlib, json, os, plistlib, re, runpy, shutil, subprocess, sys
ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT/'build-mac-full'
APP = BUILD/'MeleeUnlocked.app'
# The ELF, exclusions, and Sys assets must come from the same native build.
GAME_ASSETS = GAME_LIBRARY.parent

def mac_readme(version, cpu):
    return f"""Melee Unlocked {version} for macOS ({cpu})

Requires macOS 15 or later. Intel Macs need AVX2 and FMA.
Move MeleeUnlocked.app to Applications, open the launcher and select your own
Melee NTSC 1.02 disc image. Select Play to start offline without a YouGame account.

Updating
The launcher checks at startup. You decide when to install unless you turn on
Update automatically. Close the game before installing. To replace the app by
hand, quit the launcher too. Read RELEASE_NOTES.md for this version's changes.

Data and backups
In Finder, choose Go to Folder and enter
~/Library/Application Support/Melee Unlocked
The launcher keeps your settings, saves and default replay folder there. Back
up any custom replay or mod folders separately. To uninstall, quit the game
and launcher, then move the app to the Trash. This leaves your data in place.

Video export
MP4 export uses a separate FFmpeg executable. The launcher looks in
/opt/homebrew/bin and /usr/local/bin. If you start it from a shell, you can
set MELEE_FFMPEG to the full path of your own executable.
"""


def copy(src, dst):
    if not src.exists():
        raise SystemExit(f'Missing on-disk packaging input: {src}')
    dst.parent.mkdir(parents=True, exist_ok=True)
    if src.is_dir():
        shutil.copytree(src, dst, symlinks=False, ignore=shutil.ignore_patterns('.git*', 'README.md'))
    else:
        shutil.copy2(src, dst, follow_symlinks=True)

def universal(output_dir, unsigned=False):
    """One app for Apple silicon and Intel from the two packaged single-slice apps: both hosts in one
    binary (lipo), each slice's game beside it (melee_game-<arch>.so, which the host picks), every other
    resource byte-identical between the two. Native arm64 runs first on Apple silicon."""
    apps = {arch: build_dir(False, None, arch)/'MeleeUnlocked.app' for arch in ('arm64', 'x86_64')}
    for arch, app in apps.items():
        if not (app/'Contents/MacOS/MeleeUnlocked').is_file():
            raise SystemExit(f'Package the {arch} app first: MELEE_MAC_ARCH={arch} python3 -B port/mac/package_full.py')
    infos = {arch: plistlib.loads((app/'Contents/Info.plist').read_bytes()) for arch, app in apps.items()}
    if infos['arm64']['CFBundleShortVersionString'] != infos['x86_64']['CFBundleShortVersionString']:
        raise SystemExit('The two apps are different versions; rebuild both')
    games = {'melee_game.so', 'melee_game.snapexcl', 'build-manifest.json', 'README.txt'}
    def files(app):
        res = app/'Contents/Resources'
        return {str(p.relative_to(res)): hashlib.sha256(p.read_bytes()).hexdigest()
                for p in res.rglob('*') if p.is_file() and str(p.relative_to(res)) not in games}
    shared = files(apps['arm64'])
    if shared != files(apps['x86_64']):
        differ = sorted(set(shared.items()) ^ set(files(apps['x86_64']).items()))[:5]
        raise SystemExit(f'The two apps differ outside their games: {differ}')
    out = (output_dir.resolve() if output_dir else ROOT/'build-mac-universal')/'MeleeUnlocked.app'
    if out.exists():
        shutil.rmtree(out)
    shutil.copytree(apps['arm64'], out, symlinks=False)
    exe = out/'Contents/MacOS/MeleeUnlocked'
    for program in ['MeleeUnlocked', 'MeleeUnlockedLauncher']:
        parts = [str(app/'Contents/MacOS'/program) for app in (apps['arm64'], apps['x86_64'])]
        if not all(Path(part).is_file() for part in parts):
            raise SystemExit(f'The Swift launcher and game are required for release. Missing {program}.')
        merged = out/'Contents/MacOS'/program
        subprocess.run(['/usr/bin/lipo', '-create', *parts, '-output', str(merged)], check=True)
        # Local slices retain their debug info. Remove object paths from the shipping archive.
        subprocess.run(['/usr/bin/strip', '-S', str(merged)], check=True, capture_output=True)
    res = out/'Contents/Resources'
    for name in ['melee_game.so', 'melee_game.snapexcl', 'build-manifest.json']:
        (res/name).unlink()
    manifests = {}
    for arch, app in apps.items():
        src = app/'Contents/Resources'
        shutil.copy2(src/'melee_game.so', res/f'melee_game-{arch}.so')
        shutil.copy2(src/'melee_game.snapexcl', res/f'melee_game-{arch}.snapexcl')
        manifests[arch] = json.loads((src/'build-manifest.json').read_text())
        manifests[arch]['game_sha256'] = hashlib.sha256((src/'melee_game.so').read_bytes()).hexdigest()
    (res/'build-manifest.json').write_text(json.dumps(manifests, indent=2)+'\n')
    version = infos['arm64']['CFBundleShortVersionString']
    (res/'README.txt').write_text(mac_readme(version, 'Apple silicon and Intel'), encoding='utf-8')
    info = infos['arm64']; info['LSArchitecturePriority'] = ['arm64', 'x86_64']
    (out/'Contents/Info.plist').write_bytes(plistlib.dumps(info))
    assert not any(p.is_symlink() for p in out.rglob('*')), 'Bundle contains symlinks'
    # Ad-hoc signature for local runs only; a release needs the Developer ID signature.
    if not unsigned:
        subprocess.run(['/usr/bin/codesign', '--force', '--deep', '--sign', '-', str(out)], check=True)
    subprocess.run(['/usr/bin/lipo', '-info', str(exe)], check=True)
    print('Universal bundle (unsigned):' if unsigned else 'Universal bundle (ad-hoc signed):', out)

def main():
    global BUILD, APP
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--agent-test-hook', action='store_true', help='Package the STAGING ONLY hook variant')
    parser.add_argument('--output-dir', type=Path, help='Destination containing MeleeUnlocked.app (default: build directory)')
    parser.add_argument('--unsigned', action='store_true', help='Prepare files only, with no signing commands')
    parser.add_argument('--universal', action='store_true', help='Merge the packaged arm64 and x86_64 apps into one (build-mac-universal)')
    args = parser.parse_args()
    if args.universal:
        return universal(args.output_dir, args.unsigned)
    BUILD = build_dir(args.agent_test_hook)
    APP = (args.output_dir.resolve() if args.output_dir else BUILD)/'MeleeUnlocked.app'
    if not (BUILD/'MeleeUnlocked').is_file():
        raise SystemExit('Build the full host first: python3 -B port/mac/build_full.py')
    version = (ROOT/'VERSION').read_text().strip()
    manifest = BUILD/'build-manifest.json'
    if not manifest.is_file():
        raise SystemExit('Missing full-host build manifest. Rebuild before packaging.')
    built = json.loads(manifest.read_text())
    if (built.get('build_script') != 'port/mac/build_full.py' or
        built.get('host_entry') != 'port/app/main.cpp'):
        raise SystemExit('Packaging requires build_full.py with port/app/main.cpp; dev spike hosts cannot ship')
    if built.get('version') != version or built.get('host_sha256') != hashlib.sha256((BUILD/'MeleeUnlocked').read_bytes()).hexdigest():
        raise SystemExit('Full host does not match the current version/build manifest; rebuild first')
    artifact_hook = b'agent-test.json' in (BUILD/'MeleeUnlocked').read_bytes()
    if built.get('agent_test_hook') != args.agent_test_hook or artifact_hook != args.agent_test_hook:
        raise SystemExit('Agent-test variant does not match the build manifest/binary; rebuild first')
    if not artifact_hook:
        subprocess.run(['sh', str(ROOT/'port/tests/agent_test_hook_absent.sh'),
                        str(BUILD/'MeleeUnlocked')], check=True)
    for needed in [GAME_LIBRARY, GAME_LIBRARY.with_suffix('.snapexcl'), GAME_ASSETS/'Sys/GC/dsp_coef.bin']:
        if not needed.is_file():
            raise SystemExit(f'Missing native build input: {needed}')
    if APP.exists():
        shutil.rmtree(APP)
    contents = APP/'Contents'
    res = contents/'Resources'
    copy(ROOT/'port/mac/update.sh', res/'update.sh')
    (res/'Launcher.icns').write_bytes(bundle_icon.icns((ROOT/'port/app/launcher.ico').read_bytes()))
    notes = ROOT/'release'/f'RELEASE_NOTES_{version}.md'
    if notes.is_file():
        copy(notes, res/'RELEASE_NOTES.md')
    copy(BUILD/'MeleeUnlocked', contents/'MacOS/MeleeUnlocked')
    # The launcher is the app's main program; it starts the game (MeleeUnlocked) beside it.
    launcher = (BUILD/'MeleeUnlockedLauncher').is_file()
    if launcher:
        copy(BUILD/'MeleeUnlockedLauncher', contents/'MacOS/MeleeUnlockedLauncher')   # the Mac style (SwiftUI)
        for icon in sorted((ROOT/'port/app/stock_icons').glob('*.ico')):             # the Mac style's stock icons
            copy(icon, res/'ui/stock_icons'/icon.name)
        for emote in sorted((ROOT/'port/app/emotes').glob('*.png')):                 # the chat's :walter: and :bailey:
            copy(emote, res/'ui/emotes'/emote.name)
    copy(SDL/'lib/libSDL2-2.0.0.dylib', contents/'Frameworks/libSDL2-2.0.0.dylib')
    # The Vulkan backend (gx_vulkan.cpp) runs on MoltenVK (fork): Khronos' official universal release, v1.4.2
    # (MoltenVK-macos.tar), kept in deps/moltenvk (or MELEE_MAC_MOLTENVK) with its Apache-2.0 license.
    moltenvk = Path(os.environ.get('MELEE_MAC_MOLTENVK', str(ROOT.parent/'deps/moltenvk')))
    copy(moltenvk/'libMoltenVK.dylib', contents/'Frameworks/libMoltenVK.dylib')
    copy(moltenvk/'LICENSE', contents/'Resources/licenses/MoltenVK-LICENSE.txt')
    if launcher:
        # Strip the development SDL search path from the shipped launcher.
        binary = contents/'MacOS/MeleeUnlockedLauncher'
        text = subprocess.run(['/usr/bin/otool', '-l', str(binary)], check=True, capture_output=True, text=True).stdout
        for path in sorted(set(re.findall(r'path (/.*?) \(offset', text))):
            subprocess.run(['/usr/bin/install_name_tool', '-delete_rpath', path, str(binary)], check=True, capture_output=True)
        if not args.unsigned:
            subprocess.run(['/usr/bin/codesign', '--force', '--sign', '-', str(binary)], check=True, capture_output=True)
    content = prepare_content.CONTENT
    prepare_content.validate(content)
    for name in prepare_content.STAGES:
        copy(content/'StageBuilder'/name, res/'StageBuilder'/name)
    for name in (*prepare_content.MODELS, 'catalog.json'):
        copy(content/'ProAI'/name, res/'ProAI'/name)
    copy(content/'libonnxruntime.dylib', contents/'Frameworks/libonnxruntime.dylib')
    copy(GAME_LIBRARY,res/'melee_game.so')
    if SHADER_SEED.is_dir():
        copy(SHADER_SEED,res/'shader-seed')
    copy(GAME_LIBRARY.with_suffix('.snapexcl'),res/'melee_game.snapexcl')
    for tool in ['glslangValidator','spirv-cross']:
        # copy2 follows the glslang symlink (equivalent to cp -L).
        copy(TOOLS/tool,res/'bin'/tool)
    if launcher:
        # The Mods page's patch tool (port/mac/build_mod_tools.py: universal xdelta3 3.0.11), with its license and
        # source. .7z mods are unpacked by the system's bsdtar, so no 7-Zip ships.
        xdelta = TOOLS/'xdelta3'
        if not xdelta.is_file():
            raise SystemExit(f'Missing {xdelta}: python3 -B port/mac/build_mod_tools.py')
        copy(xdelta, res/'tools/xdelta3')
        copy(ROOT/'port/third_party/mod_tools/xdelta-COPYING.txt', res/'licenses/xdelta3-COPYING.txt')
        copy(ROOT/'port/third_party/mod_tools/SOURCES.txt', res/'licenses/mod-tools-SOURCES.txt')
    # Linux release's runtime asset list, mapped to Resources. All mutable state lives in --user-dir.
    for src, dst in [('port/slippi_sys','Sys'), ('port/slippi_sys_playback','SysPlayback'),
                     ('port/slippi_sys_general','slippi_sys_general'),('lang','lang')]:
        copy(ROOT/src, res/dst)
    shutil.copytree(GAME_ASSETS/'Sys',res/'Sys',dirs_exist_ok=True,symlinks=False)
    copy(GAME_ASSETS/'Sys/GC/dsp_coef.bin',res/'Sys/GC/dsp_coef.bin')
    copy(GAME_ASSETS/'Sys/GC/dsp_coef.bin',res/'SysPlayback/GC/dsp_coef.bin')
    # Two of Slippi's Sys files are mostly Nintendo's own disc assets (compliance review, 10-25): they never ship. The
    # host rebuilds them from the player's disc (host/sysgen.cpp reads Resources/deltas, next to Sys).
    deltas = json.loads((ROOT/'port/sys_deltas/manifest.json').read_text())
    disc_derived = {f['target'] for f in deltas['files']}
    for folder in ['Sys','SysPlayback','slippi_sys_general']:
        for name in disc_derived:
            (res/folder/'GameFiles/GALE01'/name).unlink(missing_ok=True)
    (res/'deltas').mkdir()
    copy(ROOT/'port/sys_deltas/manifest.json',res/'deltas/manifest.json')
    for f in deltas['files']:
        copy(ROOT/'port/sys_deltas'/f['delta'],res/'deltas'/f['delta'])
    # v0.9.204: package_linux_release.py imports build_content_release beside it; run_path does not add its folder.
    if str(ROOT/'tools') not in sys.path:
        sys.path.insert(0, str(ROOT/'tools'))
    packaging = runpy.run_path(str(ROOT/'tools/package_linux_release.py'),run_name='mac_pack')
    (res/'Shaders').mkdir()
    (res/'Shaders/crt-shaders.pak').write_bytes(packaging['shader_pak']())
    copy(ROOT/'port/app/bailey_cut.bmp',res/'ui/bailey.bmp')
    for source in ['gd_melee','mockups','menu_previews','vendor','redesigned']:
        copy(ROOT/'port/runtime/gx/ui_sources'/source/'assets',res/'ui_sources'/source)
    copy(ROOT/'docs/training-mods.md',res/'TrainingMods.md')
    # Keep the same notices as the Linux packaging script, without executing Linux packaging.
    import ast
    tree = ast.parse((ROOT/'tools/package_linux_release.py').read_text())
    for node in ast.walk(tree):
        if isinstance(node,ast.For) and isinstance(node.target,ast.Tuple) and [n.id for n in node.target.elts if isinstance(n,ast.Name)] == ['src','dst']:
            def rooted_path(expression):
                if isinstance(expression, ast.Name) and expression.id == 'ROOT':
                    return ROOT
                if isinstance(expression, ast.BinOp) and isinstance(expression.op, ast.Div):
                    return rooted_path(expression.left) / ast.literal_eval(expression.right)
                raise SystemExit('Unsupported source in Linux release license list')
            for pair in node.iter.elts:
                copy(rooted_path(pair.elts[0]), res/'licenses'/ast.literal_eval(pair.elts[1]))
    for name in prepare_content.NOTICES.values():
        copy(content/'licenses'/name, res/'licenses'/name)
    staging = 'STAGING ONLY: STAGING AGENT-TEST BUILD. NOT FOR PRODUCTION\n\n' if artifact_hook else ''
    (res/'README.txt').write_text(staging + mac_readme(version, ARCH), encoding='utf-8')
    (res/'build-manifest.json').write_text(json.dumps(built, indent=2)+'\n')
    version = (ROOT/'VERSION').read_text().strip()
    info = dict(CFBundleIdentifier='co.yougame.meleeunlocked', CFBundleName='Melee Unlocked',
                CFBundleDisplayName='Melee Unlocked', CFBundleIconFile='Launcher.icns', CFBundleExecutable='MeleeUnlockedLauncher' if launcher else 'MeleeUnlocked',
                CFBundlePackageType='APPL',CFBundleShortVersionString=version, CFBundleVersion=mac_build_version(),
                LSMinimumSystemVersion='15.0',LSArchitecturePriority=[ARCH],
                LSApplicationCategoryType='public.app-category.games',
                NSHighResolutionCapable=True, NSPrincipalClass='NSApplication',
                NSMicrophoneUsageDescription='Melee Unlocked uses your microphone for voice chat and microphone testing when you turn them on.',
                CFBundleURLTypes=[dict(CFBundleURLName='co.yougame.meleeunlocked', CFBundleTypeRole='Viewer',
                                       CFBundleURLSchemes=['meleeunlocked'])])
    with (contents/'Info.plist').open('wb') as f:
        plistlib.dump(info,f)
    assert not any(p.is_symlink() for p in APP.rglob('*')), 'Bundle contains symlinks'
    shipped = sorted(str(p.relative_to(APP)) for p in APP.rglob('*') if p.name in disc_derived)
    assert not shipped, f'Bundle carries disc-derived Sys files: {shipped}'
    subprocess.run(['/usr/bin/otool','-L',str(contents/'MacOS/MeleeUnlocked')],check=True)
    print('Unsigned bundle:',APP)
if __name__ == '__main__':
    main()
