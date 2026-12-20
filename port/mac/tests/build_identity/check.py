#!/usr/bin/env python3
"""Run with two freshly linked probes and the corresponding packaged Mac apps."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import hashlib
import json
import os
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import threading

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT/'port/mac'))
from launch_online import check_profile, environment


def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


class Fixture(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def respond(self, obj):
        body = json.dumps(obj, separators=(',', ':')).encode()
        self.send_response(200)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path == '/api/multiplayer/code':
            return self.respond(dict(name='MapleMac', code='MAPLEMAC', account='local-only'))
        if self.path == '/g/melee-unlocked':
            return self.respond(self.server.listing)
        self.send_error(404)

    def do_POST(self):
        if self.path != '/api/multiplayer/ticket':
            return self.send_error(404)
        ticket = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        self.server.tickets.append(ticket)
        self.respond(dict(room='macprivate01', queue='private', ticket='local-only'))


def row(index, version, platform):
    return dict(buildId=f'00000000-0000-0000-0000-{index:012d}', version=version, platform=platform)


def listings(version):
    # Exact, newest and numbered records differ between platforms.
    mac = row(1, version, 'macos')
    newer = row(2, '90.0.0', 'macos')
    windows = row(3, version, 'windows')
    linux = row(4, version, 'linux')
    yield 'exact', [mac, newer, windows, linux], mac['buildId'], newer['buildId']
    yield 'unlisted', [windows, linux], None, ''
    older = row(5, '102', 'macos')
    numbered = row(6, '105', 'macos')
    yield 'numbered', dict(version='v'+version, builds=[numbered, older, row(7, '107', 'linux')]), \
        numbered['buildId'], numbered['buildId']


def check(site, arch, app, probe, universal):
    resources = app/'Contents/Resources'
    host = app/'Contents/MacOS/MeleeUnlocked'
    filename = f'melee_game-{arch}.so' if universal else 'melee_game.so'
    manifest = json.loads((resources/'build-manifest.json').read_text())
    build = manifest[arch] if universal else manifest
    assert build['arch'] == arch
    game_hash = digest(resources/filename)
    host_hash = digest(host)
    if universal:
        assert build['game_sha256'] == game_hash
    for case, listing, native, newest in listings(build['version']):
        with tempfile.TemporaryDirectory() as tmp:
            home = Path(tmp).resolve()
            _, env = environment(home, site.server_address)
            # Spaces, combining accents and non-Latin characters exercise UTF-8 conversion.
            contents = home/'Cafe\u0301 日本語.app/Contents'
            macos = contents/'MacOS'
            macos.mkdir(parents=True)
            (contents/'Resources').symlink_to(resources, target_is_directory=True)
            launcher = macos/'Probe'
            shutil.copy2(probe, launcher)
            os.link(launcher, macos/'MeleeUnlocked')
            site.listing, site.tickets = listing, []
            result = subprocess.run([launcher, str(site.server_port), host], cwd=home, env=env,
                                    timeout=30, capture_output=True, text=True)
            assert result.returncode == 0, (case, result.returncode, result.stderr)
            assert 'slippi: logged in as' not in result.stdout + result.stderr
            check_profile(home)
            assert f'host {filename}\n' in result.stdout, result.stdout
            assert f'listed {newest}\n' in result.stdout, result.stdout
            assert f'exe {host_hash}\n' in result.stdout
            ticket, = site.tickets
            assert ticket['queue'] == 'private' and ticket['room'] == 'macprivate01'
            assert ticket.get('native_build') == native, (case, ticket.get('native_build'))
            assert ticket['build'] == dict(version=build['version'], exe_sha256=digest(launcher),
                                           game_sha256=game_hash), (case, ticket['build'])
        print('PASS', arch, filename, case, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('probes', type=Path)
    parser.add_argument('--universal', type=Path, default=ROOT/'build-mac-universal/MeleeUnlocked.app')
    args = parser.parse_args()
    with HTTPServer(('127.0.0.1', 0), Fixture) as site:
        thread = threading.Thread(target=site.serve_forever, daemon=True)
        thread.start()
        try:
            for arch, directory in [('arm64', 'build-mac-full-arm64'), ('x86_64', 'build-mac-full')]:
                probe = args.probes/f'probe-{arch}'
                check(site, arch, ROOT/directory/'MeleeUnlocked.app', probe, False)
                check(site, arch, args.universal.resolve(), probe, True)
        finally:
            site.shutdown()
            thread.join()


if __name__ == '__main__':
    main()
