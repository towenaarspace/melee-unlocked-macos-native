// SPDX-License-Identifier: GPL-2.0-or-later
// Action tests use the real Swift stores and bridge in an isolated profile.
// No application, timers, sign-in, launcher restart or game process.
import Foundation

@MainActor
enum ControlTests {
  static let store = Store.shared
  static let settings = SettingsStore.shared
  static var checks: Set<String> = []
  static var failures = 0
  static func check(_ id: String, _ result: Bool) {
    if !checks.insert(id).inserted { print("DUPLICATE", id); failures += 1 }
    if !result { print("FAIL", id); failures += 1 }
  }
  static func reload() {
    fixture_prepare()
    store.refresh()
    settings.load()
  }
  static func run() {
    store.page = .build
    store.showWhatsNew = true
    reload()
    let dir = settings.dir
    guard !dir.isEmpty && dir == ProcessInfo.processInfo.environment["HOME"] else { exit(2) }
    let ini = dir + "/launcher.ini"
    func content() -> String { (try? String(contentsOfFile: ini, encoding: .utf8)) ?? "" }
    func write(_ name: String, _ text: String) {
      do { try text.write(toFile: dir + "/" + name, atomically: true, encoding: .utf8) }
      catch { print("Could not write fixture", name); exit(2) }
    }
    check("new profile lobby", !store.app["options"]["lobby_beta"].b)
    check("quick reactions", quickReactions == ["🔥", "❤️", "😭"])
    check("Windows picker order", ChatCodes.order.count == 240 && ChatCodes.order.first == "joy")
    check("all unique picker names", Set(ChatCodes.order).count == ChatCodes.order.count)
    for key in ChatCodes.names {
      let value = ChatCodes.table["emoji"][key].s
      check("emoji " + key, !value.isEmpty && !value.contains("�") && ChatCodes.expand(":\(key):") == value)
      check("uppercase " + key, ChatCodes.expand(":\(key.uppercased()):") == value)
    }
    let edit = ChatCodes.insert(":fox:", into: "🎮ok!", replacing: NSRange(location: 2, length: 2))
    check("picker replaces selected text", edit.text == "🎮:fox:!" && edit.text[edit.cursor...] == "!")
    check("picker inserts at caret", ChatCodes.insert("👋", into: "ab", replacing: NSRange(location: 1, length: 0)).text == "a👋b")
    check("reserved icons", ChatCodes.icons.count == 28)
    for key in ChatCodes.icons {
      check("chat image " + key, ChatCodes.picture(key, size: 22) != nil && ChatCodes.expand(":\(key):") == ":\(key):")
    }
    check("times and unknown shortcodes", ChatCodes.expand("10:30:00 :abcde: :wave::fire:") == "10:30:00 :abcde: 👋🔥")
    let oldLobby = store.lobby
    store.lobby = J(["players":[["code":"A", "name":"Sam", "main":8], ["code":"B", "name":"Sam", "main":2]]])
    for i in 0..<26 {
      check("fighter line \(i)", store.chatMain(J(["sender":"b","main":i])) == i)
    }
    check("negative main falls back by sender", store.chatMain(J(["name":"Sam","sender":"b","main":-1])) == 2)
    check("ambiguous name has no guessed main", store.chatMain(J(["name":"Sam"])) == -1)
    check("party and DMs use roster", store.chatMain(J(["user":"a","main":30])) == 8)
    store.lobby = oldLobby
    print("Chat catalog", ChatCodes.order.count, "picker entries", ChatCodes.names.count, "names", ChatCodes.icons.count, "images")
    var translation = PublicLineTranslation()
    let line = ["id": "one", "sender": "member", "body": "Bonjour 👋"]
    func conversation(_ lines: [[String: String]]) -> J { J(["chat": ["lines": lines]]) }
    check("translation starts empty", translation.text.isEmpty)
    translation.select(J(line), in: conversation([line]))
    check("selected public text", translation.text == "Bonjour 👋")
    translation.dismiss()
    check("translation dismissed", translation.text.isEmpty)
    for (key, change) in ["body": "edited", "id": "other", "sender": "other", "invite": "room01"] {
      var current = line
      current[key] = change
      translation.select(J(line), in: conversation([current]))
      check("stale public text \(key)", translation.text.isEmpty)
    }
    for (name, source) in [("dm", J(["dms": [["messages": [line]]]])), ("party", J(["party": ["chat": [line]]])),
                           ("ambiguous", conversation([line, line])), ("removed", conversation([]))] {
      translation.select(J(line), in: source)
      check("skip translation \(name)", translation.text.isEmpty)
    }
    for text in ["", "  ", "(party code hidden)", "MELEEUNLOCKED://play/friends"] {
      var invalid = line
      invalid["body"] = text
      translation.select(J(invalid), in: conversation([invalid]))
      check("skip translation body '\(text)'", translation.text.isEmpty)
    }
    let friend = J(["name": "Kirbo", "code": "kirbo", "friend": true, "tier": 4, "in_match": true])
    let me = J(["name": "Player", "code": "me", "you": true, "tier": 2, "hidden": true])
    let other = J(["name": "Sandy", "code": "sandy", "tier": 3])
    let request = J(["name": "Incoming", "code": "arrived", "link": 3])
    let lobby = J(["players": [friend.raw, me.raw, other.raw, request.raw]])
    let rows = PlayerSections(lobby, friendsOnly: false, search: "")
    check("distinct roster IDs", Set((rows.requests + rows.friends + rows.others).map { $0.id }).count == 4)
    check("self included once", rows.others.filter { $0.player["you"].b }.count == 1)
    let matching = PlayerSections(lobby, friendsOnly: false, search: " ME ")
    check("search by code", matching.others.count == 1 && matching.others[0].player["you"].b)
    let pending = PlayerSections(lobby, friendsOnly: true, search: "")
    check("friend requests", pending.others.isEmpty && pending.requests.count == 1 && pending.incoming == 1 && pending.friends.count == 1)
    let party = J(["members": [["name": "Kirbo#1"]]])
    check("party status", PlayerRow.status(friend, party: party, elo: false) == "In your party · Diamond")
    check("rank beside match", PlayerRow.status(friend, party: J(nil), elo: false) == "In match · Diamond")
    check("numeric rank", PlayerRow.status(friend, party: J(nil), elo: true) == "In match")
    check("self status", PlayerRow.status(me, party: J(nil), elo: false) == "Online · Gold")
    let cached = Core.get("lobby_pages")
    for key in ["online", "offline", "leaders", "history"] {
      check("cached \(key) array", cached[key].v is [Any])
    }
    let standings = J(["online": [friend.raw], "offline": [other.raw],
                       "leaders": [["user": "KirBo", "name": "Friend"], ["user": "sandy", "name": "Away"],
                                   ["user": "rafael", "name": "Rafaël"], ["user": "", "name": "Guest"]]])
    check("leaderboard all", LobbyPage.standings(standings, search: "", friendsOnly: false).count == 4)
    check("leaderboard friends", LobbyPage.standings(standings, search: "", friendsOnly: true).map { $0["user"].s } == ["KirBo", "sandy"])
    check("leaderboard search offline", LobbyPage.standings(standings, search: "  AWAY ", friendsOnly: true).count == 1)
    check("leaderboard search misses", LobbyPage.standings(standings, search: "Rafaël", friendsOnly: true).isEmpty)
    check("leaderboard search Unicode", LobbyPage.standings(standings, search: "FAËL", friendsOnly: false).count == 1)
    check("leaderboard search code", LobbyPage.standings(standings, search: "irbo", friendsOnly: false).count == 1)
    let unavailable = Core.get("room_share_code")
    check("idle room code", unavailable["code"].v is String && unavailable["code"].s.isEmpty)
    var clipboard = "untouched"
    let result = CopyRoomButton.copy("") { clipboard = $0; return true }
    check("copy stale room", clipboard == "untouched" && result == "Your room has no code yet.")
    check("copy failure", CopyRoomButton.copy("room01") { _ in false } == "Could not copy room code.")
    let copied = CopyRoomButton.copy("room01") { clipboard = $0; return true }
    check("copy mock", clipboard == "room01" && copied == "Room code copied.")
    let room1 = J(["code": "room01"]), room2 = J(["code": "room02"])
    check("room row after reorder", RoomRow.list([room1, room2])[0].id == RoomRow.list([room2, room1])[1].id)
    check("invalid room rows", RoomRow.list([room1, room2, room1, J(nil)]).map(\.id) == ["room02"])
    func live(_ kind: Int, _ code: String, _ viewers: Int, _ name: String) -> [String: Any] {
      ["kind": kind, "code": code, "viewers": viewers, "a": [["name": "Everyone"]], "b": [["name": name]]]
    }
    let liveRows = [live(0, "r", 2, "Kirbo"), live(1, "u", 10, "Rafaël"), live(2, "d", 2, "Sandy"),
                    live(3, "t", 4, "Bird"), live(0, "", 20, "No code"), live(0, "x", 10, "A"), live(0, "x", 1, "B")]
    let listings = J(["live": liveRows, "players": [["name": "Bird", "code": "BLUEBIRD#09"]]])
    for (kind, expected) in [["u", "t", "r", "d"], ["r"], ["u"], ["d"], ["t"]].enumerated() {
      for (term, narrowed) in [("", expected), ("eveRy", expected), ("AËL", expected.filter { $0 == "u" }),
                               (" bird#09 ", expected.filter { $0 == "t" }), ("absent", [])] {
        check("watch filter \(kind) \(term)", SpectatePage.matches(listings, category: kind, search: term).map { $0["code"].s } == narrowed)
      }
    }
    func dm(_ sender: String, _ age: Double, _ code: String, mine: Bool = false) -> [String: Any] {
      let messages: [[String: Any]] = [
        ["invite": "prior", "at": 9900.0], ["invite": code, "at": 10000 - age, "mine": mine]]
      return ["name": sender, "user": sender, "messages": messages]
    }
    let incoming = dm("A", 5, "invA")
    func newest(_ chats: [[String: Any]], answered: Set<PartyInvitation.Key> = [], joined: String = "") -> PartyInvitation? {
      PartyInvitation.latest(J(["dms": chats, "party": ["code": joined]]), answered: answered,
                             now: Date(timeIntervalSince1970: 10000))
    }
    let first = newest([incoming])
    check("newest invitation", newest([incoming, dm("B", 1, "invB")])?.name == "B")
    check("outgoing invitation", newest([incoming, dm("B", 1, "invB", mine: true)])?.name == "A")
    check("joined invitation", newest([incoming], joined: "invA") == nil)
    check("invitation malformed", newest([["user": "A", "messages": [["at": "unknown", "invite": "invA"]]]]) == nil)
    if let key = first?.key {
      check("answered invitation", newest([incoming], answered: [key]) == nil)
      check("new invitation same party", newest([dm("A", 4, "invA")], answered: [key])?.key.code == "invA")
      check("changed invitation", newest([dm("A", 5, "other")], answered: [key])?.key.code == "other")
    } else { check("missing invitation", false) }
    for age in [-61, -60, -20, 0, 599, 600, 601] {
      check("invitation age \(age)", (newest([dm("A", Double(age), "invA")]) != nil) == (-60...600).contains(age))
    }
    write("launcher-social.ini", "@privacy 9\n@size -9\n@mode 99\n@stocks 123\n@items x\n@unrelated 172\n")
    settings.load()
    check("room rules clamp", settings.values["@privacy"] == 2 && settings.values["@size"] == 2 &&
          settings.values["@mode"] == 1 && settings.values["@stocks"] == 99 && settings.values["@items"] == 0)
    for preset in RoomPreset.allCases {
      settings.apply(preset)
      settings.load()
      check("preset size \(preset)", settings.values["@size"] == (preset == .singles ? 2 : preset == .doubles ? 4 : 6))
      check("preset mode \(preset)", settings.values["@mode"] == (preset == .doubles ? 1 : 0))
      check("preset items \(preset)", settings.values["@items"] == (preset == .party ? 3 : 0))
      check("preset stocks \(preset)", settings.values["@stocks"] == 4)
      check("preset privacy \(preset)", settings.values["@privacy"] == 2)
      let text = (try? String(contentsOfFile: settings.path(true), encoding: .utf8)) ?? ""
      check("preset unrelated \(preset)", text.contains("@unrelated 172\n") && text.components(separatedBy: "@mode").count == 2)
    }
    write("launcher.ini", "custom=保持 ✨\n")
    reload()
    check("preference absent", !store.app["options"]["lobby_beta"].b)
    var picks = 0
    playMelee(store) { picks += 1; return nil }
    check("first run cancel", picks == 1 && !store.app["playing"].b && store.app["iso"].s.isEmpty)
    write("wrong.iso", "invalid disc")
    playMelee(store) { picks += 1; return dir + "/wrong.iso" }
    check("first run wrong disc", picks == 2 && !store.app["playing"].b && !store.app["iso_ok"].b &&
          store.app["iso"].s == dir + "/wrong.iso" && !store.app["iso_why"].s.isEmpty)
    playMelee(store) { picks += 1; return nil }
    check("replace invalid disc", picks == 3 && !store.app["playing"].b)
    Core.act("set_iso", ["s": ""])
    openModsFolder(store)
    openModsFolder(store)
    check("Mods folder create and reopen", fixture_open_count() == 2)
    for key in ["save_replays", "compress_replays", "yg_extension", "sb_downloads", "replay_as_played", "replay_hide_short"] {
      for value in [true, false] {
        Core.act("option", ["s": key, "b": value])
        reload()
        check("option \(key) \(value)", store.app["options"][key].b == value)
      }
    }
    for value in [-1, 0, 1, 2, 3, 4] {
      Core.act("option", ["s": "replay_sort", "n": value])
      reload()
      check("replay sort \(value)", store.app["options"]["replay_sort"].i() == min(3, max(0, value)))
    }
    for value in [dir + "/影片 folder", dir + "/Replays", ""] {
      Core.act("replay_folder", ["s": value])
      reload()
      check("replay folder \(value)", store.app["options"]["replay_folder"].s == (value == dir + "/Replays" ? "" : value))
    }
    for key in ["vanilla", "vanilla_own_code"] {
      for value in [true, false] {
        Core.act("choices", [key: value])
        reload()
        check("choice \(key) \(value)", store.app["choices"][key].b == value)
      }
    }
    for color in [0, 0x123456, 0xffffff, -1] {
      Core.act("skin_color", ["n": color])
      reload()
      check("colour \(color)", store.app["skin_color"].i() == (color < 0 ? 0x4C5FD5 : color)
            && store.app["skin_color_set"].b == (color >= 0) && content().contains("skincolor=") == (color >= 0))
      check("palette \(color)", settings.values["!edition"] == (color < 0 ? 0 : -1))
    }
    if let row = SettingsCatalog.rows.first(where: { $0.key == "!edition" }) {
      Core.act("skin_color", ["n": 0x123456])
      reload()
      settings.set(row, 0)
      reload()
      check("custom back to blue", settings.value(row) == 0 && store.app["skin_color"].i() == 0x4C5FD5)
    }
    write("port-settings.ini", "keep_unknown 1\nunlock_all\t0\n  showfps    1\nunrelated 12\n")
    settings.load()
    check("tab-separated input", settings.values["unlock_all"] == 0)
    let keys = Set(SettingsCatalog.rows.map { $0.key })
    for row in SettingsCatalog.rows {
      let prefix = "\(row.group) \(row.key)"
      check("search \(prefix)", SettingsSearch.find(row.label).contains { $0.key == row.key })
      check("range \(prefix)", row.initial >= row.min && row.initial <= row.max && row.step > 0)
      if let choices = row.choices {
        check("choices \(prefix)", choices.count == row.max - row.min + 1)
      }
      let all = [row.min - 1, row.max + 1] + Array(stride(from: row.min, through: row.max, by: row.step))
      for input in all {
        settings.set(row, input)
        if row.key.hasPrefix("!") { reload() } else { settings.load() }
        check("save \(prefix) \(input)", settings.value(row) == min(max(input, row.min), row.max))
      }
      settings.set(row, row.initial)
      settings.load()
      check("reset \(prefix)", settings.value(row) == row.initial)
    }
    let file = (try? String(contentsOfFile: settings.path(false), encoding: .utf8)) ?? ""
    check("preserve unrelated settings", file.contains("keep_unknown 1\n") && file.contains("unrelated 12\n"))
    check("one entry after rewrite", file.components(separatedBy: "unlock_all").count == 2)
    check("empty search", SettingsSearch.find("  \t").isEmpty)
    check("typo search", SettingsSearch.find("rumbl").contains { $0.key == "rumble" })
    let previous = store.app
    var playing = previous.raw
    playing["playing"] = true
    store.app = J(playing)
    if let row = SettingsCatalog.rows.first(where: { $0.key == "unlock_all" }) {
      let before = settings.value(row)
      settings.set(row, 1 - before)
      check("protect game settings during play", before == settings.value(row) && settings.message.contains("Close"))
    }
    store.app = previous
    Core.act("skin_color", ["n": -1])
    for state in [true, false] {
      Core.act("option", ["s": "lobby_beta", "b": state])
      reload()
      check("lobby \(state)", store.app["options"]["lobby_beta"].b == state &&
            content().contains("lobbybeta=" + (state ? "1" : "0")))
      check("default palette \(state)", store.app["skin_color"].i() == (state ? 0x6C5FC0 : 0x4C5FD5))
      check("preserve unknown launcher key \(state)", content().contains("custom=保持 ✨"))
    }
    for language in store.app["languages"].a {
      let code = language["code"].s
      Core.act("language", ["s": code])
      reload()
      Lang.load(code: store.app["language"].s)
      check("language \(code)", store.app["language"].s == code && (code == "en" || !Lang.table.isEmpty))
      let counts = [onlineCount(1), onlineCount(128), rankedRecord(12, 7, 5), L("{} in queue", replacing: 19)]
      check("placeholder counts \(code)", zip(counts, ["1", "128", "12", "19"]).allSatisfy { $0.contains($1) && !$0.contains("{}") })
      check("literal player name \(code)", L("Add {} as a friend", replacing: "100%{}").contains("100%{}"))
      if code == "ru" { check("Russian queue", counts.last == "В очереди: 19") }
      if code == "de" { check("German count", counts[1] == "128 Spieler im Spiel") }
    }
    print("Control tests", checks.count, "distinct checks across", keys.count, "settings keys and",
          SettingsCatalog.rows.count, "settings rows, failures", failures)
    if failures != 0 { exit(1) }
  }
}
