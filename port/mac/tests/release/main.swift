// SPDX-License-Identifier: GPL-2.0-or-later
// Hidden launcher test. Only screenshot mode creates detached windows.
import Foundation

let env = ProcessInfo.processInfo.environment
precondition(env["HOME"] == env["TMPDIR"] && env["MELEE_LAUNCHER_TEST_NO_API"] == "1")
let base = env["MELEE_UPDATER_TEST_BASE"] ?? ""
precondition(base.hasPrefix("http://127.0.0.1:") && UInt16(base.dropFirst("http://127.0.0.1:".count)) != nil)
if let at = CommandLine.arguments.firstIndex(of: "--screenshot-pages") {
  precondition(env["MELEE_YOUGAME_SITE"] == base && env["MELEE_LAUNCHER_TEST_SCRIPT"] == "1")
  if let index = CommandLine.arguments.firstIndex(of: "--offline-layout") {
    MainActor.assumeIsolated {
      LayoutTests.run(into: URL(fileURLWithPath: CommandLine.arguments[at + 1]), mode: CommandLine.arguments[index + 1])
    }
    exit(0)
  }
  mu_init(CommandLine.argc, CommandLine.unsafeArgv)
  MainActor.assumeIsolated {
    Screenshots.run(into: URL(fileURLWithPath: CommandLine.arguments[at + 1]))
  }
  exit(0)
}
if CommandLine.arguments.contains("--update") {
  exit(mu_run_cli(CommandLine.argc, CommandLine.unsafeArgv))
}
if CommandLine.arguments.contains("--controls") {
  MainActor.assumeIsolated { ControlTests.run() }
  exit(0)
}
MainActor.assumeIsolated {
  fixture_prepare()
  let bundled = Core.get("whatsnew")
  let notes = bundled[0]["notes"].a.map { $0["text"].s }
  precondition(!notes.isEmpty && !notes.contains("Install"))
  precondition(bundled[0]["version"].s == Core.get("app_snapshot")["version"].s)
  if bundled[0]["version"].s == "1.1.0" {
    for scale in ["2×", "3×", "4×"] { precondition(notes.contains { $0.contains(scale) }) }
    let credit = notes.first { $0.contains("PR #170") }!
    precondition(!credit.hasPrefix(">") && credit.contains("towenaarspace"))
    let links = WhatsNewList.note(credit).runs.compactMap { $0.link?.absoluteString }
    precondition(links == ["https://github.com/towenaarspace", "https://github.com/Hero88go/melee-unlocked/pull/170"])
  }
  for mode in ["ranked", "unranked", "doubles", "ranked-doubles", "friends"] {
    let link = "meleeunlocked://play/" + mode
    precondition(AppDelegate.playLink(URL(string: link.uppercased())!) == link)
  }
  for invalid in ["https://example.test/meleeunlocked://play/ranked", "meleeunlocked://play/unknown",
                  "meleeunlocked://user@play/ranked", "meleeunlocked://play/ranked/extra", "meleeunlocked://play/friends?extra",
                  "meleeunlocked://play/friends%22", "meleeunlocked://play:1/doubles", "meleeunlocked://play/doubles#suffix"] {
    precondition(AppDelegate.playLink(URL(string: invalid)!) == nil)
  }
  let note = WhatsNewList.note("感谢 🏆 [PR #170](https://github.com/Hero88go/melee-unlocked/pull/170) [Local](file:///tmp/local) [Play](meleeunlocked://play)")
  precondition(String(note.characters) == "感谢 🏆 PR #170 Local Play")
  precondition(note.runs.compactMap { $0.link?.absoluteString } == ["https://github.com/Hero88go/melee-unlocked/pull/170"])
  let store = Store.shared
  store.page = .build
  let automatic = CommandLine.arguments.contains("--auto")
  let optedOut = CommandLine.arguments.contains("--opt-out")
  precondition(Core.get("app_snapshot")["versions"]["auto_update"].b == optedOut)
  // Keep release notes open while a new check finishes. Reading the state
  // behind the sheet must not consume or install the update.
  store.showWhatsNew = true
  store.refresh()
  let settings = SettingsStore.shared
  precondition(settings.dir == env["HOME"])
  let app = store.app
  store.app = J(["yougame": ["signed_in": true, "code": "fixture"]])
  store.lobby = J(["party": ["code": "one"]])
  store.drafts["friend"] = "private ✨"
  store.drafts[kParty] = "party"
  precondition(store.drafts[kAll].isEmpty && store.drafts["other"].isEmpty)
  store.page = .game
  precondition(store.drafts["friend"] == "private ✨" && store.drafts[kParty] == "party")
  store.page = .build
  store.lobby = J(["party": ["code": "two"]])
  precondition(store.drafts["friend"] == "private ✨" && store.drafts[kParty].isEmpty)
  store.app = app
  precondition(store.drafts["friend"].isEmpty)
  store.lobby = J(["party": ["chat_open": true], "dms": [["user": "friend", "name": "Friend", "unread": 3]]])
  settings.load()
  precondition(!settings.hidesChat(kAll) && !settings.muteInvites)
  precondition(chatChannels(store).last?.unread == 3)
  for n in [1, 0] {
    for key in ["@public", "@chat", "@invites"] {
      settings.set(SettingsCatalog.rows.first { $0.key == key }!, n)
    }
    settings.values = [:]
    settings.load()
    precondition(settings.hidesChat(kAll) == (n == 1) && settings.muteInvites == (n == 1))
    precondition(!settings.hidesChat(kParty) && !settings.hidesChat("friend"))
    let channels = chatChannels(store)
    precondition(channels.map { $0.id } == [kAll, kParty, "friend"])
    precondition(channels.last?.unread == (n == 1 ? 0 : 3))
    precondition(store.lobby["dms"][0]["unread"].i() == 3)
  }
  Core.act("auto_update", ["b": automatic])
  Core.act("update_press")
  for _ in 0..<100 where !store.app["update"]["enabled"].b {
    Thread.sleep(forTimeInterval: 0.03)
    store.refresh()
  }
  precondition(store.app["update"]["latest"].s == "9.9.9")
  precondition(!store.showUpdatePrompt && !store.showCrashPrompt)
  precondition(store.app["versions"]["auto_update"].b == automatic)
  precondition(Core.get("versions").a.count == 1)
  store.showWhatsNew = false
  store.showCrashPrompt = true
  store.refresh()
  precondition(!store.showUpdatePrompt)
  store.showCrashPrompt = false
  store.refresh()
  precondition(store.showUpdatePrompt == !automatic)
  if !automatic {
    store.showUpdatePrompt = false   // Not now
    store.refresh()
    precondition(!store.showUpdatePrompt)
    precondition(store.app["update"]["enabled"].b)
  }
  mu_shutdown()
  print("PASS", "Mac", automatic ? "automatic" : "ask")
}
