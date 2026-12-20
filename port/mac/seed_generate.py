"""Record a shader seed for the Mac's OpenGL renderer (Resources/shader-seed, renderer_gl.cpp seed_cache).

    MELEE_CHECK_DISC=<disc> python3 -B port/mac/seed_generate.py [--scales 2 3 4] [--replays <dir> ...]

Plays scripted matches (port/scripts) and Slippi replays hidden, muted and fast, each with an empty shader
cache, at each internal scale, then merges each scale's caches with seed-merge.py into the seed folder
(MELEE_MAC_SHADER_SEED, default build-mac-deps/shader-seed), which package_full.py ships. macOS keeps no
compiled programs, so without a seed every first appearance of an effect compiles in the middle of a match.
Every run has its own throwaway HOME and profile, never opens the adapter and never signs in.
"""
from pathlib import Path
import argparse, concurrent.futures, os, shutil, subprocess, sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parent))
from build_full import SHADER_SEED, build_dir

SCRIPTS = ['parity_vs.txt', 'parity_vs_onett.txt', 'parity_vs_west.txt', 'parity_vs_items_off.txt', 'parity_lcancel.txt',
           'parity_lcancel_miss.txt', 'parity_vs_sfx_only.txt', 'airdodge.txt', 'ucf_shielddrop.txt', 'lcancel.txt',
           'graphics_effects.txt', 'graphics_fod.txt', 'graphics_yoshi.txt', 'graphics_yoshi_move.txt', 'classic_fox.txt']

def one_run(app, disc, work, scale, extra):
    if work.exists():
        shutil.rmtree(work)
    work.mkdir(parents=True)
    env = {'PATH': '/usr/bin:/bin', 'LANG': 'C', 'LC_ALL': 'C', 'SDL_AUDIODRIVER': 'dummy', 'SDL_MAC_BACKGROUND_APP': '1',
           'MELEE_NO_GC_ADAPTER': '1', 'MELEE_SHADER_SEED': '', 'MELEE_SYNC_SHADERS': '1'}
    for key, sub in [('HOME', 'home'), ('TMPDIR', 'tmp')]:
        env[key] = str(work/sub); (work/sub).mkdir()
    exe = app/'Contents/MacOS/MeleeUnlocked'
    args = [str(exe), '--iso', disc, '--hidden', '--volume', '0', '--fast', '--scale', str(scale),
            '--settings-path', str(work/'settings.ini'), '--sys-dir', str(app/'Contents/Resources/Sys'),
            '--user-dir', str(work/'user'), '--card-dir', str(work/'cards'), '--replay-dir', str(work/'replays'),
            '--log-file', str(work/'host.log'), '--shader-cache', str(work/'shaders'), *extra]
    with (work/'console.log').open('w') as log:
        code = subprocess.run(args, cwd=work, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=900).returncode
    if 'slippi: logged in as' in (work/'host.log').read_text(errors='replace'):
        raise SystemExit(f'Slippi login in {work}: stop')
    return code, work/'shaders'

def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--scales', type=int, nargs='+', default=[2, 3, 4])
    parser.add_argument('--replays', type=Path, nargs='*', default=[], help='folders searched for .slp files')
    parser.add_argument('--jobs', type=int, default=2)
    args = parser.parse_args()
    disc = os.environ.get('MELEE_CHECK_DISC')
    if not disc or not Path(disc).is_file():
        sys.exit('Set MELEE_CHECK_DISC to the NTSC 1.02 disc image')
    app = build_dir(False, None, 'arm64')/'MeleeUnlocked.app'
    if not app.is_dir():
        sys.exit(f'Package the arm64 app first: {app}')
    replays = sorted({p.resolve() for folder in args.replays for p in folder.rglob('*.slp')})
    runs = [(f'script-{s[:-4]}', ['--frames', '9000', '--vanilla-game', '--time-base', '0', '--rng-seed', '0x12345678',
                                 '--script', str(ROOT/'port/scripts'/s), '--vanilla-only'])
            for s in SCRIPTS if (ROOT/'port/scripts'/s).is_file()]
    runs += [(f'replay-{i:02d}', ['--replay', str(p), '--vanilla-only']) for i, p in enumerate(replays)]
    base = build_dir(False, None, 'arm64')/'seed-runs'
    for scale in args.scales:
        jobs = [(name, base/f's{scale}'/name, extra) for name, extra in runs]
        caches = []
        with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
            for (name, _, _), (code, cache) in zip(jobs, pool.map(lambda j: one_run(app, disc, j[1], scale, j[2]), jobs)):
                print(f'scale {scale} {name}: exit {code}', flush=True)
                if (cache/f'gx-gl410-v2-s{scale}').is_dir():
                    caches.append(str(cache))
        subprocess.run([sys.executable, '-B', str(Path(__file__).with_name('seed-merge.py')), str(SHADER_SEED), *caches],
                       env=dict(os.environ, MELEE_SEED_SCALE=str(scale)), check=True)
    print('Shader seed:', SHADER_SEED, flush=True)

if __name__ == '__main__':
    main()
