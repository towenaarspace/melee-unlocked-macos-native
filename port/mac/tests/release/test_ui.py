"""Guard wiring that a hidden update probe cannot exercise by clicking a window."""
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import unittest

LAUNCHER = Path(__file__).resolve().parents[2]/'launcher'
CORE = LAUNCHER.parents[1]/'linux/launcher/core'


class NativePresentation(unittest.TestCase):
    def test_swift_launcher_has_one_set_of_presenters(self):
        source = (LAUNCHER/'App.swift').read_text()
        shared = source.split('struct StyleRoot: View {', 1)[1].split('struct ContentView:', 1)[0]
        self.assertNotIn('BrawlRoot()', shared)
        self.assertIn('ContentView()', shared)
        for key in ('showCrashPrompt', 'showUpdatePrompt', 'showWhatsNew'):
            self.assertEqual(shared.count('isPresented: $store.'+key), 1)
        self.assertIn('Core.act("update_install")', shared)
        self.assertIn('Core.act("auto_update", ["b": true])', shared)
        self.assertIn('Button(L("Not now"), role: .cancel) {}', shared)
        self.assertIn('Core.act("auto_update", ["b": $0])', (LAUNCHER/'Pages.swift').read_text())

    def test_hidden_capture_never_orders_a_window(self):
        capture = (LAUNCHER/'App.swift').read_text().split('enum Screenshots {', 1)[1]
        self.assertIn('setActivationPolicy(.prohibited)', capture)
        self.assertIn('precondition(!window.isVisible)', capture)
        self.assertNotIn('MELEE_LAUNCHER_TEST_VISIBLE', capture)
        for action in ('orderFront', 'orderWindow', 'makeKeyAndOrderFront', '.activate('):
            self.assertNotIn(action, capture)

    def test_hidden_capture_cannot_start_qt(self):
        main = (LAUNCHER/'main.swift').read_text()
        self.assertIn('let captureFlags = ["--screenshot-pages", "--tag-frames"]', main)
        for path in LAUNCHER.glob('*.swift'):
            for obsolete in ('MeleeUnlockedQt', 'startWindowsStyle', 'StyleChoice', 'macstyle=', '--brawl-native'):
                self.assertNotIn(obsolete, path.read_text())

    def test_first_lobby_asks_before_creating(self):
        native = (LAUNCHER/'LobbyViews.swift').read_text()
        self.assertIn('CreateRoomButton()', native)
        self.assertNotIn('Core.act("create_room",', native)

    def test_room_dispatch_preserves_identity_and_mode(self):
        native = (LAUNCHER/'LobbyViews.swift').read_text()
        self.assertIn('Core.act("room_join", ["s": r["code"].s, "mode": r["native_mode"].s, "b": r["in_game"].b])', native)
        chat = (LAUNCHER/'ChatViews.swift').read_text()
        self.assertIn('for row in RoomRow.list(store.lobby["rooms"].a)', chat)
        self.assertIn('RoomButton(r: room)', chat)
        self.assertEqual(sum(p.read_text().count('Core.act("room_join"') for p in LAUNCHER.glob('*.swift')), 1)
        core = (CORE/'yglobby_core.cpp').read_text()
        route = core.split('void join_room(const Room& shown)', 1)[1].split('#else', 1)[0]
        self.assertIn('mac_room::select(current().rooms, shown, &room)', route)
        self.assertIn('yg::watch(in::wide(room.code))', route)
        self.assertIn('join_party_code(room.code,', route)
        self.assertIn('join_text(room.code)', route)
        self.assertIn('if (yg::room_locked(code))', core)

    def test_saved_disc_controls_first_page(self):
        model = (LAUNCHER/'Core.swift').read_text()
        self.assertIn('refresh(starting: true)', model)
        self.assertIn('if starting && page == .play && !app["iso_ok"].b { page = .game }', model)
        pages = (LAUNCHER/'Pages.swift').read_text()
        for action in ('choose_disc', 'yg_connect', 'auto_update'):
            self.assertIn(f'Core.act("{action}"', pages)

    def test_translation_requires_a_public_line_choice(self):
        source = (LAUNCHER/'ChatViews.swift').read_text()
        public = source.split('struct ChatLineView: View', 1)[1].split('struct LineHead: View', 1)[0]
        self.assertIn('Button(L("Translate")) { translation.select(line, in: store.lobby) }', public)
        self.assertIn('get: { !translation.text.isEmpty }', public)
        self.assertIn('text: translation.text)', public)
        self.assertEqual(source.count('.translationPresentation('), 1)
        self.assertEqual(source.count('translation.select('), 1)
        self.assertNotIn('.translationTask(', source)
        private = source.split('struct PartyFeed: View', 1)[1].split('struct Composer:', 1)[0]
        self.assertNotIn('translation', private)

    def test_party_banner_and_live_filters(self):
        lobby = (LAUNCHER/'LobbyViews.swift').read_text()
        self.assertIn('InviteBanner()', lobby)
        self.assertIn('if !rail { InviteBanner(compact: true) }', (LAUNCHER/'Embed.swift').read_text())
        self.assertIn('guard !SettingsStore.shared.muteInvites,', lobby)
        self.assertIn('PartyInvitation.latest(store.lobby, answered: store.answeredInvites)?.key == invite.key', lobby)
        self.assertIn('if accepting { join(invite.key.code, invite.name) }', lobby)
        self.assertIn('Core.act("party_code", ["s": code, "from": name])', lobby)
        self.assertIn('live = Self.matches(l, category: category, search: search)', lobby)
if __name__ == '__main__':
    unittest.main()
