"""Exercise the local Mac replay export and read both encoded tracks without playback."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import json
import os
from pathlib import Path
import struct
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
import check_full as check


def run(app, clip, ffmpeg, *, development=False, complete=False):
    for path in (app, clip, ffmpeg):
        if not path.exists() or set(path.resolve().parts) & {'Desktop', 'Downloads', 'Documents'}:
            raise SystemExit('Use local build fixtures in the development folder')
    if clip.suffix != '.slp' or not clip.is_file() or not os.access(ffmpeg, os.X_OK):
        raise SystemExit('Provide one test replay and an executable FFmpeg')
    if development:
        check.BUILD = app.parent
        check.EXE = app/'Contents/MacOS/MeleeUnlocked'
        check.check_development_build()
    else:
        check.use_universal(app, check.ARCH)
    label = 'export-complete' if complete else 'export-bounded'
    work, env, args = check.isolation(label)
    env['MELEE_SHADER_SEED'] = str(app/'Contents/Resources/shader-seed')
    args[args.index('--headless')] = '--hidden'
    if args[args.index('--volume')+1] != '0':
        raise SystemExit('A muted test is required')
    decoder = work/'decode'
    if check.checked_run(['/usr/bin/nice', '-n', '15', '/usr/bin/swiftc', '-O', '-module-cache-path', work/'modules',
                          Path(__file__).with_name('decode.swift').resolve(), '-o', decoder],
                         work, env, 'compile.log', 280):
        raise SystemExit('Cannot build the local media reader')
    if any(Path(p).is_file() for p in ['/opt/homebrew/bin/ffmpeg', '/usr/local/bin/ffmpeg']):
        raise SystemExit('This test needs an isolated FFmpeg outside the two default locations')
    with tempfile.TemporaryDirectory(dir=work) as folder:
        frames = Path(folder)
        # The launcher passes absolute paths. A shell export can supply a
        # relative disc, communication file and output directory together.
        if complete and development:
            disc_index = args.index('--iso')
            args[disc_index:disc_index+2] = ['-e', os.path.relpath(check.DISC, work)]
            request = work/'Replay selection.json'
            request.write_text(json.dumps({'replay': str(clip)})+'\n')
            args.extend(['-i', request.name, '--output-directory', frames.name])
        else:
            args.extend(['--replay', str(clip), '--output-directory', str(frames)])
        if not complete:
            args.extend(['--frames', '480'])
        args += ['--no-music', '--vanilla-only', '--window', '640x480', '--scale', '1', '--dump-unpaced']
        if check.checked_run(args, work, env, timeout=300):
            raise SystemExit('Failed to render the test replay')
        with (frames/'framedump0.avi').open('rb') as avi:
            header = avi.read(52)
            raw_frames = struct.unpack_from('<I', header, 48)[0]
            remaining = sum(1 for _ in frames.glob('fd_*.ppm'))
            if (header[:4] != b'RIFF' or not raw_frames or
                    struct.unpack_from('<I', header, 4)[0]+8 != os.fstat(avi.fileno()).st_size or
                    remaining):
                raise SystemExit(f'Export incomplete ({raw_frames} indexed frames, {remaining} raw frames left)')
        console = (work/'console.log').read_text(errors='replace')
        if 'opengl: skipped ' in console:
            raise SystemExit('Missing draws in export')
        if complete and 'replay: playback finished' not in (work/'host.log').read_text(errors='replace'):
            raise SystemExit('Playback stopped before the replay finished')
        for present in (False, True):
            target, isolated, _ = check.isolation(label+('-with-encoder' if present else '-no-encoder'))
            if present:
                isolated['MELEE_FFMPEG'] = str(ffmpeg)
            mp4 = target/'Muted test.mp4'
            code = check.checked_run([str(check.EXE), '--mux-video', str(frames), str(mp4)], target, isolated, timeout=300)
            if code != (0 if present else 3) or mp4.exists() != present:
                raise SystemExit('Unexpected mux result or partial file')
    if check.checked_run([decoder, mp4], work, env, 'decode.log', 180):
        raise SystemExit('Independent audio or video decoding failed')
    result = json.loads((work/'decode.log').read_text())
    if (not complete and not 476 <= raw_frames <= 480) or raw_frames != result['frames']:
        raise SystemExit('Mismatch between saved and decoded frames')
    if result['channels'] != 2 or result['sample_rate'] <= 0:
        raise SystemExit('Unexpected frame count or audio configuration')
    if abs(result['frames']/result['fps'] - result['samples']/result['sample_rate']) > 0.07:
        raise SystemExit('The two tracks end at different times')
    result.update(arch=check.ARCH, complete=complete, source='development' if development else 'extracted',
                  avi_frames=raw_frames, bytes=mp4.stat().st_size, missing_encoder_exit=3, muted=True)
    (work/'result.json').write_text(json.dumps(result, indent=2)+'\n')
    print(json.dumps(result))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    target = parser.add_mutually_exclusive_group(required=True)
    target.add_argument('--app', type=Path, help='Verified app from an extracted archive')
    target.add_argument('--development', type=Path, help='Single-slice development app with matching build manifest')
    parser.add_argument('--complete', action='store_true', help='Run a short local replay to its natural end')
    parser.add_argument('--clip', type=Path, required=True)
    parser.add_argument('--ffmpeg', type=Path, required=True)
    args = parser.parse_args()
    run((args.app or args.development).resolve(), args.clip.resolve(), args.ffmpeg.resolve(),
        development=bool(args.development), complete=args.complete)
