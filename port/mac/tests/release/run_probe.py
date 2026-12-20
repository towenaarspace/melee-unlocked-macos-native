"""Exercise the native Mac update flow against local GitHub release and ZIP fixtures.
Usage: python3 -B port/mac/tests/release/run_probe.py "$(bash port/mac/tests/release/build_probe.sh arm64)"
"""
# SPDX-License-Identifier: GPL-2.0-or-later
import hashlib
from http.server import BaseHTTPRequestHandler, HTTPServer
import io
import json
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from zipfile import ZipFile
from test_update import FAT_HEADER, HARNESS, SCRIPT

PROBE = Path(sys.argv[1]).resolve(strict=True)
VERSION = '9.9.9'
API = '/repos/hero88go/melee-unlocked/releases?per_page=100'
FEED = '/hero88go/melee-unlocked/releases.atom'
ROOT = '/Hero88go/melee-unlocked/releases/download/'
NAME = f'MeleeUnlocked-{VERSION}-macos-universal.zip'
DOWNLOAD = ROOT+f'v{VERSION}/{NAME}'


class Fixture(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        self.server.paths.append(self.path)
        if self.path == API:
            if self.server.mode == 'atom':
                self.send_error(403)
                return
            body = json.dumps(self.server.listing).encode()
        elif self.path == FEED and self.server.mode == 'atom':
            body = f'<feed><entry><link href="/Hero88go/melee-unlocked/releases/tag/v{VERSION}"/></entry></feed>'.encode()
        elif self.path == API+'&page=2' and self.server.mode == 'page-two':
            body = json.dumps([release(self.server)]).encode()
        elif self.path == DOWNLOAD:
            body = self.server.archive
        else:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def archive(stray=False):
    buffer = io.BytesIO()
    with ZipFile(buffer, 'w') as z:
        root = 'MeleeUnlocked.app/'
        z.writestr(root+'marker', 'new')
        z.writestr(root+'Contents/Info.plist', plistlib.dumps({'CFBundleShortVersionString': VERSION}))
        z.writestr(root+'Contents/Resources/padding', b'x'*1_000_000)
        for name in ('MeleeUnlocked', 'MeleeUnlockedLauncher'):
            z.writestr(root+'Contents/MacOS/'+name, FAT_HEADER)
        if stray:
            z.writestr('Other/unexpected', 'unexpected')
    return buffer.getvalue()


def release(server, version=VERSION, suffix='macos-universal.zip', **flags):
    name = f'MeleeUnlocked-{version}-{suffix}'
    asset = dict(name=name, size=len(server.archive), state='uploaded',
                 digest='sha256:'+hashlib.sha256(server.archive).hexdigest(),
                 browser_download_url=f'{server.base}{ROOT}v{version}/{name}')
    return dict(tag_name='v'+version, assets=[asset], **flags)


def check(server, mode, *flags):
    server.paths = []
    server.mode = mode
    server.archive = archive(mode == 'stray')
    row = release(server)
    asset = row['assets'][0]
    if mode == 'corrupt':
        asset['digest'] = 'sha256:'+'0'*64
    if mode == 'incomplete':
        asset['size'] += 1
    if mode == 'no-checksum':
        asset.pop('digest')
    if mode == 'malformed-digest':
        asset['digest'] = 'sha256:'+'X'*64
    if mode == 'wrong-url':
        asset['browser_download_url'] = server.base+ROOT+'v1.1.0/'+NAME
    if mode == 'unpublished':
        asset['state'] = 'starter'
    ignored = [None, {}, dict(tag_name=1), dict(tag_name='v9.0.0', assets=[None]),
               release(server, '10.1.0', prerelease=True), release(server, '10.2.0', draft=True),
               release(server, '10.3.0', 'win64.zip'), dict(tag_name='parts-10.4.0'),
               release(server, '10.5.0-beta'), release(server, '010.6.0'), dict(tag_name='content-1')]
    server.listing = ignored + [release(server, '0.0.1'), row]
    if mode == 'downgrade':
        server.listing.pop()
    if mode == 'page-two':
        server.listing = [release(server, '0.0.'+str(i)) for i in range(100)]
    no_offer = mode in ('no-checksum', 'malformed-digest', 'wrong-url', 'unpublished', 'downgrade', 'atom')
    refusal = mode in ('corrupt', 'stray', 'incomplete', 'untrusted', 'playing', 'started')
    no_install = no_offer or mode in ('ask', 'opt-out') or refusal
    cli = mode not in ('auto', 'ask', 'opt-out')
    with tempfile.TemporaryDirectory(prefix="MU player's ") as temp:
        home = Path(temp)
        app = home/'Melee Unlocked.app'
        program = app/'Contents/MacOS/probe'
        helper = app/'Contents/Resources/update.sh'
        program.parent.mkdir(parents=True)
        helper.parent.mkdir(parents=True)
        shutil.copy(PROBE, program)
        root = SCRIPT.parents[2]
        version = (root/'VERSION').read_text().strip()
        shutil.copyfile(root/f'release/RELEASE_NOTES_{version}.md', helper.parent/'RELEASE_NOTES.md')
        (app/'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleShortVersionString': '1.0.98'}))
        (app/'marker').write_text('old')
        # Only the disposable app has this harness. It simulates Apple trust,
        # process waits and launch, then sources the actual installer.
        helper.write_text(HARNESS)
        trace = home/'trace'
        trace.touch()
        curl = home/'curl'
        curl.write_text('#!/bin/sh\nexit 77\n')
        curl.chmod(0o700)
        player = home/'Library/Application Support/Melee Unlocked/User/save.gci'
        player.parent.mkdir(parents=True)
        player.write_bytes(b'keep')
        env = dict(HOME=temp, TMPDIR=temp, PATH=temp+':/usr/bin:/bin:/usr/sbin:/sbin',
                   MELEE_LAUNCHER_TEST='1', MELEE_LAUNCHER_TEST_NO_API='1', MELEE_LAUNCHER_TEST_SCRIPT='1',
                   MELEE_LAUNCHER_TEST_LISTED_OLDER='1.0.99',
                   MELEE_UPDATER_TEST_BASE=server.base, MELEE_YOUGAME_SITE='http://127.0.0.1:1',
                   SDL_AUDIODRIVER='dummy', SDL_MAC_BACKGROUND_APP='1', SCRIPT=str(SCRIPT),
                   TRACE=str(trace), FIXTURE_GAME=mode, FAIL='assessment' if mode == 'untrusted' else '')
        if mode == 'opt-out':
            (home/'launcher.ini').write_text('autoupdate=1\n')
        args = ['--update'] if cli else [*flags] + ([] if mode == 'ask' else ['--'+mode])
        output = subprocess.run([str(program), *args], cwd=temp, env=env, timeout=15, text=True,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        assert 'slippi: logged in as' not in output.stdout.lower()
        for ini in home.rglob('launcher.ini'):
            assert not any('/'+p+'/' in ini.read_text() for p in ('Desktop', 'Documents', 'Downloads'))
        expected = 1 if refusal else 0
        assert output.returncode == expected, (mode, output.returncode, server.paths, output.stdout[:500])
        if not cli:
            automatic = 'autoupdate=1' in (home/'launcher.ini').read_text().splitlines()
            assert automatic == (mode == 'auto')
        no_download = no_offer or mode in ('ask', 'opt-out', 'playing')
        checks = [API] + {'atom': [FEED], 'page-two': [API+'&page=2']}.get(mode, [])
        assert server.paths == (checks if no_download else checks+[DOWNLOAD]), (mode, server.paths, output.stdout[:500])
        if mode in ('started', 'playing'):
            assert 'Close the game' in output.stdout
        if no_install:
            assert (app/'marker').read_text() == 'old' and 'launch' not in trace.read_text()
            assert not list(home.glob('.mu-update-*'))
        else:
            for _ in range(120):
                if 'launch new' in trace.read_text() and not list(home.glob('.mu-update-*/download.zip')):
                    break
                time.sleep(0.05)
            assert 'launch new' in trace.read_text(), (mode, trace.read_text(), output.stdout[:500])
            assert (app/'marker').read_text() == 'new'
            assert next(home.glob('.mu-update-*/previous.app/marker')).read_text() == 'old'
        assert player.read_bytes() == b'keep'
        print('PASS', mode, *flags, flush=True)


with HTTPServer(('127.0.0.1', 0), Fixture) as server:
    server.base = f'http://127.0.0.1:{server.server_port}'
    threading.Thread(target=server.serve_forever, daemon=True).start()
    try:
        for mode in ('downgrade', 'wrong-url', 'unpublished', 'no-checksum', 'malformed-digest',
                     'atom', 'page-two', 'corrupt', 'incomplete', 'stray', 'untrusted', 'playing', 'started', 'cli'):
            check(server, mode)
        for mode in ('ask', 'auto', 'opt-out'):
            check(server, mode)
    finally:
        server.shutdown()
