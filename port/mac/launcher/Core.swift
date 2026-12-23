// The launcher core as Swift sees it (bridge.h): JSON snapshots read with a small dynamic wrapper, actions sent as
// {"op": ...}. The Mac style never decides anything itself; the core keeps the rules shared with Linux and Windows.
// SPDX-License-Identifier: GPL-2.0-or-later
import AppKit
import Foundation
import UniformTypeIdentifiers

/// A read-only view of a JSON value: missing keys read as empty, so views stay simple.
struct J {
  let v: Any?
  init(_ v: Any?) { self.v = v }
  subscript(_ k: String) -> J { J((v as? [String: Any])?[k]) }
  subscript(_ i: Int) -> J { let a = (v as? [Any]) ?? []; return J(i >= 0 && i < a.count ? a[i] : nil) }
  var s: String { (v as? String) ?? "" }
  var b: Bool { (v as? NSNumber)?.boolValue ?? false }
  func i(_ fallback: Int = 0) -> Int { (v as? NSNumber)?.intValue ?? fallback }
  var d: Double { (v as? NSNumber)?.doubleValue ?? 0 }
  var a: [J] { ((v as? [Any]) ?? []).map(J.init) }
  var ints: [Int] { ((v as? [Any]) ?? []).compactMap { ($0 as? NSNumber)?.intValue } }
  var isNull: Bool { v == nil }
  var raw: [String: Any] { (v as? [String: Any]) ?? [:] }
}

@MainActor
enum Core {
  /// A topic's JSON as text, to see whether it changed before parsing and showing it again.
  static func text(_ topic: String) -> String {
    guard let p = mu_get(topic, "") else { return "" }
    defer { mu_free(p) }
    return String(cString: p)
  }
  static func parse(_ text: String) -> J { J(try? JSONSerialization.jsonObject(with: Data(text.utf8))) }
  static func get(_ topic: String, _ arg: [String: Any]? = nil) -> J {
    var argText = ""
    if let arg, let data = try? JSONSerialization.data(withJSONObject: arg) { argText = String(decoding: data, as: UTF8.self) }
    guard let p = mu_get(topic, argText) else { return J(nil) }
    defer { mu_free(p) }
    return J(try? JSONSerialization.jsonObject(with: Data(String(cString: p).utf8)))
  }
  @discardableResult
  static func act(_ op: String, _ fields: [String: Any] = [:]) -> J {
    var all = fields; all["op"] = op
    guard let data = try? JSONSerialization.data(withJSONObject: all), let p = mu_do(String(decoding: data, as: UTF8.self)) else { return J(nil) }
    defer { mu_free(p) }
    let answer = J(try? JSONSerialization.jsonObject(with: Data(String(cString: p).utf8)))
    Store.shared.refresh()
    return answer
  }
  static func open(_ s: String) { Core.act("open", ["s": s]) }
}

/// Text in the player's language (the launcher's lang files, matched by the English wording, as on Windows).
func L(_ english: String) -> String {
  Lang.table[english] ?? english
}
// The language packs use {} for a single value. Substitution is literal,
// including when a player name contains a percent sign or braces.
func L(_ english: String, replacing value: CustomStringConvertible) -> String {
  let translated = L(english)
  let template = translated.components(separatedBy: "{}").count == 2 ? translated : english
  return template.replacingOccurrences(of: "{}", with: value.description)
}

// Only service status text passes through here. Leave player messages untouched.
func socialStatus(_ text: String, fallback: String) -> String {
  let normalized = text.replacingOccurrences(of: "’", with: "'").lowercased()
  guard normalized.contains("the player didn't approve this") else { return text }
  if normalized.contains("room code") { return "Invite not sent. Use Copy code and ask your friend to enter it in Join." }
  return fallback
}

func onlineCount(_ count: Int) -> String {
  L(count == 1 ? "{} player in-game" : "{} players in-game", replacing: count)
}

func rankedRecord(_ matches: Int, _ wins: Int, _ losses: Int) -> String {
  L("{} ranked sets", replacing: matches) + " · \(wins)W-\(losses)L"
}
enum Lang {
  static var table: [String: String] = [:]
  static func load(code: String) {
    table = [:]
    guard code != "en", let dir = Bundle.main.resourceURL?.appendingPathComponent("lang"),
          let text = try? String(contentsOf: dir.appendingPathComponent(code + ".txt"), encoding: .utf8) else { return }
    for line in text.split(whereSeparator: \.isNewline) {
      let l = line.trimmingCharacters(in: .whitespaces)
      guard l.hasPrefix("@"), let eq = l.firstIndex(of: "=") else { continue }
      let key = String(l[l.index(after: l.startIndex)..<eq]).trimmingCharacters(in: .whitespaces)
      let value = String(l[l.index(after: eq)...]).trimmingCharacters(in: .whitespaces)
      if !value.isEmpty { table[key] = value.replacingOccurrences(of: "\\n", with: "\n") }
    }
  }
}

/// Resources the Mac style shows: stock icons (Resources/ui/stock_icons/<n>.ico) and Bailey.
enum Art {
  static var stocks: [Int: NSImage] = [:]
  static func stock(_ main: Int) -> NSImage? {
    guard main >= 0 && main < 26 else { return nil }
    if let i = stocks[main] { return i }
    guard let url = Bundle.main.resourceURL?.appendingPathComponent("ui/stock_icons/\(main).ico"), let img = NSImage(contentsOf: url) else { return nil }
    stocks[main] = img
    return img
  }
  static let tierNames = ["Bronze", "Silver", "Gold", "Platinum", "Diamond", "Challenger"]
  static let buildNames = ["", "Akaneia 1.0.1", "ACE 2.0.1", "20XX Melee 1.03"]
}

private func wakeFromCore() { DispatchQueue.main.async { MainActor.assumeIsolated { Store.shared.refresh() } } }
private func passwordPrompt(_ out: UnsafeMutablePointer<CChar>?, _ capacity: Int32) -> Int32 {
  MainActor.assumeIsolated { askPassword(out, capacity) }
}
@MainActor private func askPassword(_ out: UnsafeMutablePointer<CChar>?, _ capacity: Int32) -> Int32 {
  let alert = NSAlert()
  alert.messageText = L("This room needs a password")
  alert.informativeText = L("Ask the host for it.")
  let field = NSSecureTextField(frame: NSRect(x: 0, y: 0, width: 240, height: 24))
  alert.accessoryView = field
  alert.addButton(withTitle: L("Join")); alert.addButton(withTitle: L("Cancel"))
  alert.window.initialFirstResponder = field
  guard alert.runModal() == .alertFirstButtonReturn, let out else { return 0 }
  let bytes = Array(field.stringValue.utf8.prefix(Int(capacity) - 1))
  for (k, c) in bytes.enumerated() { out[k] = CChar(bitPattern: c) }
  out[bytes.count] = 0
  return 1
}

enum Page: String, CaseIterable, Identifiable {
  case play, spectate, game, replays, mods, build, report
  static let shortcuts: [Page] = [.play, .spectate, .game, .replays, .mods, .build]   // Command+1...
  var id: String { rawValue }
  var title: String {
    switch self {
    case .play: return L("Play"); case .spectate: return L("Spectate"); case .game: return L("Game")
    case .replays: return L("Replays"); case .mods: return L("Mods"); case .build: return L("Build")
    case .report: return L("Report a problem")
    }
  }
  var symbol: String {
    switch self {
    case .play: return "play.fill"; case .spectate: return "eye"; case .game: return "gamecontroller"
    case .replays: return "film.stack"; case .mods: return "puzzlepiece.extension"; case .build: return "wrench.and.screwdriver"
    case .report: return "ladybug"
    }
  }
}

// The launcher owns authentication. Lobby details may be absent on any
// non-lobby page or still refer to the previous user during a switch.
struct SidebarAccount {
  let signedIn, busy, hasProfile: Bool
  let name, code, title, subtitle: String
  let main: Int

  init(app: J, lobby: J) {
    let account = app["yougame"], me = lobby["me"], flow = app["sign_in"]
    signedIn = account["signed_in"].b
    busy = !signedIn && account["busy"].b
    code = signedIn ? account["code"].s : ""
    hasProfile = signedIn && lobby["me_known"].b && !code.isEmpty &&
      code.caseInsensitiveCompare(me["code"].s) == .orderedSame
    main = hasProfile ? me["main"].i(-1) : -1
    let display = account["name"].s.isEmpty && hasProfile ? me["name"].s : account["name"].s
    name = signedIn ? (display.isEmpty ? L("YouGame") : display) : ""
    let waiting = busy && flow["state"].i() == 2 && !flow["text"].s.isEmpty
    title = signedIn ? name : waiting ? flow["text"].s : busy ? L("Connecting...") : L("Sign in")
    if signedIn { subtitle = code.isEmpty ? L("Connected") : code }
    else if waiting { subtitle = L("at yougame.co/link") }
    else if busy { subtitle = L("Waiting for YouGame...") }
    else if flow["state"].i() == 4 && !flow["text"].s.isEmpty { subtitle = flow["text"].s }
    else if account["message"].s.hasPrefix("Not connected") { subtitle = account["message"].s }
    else { subtitle = L("with a YouGame code") }
  }
}

/// Everything the window shows, refreshed from the core on a timer and whenever a worker wakes it.
@MainActor
final class Store: ObservableObject {
  static let shared = Store()
  var sidebarAccount: SidebarAccount { SidebarAccount(app: app, lobby: lobby) }
  @Published var app = J(nil) {
    didSet {
      if oldValue["yougame"]["code"].s != app["yougame"]["code"].s ||
         oldValue["yougame"]["signed_in"].b != app["yougame"]["signed_in"].b { clearChat() }
    }
  }
  @Published var lobby = J(nil) {
    didSet {
      if embedded && (oldValue["me"]["code"].s != lobby["me"]["code"].s ||
                      oldValue["chat"]["signed_in"].b != lobby["chat"]["signed_in"].b) { clearChat() }
      if oldValue["party"]["code"].s != lobby["party"]["code"].s { drafts[kParty] = "" }
    }
  }
  @Published var replays = J(nil)
  @Published var stats = J(nil)
  @Published var mods = J(nil)
  @Published var page: Page = .play
  @Published var replayFilter = ""
  @Published var toast = ""
  @Published var showCrashPrompt = false
  @Published var showUpdatePrompt = false
  @Published var showFriendPrompt = false
  var friendProfile = ""
  @Published var showWhatsNew = false
  @Published var railVersion = 0   // the sidebar picture changed
  // The chat (ChatViews.swift): the line being answered or edited, text to add to the typing box, where each docked
  // window was dragged, the chat windows open, and when each public room was first seen (its Join card's place).
  @Published var chatReply: J? = nil
  @Published var chatEdit: J? = nil
  @Published var chatInsert = ""
  @Published var dmOffsets: [String: CGSize] = [:]
  @Published var railChannel = kAll
  @Published var answeredInvites: Set<PartyInvitation.Key> = []
  let drafts = ChatDrafts()
  private func clearChat() {
    drafts.clear()
    answeredInvites.removeAll()
    chatReply = nil
    chatEdit = nil
    chatInsert = ""
    railChannel = kAll
  }
  var chatWindows = 0
  // Inside the Windows style (Embed.swift): the Qt window drives the core; this reads only the chat's data and hands
  // what it says to the Qt window's toast.
  var embedded = false
  var chatSignedIn: Bool { embedded ? lobby["chat"]["signed_in"].b : app["yougame"]["signed_in"].b }
  // The last texts shown: an unchanged one is not parsed or published again, so the views redraw only on a change.
  private var appText = "", lobbyText = ""
  private func take(_ topic: String, _ last: inout String) -> J? {
    let t = Core.text(topic)
    if t == last { return nil }
    last = t
    return Core.parse(t)
  }
  var toastHook: ((String) -> Void)?
  private var roomsSeen: [String: Date] = [:]
  private var roomsBefore: Set<String>? = nil
  /// When a room opened as far as this launcher saw it; nil for the rooms already open when the launcher first looked
  /// (Windows note_rooms: those get no Join card, only rooms opened while you are here are announced).
  func firstSeen(room code: String) -> Date? {
    if roomsBefore == nil, lobby["known"].b { roomsBefore = Set(lobby["rooms"].a.map { $0["code"].s }) }
    guard let before = roomsBefore, !before.contains(code) else { return nil }
    if let d = roomsSeen[code] { return d }
    let now = Date(); roomsSeen[code] = now; return now
  }
  private var timer: Timer?
  private var toastUntil = Date.distantPast

  func start() {
    mu_set_wake(wakeFromCore)
    mu_set_password_prompt(passwordPrompt)
    refresh(starting: true)
    SettingsStore.shared.load()
    // Test runs only (as the Windows style's page captures): sign in by code at once. With MELEE_LAUNCHER_TEST_SCRIPT
    // the sign-in link is logged, never opened.
    let env = ProcessInfo.processInfo.environment
    if env["MELEE_LAUNCHER_TEST"] != nil && env["MELEE_LAUNCHER_TEST_SIGNIN"] != nil { Core.act("yg_connect") }
    Lang.load(code: app["language"].s)
    schedule(0.5)
  }
  private func schedule(_ seconds: TimeInterval) {
    timer?.invalidate()
    timer = Timer.scheduledTimer(withTimeInterval: seconds, repeats: true) { _ in
      MainActor.assumeIsolated { Store.shared.tick() }
    }
  }
  func tick() {
    if mu_tick() != 0 { NSApp.activate(ignoringOtherApps: true) }
    refresh()
    if mu_exit_requested() != 0 { NSApp.terminate(nil) }
    let want: TimeInterval = mu_busy() != 0 ? 0.1 : 0.5
    if timer?.timeInterval != want { schedule(want) }
    if Date() > toastUntil && !toast.isEmpty { toast = "" }
  }
  func refresh(starting: Bool = false) {
    if embedded {
      if let a = take("chat_app", &appText) { app = a }
      // Opening Settings in the first Qt lobby must not start public chat.
      if app["options"]["lobby_beta"].b, let l = take("lobby", &lobbyText) { lobby = l }
      return
    }
    // Update and release-note prompts are consumed once. Let the bridge offer
    // only one when the main window can present it in either native style.
    let canPrompt = !showCrashPrompt && !showUpdatePrompt && !showWhatsNew && !showFriendPrompt
    if let a = take(canPrompt ? "app" : "app_snapshot", &appText) { app = a }
    // Put Browse and Play in front of new players before opening the online lobby.
    if starting && page == .play && !app["iso_ok"].b { page = .game }
    let lobbyShown = page == .play || page == .spectate || chatWindows > 0
    _ = mu_do("{\"op\":\"lobby_view\",\"b\":\(lobbyShown)}").map { mu_free($0) }
    if lobbyShown, let l = take("lobby", &lobbyText) {
      lobby = l
      let said = lobby["feedback"].s
      if !said.isEmpty { say(said) }
    }
    if page == .replays {
      let o = app["options"]
      replays = Core.get("replays", ["filter": replayFilter, "hide_short": o["replay_hide_short"].b, "sort": o["replay_sort"].i()])
      stats = Core.get("stats")
    }
    if page == .mods { mods = Core.get("mods") }
    guard canPrompt else { return }
    if !app["crash_offer"].s.isEmpty {
      showCrashPrompt = true
    } else if !app["friend_profile"].s.isEmpty {
      friendProfile = app["friend_profile"].s
      showFriendPrompt = true
    } else if app["update_prompt"].b {
      if app["versions"]["auto_update"].b { Core.act("update_install") }
      else { showUpdatePrompt = true }
    } else if app["notes_prompt"].b {
      showWhatsNew = true
    }
  }
  func say(_ text: String) {
    guard !text.isEmpty else { return }
    let message = socialStatus(text, fallback: "YouGame declined this action. Check your account permissions on YouGame.")
    if embedded { toastHook?(L(message)); return }
    toast = L(message); toastUntil = Date().addingTimeInterval(4)
  }
}

/// Bailey under the sidebar's pages, or the player's own picture (rail-image.<ext> in the launcher's folder, shared
/// with the Windows style). Bailey is Resources/ui/bailey.bmp: 32-bit premultiplied BGRA, top row first or last.
enum Rail {
  static let exts = ["png", "jpg", "jpeg", "bmp", "gif"]
  static func customPath(_ dir: String) -> String? {
    exts.map { dir + "/rail-image." + $0 }.first { FileManager.default.fileExists(atPath: $0) }
  }
  static func image(_ dir: String) -> NSImage? {
    if let p = customPath(dir), let img = NSImage(contentsOfFile: p) { return img }
    return bailey
  }
  static let bailey: NSImage? = {
    guard let url = Bundle.main.resourceURL?.appendingPathComponent("ui/bailey.bmp"), let d = try? Data(contentsOf: url), d.count > 54 else { return nil }
    func u32(_ o: Int) -> Int { Int(d[o]) | Int(d[o + 1]) << 8 | Int(d[o + 2]) << 16 | Int(d[o + 3]) << 24 }
    let offset = u32(10), w = u32(18), hRaw = Int32(truncatingIfNeeded: u32(22)), bpp = Int(d[28]) | Int(d[29]) << 8
    let h = Int(abs(hRaw)), topDown = hRaw < 0
    guard bpp == 32, w > 0, h > 0, w < 4096, h < 4096, offset + w * h * 4 <= d.count else { return NSImage(data: d) }
    var rgba = [UInt8](repeating: 0, count: w * h * 4)
    for y in 0..<h {
      let src = offset + (topDown ? y : h - 1 - y) * w * 4
      for x in 0..<w {
        let s = src + x * 4, t = (y * w + x) * 4, a = Int(d[s + 3])
        // Premultiplied BGRA in the file; CoreGraphics takes premultiplied RGBA as is.
        rgba[t] = d[s + 2]; rgba[t + 1] = d[s + 1]; rgba[t + 2] = d[s]; rgba[t + 3] = UInt8(a)
      }
    }
    guard let provider = CGDataProvider(data: Data(rgba) as CFData),
          let cg = CGImage(width: w, height: h, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: w * 4, space: CGColorSpaceCreateDeviceRGB(),
                           bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.premultipliedLast.rawValue), provider: provider,
                           decode: nil, shouldInterpolate: true, intent: .defaultIntent) else { return nil }
    return NSImage(cgImage: cg, size: NSSize(width: w, height: h))
  }()
  /// Choose a picture...: copied in as rail-image.<ext>, so it stays when the original moves.
  static func choose(_ dir: String) -> Bool {
    let p = NSOpenPanel(); p.title = L("Choose a picture for the launcher"); p.allowedContentTypes = exts.compactMap { UTType(filenameExtension: $0) }
    guard p.runModal() == .OK, let url = p.url else { return false }
    guard NSImage(contentsOf: url) != nil else {
      let a = NSAlert(); a.messageText = L("That picture could not be opened."); a.runModal(); return false
    }
    bringBack(dir)
    try? FileManager.default.copyItem(atPath: url.path, toPath: dir + "/rail-image." + url.pathExtension.lowercased())
    return true
  }
  static func bringBack(_ dir: String) { for e in exts { try? FileManager.default.removeItem(atPath: dir + "/rail-image." + e) } }
}
