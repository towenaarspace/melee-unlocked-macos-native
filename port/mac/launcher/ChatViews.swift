// The lobby's chat in the Mac style: the Windows Beta lobby's chat (launcher_skin_beta.inl) and then some. Public chat
// grouped by sender with day labels, the rooms' Join cards, reactions, replies, edits, delete, @mentions with
// suggestions, Tab to go from All to Party to each friend; the party's own chat; direct messages as windows docked along
// the bottom that drag anywhere, or as tabs in a panel bottom right (Look > Chats). Any conversation also opens in a
// window of its own, which goes anywhere on the screen. Same data and actions as the Windows style, through the core.
// SPDX-License-Identifier: GPL-2.0-or-later
import AppKit
import SwiftUI
import Translation

let kAll = "*all*", kParty = "*party*"
let quickReactions = ["🔥", "❤️", "😭"]


/// When a chat line was sent, as Windows shows it: "2:30 PM" today, "Yesterday 2:30 PM", else "Dec 8 2:30 PM".
// Made once: a formatter per line on every redraw made long chats slow.
private let timeOnly: DateFormatter = { let f = DateFormatter(); f.timeStyle = .short; f.dateStyle = .none; return f }()
private let dayAndTime: DateFormatter = { let f = DateFormatter(); f.setLocalizedDateFormatFromTemplate("MMM d j:mm"); return f }()
private let dayName: DateFormatter = { let f = DateFormatter(); f.setLocalizedDateFormatFromTemplate("EEEE MMMM d"); return f }()
private let isoFraction: ISO8601DateFormatter = { let f = ISO8601DateFormatter(); f.formatOptions = [.withInternetDateTime, .withFractionalSeconds]; return f }()
private let isoPlain = ISO8601DateFormatter()
func chatStamp(_ at: Double) -> String {
  guard at > 0 else { return "" }
  let d = chatDate(at), cal = Calendar.current
  if cal.isDateInToday(d) { return timeOnly.string(from: d) }
  if cal.isDateInYesterday(d) { return L("Yesterday") + " " + timeOnly.string(from: d) }
  return dayAndTime.string(from: d)
}
/// A direct message's time: YouGame sends an ISO 8601 date (or seconds).
func dmTime(_ v: J) -> Double? {
  if v.d > 0 { return v.d }
  if let n = Double(v.s), n > 0 { return n }
  if let d = isoFraction.date(from: v.s) ?? isoPlain.date(from: v.s) { return d.timeIntervalSince1970 }
  return nil
}
func chatDate(_ at: Double) -> Date { Date(timeIntervalSince1970: at >= 100_000_000_000 ? at / 1000 : at) }
func dayLabel(_ d: Date) -> String {
  let cal = Calendar.current
  if cal.isDateInToday(d) { return L("Today") }
  if cal.isDateInYesterday(d) { return L("Yesterday") }
  return dayName.string(from: d)
}
/// A name's own colour when it has none from a tag: steady for the same name, readable on dark and light.
func nameColor(_ name: String) -> Color {
  let hues: [Color] = [.pink, .orange, .yellow, .green, .mint, .teal, .cyan, .blue, .indigo, .purple]
  let h = name.lowercased().unicodeScalars.reduce(UInt32(2166136261)) { ($0 ^ $1.value) &* 16777619 }
  return hues[Int(h % UInt32(hues.count))]
}

extension Store {
  /// The players the lobby knows, by YouGame username (lowercased), for chat names: their tag, colour and menu.
  func player(user: String, name: String = "") -> J? {
    let u = user.lowercased(), n = name.lowercased()
    let players = lobby["players"].a
    if !u.isEmpty, let match = players.first(where: { $0["code"].s.lowercased() == u }) { return match }
    guard !n.isEmpty else { return nil }
    let matches = players.filter { $0["name"].s.lowercased() == n }
    return matches.count == 1 ? matches.first : nil
  }

  func chatMain(_ line: J) -> Int {
    let sender = [line["sender"], line["user"], line["code"]].first { !$0.s.isEmpty }?.s ?? ""
    let name = line["name"].s
    let mine = line["mine"].b || (!sender.isEmpty && sender.lowercased() == sidebarAccount.code.lowercased())
      || (sender.isEmpty && !name.isEmpty && name == myName)
    if (0..<26).contains(line["main"].i(-1)) { return line["main"].i() }
    if let p = player(user: sender, name: name), (0..<26).contains(p["main"].i(-1)) { return p["main"].i() }
    if mine {
      if (0..<26).contains(sidebarAccount.main) { return sidebarAccount.main }
      if let main = app["mains"].ints.first(where: { (0..<26).contains($0) }) { return main }
    }
    return sender.isEmpty ? -1 : Core.get("chat_main", ["user": sender])["main"].i(-1)
  }
  var myName: String { lobby["me"]["name"].s }
  var chatTimes: Bool { app["chat_times"].b }
  var dmStyle: Int { app["dm_style"].i() }
}

// ---------------------------------------------------------------- the channels: All, Party, each conversation
struct ChatChannel: Identifiable, Hashable { let id: String; let title: String; let unread: Int }
@MainActor func chatChannels(_ store: Store) -> [ChatChannel] {
  var out = [ChatChannel(id: kAll, title: L("All"), unread: 0)]
  if store.lobby["party"]["chat_open"].b { out.append(ChatChannel(id: kParty, title: L("Party"), unread: 0)) }
  for c in store.lobby["dms"].a {
    out.append(ChatChannel(id: c["user"].s, title: c["name"].s, unread: SettingsStore.shared.unreadBadge(c)))
  }
  return out
}

/// One chat panel: its channel bar, the conversation and the typing box. Beside the rooms, in the rail's bottom right
/// and in a window of its own.
struct ChatPanel: View {
  @EnvironmentObject var store: Store
  @ObservedObject private var settings = SettingsStore.shared
  @Environment(\.openWindow) private var openWindow
  @Binding var channel: String
  var compact = false
  var showBar = true
  var body: some View {
    let channels = chatChannels(store)
    let current = channels.contains { $0.id == channel } ? channel : kAll
    VStack(spacing: 0) {
      if showBar {
        HStack(spacing: 6) {
          ScrollView(.horizontal, showsIndicators: false) {
            HStack(spacing: 4) { ForEach(channels) { ChannelTab(ch: $0, selected: $0.id == current) { channel = $0 } } }
          }
          if !store.embedded {   // the Windows style has no SwiftUI windows of its own
            // Dock bottom right (under the players), or back under the rooms; or a window of its own.
            Button { Core.act("ini", ["key": "dmstyle", "s": store.dmStyle == 1 ? "" : "1"]) } label: {
              Image(systemName: store.dmStyle == 1 ? "rectangle.split.1x2" : "rectangle.inset.bottomright.filled")
            }
            .buttonStyle(.borderless).help(store.dmStyle == 1 ? L("Put the chat back under the rooms") : L("Dock the chat bottom right"))
            Button { openWindow(id: "chat", value: current) } label: { Image(systemName: "macwindow.badge.plus") }
              .buttonStyle(.borderless).help(L("Open this chat in its own window"))
          }
        }
        .padding(.horizontal, 8).padding(.vertical, store.embedded ? 4 : 6)
        Divider()
      }
      if settings.hidesChat(current) {
        ContentUnavailableView(L("Public chat hidden"), systemImage: "bubble.left")
          .frame(maxHeight: .infinity)
      } else {
        Conversation(channel: current, compact: compact)
        if current != kAll || store.chatSignedIn {
          Composer(channel: current, cycle: { next(channels, from: current) })
            .layoutPriority(1)
        }
      }
    }
  }
  func next(_ channels: [ChatChannel], from current: String) {
    guard let k = channels.firstIndex(where: { $0.id == current }) else { channel = kAll; return }
    channel = channels[(k + 1) % channels.count].id
  }
}

struct ChannelTab: View {
  let ch: ChatChannel, selected: Bool
  let pick: (String) -> Void
  var body: some View {
    Button { pick(ch.id) } label: {
      HStack(spacing: 4) {
        Image(systemName: ch.id == kAll ? "number" : ch.id == kParty ? "person.3.fill" : "bubble.left.fill").font(.caption2)
        Text(ch.title).lineLimit(1)
        if ch.unread > 0 { Text("\(ch.unread)").font(.caption2.bold()).padding(.horizontal, 5).background(.red, in: Capsule()).foregroundStyle(.white) }
      }
      .padding(.horizontal, 8).padding(.vertical, 3)
      .background(selected ? AnyShapeStyle(Color.accentColor.opacity(0.25)) : AnyShapeStyle(.quaternary.opacity(0.5)), in: Capsule())
    }
    .buttonStyle(.plain)
    .contextMenu {
      if ch.id != kAll && ch.id != kParty { Button(L("Close conversation")) { Core.act("dm_close", ["s": ch.id]) } }
    }
  }
}

// ---------------------------------------------------------------- what a channel shows
struct Conversation: View {
  @EnvironmentObject var store: Store
  let channel: String
  var compact = false
  var body: some View {
    if channel == kAll { PublicFeed(compact: compact) }
    else if channel == kParty { PartyFeed() }
    else if let c = store.lobby["dms"].a.first(where: { $0["user"].s == channel }) { DmFeed(chat: c) }
    else { ContentUnavailableView(L("This conversation was closed."), systemImage: "bubble.left").frame(maxHeight: .infinity) }
  }
}

/// A scrolling feed that stays at the newest line, unless you scrolled up (then Newest takes you back).
struct Feed<Content: View>: View {
  let count: Int
  var onTop: (() -> Void)? = nil
  @ViewBuilder let content: () -> Content
  @State private var atBottom = true
  var body: some View {
    ScrollViewReader { proxy in
      ScrollView {
        LazyVStack(alignment: .leading, spacing: 0) {
          Color.clear.frame(height: 1).onAppear { onTop?() }
          content()
          Color.clear.frame(height: 1).id("bottom").onAppear { atBottom = true }.onDisappear { atBottom = false }
        }
        .padding(.vertical, 6)
      }
      .defaultScrollAnchor(.bottom)
      .onChange(of: count) { if atBottom { withAnimation(.easeOut(duration: 0.15)) { proxy.scrollTo("bottom", anchor: .bottom) } } }
      .overlay(alignment: .bottomTrailing) {
        if !atBottom {
          Button { withAnimation { proxy.scrollTo("bottom", anchor: .bottom) } } label: { Label(L("Newest"), systemImage: "arrow.down") }
            .controlSize(.small).buttonStyle(.borderedProminent).padding(8)
        }
      }
    }
  }
}

// ---------------------------------------------------------------- public chat
enum FeedItem: Identifiable {
  case day(String, Date)
  case line(J, head: Bool)
  case room(J)
  var id: String {
    switch self {
    case .day(let s, _): return "d:" + s
    case .line(let l, _): return "l:" + l["id"].s
    case .room(let r): return "r:" + r["code"].s
    }
  }
}

struct PublicFeed: View {
  @EnvironmentObject var store: Store
  var compact = false
  var body: some View {
    let chat = store.lobby["chat"]
    let items = feedItems(chat["lines"].a)
    if !store.chatSignedIn && chat["lines"].a.isEmpty {
      VStack(spacing: 8) {
        Text(L("Sign in to YouGame to chat with everyone.")).foregroundStyle(.secondary).multilineTextAlignment(.center)
        Button(L("Sign in")) { Core.act("yg_connect") }
      }
      .padding(8).frame(maxWidth: .infinity, maxHeight: .infinity)
    } else if items.isEmpty {
      Text(chat["loaded"].b ? L("No messages yet. Say hi to everyone playing Melee Unlocked.") : L("Loading the chat..."))
        .font(store.embedded ? .caption : .body).foregroundStyle(.secondary).multilineTextAlignment(.center)
        .padding(store.embedded ? 4 : 14).frame(maxWidth: .infinity, maxHeight: .infinity)
    } else {
      Feed(count: chat["lines"].a.count, onTop: { if chat["more"].b { Core.act("chat_more") } }) {
        ForEach(items) { item in
          switch item {
          case .day(let s, _): DayLabel(text: s)
          case .line(let l, let head): ChatLineView(line: l, head: head, compact: compact)
          case .room(let r): JoinCard(room: r)
          }
        }
      }
    }
  }
  /// The lines in order with a label at each new day, a sender's run within five minutes as one group, and each public
  /// room's Join card where this launcher first saw it open (Windows: note_rooms).
  func feedItems(_ lines: [J]) -> [FeedItem] {
    var entries: [(Date, FeedItem)] = lines.map { (chatDate($0["at"].d), .line($0, head: true)) }
    for row in RoomRow.list(store.lobby["rooms"].a) {
      let r = row.r
      guard !r["in_game"].b, r["players"].i() < r["size"].i() else { continue }
      if let at = store.firstSeen(room: row.id) { entries.append((at, .room(r))) }
    }
    entries.sort { $0.0 < $1.0 }
    var out: [FeedItem] = []
    var lastDay: Date? = nil, lastSender = "", lastAt = Date.distantPast
    for (at, item) in entries {
      let day = Calendar.current.startOfDay(for: at)
      if lastDay != day { out.append(.day(dayLabel(at), day)); lastDay = day; lastSender = "" }
      if case .line(let l, _) = item {
        let who = l["sender"].s.isEmpty ? l["name"].s : l["sender"].s
        let head = who != lastSender || at.timeIntervalSince(lastAt) > 300 || !l["reply_to"].s.isEmpty
        out.append(.line(l, head: head)); lastSender = who; lastAt = at
      } else { out.append(item); lastSender = "" }
    }
    return out
  }
}

struct DayLabel: View {
  let text: String
  var body: some View {
    HStack { VStack { Divider() }; Text(text).font(.caption.weight(.semibold)).foregroundStyle(.secondary).fixedSize(); VStack { Divider() } }
      .padding(.horizontal, 12).padding(.vertical, 8)
  }
}

/// A public room as a card in the chat (Windows' join cards): who hosts, the room, its settings and seats, and Join.
struct JoinCard: View {
  let room: J
  var body: some View {
    HStack(spacing: 10) {
      Image(systemName: "door.left.hand.open").font(.title3).foregroundStyle(.purple)
      VStack(alignment: .leading, spacing: 2) {
        Text(String(format: L("%@ opened a room"), room["host"].s.isEmpty ? L("Someone") : room["host"].s)).font(.caption).foregroundStyle(.secondary)
        Text(room["name"].s).fontWeight(.semibold).lineLimit(1)
        HStack(spacing: 6) { Text(modeName(room)); if room["build"].i() > 0 { Text(room["build_name"].s).foregroundStyle(.orange) }; Seats(r: room) }.font(.caption)
      }
      Spacer(minLength: 6)
      RoomButton(r: room).buttonStyle(.borderedProminent).controlSize(.small)
    }
    .padding(10).background(.purple.opacity(0.12), in: RoundedRectangle(cornerRadius: 10))
    .overlay(RoundedRectangle(cornerRadius: 10).stroke(.purple.opacity(0.35)))
    .padding(.horizontal, 10).padding(.vertical, 4)
  }
}

/// Who is in, then a dashed ring for each open seat (Windows RS6).
struct Seats: View {
  let r: J
  var body: some View {
    let taken = r["players"].i(), size = max(r["size"].i(), taken)
    HStack(spacing: 2) {
      ForEach(0..<min(size, 8), id: \.self) { k in
        if k < taken { Circle().fill(.green).frame(width: 7, height: 7) }
        else { Circle().strokeBorder(.secondary, style: StrokeStyle(lineWidth: 1, dash: [2, 1.5])).frame(width: 7, height: 7) }
      }
      Text("\(taken)/\(size)").monospacedDigit().foregroundStyle(.secondary)
    }
  }
}

/// The system translator gets one public line after an explicit menu choice.
/// The sender and text must still match the live row when the menu closes.
struct PublicLineTranslation {
  private(set) var text = ""
  static func eligible(_ line: J) -> Bool {
    let body = line["body"].s
    return !line["id"].s.isEmpty && !body.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty &&
      line["invite"].s.isEmpty && !body.localizedCaseInsensitiveContains("(party code ") &&
      !body.localizedCaseInsensitiveContains("meleeunlocked://")
  }
  mutating func select(_ line: J, in lobby: J) {
    text = ""
    guard Self.eligible(line) else { return }
    let matches = lobby["chat"]["lines"].a.filter { $0["id"].s == line["id"].s }
    guard matches.count == 1, let current = matches.first, Self.eligible(current),
          current["body"].s == line["body"].s, current["sender"].s == line["sender"].s else { return }
    text = current["body"].s
  }
  mutating func dismiss() { text = "" }
}

/// One public line: the sender's head (picture, coloured name, tag, time) when it starts a group, the reply it answers,
/// the text with @mentions, its reactions, and a bar of actions on hover (react, reply, edit, delete, more).
struct ChatLineView: View {
  @EnvironmentObject var store: Store
  let line: J, head: Bool
  var compact = false
  @State private var hover = false
  @State private var reacting = false
  @State private var translation = PublicLineTranslation()
  var body: some View {
    let p = store.player(user: line["sender"].s, name: line["name"].s)
    let mentionsMe = !store.myName.isEmpty && !line["mine"].b && line["body"].s.localizedCaseInsensitiveContains("@" + store.myName)
    HStack(alignment: .top, spacing: 8) {
      if head { ChatAvatar(line: line, size: compact ? 24 : 32).padding(.top, 2) }
      else { Color.clear.frame(width: compact ? 24 : 32, height: 1) }
      VStack(alignment: .leading, spacing: 2) {
        if let parent = replyParent { ReplyQuote(parent: parent) }
        if head { LineHead(line: line, player: p, reacting: $reacting) }
        BodyText(text: line["body"].s, edited: line["edited"].b)
        if !line["invite"].s.isEmpty {
          Button(L("Join their party")) { Core.act("party_code", ["s": line["invite"].s, "from": line["name"].s]) }.controlSize(.small)
        }
        if !line["reactions"].a.isEmpty { ReactionChips(id: line["id"].s, reactions: line["reactions"].a) }
      }
      Spacer(minLength: 0)
    }
    .padding(.horizontal, 10).padding(.top, head ? 6 : 1).padding(.bottom, 1)
    .background(mentionsMe ? Color.yellow.opacity(0.12) : hover ? Color.primary.opacity(0.05) : Color.clear)
    .overlay(alignment: .leading) { if mentionsMe { Rectangle().fill(.yellow).frame(width: 2) } }
    .overlay(alignment: .topTrailing) { if hover { LineActions(line: line, reacting: $reacting).offset(y: -10).padding(.trailing, 10) } }
    .onHover { hover = $0 }
    .contextMenu {
      if PublicLineTranslation.eligible(line) {
        Button(L("Translate")) { translation.select(line, in: store.lobby) }
      }
      LineMenu(line: line, player: p, reacting: $reacting)
    }
    .popover(isPresented: $reacting) {
      ChatPicker { value in reacting = false; Core.act("chat_react", ["id": line["id"].s, "s": value]) }
    }
    .translationPresentation(isPresented: Binding(get: { !translation.text.isEmpty },
      set: { if !$0 { translation.dismiss() } }), text: translation.text)
    .onChange(of: line["body"].s) { translation.dismiss() }
    .onDisappear { translation.dismiss() }
  }
  var replyParent: J? {
    let id = line["reply_to"].s
    guard !id.isEmpty else { return nil }
    return store.lobby["chat"]["lines"].a.first { $0["id"].s == id } ?? J(["name": "", "body": L("An older message")])
  }
}

/// Walter, Melee Unlocked's helper, by his exact YouGame username (as on Windows, launcher_skin_beta.inl
/// is_walter_account): his own picture and a BOT tag. A player who takes his name never passes as him.
func isWalter(_ line: J) -> Bool { line["sender"].s.lowercased() == "retrokoala-6530" }
struct ChatAvatar: View {
  @EnvironmentObject var store: Store
  let line: J, size: CGFloat
  var body: some View {
    if isWalter(line), let img = ChatCodes.picture("walter", size: size) {
      Image(nsImage: img).frame(width: size, height: size)
    } else {
      Avatar(main: store.chatMain(line), name: line["name"].s, size: size)
    }
  }
}

struct LineHead: View {
  @EnvironmentObject var store: Store
  let line: J, player: J?
  @Binding var reacting: Bool
  var body: some View {
    let tagColour = player?["tag_name"].i() ?? 0
    HStack(spacing: 5) {
      Menu {
        if let player, !player["you"].b { PlayerMenu(p: player) } else { LineMenu(line: line, player: player, reacting: $reacting) }
      } label: {
        Text(line["name"].s).fontWeight(.semibold)
          .foregroundStyle(tagColour != 0 ? TagLook.color(UInt32(tagColour)) : line["mine"].b ? Color.accentColor : nameColor(line["name"].s))
      }
      .menuStyle(.borderlessButton).menuIndicator(.hidden).fixedSize()
      if isWalter(line) {
        Text("BOT").font(.system(size: 10, weight: .bold)).foregroundStyle(.white)
          .padding(.horizontal, 5).padding(.vertical, 1)
          .background(RoundedRectangle(cornerRadius: 4).fill(Color(red: 0.345, green: 0.396, blue: 0.949)))
      } else if let player, !player["tag"].s.isEmpty { TagView(word: player["tag"].s, style: player["tag_look"].i(86)) }
      if store.chatTimes { Text(chatStamp(line["at"].d)).font(.caption).foregroundStyle(.tertiary) }
    }
  }
}

/// The text, with each @name in the accent colour (and bold when it is you).
struct BodyText: View {
  @EnvironmentObject var store: Store
  let text: String, edited: Bool
  var body: some View {
    (styled + (edited ? Text(" " + L("(edited)")).font(.caption2).foregroundStyle(.tertiary) : Text("")))
      .textSelection(.enabled).fixedSize(horizontal: false, vertical: true)
  }
  var styled: Text { chatText(text, me: store.myName) }
}

/// The chat's :codes: as Windows draws them (bridge "chat_codes"): a fighter's stock icon (:fox:), Melee Unlocked's own
/// emotes (:walter:, :bailey:), a named emoji (:fire:); anything else stays as typed.
@MainActor
enum ChatCodes {
  static let table = Core.get("chat_codes")
  static let order = table["order"].a.map(\.s)
  static let names = order + table["emoji"].raw.keys.filter { !order.contains($0) }.sorted()
  static let icons = table["fighters"].raw.keys.sorted { table["fighters"][$0].i() < table["fighters"][$1].i() } + table["emotes"].a.map(\.s)
  static func insert(_ value: String, into text: String, replacing selection: NSRange?) -> (text: String, cursor: String.Index) {
    let range = selection.flatMap { Range($0, in: text) } ?? (text.endIndex..<text.endIndex)
    var result = String(text[..<range.lowerBound]) + value
    let offset = result.utf16.count
    result += text[range.upperBound...]
    return (result, String.Index(utf16Offset: offset, in: result))
  }
  static func expand(_ text: String) -> String {
    guard text.contains(":") else { return text }
    var result = "", i = text.startIndex
    while i < text.endIndex {
      let next = text.index(after: i)
      if text[i] == ":", let end = text[next...].prefix(49).firstIndex(of: ":"),
         let glyph = emoji(String(text[next..<end]).lowercased()) {
        result += glyph
        i = text.index(after: end)
      } else { result.append(text[i]); i = next }
    }
    return result
  }
  static var pictures: [String: NSImage] = [:]
  /// The picture for a code, at the text's size, or nil.
  static func picture(_ code: String, size: CGFloat) -> NSImage? {
    let key = code + "@\(size)"
    if let p = pictures[key] { return p }
    var source: NSImage? = nil
    if table["emotes"].a.contains(where: { $0.s == code }),
       let url = Bundle.main.resourceURL?.appendingPathComponent("ui/emotes/\(code).png") { source = NSImage(contentsOf: url) }
    else if !table["fighters"][code].isNull { source = Art.stock(table["fighters"][code].i(-1)) }
    guard let source else { return nil }
    let sized = NSImage(size: NSSize(width: size, height: size), flipped: false) { rect in
      source.draw(in: rect, from: .zero, operation: .sourceOver, fraction: 1); return true
    }
    pictures[key] = sized
    return sized
  }
  static func emoji(_ code: String) -> String? {
    guard !icons.contains(code) else { return nil }
    let glyph = table["emoji"][code].s
    return glyph.isEmpty ? nil : glyph
  }
}

/// A chat line as text: @names in the accent colour (bold when it is you), :codes: as their pictures or emoji.
@MainActor
func chatText(_ text: String, me: String, size: CGFloat = 16) -> Text {
  var out = Text("")
  var plain = ""
  func flush() { if !plain.isEmpty { out = out + Text(plain); plain = "" } }
  var i = text.startIndex
  while i < text.endIndex {
    let c = text[i]
    if c == ":", let end = text[text.index(after: i)...].firstIndex(of: ":") {
      let code = String(text[text.index(after: i)..<end]).lowercased()
      if !code.isEmpty, code.count <= 48, !code.contains(" ") {
        if let picture = ChatCodes.picture(code, size: size) {
          flush(); out = out + Text(Image(nsImage: picture)).baselineOffset(-3); i = text.index(after: end); continue
        }
        if let glyph = ChatCodes.emoji(code) { plain += glyph; i = text.index(after: end); continue }
      }
    }
    if c == "@", i == text.startIndex || text[text.index(before: i)] == " " {
      let end = text[i...].firstIndex(of: " ") ?? text.endIndex
      let word = String(text[i..<end])
      if word.count > 1 {
        flush()
        let mine = !me.isEmpty && word.dropFirst().lowercased().hasPrefix(me.lowercased())
        out = out + Text(word).foregroundColor(.accentColor).fontWeight(mine ? .bold : .semibold)
        i = end; continue
      }
    }
    plain.append(c); i = text.index(after: i)
  }
  flush()
  return out
}

struct ReplyQuote: View {
  @EnvironmentObject var store: Store
  let parent: J
  var body: some View {
    HStack(spacing: 4) {
      Image(systemName: "arrowshape.turn.up.left.fill").font(.caption2)
      if !parent["name"].s.isEmpty {
        ChatAvatar(line: parent, size: 16)
        Text(parent["name"].s).fontWeight(.semibold)
      }
      chatText(parent["body"].s, me: store.myName, size: 14).lineLimit(1)
    }
    .font(.caption).foregroundStyle(.secondary)
  }
}

struct ReactionChips: View {
  @EnvironmentObject var store: Store
  let id: String, reactions: [J]
  var body: some View {
    HStack(spacing: 4) {
      ForEach(reactions.indices, id: \.self) { k in
        let r = reactions[k]
        Button { Core.act("chat_react", ["id": id, "s": r["emoji"].s]) } label: {
          HStack(spacing: 3) { chatText(r["emoji"].s, me: store.myName); Text("\(r["users"].a.count)").font(.caption.monospacedDigit()) }
            .padding(.horizontal, 6).padding(.vertical, 2)
            .background(r["mine"].b ? Color.accentColor.opacity(0.3) : Color.secondary.opacity(0.15), in: Capsule())
            .overlay(Capsule().stroke(r["mine"].b ? Color.accentColor : .clear))
        }
        .buttonStyle(.plain).help(r["users"].a.map(\.s).joined(separator: ", "))
      }
      ReactMenu(id: id) { Image(systemName: "face.smiling").padding(.horizontal, 4) }
    }
  }
}

/// The same ordered picker feeds chat, DMs, party messages and reactions.
struct ChatPicker: View {
  let choose: (String) -> Void
  @State private var search = ""
  @State private var hot = ""
  private let columns = Array(repeating: GridItem(.fixed(32), spacing: 4), count: 8)
  var body: some View {
    let query = search.lowercased().trimmingCharacters(in: CharacterSet(charactersIn: ": "))
    let names = query.isEmpty ? ChatCodes.order : ChatCodes.names.filter { $0.contains(query) }
    VStack(alignment: .leading, spacing: 8) {
      HStack {
        TextField(L("Emoji"), text: $search).textFieldStyle(.roundedBorder)
        Text(hot.isEmpty ? "" : ":\(hot):").font(.caption).foregroundStyle(.secondary).lineLimit(1)
      }
      ScrollView {
        LazyVGrid(columns: columns, spacing: 4) {
          ForEach(names, id: \.self) { name in
            if let glyph = ChatCodes.emoji(name) { cell(name, glyph, Text(glyph).font(.system(size: 21))) }
          }
        }
      }.frame(height: 176)
      Divider()
      Text(L("Fighters")).font(.caption.bold()).foregroundStyle(.secondary)
      LazyVGrid(columns: columns, spacing: 4) {
        ForEach(ChatCodes.icons, id: \.self) { code in
          if let image = ChatCodes.picture(code, size: 24) { cell(code, ":\(code):", Image(nsImage: image)) }
        }
      }
    }.padding(12).frame(width: 322)
  }
  func cell<V: View>(_ name: String, _ value: String, _ view: V) -> some View {
    view.frame(width: 32, height: 32).contentShape(Rectangle())
      .background(hot == name ? Color.accentColor.opacity(0.2) : Color.clear, in: RoundedRectangle(cornerRadius: 6))
      .accessibilityHidden(true)
      .overlay {
        NativeButtonTarget(identifier: "picker." + name, label: ":\(name):") { choose(value) }
          .frame(width: 32, height: 32)
      }
      .help(":\(name):")
      .onHover { inside in if inside { hot = name } else if hot == name { hot = "" } }
  }
}

struct ReactMenu<Label: View>: View {
  let id: String
  @ViewBuilder let label: () -> Label
  @State private var open = false
  var body: some View {
    Button { open = true } label: { label() }
      .buttonStyle(.borderless).help(L("Add a reaction"))
      .popover(isPresented: $open) {
        ChatPicker { value in open = false; Core.act("chat_react", ["id": id, "s": value]) }
      }
  }
}

/// The hover bar (as Discord's): quick reactions, more, reply, edit and delete for your own.
struct LineActions: View {
  @EnvironmentObject var store: Store
  let line: J
  @Binding var reacting: Bool
  var body: some View {
    HStack(spacing: 2) {
      ForEach(quickReactions, id: \.self) { e in
        Button(e) { Core.act("chat_react", ["id": line["id"].s, "s": e]) }.buttonStyle(.borderless)
      }
      Button { reacting = true } label: { Image(systemName: "face.smiling") }.buttonStyle(.borderless).help(L("Add a reaction"))
      Divider().frame(height: 14)
      Button { store.chatReply = line } label: { Image(systemName: "arrowshape.turn.up.left") }.buttonStyle(.borderless).help(L("Reply"))
      if line["mine"].b {
        Button { store.chatEdit = line } label: { Image(systemName: "pencil") }.buttonStyle(.borderless).help(L("Edit"))
        if canDelete(line) { Button { Core.act("chat_delete", ["s": line["id"].s]) } label: { Image(systemName: "trash") }.buttonStyle(.borderless).help(L("Delete")) }
      }
    }
    .padding(.horizontal, 6).padding(.vertical, 3)
    .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 7)).overlay(RoundedRectangle(cornerRadius: 7).stroke(.separator))
  }
}
/// YouGame lets you take a line back within a minute.
func canDelete(_ line: J) -> Bool { line["mine"].b && Date().timeIntervalSince(chatDate(line["at"].d)) < 60 }

struct LineMenu: View {
  @EnvironmentObject var store: Store
  let line: J, player: J?
  @Binding var reacting: Bool
  var body: some View {
    Button(L("Reply")) { store.chatReply = line }
    Button(L("Add a reaction")) { reacting = true }
    Button(L("Copy text")) { NSPasteboard.general.clearContents(); NSPasteboard.general.setString(line["body"].s, forType: .string) }
    if line["mine"].b {
      Button(L("Edit")) { store.chatEdit = line }
      if canDelete(line) { Button(L("Delete"), role: .destructive) { Core.act("chat_delete", ["s": line["id"].s]) } }
    } else {
      Button(String(format: L("Mention %@"), line["name"].s)) { store.chatInsert = "@" + line["name"].s + " " }
      if let player { Divider(); PlayerMenu(p: player) }
      else if !line["sender"].s.isEmpty {
        Button(L("Message")) { Core.act("dm_open", ["player": ["name": line["name"].s, "code": line["sender"].s, "main": store.chatMain(line)]]); store.railChannel = line["sender"].s }
        Button(L("View profile")) { Core.open("https://yougame.co/u/" + line["sender"].s) }
      }
    }
  }
}

// ---------------------------------------------------------------- the party's chat
struct PartyFeed: View {
  @EnvironmentObject var store: Store
  var body: some View {
    let lines = store.lobby["party"]["chat"].a
    if lines.isEmpty { Text(L("Say hi to your party.")).foregroundStyle(.secondary).frame(maxWidth: .infinity, maxHeight: .infinity) }
    else {
      Feed(count: lines.count) {
        ForEach(lines.indices, id: \.self) { k in
          let m = lines[k]
          HStack(alignment: .firstTextBaseline, spacing: 6) {
            Avatar(main: store.chatMain(m), name: m["name"].s, size: 20)
            Text(m["name"].s).fontWeight(.semibold).foregroundStyle(m["mine"].b ? Color.accentColor : nameColor(m["name"].s))
            BodyText(text: m["body"].s, edited: false)
            Spacer(minLength: 0)
            if store.chatTimes { Text(chatStamp(m["at"].d)).font(.caption2).foregroundStyle(.tertiary) }
          }
          .padding(.horizontal, 10).padding(.vertical, 2)
        }
      }
    }
  }
}

// ---------------------------------------------------------------- direct messages
struct DmFeed: View {
  @EnvironmentObject var store: Store
  let chat: J
  var body: some View {
    let msgs = chat["messages"].a
    if msgs.isEmpty {
      VStack(spacing: 8) {
        Avatar(main: store.chatMain(chat), name: chat["name"].s, size: 44)
        Text(chat["loading"].b ? L("Loading...") : chat["note"].s.isEmpty ? String(format: L("Say hi to %@."), chat["name"].s) : socialStatus(chat["note"].s, fallback: "Check your friendship on YouGame before messaging."))
          .foregroundStyle(.secondary).multilineTextAlignment(.center)
      }
      .padding().frame(maxWidth: .infinity, maxHeight: .infinity)
    } else {
      Feed(count: msgs.count) {
        ForEach(msgs.indices, id: \.self) { k in Bubble(m: msgs[k], from: chat["name"].s) }
        if !chat["note"].s.isEmpty { Text(socialStatus(chat["note"].s, fallback: "Check your friendship on YouGame before messaging.")).font(.caption).foregroundStyle(.orange).padding(8) }
      }
    }
  }
}

/// A message bubble: theirs grey on the left, yours in the accent colour on the right; an invite is a Join card.
struct Bubble: View {
  @EnvironmentObject var store: Store
  let m: J, from: String
  var body: some View {
    HStack {
      if m["mine"].b { Spacer(minLength: 40) }
      VStack(alignment: m["mine"].b ? .trailing : .leading, spacing: 2) {
        if !m["invite"].s.isEmpty {
          VStack(alignment: .leading, spacing: 6) {
            Label(m["mine"].b ? L("You invited them to your party") : String(format: L("%@ invited you to their party"), from), systemImage: "person.2.wave.2")
              .fontWeight(.semibold)
            if !m["mine"].b { Button(L("Join")) { Core.act("party_code", ["s": m["invite"].s, "from": from]) }.buttonStyle(.borderedProminent).controlSize(.small) }
          }
          .padding(10).background(.purple.opacity(0.18), in: RoundedRectangle(cornerRadius: 12))
        } else {
          chatText(m["text"].s, me: store.myName).textSelection(.enabled).padding(.horizontal, 11).padding(.vertical, 6)
            .background(m["mine"].b ? Color.accentColor.opacity(0.85) : Color.secondary.opacity(0.22), in: RoundedRectangle(cornerRadius: 14))
            .foregroundStyle(m["mine"].b ? Color.white : Color.primary)
            .contextMenu { Button(L("Copy text")) { NSPasteboard.general.clearContents(); NSPasteboard.general.setString(m["text"].s, forType: .string) } }
        }
        if store.chatTimes, let at = dmTime(m["at"]) { Text(chatStamp(at)).font(.caption2).foregroundStyle(.tertiary) }
      }
      if !m["mine"].b { Spacer(minLength: 40) }
    }
    .padding(.horizontal, 10).padding(.vertical, 2)
  }
}

// ---------------------------------------------------------------- the typing box
/// A draft belongs to its conversation, even when moving to a different
/// tab, window or native style. Keep private text in memory only.
@MainActor
final class ChatDrafts: ObservableObject {
  @Published private var values: [String: String] = [:]
  subscript(_ channel: String) -> String {
    get { values[channel] ?? "" }
    set { values[channel] = newValue.isEmpty ? nil : newValue }
  }
  func clear() { values.removeAll() }
}

struct Composer: View {
  @EnvironmentObject var store: Store
  @ObservedObject private var drafts = Store.shared.drafts
  let channel: String
  let cycle: () -> Void
  private var text: String {
    get { drafts[channel] }
    nonmutating set { drafts[channel] = newValue }
  }
  @State private var picking = false
  // SwiftUI can reuse a TextSelection from the old draft after Return clears
  // the field. Snapshot the native UTF-16 range only while opening the picker.
  private final class Field { weak var editor: NSTextView? }
  @State private var field = Field()
  @State private var insertion: NSRange?
  @State private var originalDraft = ""
  @State private var pick = 0
  @FocusState private var focused: Bool
  var body: some View {
    let signedIn = store.chatSignedIn || channel != kAll
    let byteCount = ChatCodes.expand(text).utf8.count
    let suggestions = mentionSuggestions()
    VStack(alignment: .leading, spacing: 4) {
      if channel == kAll, let r = store.chatReply { banner(L("Replying to") + " " + r["name"].s, r["body"].s) { store.chatReply = nil } }
      if channel == kAll, let e = store.chatEdit { banner(L("Editing your message"), e["body"].s) { store.chatEdit = nil; text = "" } }
      if !suggestions.isEmpty {
        VStack(alignment: .leading, spacing: 0) {
          ForEach(suggestions.indices, id: \.self) { k in
            Button { complete(suggestions[k]) } label: {
              Text("@" + suggestions[k]).frame(maxWidth: .infinity, alignment: .leading).padding(.horizontal, 8).padding(.vertical, 3)
                .background(k == pick ? Color.accentColor.opacity(0.3) : .clear)
            }.buttonStyle(.plain)
          }
        }
        .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 8))
      }
      HStack(spacing: 6) {
        TextField(placeholder, text: Binding(get: { text }, set: { text = $0 }))
          .accessibilityIdentifier("chat.message")
          .textFieldStyle(.plain)
          .padding(.horizontal, 10).padding(.vertical, 6)
          .background(.quaternary.opacity(0.6), in: RoundedRectangle(cornerRadius: 14))
          .focused($focused).disabled(!signedIn)
          .onReceive(NotificationCenter.default.publisher(for: NSTextView.didChangeSelectionNotification)) { event in
            if focused, let editor = event.object as? NSTextView, editor.isFieldEditor,
               editor.window?.firstResponder === editor { field.editor = editor }
          }
          .onSubmit(send)
          .onKeyPress(.tab) { if !suggestions.isEmpty { complete(suggestions[min(pick, suggestions.count - 1)]) } else { cycle() }; return .handled }
          .onKeyPress(.upArrow) {
            if !suggestions.isEmpty { pick = max(0, pick - 1); return .handled }
            if text.isEmpty && channel == kAll, let last = store.lobby["chat"]["lines"].a.last(where: { $0["mine"].b }) { store.chatEdit = last; return .handled }
            return .ignored
          }
          .onKeyPress(.downArrow) { if !suggestions.isEmpty { pick = min(suggestions.count - 1, pick + 1); return .handled }; return .ignored }
          .onKeyPress(.escape) { if channel == kAll && (store.chatReply != nil || store.chatEdit != nil) { store.chatReply = nil; store.chatEdit = nil; text = ""; return .handled }; return .ignored }
        Button {
          originalDraft = text
          insertion = nil
          if let editor = field.editor, editor.string == text {
            insertion = editor.selectedRange()
          }
          picking = true
        } label: { Image(systemName: "face.smiling") }
          .buttonStyle(.borderless).help(L("Emoji")).disabled(!signedIn)
          .popover(isPresented: $picking) {
            ChatPicker { value in
              let edit = ChatCodes.insert(value, into: text, replacing: originalDraft == text ? insertion : nil)
              text = edit.text
              let caret = edit.cursor.utf16Offset(in: edit.text)
              picking = false
              focused = true
              DispatchQueue.main.async {
                guard let editor = field.editor, editor.string == edit.text,
                      editor.window?.firstResponder === editor else { return }
                editor.setSelectedRange(NSRange(location: caret, length: 0))
              }
            }
          }
        Button(action: send) { Image(systemName: "paperplane.fill") }.buttonStyle(.borderless).accessibilityLabel(L("Send")).disabled(!signedIn || byteCount > 2000 || text.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
          .keyboardShortcut(.return, modifiers: [.command])
      }
      if byteCount > 2000 { Text("\(byteCount) / 2000").font(.caption).foregroundStyle(.orange) }
      if !store.lobby["chat"]["note"].s.isEmpty && channel == kAll { Text(socialStatus(store.lobby["chat"]["note"].s, fallback: "Check your YouGame account’s chat permissions.")).font(.caption).foregroundStyle(.orange) }
    }
    .padding(store.embedded ? 5 : 8)
    .onChange(of: store.chatEdit?["id"].s) { if channel == kAll, let e = store.chatEdit { text = e["body"].s; focused = true } }
    .onChange(of: store.chatReply?["id"].s) { if channel == kAll && store.chatReply != nil { focused = true } }
    .onChange(of: store.chatInsert) { if channel == kAll && !store.chatInsert.isEmpty { text += store.chatInsert; store.chatInsert = ""; focused = true } }
    .onChange(of: text) { pick = 0 }
    .onChange(of: channel) { picking = false; field.editor = nil; originalDraft = "" }
  }
  var placeholder: String {
    if channel == kAll && store.embedded { return L("Chat") }
    if channel == kAll { return store.chatSignedIn ? L("Message everyone (Tab: next chat)") : L("Sign in to YouGame to chat with everyone.") }
    if channel == kParty { return L("Message your party") }
    return String(format: L("Message %@"), store.lobby["dms"].a.first { $0["user"].s == channel }?["name"].s ?? "")
  }
  func banner(_ title: String, _ body: String, cancel: @escaping () -> Void) -> some View {
    HStack(spacing: 6) {
      Text(title).fontWeight(.semibold); Text(body).lineLimit(1).foregroundStyle(.secondary)
      Spacer(); Button(action: cancel) { Image(systemName: "xmark.circle.fill") }.buttonStyle(.borderless).help(L("Cancel (Esc)"))
    }
    .font(.caption).padding(.horizontal, 8)
  }
  /// The word being typed, when it starts with @: the players online, then everyone who wrote, never you.
  func mentionSuggestions() -> [String] {
    guard let word = text.split(separator: " ", omittingEmptySubsequences: false).last, word.hasPrefix("@") else { return [] }
    let typed = word.dropFirst().lowercased()
    var names: [String] = store.lobby["players"].a.filter { !$0["you"].b }.map { $0["name"].s }
    names += store.lobby["chat"]["lines"].a.filter { !$0["mine"].b }.map { $0["name"].s }
    var seen = Set<String>()
    return names.filter { !$0.isEmpty && seen.insert($0.lowercased()).inserted && (typed.isEmpty || $0.lowercased().hasPrefix(typed)) && $0 != store.myName }
      .prefix(6).map { $0 }
  }
  func complete(_ name: String) {
    var words = text.split(separator: " ", omittingEmptySubsequences: false).map(String.init)
    if !words.isEmpty { words.removeLast() }
    text = (words + ["@" + name]).joined(separator: " ") + " "
  }
  func send() {
    let t = ChatCodes.expand(text.trimmingCharacters(in: .whitespacesAndNewlines))
    guard !t.isEmpty, t.utf8.count <= 2000, channel != kAll || store.chatSignedIn else { return }
    if channel == kAll {
      if let e = store.chatEdit { Core.act("chat_edit", ["id": e["id"].s, "s": t]); store.chatEdit = nil }
      else { Core.act("chat_send", ["s": t, "reply_to": store.chatReply?["id"].s ?? ""]); store.chatReply = nil }
    } else if channel == kParty {
      let error = Core.act("party_chat", ["s": t])["say"].s
      if !error.isEmpty { store.say(error); return }
    } else { Core.act("dm_send", ["user": channel, "s": t]) }
    text = ""
  }
}

// ---------------------------------------------------------------- docked chat windows (Messenger style)
/// Windows' default: a window per conversation along the bottom of the page, newest on the right, each over its tab.
/// A window's header drags it anywhere on the page (double-click puts it back); it folds to its tab, closes, or opens
/// as a window of its own.
struct DockedChats: View {
  @EnvironmentObject var store: Store
  @Environment(\.openWindow) private var openWindow
  var body: some View {
    let chats = store.lobby["dms"].a
    HStack(alignment: .bottom, spacing: 10) {
      ForEach(chats.indices, id: \.self) { k in
        let c = chats[k]
        if c["expanded"].b { DockedWindow(chat: c) } else { DockTab(chat: c) }
      }
    }
    .padding(.trailing, 16)
  }
}

struct DockTab: View {
  @EnvironmentObject var store: Store
  @ObservedObject private var settings = SettingsStore.shared
  let chat: J
  var body: some View {
    let unread = settings.unreadBadge(chat)
    HStack(spacing: 6) {
      Button { Core.act("dm_toggle", ["s": chat["user"].s]) } label: {
        HStack(spacing: 6) {
          Avatar(main: store.chatMain(chat), name: chat["name"].s, size: 20)
          Text(chat["name"].s).fontWeight(.medium).lineLimit(1)
          if unread > 0 { Text("\(unread)").font(.caption2.bold()).padding(.horizontal, 5).background(.red, in: Capsule()).foregroundStyle(.white) }
        }
      }.buttonStyle(.plain)
      Button { Core.act("dm_close", ["s": chat["user"].s]) } label: { Image(systemName: "xmark").font(.caption) }.buttonStyle(.borderless)
    }
    .padding(.horizontal, 10).padding(.vertical, 7)
    .background(.regularMaterial, in: UnevenRoundedRectangle(topLeadingRadius: 10, topTrailingRadius: 10))
    .shadow(radius: 4, y: 1)
  }
}

struct DockedWindow: View {
  @EnvironmentObject var store: Store
  @Environment(\.openWindow) private var openWindow
  let chat: J
  @GestureState private var drag = CGSize.zero
  var body: some View {
    let user = chat["user"].s
    let at = store.dmOffsets[user] ?? .zero
    VStack(spacing: 0) {
      HStack(spacing: 8) {
        Avatar(main: store.chatMain(chat), name: chat["name"].s, size: 26)
        VStack(alignment: .leading, spacing: 0) {
          Text(chat["name"].s).fontWeight(.semibold).lineLimit(1)
          if !chat["code"].s.isEmpty { Text(chat["code"].s).font(.caption2).foregroundStyle(.secondary).lineLimit(1) }
        }
        Spacer()
        if !store.embedded {
          Button { openWindow(id: "chat", value: user); Core.act("dm_toggle", ["s": user]) } label: { Image(systemName: "macwindow.badge.plus") }.help(L("Open in its own window"))
        }
        Button { Core.act("dm_toggle", ["s": user]) } label: { Image(systemName: "minus") }.help(L("Fold to its tab"))
        Button { store.dmOffsets[user] = nil; Core.act("dm_close", ["s": user]) } label: { Image(systemName: "xmark") }.help(L("Close"))
      }
      .buttonStyle(.borderless)
      .padding(.horizontal, 10).padding(.vertical, 7)
      .background(Color.accentColor.opacity(0.25))
      .contentShape(Rectangle())
      .gesture(store.embedded ? nil : DragGesture(minimumDistance: 3).updating($drag) { v, s, _ in s = v.translation }
        .onEnded { v in store.dmOffsets[user] = CGSize(width: at.width + v.translation.width, height: at.height + v.translation.height) })
      // Inside the Windows style the Qt window moves the whole window (Embed.swift), in window coordinates.
      .gesture(store.embedded ? DragGesture(minimumDistance: 3, coordinateSpace: .global)
        .onChanged { v in EmbedHooks.dragged(user, v.translation, ended: false) }
        .onEnded { v in EmbedHooks.dragged(user, v.translation, ended: true) } : nil)
      .onTapGesture(count: 2) { if store.embedded { EmbedHooks.dock(user) } else { withAnimation { store.dmOffsets[user] = nil } } }
      .help(L("Drag to move; double-click to dock"))
      DmFeed(chat: chat)
      Divider()
      Composer(channel: user, cycle: {})
    }
    .frame(width: 300, height: 380)
    .background(store.embedded ? AnyShapeStyle(EmbedHooks.raised) : AnyShapeStyle(.background), in: UnevenRoundedRectangle(topLeadingRadius: 12, topTrailingRadius: 12))
    .clipShape(UnevenRoundedRectangle(topLeadingRadius: 12, topTrailingRadius: 12))
    .overlay(UnevenRoundedRectangle(topLeadingRadius: 12, topTrailingRadius: 12).stroke(.separator))
    .shadow(color: .black.opacity(0.35), radius: 12, y: 2)
    .offset(x: at.width + drag.width, y: at.height + drag.height)
    .zIndex(drag == .zero ? 0 : 1)
  }
}

// ---------------------------------------------------------------- a conversation in a window of its own
struct ChatWindowView: View {
  @EnvironmentObject var store: Store
  @State var channel: String
  var body: some View {
    ChatPanel(channel: $channel)
      .frame(minWidth: 320, minHeight: 360)
      .onAppear { store.chatWindows += 1; store.refresh() }
      .onDisappear { store.chatWindows -= 1 }
      .navigationTitle(title)
  }
  var title: String {
    if channel == kAll { return L("Chat") }
    if channel == kParty { return L("Party chat") }
    return store.lobby["dms"].a.first { $0["user"].s == channel }?["name"].s ?? L("Chat")
  }
}
