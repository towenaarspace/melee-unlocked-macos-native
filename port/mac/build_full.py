"""Incremental macOS host build for one CPU slice (MELEE_MAC_ARCH or --arch: x86_64 or arm64).

Release options by default, as on Windows and Linux: Doubles, Squad Strike and the Ranked branch on.
Folders: build-mac-full (x86_64) or build-mac-full-arm64, plus -hook for staging hooks and -nosquad
for a host without Squad Strike."""
from pathlib import Path
import argparse, concurrent.futures, hashlib, json, os, shlex, shutil, subprocess, sys, time
ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / 'build-mac-full'
RANKED_BRANCH = True  # Match port/CMakeLists.txt and the native game.
ARCHES = ('x86_64', 'arm64')
ARCH = os.environ.get('MELEE_MAC_ARCH', 'x86_64')
if ARCH not in ARCHES:
    sys.exit('MELEE_MAC_ARCH must be x86_64 or arm64')
# The game library for this slice, with its .snapexcl and Sys folder beside it (and the reference digest
# for check_full.py). The x86_64 game is the Linux release build; the arm64 game is the aarch64 build.
DEFAULT_GAME_LIBRARY = ROOT / 'build-mac-input' / ('melee_game.so' if ARCH == 'x86_64' else 'arm64/melee_game.so')
GAME_LIBRARY = Path(os.environ.get('MELEE_GAME_LIBRARY', str(DEFAULT_GAME_LIBRARY))).resolve()
# Local inputs that are not in the repo. Each can be pointed elsewhere; the defaults live in the
# ignored build-mac-deps folder next to the build output.
DEPS = Path(os.environ.get('MELEE_MAC_DEPS', str(ROOT / 'build-mac-deps'))).resolve()
# SDL2 laid out as include/SDL2/*.h and lib/libSDL2-2.0.0.dylib (the release framework, flattened).
SDL = Path(os.environ.get('MELEE_MAC_SDL', str(DEPS / 'sdl2'))).resolve()
# glslangValidator and spirv-cross, shipped in Resources/bin for the GL renderer.
TOOLS = Path(os.environ.get('MELEE_MAC_TOOLS', str(DEPS / 'tools/bin'))).resolve()
# Optional scale-2 shader seed folder (made by check_full.py seed-build).
SHADER_SEED = Path(os.environ.get('MELEE_MAC_SHADER_SEED', str(DEPS / 'shader-seed'))).resolve()

def mac_build_version():
    # Fork: the app's build number (CFBundleVersion, which the fork's updater compares): VERSION, plus
    # .MAC_REVISION (port/mac/launcher/MAC_REVISION) for Mac-only fix builds of the same official release.
    version = (ROOT/'VERSION').read_text().strip()
    rev = ROOT/'port/mac/launcher/MAC_REVISION'
    revision = rev.read_text().split()[0] if rev.is_file() and rev.read_text().split() else '0'
    return version if revision == '0' else f'{version}.{revision}'

def squad_env():
    # On in every release since 0.9.990; the game library must be built the same way.
    return os.environ.get('MELEE_SQUAD_STRIKE', 'ON').upper() in ('ON', '1', 'TRUE')

def build_dir(agent_test_hook=False, squad=None, arch=None):
    # Each slice and variant gets its own directory so objects never mix between them.
    squad = squad_env() if squad is None else squad
    arch = arch or ARCH
    return ROOT / ('build-mac-full' + ('' if arch == 'x86_64' else '-' + arch) +
                   ('-hook' if agent_test_hook else '') + ('' if squad else '-nosquad'))

def memory_gate():
    while True:
        output = subprocess.check_output(['memory_pressure'], text=True)
        line = next(s for s in output.splitlines() if 'free percentage' in s)
        print(line, flush=True)
        if int(line.split()[-1].rstrip('%')) >= 15:
            return
        print('Below 15%; waiting 60 seconds', flush=True)
        time.sleep(60)

def generate(command, path):
    pending = path.with_suffix('.pending' + path.suffix)
    pending.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run([*command, str(pending)], check=True)
    if not path.exists() or pending.read_bytes() != path.read_bytes():
        pending.replace(path)
    else:
        pending.unlink()

def compiler_flags():
    return ['-arch',ARCH,'-mmacosx-version-min=15.0','-O2','-g','-fno-strict-aliasing',
             '-ffp-contract=off','-pthread','-Wno-unknown-pragmas','-Wno-multichar','-Wno-deprecated-declarations']

def build_launcher(flags, version):
    """Link the shared launcher core to the native SwiftUI front end."""
    objects = BUILD/'launcher-objects'
    objects.mkdir(exist_ok=True)
    gen = objects/'gen'
    gen.mkdir(exist_ok=True)
    tp = Path('port/third_party'); L = 'port/linux/launcher'
    # The Windows launcher's built-in mod catalog, read out of launcher_mods.inl (as the Linux build does).
    generate([sys.executable, '-I', f'{L}/extract_mod_catalog.py', 'port/app/launcher_mods.inl'], gen/'mod_catalog_builtin.inc')
    compat = [f'{L}/core/launcher_core.cpp', f'{L}/core/lobby_core.cpp', f'{L}/core/mods_core.cpp', f'{L}/core/lang_core.cpp',
              f'{L}/core/links_core.cpp', f'{L}/core/lunar_core.cpp', 'port/app/launcher_melee_assets.cpp', 'port/app/launcher_replay_data.cpp',
              'port/app/launcher_lobby_p2p.cpp', 'port/app/launcher_yougame.cpp', 'port/runtime/host/updater.cpp',
              'port/linux/compat/compat.cpp', 'port/linux/compat/winhttp_ws.cpp', 'port/app/launcher_mod_catalog.cpp',
              'port/runtime/host/mod_scan.cpp', 'port/runtime/host/mod_profile.cpp', 'port/app/launcher_room.cpp']
    # The YouGame lobby's data lives beside its GDI page in launcher_yglobby.cpp: compiled unchanged over win_ui's
    # no-op window and drawing calls.
    win_ui = ['port/app/launcher_yglobby.cpp', f'{L}/core/yglobby_core.cpp', f'{L}/core/win_ui/lobby_linux.cpp']
    core_plain = ['port/app/launcher_trace_view.cpp', 'port/runtime/host/net_trace_read.cpp', 'port/app/launcher_yougame_app.cpp',
                  'port/runtime/hle/yougame_channel.cpp', f'{L}/core/pad_core.cpp', 'port/app/disc_rvz.cpp', 'port/app/replay_slpz.cpp']
    c = [str(tp/'dht/dht.c'), str(tp/'monocypher/monocypher.c'), str(tp/'monocypher/monocypher-ed25519.c')]
    c += [str(p) for part in ['common','decompress','compress'] for p in sorted((tp/'zstd'/part).glob('*.c'))]
    c += [str(tp/'lzma'/n) for n in ['LzmaDec.c','Lzma2Dec.c']]
    c += [str(tp/'bzip2'/n) for n in ['blocksort.c','huffman.c','crctable.c','randtable.c','compress.c','decompress.c','bzlib.c']]
    includes = [f'-I{L}/core','-Iport/app','-Iport/runtime/host','-Iport/linux/compat','-I'+str(gen),'-Iport/linux','-Iport/runtime/abi',
                '-Iport/runtime/hle','-Iport/runtime/ppc','-Iport/runtime/gx','-Iport/third_party','-Iport/third_party/dht',
                '-Iport/third_party/monocypher','-Iport/third_party/lzma','-Iport/third_party/bzip2','-Iport/third_party/zstd',
                '-I'+str(SDL/'include'),'-I'+str(SDL/'include/SDL2')]
    defines = ['-DMELEE_LINUX', f'-DMELEE_PORT_VERSION="{version}"', f'-DMELEE_MAC_LAUNCHER_VERSION="{mac_build_version()}"', '-DZSTD_DISABLE_ASM=1', '-DXXH_NAMESPACE=ZSTD_', '-DBZ_EXPORT', '-DNOMINMAX']
    cxx = ['/usr/bin/clang++', *flags, '-std=c++17', '-Wno-unknown-pragmas', *defines]
    jobs = []
    for src in compat:
        jobs.append((src, [*cxx, '-include', 'port/linux/compat/windows.h', *includes]))
    for src in win_ui:
        jobs.append((src, [*cxx, '-include', 'port/linux/compat/windows.h', '-include', f'{L}/core/win_ui/win_ui.h', f'-I{L}/core/win_ui', *includes]))
    for src in core_plain:
        jobs.append((src, [*cxx, *includes]))
    for src in c:
        jobs.append((src, ['/usr/bin/clang', *flags, '-w', *defines, *includes]))
    jobs.append(('port/mac/mac_dialogs.mm', ['/usr/bin/clang++', *flags, '-std=c++17', '-fobjc-arc']))
    jobs.append(('port/mac/mac_desktop.mm', ['/usr/bin/clang++', *flags, '-std=c++17', '-fobjc-arc']))
    def compile_job(job):
        src, cmd = job
        obj = objects/(src.replace('/','_')+'.o')
        stamp = obj.with_suffix('.flags'); fingerprint = hashlib.sha256(repr(cmd).encode()).hexdigest()
        dep = obj.with_suffix('.d')
        deps = [Path(src)]
        if dep.exists():
            deps += [Path(x) for x in shlex.split(dep.read_text().replace('\\\n',' ').split(':',1)[1])]
        if not (obj.exists() and stamp.exists() and stamp.read_text() == fingerprint and
                all(x.exists() and x.stat().st_mtime <= obj.stat().st_mtime for x in deps)):
            memory_gate()
            print('Compile', src, flush=True)
            subprocess.run([*cmd, '-MMD', '-MF', str(dep), '-c', src, '-o', str(obj)], check=True)
            stamp.write_text(fingerprint)
        return str(obj)
    # The Mac style (owner 12-17): a SwiftUI window over the same core, through a small C bridge (port/mac/launcher).
    jobs.append(('port/mac/launcher/bridge.cpp', [*cxx, f'-I{L}/core', '-Iport/app', '-Iport/runtime/host', '-Iport/third_party']))
    paths = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
        for i in range(0, len(jobs), 2):
            paths += list(pool.map(compile_job, jobs[i:i+2]))
    swift = sorted(str(p) for p in Path('port/mac/launcher').glob('*.swift'))
    target = ('arm64' if ARCH == 'arm64' else 'x86_64') + '-apple-macos15.0'
    memory_gate()
    print('Swift', ' '.join(Path(s).name for s in swift), flush=True)
    subprocess.run(['/usr/bin/xcrun', 'swiftc', '-O', '-g', '-swift-version', '5', '-target', target, '-module-name', 'MeleeUnlockedLauncher',
                    '-import-objc-header', 'port/mac/launcher/bridge.h', *swift, *paths, '-lc++',
                    '-Xlinker', '-rpath', '-Xlinker', '@executable_path/../Frameworks', '-Xlinker', '-rpath', '-Xlinker', str(SDL/'lib'),
                    '-L'+str(SDL/'lib'), '-lSDL2-2.0.0', '-lcurl', '-liconv', '-framework', 'OpenGL', '-framework', 'AppKit',
                    '-framework', 'Security', '-framework', 'CoreServices', '-framework', 'IOKit', '-framework', 'UniformTypeIdentifiers',
                    '-o', str(BUILD/'MeleeUnlockedLauncher')], check=True)
    print('Launcher:', BUILD/'MeleeUnlockedLauncher', flush=True)

def main():
    global BUILD, ARCH
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--agent-test-hook', action='store_true', help='STAGING ONLY: enable agent-test.json hooks')
    parser.add_argument('--arch', choices=ARCHES, default=ARCH, help='CPU slice to build (default MELEE_MAC_ARCH, else x86_64)')
    parser.add_argument('--no-doubles', action='store_true', help='leave console Doubles out (every release has it; the game library must match)')
    parser.add_argument('--unsigned', action='store_true', help='Package without ad hoc signing')
    parser.add_argument('--host-only', action='store_true', help='Compile and link the host without game assets or packaging')
    parser.add_argument('--yougame-mac-tray-from', help='First shipped Mac YouGame Staging version supporting --yougame-tray (X.Y.Z)')
    parser.add_argument('--yougame-mac-prod-tray-from', help='First shipped Mac YouGame (production) version supporting --yougame-tray (X.Y.Z)')
    parser.add_argument('--yougame-start-staging', action='store_true', help='test builds: start and link YouGame Staging instead of YouGame')
    # Based on Squad Strike by Chris (x9x9x9x9x9), https://github.com/x9x9x9x9x9/squad-strike v1.0.0, used with the author's permission (11-03-2026)
    parser.add_argument('--squad-strike', action=argparse.BooleanOptionalAction,
                        default=squad_env(),
                        help='MELEE_SQUAD_STRIKE: squad host ABI, on by default as in every release (pair with a matching game library)')
    parser.add_argument('--launcher-only', action='store_true', help='Build the Swift launcher without private game inputs')
    args = parser.parse_args()
    if args.arch != ARCH:
        sys.exit('Pick the slice with MELEE_MAC_ARCH so check_full.py and package_full.py agree: MELEE_MAC_ARCH=' + args.arch)
    os.environ['MELEE_MAC_ARCH'] = ARCH
    for flag, value in [('--yougame-mac-tray-from', args.yougame_mac_tray_from), ('--yougame-mac-prod-tray-from', args.yougame_mac_prod_tray_from)]:
        if not value:
            continue
        parts = value.split('.')
        if len(parts) != 3 or any(not p.isascii() or not p.isdigit() or len(p) > 5 or int(p) > 65535 for p in parts):
            parser.error(flag + ' must be three version components, each 0..65535')
    os.environ['MELEE_SQUAD_STRIKE'] = 'ON' if args.squad_strike else 'OFF'  # package_full (subprocess) resolves the same directory
    BUILD = build_dir(args.agent_test_hook, args.squad_strike)
    os.chdir(ROOT)
    BUILD.mkdir(exist_ok=True)
    if args.launcher_only:
        build_launcher(compiler_flags(), (ROOT/'VERSION').read_text().strip())
        return
    gen = BUILD / 'gen/port-generated'
    primary = build_dir(False, True, 'x86_64')
    if BUILD != primary:
        # The recomp is identical; only host/runtime objects differ between slices and variants.
        gen.mkdir(parents=True, exist_ok=True)
        for name in ['hle_decls.h', 'guest_symbols.h']:
            shutil.copy2(primary/'gen/port-generated'/name, gen/name)
    needed_inputs = [SDL/'include/SDL2/SDL.h', SDL/'lib/libSDL2-2.0.0.dylib', gen/'hle_decls.h', gen/'guest_symbols.h']
    if not args.host_only:
        needed_inputs += [GAME_LIBRARY, GAME_LIBRARY.with_suffix('.snapexcl'), GAME_LIBRARY.parent/'Sys/GC/dsp_coef.bin']
    for needed in needed_inputs:
        if not needed.exists():
            sys.exit(f'Missing on-disk input: {needed}')
    if not args.host_only:
        from elf_imports import missing
        unbound = missing(GAME_LIBRARY)
        if unbound:
            sys.exit(f'{GAME_LIBRARY.name} imports {", ".join(unbound)}, which port/mac/elf_loader.cpp does not bind: '
                     'add them to its table, or the game stops at start on every Mac')
    generate(['python3', 'tools/generate_fobj_host.py'], BUILD/'gen/FObjHost.cpp')
    generate(['python3', 'tools/native_recording_codes.py'], BUILD/'gen/native_recording_codes.h')
    # Chat's hidden-word list as a header, exactly as port/linux/full/CMakeLists.txt writes it.
    words = (ROOT/'port/runtime/hle/chat_hidden_words.txt').read_text()
    chat = ('// Generated from runtime/hle/chat_hidden_words.txt by port/mac/build_full.py.\n#pragma once\n'
            'namespace chat {\ninline constexpr const char* kHiddenWords = R"WORDS(' + words + ')WORDS";\n}\n')
    chat_header = BUILD/'gen/chat_hidden_words.h'
    if not chat_header.exists() or chat_header.read_text() != chat:
        chat_header.write_text(chat)
    sources = []
    for directory in ['ppc', 'hle', 'host', 'gx']:
        sources += sorted(Path('port/runtime', directory).glob('*.cpp'))
    removed = {'leaf_stencils', 'leaf_translator', 'ram_translator', 'gx_d3d11', 'gx_d3d12', 'gx_dlss5',
               'gx_dlss5_scaling', 'gx_dxr_gpu_scene', 'gx_dxr_path_tracer', 'gx_streamline', 'gx_xess', 'gx_fsr', 'gx_fsr_vk', 'rtx_scene', 'rtx_tracer', 'rtx_melee_integrator',
               'gx_backend', 'pc_settings_dx11', 'audio'}
    sources = [p for p in sources if p.stem not in removed]
    sources += sorted(Path('port/runtime/mu_net').glob('*.cpp'))
    sources += [Path(p) for p in ['port/third_party/slippilib/SlippiGame.cpp', 'port/linux/compat/compat.cpp',
        'port/linux/compat/winhttp_ws.cpp', 'port/linux/xinput_sdl.cpp', 'port/linux/hid_linux.cpp', 'port/linux/renderer_gl.cpp',
        'port/linux/renderer_presenter.cpp', 'port/mac/mac_gl.mm', 'port/mac/elf_loader.cpp', 'port/mac/linux_abi_arm64.cpp', str(BUILD.relative_to(ROOT)/'gen/FObjHost.cpp'),
        'port/app/main.cpp', 'port/app/source_host.cpp', 'port/app/source_guest_boundary.cpp', 'port/app/source_p2p.cpp']]
    # Export video runs the player's own FFmpeg program (port/mac/video_export_mac.cpp); its libraries are not linked.
    # Audio (fork): CoreAudio's output unit (port/mac/audio_coreaudio.cpp) in place of SDL's audio_sdl.cpp.
    sources += [p for p in sorted(Path('port/linux/full').glob('*.cpp')) if p.name not in ('video_export_ffmpeg.cpp', 'audio_sdl.cpp')]
    sources += [Path('port/mac/audio_coreaudio.cpp'), Path('port/mac/coreaudio_out.cpp')]
    sources += [Path('port/app/video_export.cpp'), Path('port/mac/video_export_mac.cpp')]
    sources += [Path('port/mac/embed_mac.mm')]
    sources += [Path('port/mac/mac_desktop.mm')]   # open, link handlers and the Trash (mac_desktop.h)
    sources += [Path('port/mac/gx_metal.mm'), Path('port/mac/gx_metal_settings.cpp'),   # the Metal backend (fork)
                Path('port/third_party/imgui/backends/imgui_impl_metal.mm')]   # and its settings panel
    sources += sorted(Path('port/third_party/enet').glob('*.c'))
    # The GameCube adapter, read by this host (MELEE_MAC_DIRECT_ADAPTER): the bundled libusb with its
    # darwin backend, and the IOKit HID route Apple's own HID driver leaves open.
    LIBUSB = Path('port/third_party/libusb')
    sources += [LIBUSB/'libusb'/n for n in ['core.c','descriptor.c','hotplug.c','io.c','strerror.c','sync.c']]
    sources += [LIBUSB/'libusb/os'/n for n in ['darwin_usb.c','events_posix.c','threads_posix.c']]
    sources += [Path('port/mac/gc_adapter_hid_mac.cpp')]
    sources += sorted(Path('port/third_party/monocypher').glob('*.c'))
    # Voice chat's codec (port/cmake/opus.cmake): libopus 1.5.2, float, plain C.
    for part in ['celt', 'silk', 'silk/float', 'src']:
        sources += sorted(Path('port/third_party/opus', part).glob('*.c'))
    # .slpz replays (main.cpp playable_replay and the compress path): replay_slpz.cpp and zstd both ways, as
    # port/app/disc_rvz.cmake builds them for Windows and Linux.
    sources += [Path('port/app/replay_slpz.cpp')]
    for part in ['common', 'decompress', 'compress']:
        sources += sorted(Path('port/third_party/zstd', part).glob('*.c'))
    sources += [Path('port/third_party/imgui', p) for p in ['imgui.cpp','imgui_draw.cpp','imgui_tables.cpp',
        'imgui_widgets.cpp','backends/imgui_impl_sdl2.cpp','backends/imgui_impl_opengl3.cpp','backends/imgui_impl_vulkan.cpp']]
    version = (ROOT/'VERSION').read_text().strip()
    flags = compiler_flags()
    cpp = ['-std=c++17','-include','port/linux/compat/windows.h','-DMELEE_LINUX','-DGX_PC_SETTINGS',
           '-DMELEE_SOURCE_PORT', '-DMELEE_MAC_DIRECT_ADAPTER=1', f'-DMELEE_PORT_VERSION="{version}"','-DMELEE_CPU_BASELINE_NAME="AVX2"' if ARCH == 'x86_64' else '-DMELEE_CPU_BASELINE_NAME="ARM64"',
           '-DMELEE_GAME_LIBRARY_NAME="melee_game.so"','-DYOUGAME_RANKED_BRANCH=1','-DYOUGAME_COMPAT_TAG=""',
           '-DMELEE_VERSION_COMMAS='+','.join((version.split('.')+['0']*4)[:4]),
           '-DMELEE_PLAYBACK_GCT_BASE=0u','-DMELEE_PLAYBACK_GCT_SIZE=0u','-DGX_SHADER_CACHE_VERSION="mac-gl-1"',
           # The Vulkan renderer (gx_vulkan.cpp, MoltenVK on the Mac) opens the loader at run time: headers only.
           '-DIMGUI_IMPL_VULKAN_NO_PROTOTYPES']
    if not args.no_doubles:
        cpp += ['-DMELEE_DOUBLES=1']
    if args.yougame_mac_tray_from:
        cpp += [f'-DMELEE_YOUGAME_MAC_TRAY_FROM="{args.yougame_mac_tray_from}"']
    if args.yougame_mac_prod_tray_from:
        cpp += [f'-DMELEE_YOUGAME_MAC_PROD_TRAY_FROM="{args.yougame_mac_prod_tray_from}"']
    if args.yougame_start_staging:
        cpp += ['-DMELEE_YOUGAME_START_STAGING=1']
    if args.squad_strike:
        cpp += ['-DMU_SQUAD=1']
    for p in ['port/linux/compat','port/linux','port/app','port/runtime/ppc','port/runtime/hle','port/runtime/host',
              'port/runtime/gx','port/runtime/mu_net','port/runtime/abi','port/third_party','native',str(BUILD/'gen'),
              str(gen),'port/third_party/enet/include','port/third_party/monocypher','port/third_party/imgui','port/third_party/onnxruntime/include',
              'port/third_party/imgui/backends','port/third_party/vulkan-headers/include','port/third_party/opus/include',
              'port/third_party/libusb/libusb',
              str(SDL/'include'),str(SDL/'include/SDL2')]:
        cpp += ['-I'+p]
    cflags = ['-DHAS_SOCKLEN_T=1','-DHAS_POLL=1','-DHAS_FCNTL=1','-DHAS_MSGHDR_FLAGS=1',
              '-DHAS_GETADDRINFO=1','-DHAS_GETNAMEINFO=1','-DHAS_INET_PTON=1','-DHAS_INET_NTOP=1',
              '-Iport/third_party/enet/include']
    """Link the shared launcher core to the native SwiftUI front end."""
    objects = BUILD/'objects'
    objects.mkdir(exist_ok=True)
    def compile_one(source):
        obj = objects/(str(source).replace('/','_')+'.o')
        dep, stamp = obj.with_suffix('.d'), obj.with_suffix('.flags')
        opts = [*flags, *(['-std=c++17'] if source.suffix == '.mm' else cflags if source.suffix == '.c' else cpp)]
        if source.name == 'coreaudio_out.cpp':
            # CoreAudio's headers must not see the Win32 compatibility typedefs either.
            opts = [*flags, '-std=c++17']
        if source.name in ('embed_mac.mm', 'mac_desktop.mm', 'gx_metal.mm', 'imgui_impl_metal.mm'):
            # AppKit must not see the Win32 compatibility typedefs/macros.
            opts = [*flags, '-std=c++17', '-fblocks', '-fno-objc-arc',
                    '-I'+str(SDL/'include'), '-I'+str(SDL/'include/SDL2'), '-Iport/third_party/imgui']
        # Based on Squad Strike by Chris (x9x9x9x9x9), https://github.com/x9x9x9x9x9/squad-strike v1.0.0, used with the author's permission (11-03-2026)
        if args.squad_strike and source.suffix == '.mm':
            opts += ['-DMU_SQUAD=1']  # AppKit units also see guarded host header layouts.
        if RANKED_BRANCH and str(source).startswith(('port/runtime/', 'port/app/', 'port/linux/', 'port/mac/')):
            opts += ['-DYOUGAME_RANKED_BRANCH=1']
        if not args.no_doubles and source.suffix == '.mm':
            opts += ['-DMELEE_DOUBLES=1']  # as the Linux build defines it for every unit
        if args.agent_test_hook and (str(source).startswith(('port/runtime/', 'port/app/',
                                                            'port/linux/', 'port/mac/')) or
                                    source == Path('port/third_party/slippilib/SlippiGame.cpp')):
            # Include runtime platform replacements and host app units, as in CMake.
            opts += ['-DYOUGAME_AGENT_TEST_HOOK']
        if source.as_posix() != 'port/app/main.cpp' and ARCH == 'x86_64':
            opts += ['-mavx2', '-mfma']
        if source.as_posix().startswith('port/third_party/zstd/') or source.as_posix() == 'port/app/replay_slpz.cpp':
            # disc_rvz.cmake's flags: no assembly (the Huffman fast path is a .S file), zstd's xxhash kept private.
            opts += ['-DZSTD_DISABLE_ASM=1', '-DXXH_NAMESPACE=ZSTD_'] + (['-w'] if source.suffix == '.c' else [])
        if source.name == 'gc_adapter_hid_mac.cpp':
            opts = [*flags, '-std=c++17']   # IOKit must not see the Win32 compatibility types either
        if source.as_posix().startswith('port/third_party/libusb/'):
            # libusb's own Xcode configuration (config.h), no warnings.
            opts = [*flags, '-w', '-Iport/third_party/libusb/Xcode', '-Iport/third_party/libusb/libusb',
                    '-Iport/third_party/libusb/libusb/os']
        if source.as_posix().startswith('port/third_party/opus/'):
            # opus.cmake's flags: its own include folders, alloca for its scratch, no warnings.
            opts = [*flags, '-DOPUS_BUILD', '-DUSE_ALLOCA', '-DHAVE_LRINTF', '-DHAVE_LRINT', '-DPACKAGE_VERSION="1.5.2"', '-w',
                    *['-Iport/third_party/opus' + d for d in ['', '/include', '/celt', '/silk', '/silk/float', '/src']]]
        fingerprint = hashlib.sha256(repr(opts).encode()).hexdigest()
        dependencies = [source]
        if dep.exists():
            dependencies += [Path(p) for p in shlex.split(dep.read_text().replace('\\\n',' ').split(':',1)[1])]
        fresh = (obj.exists() and stamp.exists() and stamp.read_text() == fingerprint and
                 all(p.exists() and p.stat().st_mtime <= obj.stat().st_mtime for p in dependencies))
        if not fresh:
            memory_gate()
            print('Compile',source,flush=True)
            subprocess.run(['/usr/bin/clang' if source.suffix == '.c' else '/usr/bin/clang++',*opts,
                            '-MMD','-MF',str(dep),'-c',str(source),'-o',str(obj)],check=True)
            stamp.write_text(fingerprint)
        return str(obj)
    # Keep failures bounded: submit two jobs at a time; do not continue a large batch after errors.
    paths = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
        for i in range(0,len(sources),2):
            paths += list(pool.map(compile_one,sources[i:i+2]))
    memory_gate()
    app_objects = [p for p in paths if Path(p).name.startswith('port_app_')]
    library = BUILD/'libfull_host.a'
    if library.exists():
        library.unlink()  # ar must not retain objects removed from the source list
    subprocess.run(['/usr/bin/ar', 'rcs', str(library), *[p for p in paths if p not in app_objects]], check=True)
    subprocess.run(['/usr/bin/clang++',*flags,*app_objects,str(library),'-L'+str(SDL/'lib'),'-lSDL2-2.0.0','-lcurl','-liconv',
                    '-framework','OpenGL','-framework','AppKit','-framework','AudioToolbox','-framework','CoreAudio','-framework','Metal','-framework','QuartzCore',
                    '-framework','CoreGraphics','-framework','Security','-framework','IOKit',
                    '-framework','CoreServices','-framework','CoreFoundation',
                    # x86_64 maps MEM1 at 0x80000000 under a small page zero; arm64 cannot (see M2-arm64-probe.md)
                    # and maps it at 1<<40 instead.
                    *(['-Wl,-pagezero_size,0x10000'] if ARCH == 'x86_64' else []),
                    '-Wl,-rpath,@executable_path/../Frameworks',
                    '-o',str(BUILD/'MeleeUnlocked')],check=True)
    (BUILD/'build-manifest.json').write_text(json.dumps({'version':version,
        'build_script':'port/mac/build_full.py',
        'host_entry':'port/app/main.cpp',
        'agent_test_hook':args.agent_test_hook,
        'squad_strike':args.squad_strike,
        'arch':ARCH,
        'doubles':not args.no_doubles,
        'channel':'STAGING ONLY' if args.agent_test_hook else 'release',
        'host_sha256':hashlib.sha256((BUILD/'MeleeUnlocked').read_bytes()).hexdigest()},indent=2)+'\n')
    print('Full host:',BUILD/'MeleeUnlocked',flush=True)
    if args.host_only:
        return
    build_launcher(flags, version)
    subprocess.run([sys.executable, '-B', str(ROOT/'port/mac/package_full.py'),
                    *(['--unsigned'] if args.unsigned else []),
                    *(['--agent-test-hook'] if args.agent_test_hook else [])], check=True)
if __name__ == '__main__':
    main()
