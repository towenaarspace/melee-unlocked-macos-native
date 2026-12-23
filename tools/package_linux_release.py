#!/usr/bin/env python3
"""Package the Linux release: release/MeleeUnlocked-<version>-linux-x86_64.tar.gz.

The same game files as the Windows zip (tools/package_release.py: Sys, SysPlayback, the CRT shader
pack, the settings appearance assets, translations, licenses), with the Linux Source Port, its game
library (with melee_game.dbg and melee_game.snapexcl), the Linux launcher and, in lib/, every
library they need that differs between distributions, so the archive runs on any x86-64 desktop
without installing anything. The archive's root folder is MeleeUnlocked-<version>, which is what the
updater unpacks and copies over the installed folder.

Run inside Linux (WSL is fine) after tools/build_linux.py:
    python3 tools/package_linux_release.py
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat
import struct
import subprocess
import sys
import tarfile
import build_content_release

ROOT = Path(__file__).resolve().parents[1]
EXE = 'melee_' + 'source'

# Libraries the system must provide itself: the C runtime and the loader, the graphics driver stack,
# the display server's client libraries, the sound server's, and udev (from AppImage's exclude list).
SYSTEM_LIBRARIES = (
    'linux-vdso', 'ld-linux', 'libc.so', 'libm.so', 'libdl.so', 'libpthread.so', 'librt.so', 'libresolv.so',
    'libutil.so', 'libanl.so', 'libnsl.so', 'libBrokenLocale', 'libmvec.so',
    'libGL.so', 'libGLX', 'libGLdispatch', 'libEGL', 'libOpenGL', 'libGLESv', 'libdrm', 'libgbm', 'libglapi',
    'libX11', 'libxcb', 'libXau', 'libXdmcp', 'libXext', 'libXrender', 'libXrandr', 'libXcursor', 'libXi',
    'libXinerama', 'libXss', 'libXxf86vm', 'libXfixes', 'libxkbcommon', 'libwayland', 'libdecor',
    'libasound', 'libpulse', 'libpipewire', 'libjack', 'libudev', 'libsystemd', 'libdbus', 'libuuid',
    'libfontconfig', 'libfreetype', 'libexpat', 'libz.so', 'libgcc_s.so',
)

README_IMGUI_REQUIREMENTS = '  - zenity or kdialog for file pickers (most desktops have one).'
README_QT_REQUIREMENTS = '  - The launcher\'s Qt libraries and plugins are in lib/ too. No Qt install is needed.'
README_QT_NOTES = """Launcher window on Wayland, X11 and Steam Game Mode

  The launcher uses Wayland when it runs under Wayland and falls back to X11 (XWayland) otherwise.
  To choose yourself, start it with QT_QPA_PLATFORM set: QT_QPA_PLATFORM=xcb ./MeleeUnlocked for
  X11, QT_QPA_PLATFORM=wayland ./MeleeUnlocked for Wayland. If the window does not open, run it
  from a terminal with QT_DEBUG_PLUGINS=1 and send us what it prints.

Applications menu and links

  On its first start the launcher offers to add itself to your applications menu. Yes also lets
  meleeunlocked:// links from yougame.co open it. Nothing is written outside your home folder.
  Starting the launcher again brings the open window forward.

Controllers in the launcher

  A GameCube adapter or another controller moves Melee's hand over the launcher: A clicks, B goes
  back, Start confirms and the C-stick scrolls. The game gets the adapter as soon as it starts.

Languages

  Japanese, Chinese and Korean need a CJK font such as Noto Sans CJK (fonts-noto-cjk on Debian
  and Ubuntu); most desktops have one.

"""

README = """Melee Unlocked {version} for Linux

Melee Unlocked runs Super Smash Bros. Melee natively on Linux: the same Source Port as on Windows,
with Slippi online, replays and Watch live, spectating, mods, skins, music packs, Gecko codes, the
settings panel, and GameCube adapters, box controllers and other pads. You need your own clean,
uncompressed Melee NTSC 1.02 disc image; none is included.

Experimental: this is the first Linux version. If something does not work, Help > Send logs in
the launcher sends us your log and a note. The Static Recomp engine (needed for Melee 3D) is
Windows only for now.

Start

  ./MeleeUnlocked

Choose your disc image on the Play page, then Play. Settings opens the full settings panel, which
is also in game (F1). Replays lists your replays and the Slippi Launcher's; Watch live plays the
broadcast you open in the Slippi Launcher's Spectate tab. Online is the Melee Unlocked lobby, shared
with Windows players on the same version.

For Steam Game Mode, add the launch option --play to open the game directly without a launcher
window. It uses the ISO and replay choices saved in launcher.ini and picks the compatibility
game on older processors. You can also run ./MeleeUnlocked --play --iso "/path/to/melee.iso".

Requirements

  - An x86-64 Linux desktop and an OpenGL 4.5 graphics driver (Mesa or NVIDIA). Processors without
    AVX2 (older than Intel Haswell 2013 or AMD Ryzen) start the compatibility build beside the game.
  - Everything else the game needs is in lib/ beside it.
{ui_requirements}

{ui_notes}GameCube adapter, box controllers, PlayStation and Switch Pro pads

  Give your desktop user access once, then unplug and reconnect the device:

    sudo install -m 644 51-melee-unlocked-gc-adapter.rules /etc/udev/rules.d/
    sudo udevadm control --reload-rules

  Xbox-style and other pads work without it.

Music packs

  F1 > Audio > turn on Use custom music > Open music packs. Tracks.txt there lists the original
  track names. For /audio/name.hps, put your song at MusicPacks/audio/name.mp3 (or .wav, .m4a,
  .flac, .ogg, or stereo .hps). For random picks, put several songs in MusicPacks/audio/name/; one
  folder named name+othername serves both tracks, such as a stage's main and alternate songs. A
  direct replacement comes before a playlist. Extract ZIP packs first: audio goes directly inside
  MusicPacks. Leave and re-enter the stage or menu to hear a new song. Packs replace music, not
  voices or sound effects.

Stage Builder

  VS Mode > Stage Builder starts a match on a stage you build in game (press Y for the stage menu;
  Export writes Mods/StageBuilder/exports/<name>.sbstage). Shared stages go in
  Mods/StageBuilder/imports. On VS stage select, the Custom stage tile plays any of them. Online,
  both players need the same .sbstage; with Opponent stages on (the launcher's button under
  Try the Beta lobby) the game downloads the opponent's stage. The StageBuilder folder holds the
  editor's base stage overlays (data only, PolyForm Noncommercial, StageBuilder/LICENSE.md); the
  game joins them onto the stages from your own disc. Keep it beside the game.

Updates

  The launcher offers each new version when it starts, and Check for updates on its Play page asks
  again. Update and restart downloads the new release, checks it against the SHA-256 GitHub lists
  for it, puts it over this folder and starts the launcher again. Your settings, saves, replays and
  mods are kept. From a terminal (or over SSH): ./MeleeUnlocked --update does the same.

Saves, settings and logs

  Everything stays in this folder: User/ (memory card, Slippi sign-in), port-settings.ini,
  Replays/, melee_port.log. Help > Send logs sends the log to the developer with your note.

Licensing

  Melee Unlocked is free software under the GNU General Public License version 3 or later
  (licenses/COPYING.txt, notices in licenses/NOTICE.txt). The libraries in lib/ keep their own
  licenses, in licenses/.
"""

UDEV = (ROOT / 'port/linux/51-melee-unlocked-gc-adapter.rules')


def run(*args, **kwargs):
    return subprocess.run([str(a) for a in args], check=True, **kwargs)


def ldd(path):
    out = subprocess.run(['ldd', str(path)], capture_output=True, text=True).stdout
    return {k: v for k, v in ldd_text(out).items() if v != 'not found'}


def ldd_text(out):
    libs = {}
    for line in out.splitlines():   # paths may hold spaces: "name => /a b/name (0x...)"
        line = line.strip()
        if ' => not found' in line:
            libs[line.split(' => ')[0]] = 'not found'
        elif ' => /' in line:
            name, rest = line.split(' => ', 1)
            libs[name] = rest.rsplit(' (0x', 1)[0]
        elif line.startswith('/'):
            path = line.rsplit(' (0x', 1)[0]
            libs[os.path.basename(path)] = path
    return libs


# The xcb-util helpers match 'libxcb' above but are not part of the X client stack: Qt's X11 plugin needs them, and
# desktops without Qt apps often lack them (a clean Fedora or Ubuntu has none). They are bundled, as AppImage
# tools do; libxcb.so.1 and its protocol extensions stay the system's.
BUNDLED_XCB_UTIL = ('libxcb-icccm.so', 'libxcb-image.so', 'libxcb-keysyms.so', 'libxcb-render-util.so',
                    'libxcb-cursor.so', 'libxcb-util.so')


def bundled(name):
    if name.startswith(BUNDLED_XCB_UTIL):
        return True
    return not any(name.startswith(prefix) for prefix in SYSTEM_LIBRARIES)


# The Qt launcher (MELEE_LAUNCHER_UI=qt): Qt loads its plugins at run time, so ldd does
# not list them. These go to lib/qt/plugins/, found through qt.conf beside MeleeUnlocked. A folder name copies the
# whole folder; a file is copied when this Qt has it (the Wayland EGL plugin is optional).
QT_PLUGINS = (
    'platforms/libqxcb.so', 'platforms/libqwayland-generic.so', 'platforms/libqwayland-egl.so',
    'wayland-shell-integration', 'wayland-graphics-integration-client', 'xcbglintegrations',
    # Qt's own only: a build host's other packages put third-party plugins in these two folders (qtforkawesome,
    # adwaita decorations), with dependencies of their own. Bradient draws the title bar where the compositor does not.
    'wayland-decoration-client/libbradient.so', 'iconengines/libqsvgicon.so',
    'imageformats/libqpng.so', 'imageformats/libqjpeg.so', 'imageformats/libqgif.so', 'imageformats/libqsvg.so',
    'imageformats/libqico.so',
)
QT_REQUIRED_PLUGINS = ('platforms/libqxcb.so', 'platforms/libqwayland-generic.so', 'imageformats/libqsvg.so',
                       'imageformats/libqico.so', 'wayland-shell-integration', 'wayland-decoration-client/libbradient.so')
QT_CONF = '[Paths]\nPrefix=.\nPlugins=lib/qt/plugins\n'


def qt_version(launcher):
    """The Qt the launcher links, from its libQt6Core (None for the ImGui launcher)."""
    core = next((path for soname, path in ldd(launcher).items() if soname.startswith('libQt6Core.so')), None)
    if not core:
        return None
    real = os.path.basename(os.path.realpath(core))   # libQt6Core.so.6.4.2
    return real.split('.so.', 1)[1] if '.so.' in real else '6'


def qt_plugin_dir():
    for tool in ('qtpaths6', 'qtpaths', '/usr/lib/qt6/bin/qtpaths', '/usr/lib/qt6/bin/qtpaths6'):
        found = shutil.which(tool)
        if found:
            out = subprocess.run([found, '--query', 'QT_INSTALL_PLUGINS'], capture_output=True, text=True).stdout.strip()
            if out and Path(out).is_dir():
                return Path(out)
    raise SystemExit('cannot find the Qt plugin folder: qtpaths6 is missing (sudo apt install qt6-base-dev-tools)')


def bundle_qt_plugins(folder):
    """Copies the Qt plugins into folder/lib/qt/plugins and writes qt.conf. Returns the plugin files copied."""
    source = qt_plugin_dir()
    target = folder / 'lib' / 'qt' / 'plugins'
    copied = []
    for entry in QT_PLUGINS:
        src = source / entry
        if not src.exists():
            if entry in QT_REQUIRED_PLUGINS:
                raise SystemExit(f'missing Qt plugin {src} (sudo apt install qt6-wayland qt6-svg-dev)')
            continue
        files = sorted(src.glob('*.so')) if src.is_dir() else [src]
        for path in files:
            dst = target / path.relative_to(source)
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(os.path.realpath(path), dst)
            os.chmod(dst, 0o755)
            copied.append(dst)
    (folder / 'qt.conf').write_text(QT_CONF, encoding='utf-8')
    print(f'qt: {len(copied)} plugins from {source}')
    return copied


def shader_pak():
    shaders = ROOT / 'port/third_party/slang-shaders'
    if not (shaders / 'crt').is_dir():
        raise SystemExit(f'missing shader presets: {shaders}')
    entries = sorted((p.relative_to(shaders).as_posix(), p.read_bytes()) for p in shaders.rglob('*') if p.is_file())
    digest = hashlib.sha256()
    for entry, data in entries:
        digest.update(entry.encode('utf-8') + b'\0' + data)
    pak = bytearray(b'MUSHPAK1' + digest.hexdigest()[:16].encode('ascii') + struct.pack('<I', len(entries)))
    for entry, data in entries:
        raw = entry.encode('utf-8')
        pak += struct.pack('<H', len(raw)) + raw + struct.pack('<I', len(data)) + data
    return bytes(pak)


def agent_test_hook_enabled(executable):
    # Inspect the artifact rather than a possibly stale CMake cache. The hook loader always
    # carries this filename, including in stripped builds (the production scanner uses it too).
    return b'agent-test.json' in executable.read_bytes()


def needed_libraries(binary: Path):
    """The DT_NEEDED names of an ELF file."""
    dynamic = subprocess.run(['readelf', '-d', str(binary)], capture_output=True, text=True, check=True).stdout
    return {line.split('[', 1)[1].split(']', 1)[0] for line in dynamic.splitlines() if '(NEEDED)' in line}


def package_snapexcl(source: Path, library: Path, original: Path):
    """Only non-loaded debug sections change in packaging; offsets stay fixed.

    Bind the build's offsets to the final shipped file size, after objcopy/strip.
    Windows retains its existing build-time size contract.
    """
    lines = source.read_text().splitlines()
    sizes = [line for line in lines if line.startswith('# dll_size ')]
    if len(sizes) != 1 or sizes[0] != f'# dll_size {original.stat().st_size}':
        raise SystemExit(f'{source}: dll_size does not match the build library')
    library.with_suffix('.snapexcl').write_text('\n'.join(
        f'# dll_size {library.stat().st_size}' if line.startswith('# dll_size ') else line
        for line in lines) + '\n')


def ship_vulkan_cache(source, target):
    """The warmed Vulkan SPIR-V and its recipes (as tools/package_release.py ships them for Windows):
    SPIR-V is the same on every GPU and driver, so a first Linux session on Vulkan builds its common
    pipelines before the first frame. The recipes ship as vk_recipes.shipped.bin, which an extracted
    update never writes over the player's own vk_recipes.bin. Warm it with tools/vk_warm_cache.py too,
    so the magnifier's lens is in it at every MSAA count."""
    recipes = source / 'vk_recipes.bin'
    if not recipes.is_file():
        print(f'vulkan cache: none at {source} (first Vulkan sessions compile their shaders)')
        return 0
    target.mkdir(parents=True, exist_ok=True)
    count = 0
    for spv in sorted(source.glob('*.spv')):
        shutil.copy2(spv, target / spv.name)
        count += 1
    shutil.copy2(recipes, target / 'vk_recipes.shipped.bin')
    print(f'vulkan cache: {count} SPIR-V files and {recipes.stat().st_size} bytes of recipes from {source}')
    return count


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--build-dir', type=Path, default=ROOT / 'build-linux/port/linux/full')
    parser.add_argument('--game-build-dir', type=Path, default=ROOT / 'build-linux-game')
    # The compatibility build for processors without AVX2 (tools/build_linux.py --cpu SSE2): without it
    # those players' game stopped on its first instruction with code 132.
    parser.add_argument('--compat-build-dir', type=Path, default=ROOT / 'build-linux-compat/port/linux/full')
    parser.add_argument('--compat-game-build-dir', type=Path, default=ROOT / 'build-linux-game-compat')
    parser.add_argument('--out', type=Path, default=ROOT / 'release')
    # The Stage Builder's base stage kit (tools/build_stagebuilder_kit.py): data only, kept beside the game, which
    # joins it onto the player's own disc stages for the in-game editor (mexstages/stagebuilder_fork/sb_base.c).
    parser.add_argument('--stagebuilder-kit', type=Path, default=ROOT / 'build-stagebuilder-kit/StageBuilder',
                        help='the StageBuilder/ folder from tools/build_stagebuilder_kit.py')
    parser.add_argument('--ghost-ai-dir', type=Path, default=None,
                        help='ghost_ai_<pro>.bin for each released pro plus ghost_ai_models.json (Fight a pro)')
    parser.add_argument('--pro-ai-dir', type=Path,
                        default=ROOT / 'release/ProAI' if (ROOT / 'release/ProAI/catalog.json').is_file() else None,
                        help='Fight a pro: a ProAI folder from tools/ghost_ai/phillip_catalog.py; '
                             'libonnxruntime.so comes from port/third_party/onnxruntime/bin (tools/fetch_onnxruntime.py)')
    args = parser.parse_args()
    if sys.platform != 'linux':
        parser.error('run this inside Linux (WSL is fine)')
    version = (ROOT / 'VERSION').read_text().strip()
    exe = args.build_dir / EXE
    launcher = args.build_dir / 'launcher' / 'MeleeUnlocked'
    game = args.game_build_dir / 'melee_game.so'
    snapexcl = args.game_build_dir / 'melee_game.snapexcl'
    compat_exe = args.compat_build_dir / (EXE + '_compat')
    compat_game = args.compat_build_dir / 'melee_game_compat.so'
    compat_snapexcl = args.compat_game_build_dir / 'melee_game.snapexcl'
    for need in (exe, launcher, game, snapexcl, compat_exe, compat_game, compat_snapexcl):
        if not need.is_file():
            raise SystemExit(f'missing {need} (run tools/build_linux.py first)')
    agent_hook = agent_test_hook_enabled(exe)
    hook_status = 'ON (STAGING ONLY; not a production package)' if agent_hook else 'OFF'
    print('YOUGAME_AGENT_TEST_HOOK=' + hook_status, flush=True)
    reported = subprocess.run([str(exe), '--version'], capture_output=True, text=True, timeout=60).stdout.strip()
    if reported != version:
        raise SystemExit(f'the Source Port reports {reported!r}, not {version!r}')
    reported = subprocess.run([str(compat_exe), '--version'], capture_output=True, text=True, timeout=60).stdout.strip()
    if reported != version:
        raise SystemExit(f'the compatibility build reports {reported!r}, not {version!r}')
    for binary in (compat_exe, compat_game):
        listing = subprocess.run(['objdump', '-d', '--no-show-raw-insn', str(binary)], capture_output=True, text=True).stdout
        if any(' %ymm' in line or ',%ymm' in line or 'vfmadd' in line for line in listing.splitlines()):
            raise SystemExit(f'{binary} uses AVX instructions; the compatibility build must not')
    if version.encode() not in launcher.read_bytes():
        raise SystemExit(f'the launcher was built before VERSION became {version}')
    # The Stage Builder is part of every full build: the editor in both game libraries (sourceport/patches/
    # stagebuilder-native.patch hooks it into Battlefield and Final Destination, so the sources must have been
    # prepared by tools/prepare_native_sources.py), the stage transfer in the host, the Opponent stages switch in the
    # launcher, and the kit beside the game.
    for library in (args.game_build_dir / 'melee_game.dbg', args.compat_game_build_dir / 'melee_game.dbg'):
        symbols = subprocess.run(['nm', str(library)], capture_output=True, text=True).stdout
        for sym in ('sb_attach_runtime', 'mu_gr_stagebuilder', 'sb_base_prepare'):
            if not any(line.endswith(' ' + sym) for line in symbols.splitlines()):
                raise SystemExit(f'{library} has no {sym}: the Stage Builder is missing '
                                 '(run tools/prepare_native_sources.py, then tools/build_linux.py)')
    for decomp_dir in (ROOT / 'build-native/decomp', ROOT / 'sourceport/extern/melee'):
        if (decomp_dir / 'src/melee/gr/grbattle.c').is_file():
            if 'sb_attach_runtime' not in (decomp_dir / 'src/melee/gr/grbattle.c').read_text(errors='replace'):
                raise SystemExit(f'{decomp_dir} lacks the Stage Builder hooks (run tools/prepare_native_sources.py '
                                 'and build again)')
            break
    for binary, marker in ((exe, b'sb stage: port'), (compat_exe, b'sb stage: port'), (launcher, b'MELEE_SB_DOWNLOADS')):
        if marker not in binary.read_bytes():
            raise SystemExit(f'{binary} has no Stage Builder support ({marker.decode()!r} missing)')
    kit = args.stagebuilder_kit
    hosts = ('battlefield', 'finaldestination')
    for need in tuple(f'base_{h}.overlay.dat' for h in hosts) + ('VERSION', 'LICENSE.md'):
        if not (kit / need).is_file():
            raise SystemExit(f'missing {kit / need} (run tools/build_stagebuilder_kit.py first)')
    module = (ROOT / 'sourceport/game/mexstages/stagebuilder/UPSTREAM').read_text().strip()
    if (kit / 'VERSION').read_text().strip() != module:
        raise SystemExit(f'the Stage Builder kit in {kit} is not from the module\'s commit {module} '
                         '(run tools/build_stagebuilder_kit.py again)')

    name = f'MeleeUnlocked-{version}' + ('-agent-test' if agent_hook else '')
    stage = args.out / 'linux-stage'
    folder = stage / name
    if stage.exists():
        shutil.rmtree(stage)
    folder.mkdir(parents=True)
    (folder / 'BUILD-INFO.txt').write_text('YOUGAME_AGENT_TEST_HOOK=' + hook_status + '\n', encoding='utf-8')

    # The programs, without their debug information; the game library's goes to melee_game.dbg, linked
    # back to it, as the Windows build's does (addr2line -e melee_game.dbg reads crash offsets).
    shutil.copy2(exe, folder / EXE)
    shutil.copy2(launcher, folder / 'MeleeUnlocked')
    run('strip', '--strip-unneeded', folder / EXE)
    run('strip', '--strip-unneeded', folder / 'MeleeUnlocked')
    # The game build already split them (sourceport/game/CMakeLists.txt). The debug file's sections are
    # compressed (a third of the size; gdb and addr2line read them as is), then the library's debug link
    # is written again so it carries the compressed file's CRC. Only that non-loaded section changes.
    dbg = args.game_build_dir / 'melee_game.dbg'
    if not dbg.is_file():
        raise SystemExit(f'missing {dbg} (built with melee_game)')
    shutil.copy2(game, folder / 'melee_game.so')
    shutil.copy2(dbg, folder / 'melee_game.dbg')
    run('objcopy', '--compress-debug-sections=zlib', folder / 'melee_game.dbg')
    subprocess.run(['objcopy', '--remove-section=.gnu_debuglink', '--add-gnu-debuglink=melee_game.dbg',
                    'melee_game.so'], cwd=folder, check=True)
    # The compatibility pair, which the launcher starts on processors without AVX2. Its debug file stays
    # out of the archive (the AVX2 one is most of its size); the link to the other one is removed.
    shutil.copy2(compat_exe, folder / (EXE + '_compat'))
    shutil.copy2(compat_game, folder / 'melee_game_compat.so')
    run('strip', '--strip-unneeded', folder / (EXE + '_compat'))
    run('objcopy', '--remove-section=.gnu_debuglink', folder / 'melee_game_compat.so')

    # Fight a pro: one network per released pro beside the Source Port, as in the Windows zip.
    for pro_file in [] if args.ghost_ai_dir is None else [f'ghost_ai_{pro}.bin' for pro in ('mang0', 'zain', 'cody', 'amsa')] + ['ghost_ai_models.json']:
        source = args.ghost_ai_dir / pro_file
        if not source.is_file():
            raise SystemExit(f'missing {source} (the pro AI files for Fight a pro)')
        shutil.copy2(source, folder / pro_file)

    # lib/: the bundled libraries and their license files.
    lib = folder / 'lib'
    lib.mkdir()
    # Fight a pro with Phillip's policies: ProAI/ beside the game and onnxruntime in lib/ (dlopen).
    if args.pro_ai_dir:
        catalog = json.loads((args.pro_ai_dir / 'catalog.json').read_text())
        if catalog.get('version') != 1 or not catalog.get('models'):
            raise SystemExit(f'{args.pro_ai_dir}/catalog.json: no policies')
        (folder / 'ProAI').mkdir()
        # As in the Windows zip: each pro's own policy ships, a matchup policy downloads the first
        # time its pairing is played (Phillip's from Hugging Face, ours from the content release).
        sources = ('https://huggingface.co/vladfi/phillip-models/resolve/', build_content_release.CONTENT_BASE)
        for model in catalog['models']:
            source = args.pro_ai_dir / model['file']
            # As package_release.py (12-05): an imitation policy with a download source is fetched on its
            # first pick, like the matchup policies, when it is not in the catalog folder.
            if model['kind'] != 'imitation' or (model.get('source') and not source.is_file()):
                if not str(model.get('source') or '').startswith(sources):
                    raise SystemExit(f"Fight a pro policy {model['file']} has nowhere to download from: "
                                     f"run tools/build_content_release.py and upload it to the content release")
                continue
            if not source.is_file():
                raise SystemExit(f'missing Fight a pro policy: {source}')
            if hashlib.sha256(source.read_bytes()).hexdigest() != model['sha256']:
                raise SystemExit(f'Fight a pro policy changed: {source}')
            shutil.copy2(source, folder / 'ProAI' / source.name)
        shutil.copy2(args.pro_ai_dir / 'catalog.json', folder / 'ProAI' / 'catalog.json')
        ort = ROOT / 'port/third_party/onnxruntime/bin/libonnxruntime.so'
        if not ort.is_file():
            raise SystemExit(f'missing {ort} (py -3.12 tools/fetch_onnxruntime.py --linux)')
        shutil.copy2(ort, lib / 'libonnxruntime.so')
        os.chmod(lib / 'libonnxruntime.so', 0o755)
        print(f"Fight a pro: {len(catalog['models'])} Phillip policies")
    # bin/: the shader tools the OpenGL renderer runs (renderer_gl.cpp looks in bin/ first). Without
    # them the game stopped on its first frame ("Cannot run spirv-cross") on systems lacking them.
    tools_dir = folder / 'bin'
    tools_dir.mkdir()
    shader_tools = []
    for tool in ('glslangValidator', 'spirv-cross'):
        found = shutil.which(tool)
        if not found:
            raise SystemExit(f'missing {tool} on the build machine (apt install glslang-tools spirv-cross)')
        shutil.copy2(os.path.realpath(found), tools_dir / tool)
        os.chmod(tools_dir / tool, 0o755)
        shader_tools.append(tools_dir / tool)
    # DXC (libdxcompiler.so, the same compiler Windows uses): the Vulkan renderer compiles its shaders
    # with it from bin/ (gx_dxc_linux.cpp), with glslangValidator as the fallback.
    dxc = ROOT / 'port/third_party/dxc/linux/libdxcompiler.so'
    if not dxc.is_file():
        raise SystemExit(f'missing {dxc}')
    shutil.copy2(dxc, tools_dir / 'libdxcompiler.so')
    os.chmod(tools_dir / 'libdxcompiler.so', 0o755)
    shader_tools.append(tools_dir / 'libdxcompiler.so')
    qt = qt_version(launcher)
    qt_plugins = bundle_qt_plugins(folder) if qt else []
    libraries = {}
    for binary in (exe, launcher, game, compat_exe, compat_game, *shader_tools, *qt_plugins):
        libraries.update(ldd(binary))
    licenses = folder / 'licenses'
    licenses.mkdir()
    packages = set()
    for soname, path in sorted(libraries.items()):
        if not bundled(soname):
            continue
        shutil.copy2(os.path.realpath(path), lib / soname)
        os.chmod(lib / soname, 0o755)
        owner = subprocess.run(['dpkg', '-S', os.path.realpath(path)], capture_output=True, text=True).stdout
        if not owner:
            owner = subprocess.run(['dpkg', '-S', path], capture_output=True, text=True).stdout
        if owner:
            packages.add(owner.split(':')[0].strip())
    for dxc_licence in ('LICENSE-LLVM.txt', 'LICENSE-MS.txt'):
        shutil.copy2(ROOT / 'port/third_party/dxc' / dxc_licence, licenses / f'directx-shader-compiler-{dxc_licence[8:]}')
    for package in sorted(packages):
        copyright_file = Path('/usr/share/doc') / package / 'copyright'
        if copyright_file.is_file():
            shutil.copyfile(copyright_file, licenses / f'lib-{package}.txt')
            os.chmod(licenses / f'lib-{package}.txt', 0o644)   # a build host's doc files can be 0777 (GitHub Actions runner)
    # librashader (shader presets), loaded at run time with dlopen, so ldd does not list it. Built from
    # its source tag (port/third_party/librashader/README.txt); without it the presets are off.
    rashader = ROOT / 'port/third_party/librashader/bin/librashader.so'
    if rashader.is_file():
        shutil.copy2(rashader, lib / 'librashader.so')
        os.chmod(lib / 'librashader.so', 0o755)
    else:
        print('lib: librashader.so not built; shader presets will be off on Linux')
    print(f'lib: {sum(1 for p in lib.iterdir() if p.is_file())} libraries from {len(packages)} packages')
    # A program's RUNPATH only serves its own direct dependencies, so each bundled library gets its own
    # ($ORIGIN = lib/): otherwise libcurl looked for librtmp and libssl in the system's folders, which
    # failed on SteamOS (librtmp missing, a newer libssl than the bundled libcrypto).
    for path in lib.iterdir():
        if path.is_file():
            run('patchelf', '--set-rpath', '$ORIGIN', path)
    for path in qt_plugins:
        run('patchelf', '--set-rpath', '$ORIGIN/../../..', path)
    # The game libraries get a RUNPATH only when they need a bundled library. They are linked at a fixed
    # address with their own layout, and patchelf can damage that: on Debian 13 (binutils 2.44,
    # patchelf 0.18) it moved .dynstr and wrote a wrong .gnu.hash header, so the loader crashed opening
    # melee_game.so (signal 11 in ld-linux). Today they need only libc and libm, which are the system's.
    for game_library in (folder / 'melee_game.so', folder / 'melee_game_compat.so'):
        if needed_libraries(game_library) & {p.name for p in lib.iterdir()}:
            run('patchelf', '--set-rpath', '$ORIGIN/lib', game_library)
    # Last step that changes either game library: bind the snapshot ranges to the shipped size now.
    package_snapexcl(snapexcl, folder / 'melee_game.so', game)
    package_snapexcl(compat_snapexcl, folder / 'melee_game_compat.so', compat_game)
    for tool in shader_tools:
        run('patchelf', '--set-rpath', '$ORIGIN/../lib', tool)
    # Prove it: with no help from the environment, every dependency the package bundles resolves to lib/.
    env = {k: v for k, v in os.environ.items() if k != 'LD_LIBRARY_PATH'}
    wrong = []
    for binary in [folder / EXE, folder / 'MeleeUnlocked', folder / 'melee_game.so', folder / (EXE + '_compat'),
                   folder / 'melee_game_compat.so', *shader_tools, *(p for p in lib.iterdir() if p.is_file()),
                   *qt_plugins]:
        out = subprocess.run(['ldd', str(binary)], capture_output=True, text=True, env=env).stdout
        dynamic = subprocess.run(['readelf', '-d', str(binary)], capture_output=True, text=True).stdout
        needed = {line.split('[', 1)[1].split(']', 1)[0] for line in dynamic.splitlines() if '(NEEDED)' in line}
        # Each binary's own dependencies (what its RUNPATH serves); libraries only a system library
        # pulls in (the sound server's codecs) come with that system library.
        for soname, where in ldd_text(out).items():
            if soname not in needed:
                continue
            if (lib / soname).exists() and Path(where).resolve() != (lib / soname).resolve():
                wrong.append(f'{binary.name}: {soname} -> {where}')
            if where == 'not found':
                wrong.append(f'{binary.name}: {soname} not found')
    if wrong:
        raise SystemExit('bundled libraries do not resolve inside lib/:\n  ' + '\n  '.join(wrong[:20]))
    print('lib: every bundled dependency resolves inside lib/')
    # And each game library still loads: the launcher's crash report showed only the loader for this.
    for game_library in (folder / 'melee_game.so', folder / 'melee_game_compat.so'):
        loaded = subprocess.run([sys.executable, '-I', '-c', 'import ctypes, sys; ctypes.CDLL(sys.argv[1], mode=1)',
                                 str(game_library)], capture_output=True, text=True, env=env, timeout=120)
        if loaded.returncode != 0:
            raise SystemExit(f'{game_library.name} does not load (exit {loaded.returncode}): {loaded.stderr.strip()[-300:]}')
    print('game: melee_game.so and melee_game_compat.so load')

    # The game files, as in the Windows release.
    sys_src = ROOT / 'port/slippi_sys'
    sys_dst = folder / 'Sys'
    (sys_dst / 'GameSettings').mkdir(parents=True)
    shutil.copy2(sys_src / 'GameSettings/GALE01r2.ini', sys_dst / 'GameSettings/GALE01r2.ini')
    shutil.copy2(sys_src / 'codehandler.bin', sys_dst / 'codehandler.bin')
    shutil.copy2(sys_src / 'bootloader.gct', sys_dst / 'bootloader.gct')
    shutil.copytree(sys_src / 'GameFiles', sys_dst / 'GameFiles')
    coef = sys_src / 'GC/dsp_coef.bin'
    if hashlib.sha256(coef.read_bytes()).hexdigest() != 'c41e7d9f763da40983e83a5291cbecec1f536fd8b08ac6dda05eab33f57501ea':
        raise SystemExit(f'missing or unrecognized free DSP coefficient table: {coef}')
    (sys_dst / 'GC').mkdir()
    shutil.copy2(coef, sys_dst / 'GC/dsp_coef.bin')
    playback = ROOT / 'port/slippi_sys_playback'
    if (playback / 'codehandler.bin').is_file():
        shutil.copytree(playback, folder / 'SysPlayback', ignore=shutil.ignore_patterns('README.md', '.git*'))
        (folder / 'SysPlayback/GC').mkdir(exist_ok=True)
        shutil.copy2(coef, folder / 'SysPlayback/GC/dsp_coef.bin')
    # Two of Slippi's Sys files are mostly Nintendo's own disc assets (compliance review, 10-25): they never ship. The
    # host rebuilds them from the player's disc (host/sysgen.cpp reads deltas/ beside the program), as on the Mac.
    deltas = json.loads((ROOT / 'port/sys_deltas/manifest.json').read_text())
    for target in {f['target'] for f in deltas['files']}:
        for sys_folder in ('Sys', 'SysPlayback'):
            (folder / sys_folder / 'GameFiles/GALE01' / target).unlink(missing_ok=True)
    (folder / 'deltas').mkdir()
    shutil.copy2(ROOT / 'port/sys_deltas/manifest.json', folder / 'deltas/manifest.json')
    for f in deltas['files']:
        shutil.copy2(ROOT / 'port/sys_deltas' / f['delta'], folder / 'deltas' / f['delta'])
    # How the YouGame app starts this build, beside the program as on Windows (tools/package_release.py).
    shutil.copy2(ROOT / 'port/yougame/yougame-native.json', folder / 'yougame-native.json')
    (folder / 'Shaders').mkdir()
    (folder / 'Shaders/crt-shaders.pak').write_bytes(shader_pak())
    if (ROOT / 'lang').is_dir():
        shutil.copytree(ROOT / 'lang', folder / 'lang')
    # The launcher's picture of Bailey (the Windows launcher has her compiled in).
    (folder / 'ui').mkdir()
    shutil.copy2(ROOT / 'port/app/bailey_cut.bmp', folder / 'ui/bailey.bmp')
    ui_src = ROOT / 'port/runtime/gx/ui_sources'
    for source in ('gd_melee', 'mockups', 'menu_previews', 'vendor', 'redesigned'):
        shutil.copytree(ui_src / source / 'assets', folder / 'ui_sources' / source)
    for sub in ('User/Slippi', 'Replays', 'MusicPacks', 'Borders', 'VideoBackgrounds', 'Mods/Discs', 'Mods/Saves'):
        (folder / sub).mkdir(parents=True, exist_ok=True)
    shutil.copy2(ROOT / 'docs/training-mods.md', folder / 'TrainingMods.md')
    shutil.copytree(args.stagebuilder_kit, folder / 'StageBuilder')
    for sub in ('exports', 'imports', 'downloads'):
        (folder / 'Mods/StageBuilder' / sub).mkdir(parents=True, exist_ok=True)
    shutil.copy2(UDEV, folder / UDEV.name)
    staging = 'STAGING AGENT-TEST BUILD — NOT FOR PRODUCTION\n\n' if agent_hook else ''
    (folder / 'README.txt').write_text(staging + README.format(
        version=version, ui_requirements=README_QT_REQUIREMENTS if qt else README_IMGUI_REQUIREMENTS,
        ui_notes=README_QT_NOTES if qt else ''), encoding='utf-8')
    shutil.copy2(ROOT / 'recomplauncher.json', folder / 'recomplauncher.json')   # RecompLauncher's file, top level
    for src, dst in ((ROOT / 'LICENSE', 'COPYING.txt'), (ROOT / 'NOTICE', 'NOTICE.txt'),
                     (ROOT / 'port/third_party/dht/LICENCE', 'dht.txt'),
                     (ROOT / 'port/third_party/monocypher/LICENCE.md', 'monocypher.md'),
                     (ROOT / 'port/third_party/enet/LICENSE', 'enet.txt'),
                     (ROOT / 'port/third_party/imgui/LICENSE.txt', 'imgui.txt'),
                     (ROOT / 'port/third_party/stb/LICENSE', 'stb.txt'),
                     (ROOT / 'port/third_party/zstd/LICENSE', 'zstd.txt'),
                     (ROOT / 'port/third_party/bzip2/LICENSE', 'bzip2.txt'),
                     (ROOT / 'port/third_party/lzma/lzma-sdk.txt', 'lzma-sdk.txt'),
                     (ROOT / 'port/third_party/earcut/LICENSE', 'earcut.txt'),
                     (ROOT / 'port/third_party/librashader/LICENSE.md', 'librashader-MPL-2.0.md'),
                     (ROOT / 'docs/licenses/dsp-coefficients.txt', 'dsp-coefficients.txt'),
                     (ROOT / 'docs/licenses/hps_decode-MIT.txt', 'hps_decode.txt'),
                     (ROOT / 'docs/licenses/slippilab-MIT.txt', 'slippilab.txt'),
                     (ROOT / 'docs/licenses/slippi-ai-MIT.txt', 'phillip-slippi-ai-MIT.txt'),
                     (ROOT / 'port/third_party/onnxruntime/LICENSE', 'onnxruntime.txt'),
                     (ROOT / 'port/third_party/onnxruntime/ThirdPartyNotices.txt', 'onnxruntime-third-party.txt'),
                     (ROOT / 'port/runtime/gx/ui_sources/gd_melee/assets/kit/SourceSans3-OFL.md', 'source-sans-3-OFL.md'),
                     (ROOT / 'docs/licenses/barlow-OFL.txt', 'barlow-OFL.txt'),
                     (ROOT / 'docs/licenses/barlow-condensed-OFL.txt', 'barlow-condensed-OFL.txt'),
                     (ROOT / 'docs/licenses/jetbrains-mono-OFL.txt', 'jetbrains-mono-OFL.txt'),
                     (ROOT / 'docs/third-party-ui-attribution.md', 'ui-attribution.md'),
                     (ROOT / 'docs/third-party-training-mode-ce.txt', 'training-mode-ce.txt')):
        if not src.is_file():
            raise SystemExit(f'missing license text: {src}')
        shutil.copy2(src, licenses / dst)
    if qt:
        lgpl = next((p for p in (Path('/usr/share/common-licenses/LGPL-3'),
                                 *sorted(Path('/usr/share/doc').glob('libqt6core6*/copyright'))) if p.is_file()), None)
        if not lgpl:
            raise SystemExit("missing Qt's license text (/usr/share/common-licenses/LGPL-3)")
        shutil.copyfile(lgpl, licenses / 'qt-LGPL-3.0.txt')
        os.chmod(licenses / 'qt-LGPL-3.0.txt', 0o644)
        with open(licenses / 'NOTICE.txt', 'a', encoding='utf-8') as notice:
            notice.write(f'\n- Qt {qt} (LGPL-3.0-only), the launcher\'s toolkit, linked dynamically: its libraries are the\n'
                         f'  libQt6*.so files in lib/ and its plugins are in lib/qt/plugins/; licenses/qt-LGPL-3.0.txt.\n')
    ship_vulkan_cache(ROOT / 'shadercache/vulkan-v1', folder / 'shadercache/vulkan-v1')
    # The Lab view's fighter packs are their own download, as on Windows: MeleeUnlocked-Lab.zip on the
    # content release, fetched the first time the Lab view is used. The same checks as
    # tools/package_release.py: the packs here must be the ones in the zip the game names by hash.
    lab_packs = sorted((ROOT / 'build/lab').glob('*.lab'))
    if len(lab_packs) != 27:
        raise SystemExit(f'Lab packs missing: {len(lab_packs)} of 27 in build/lab (run tools/build_lab_assets.py)')
    lab_zip = ROOT / 'release/content-1/MeleeUnlocked-Lab.zip'
    if not lab_zip.is_file() or hashlib.sha256(lab_zip.read_bytes()).hexdigest() != build_content_release.pinned_lab_sha():
        raise SystemExit(f'{lab_zip} is missing or is not the zip the game checks for (tools/build_content_release.py)')
    if not build_content_release.lab_zip_matches(lab_zip, ROOT / 'build/lab'):
        raise SystemExit(f'the Lab packs in build/lab differ from {lab_zip}: publish them as a new content release')
    (folder / 'Lab').mkdir(exist_ok=True)
    (folder / 'Lab' / 'README.txt').write_text(
        "The Lab view's fighters are a separate download (about 85 MB). The game fetches them the first\n"
        'time the Lab view is turned on (Ctrl+F3) and keeps them here through updates.\n', encoding='utf-8')
    # Mod import tools: the system's 7-Zip and xdelta3, as the Windows release carries its own.
    tools = folder / 'tools'
    tools.mkdir()
    # 7za first (owner 12-12, SteamOS: "mods like the ACE build can't unpack"): 7zr opens only .7z, and the ACE build is
    # a .zip. 7za (and 7zz) open .7z, .zip and the rest on their own, with no 7z.so beside them.
    for wanted, names in (('7za', ('7zz', '7za', '7z', '7zr')), ('xdelta3', ('xdelta3',))):
        found = next((shutil.which(n) for n in names if shutil.which(n)), None)
        if found and open(found, 'rb').read(2) == b'#!':
            # Debian's 7zip installs 7zr as a two-line sh wrapper around /usr/lib/7zip/7zr: it only works where that
            # path exists, so a wrapper is never shipped (build 98 on Actions carried one). Ship the program it runs.
            import re as _re
            target = _re.search(r'exec\s+(\S+)', open(found, encoding='utf-8', errors='replace').read())
            real = target.group(1) if target else ''
            if real and os.path.isfile(real) and open(real, 'rb').read(4) == b'\x7fELF':
                print(f'{wanted}: {found} is a wrapper; bundling the program it runs, {real}')
                found = real
            else:
                print(f'warning: {found} is a script wrapper, not a program; {wanted} not bundled')
                found = None
        if found:
            shutil.copy2(found, tools / wanted)
            for soname, path in ldd(found).items():
                if bundled(soname) and not (lib / soname).exists():
                    shutil.copy2(os.path.realpath(path), lib / soname)
        else:
            print(f'warning: {wanted} not found on this system; mod archives will need it installed')
    # A desktop entry players can copy to their applications directory. The launcher also offers, on its first start,
    # to write one with absolute paths into ~/.local/share (qt/DesktopEntry.cpp), which also opens meleeunlocked:// links.
    # %u passes such a link through; StartupWMClass matches the window (WM_CLASS instance MeleeUnlocked).
    (folder / 'MeleeUnlocked.desktop').write_text(
        '[Desktop Entry]\nType=Application\nName=Melee Unlocked\nComment=Super Smash Bros. Melee, natively\n'
        'Exec=sh -c \'cd "$(dirname "$(readlink -f "%k")")" && exec ./MeleeUnlocked "$@"\' sh %u\n'
        'Icon=meleeunlocked\nTerminal=false\nCategories=Game;\n'
        'MimeType=x-scheme-handler/meleeunlocked;\nStartupWMClass=MeleeUnlocked\n',
        encoding='utf-8')
    for path in folder.rglob('*'):
        if path.name.endswith('.md') and path.parent == folder and path.name != 'TrainingMods.md':
            raise SystemExit(f'private notes in the package: {path}')

    archive = args.out / f'{name}-linux-x86_64.tar.gz'
    if archive.exists():
        archive.unlink()
    with tarfile.open(archive, 'w:gz', compresslevel=9) as tar:
        # The crash symbols stay in the unpacked folder (addr2line reads them there); the game never opens them.
        tar.add(folder, arcname=name, filter=lambda item: None if item.name.endswith('.dbg') else item)
    symbols = args.out / 'symbols' / f'{name}-linux'
    symbols.mkdir(parents=True, exist_ok=True)
    shutil.copy2(folder / 'melee_game.dbg', symbols / 'melee_game.dbg')   # kept for crash reports (bugwatch release_check reads it)
    total = sum(p.stat().st_size for p in folder.rglob('*') if p.is_file())
    print(f'{archive} ({archive.stat().st_size / 1e6:.1f} MB packed, {total / 1e6:.1f} MB unpacked)')


if __name__ == '__main__':
    main()
