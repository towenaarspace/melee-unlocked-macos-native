// Play and Spectate in the Mac style: the queues and your rank, public rooms, the players online with their menus,
// the Beta lobby's party, public chat and messages, Create room, and your mains. Same data and actions as the
// Windows style (launcher_yglobby through the core).
// SPDX-License-Identifier: GPL-2.0-or-later
import AppKit
import Charts
import SwiftUI

let tierColors: [Color] = [Color(red: 0.85, green: 0.56, blue: 0.39), Color(red: 0.79, green: 0.82, blue: 0.86), Color(red: 0.94, green: 0.76, blue: 0.29),
                           Color(red: 0.37, green: 0.85, blue: 0.78), Color(red: 0.47, green: 0.73, blue: 0.95), Color(red: 1.0, green: 0.78, blue: 0.34)]

struct Avatar: View {
  let main: Int, name: String, size: CGFloat
  var body: some View {
    if let img = Art.stock(main) {
      Image(nsImage: img).resizable().interpolation(.high).frame(width: size, height: size)
    } else if let first = name.first(where: { $0.isLetter || $0.isNumber }) {
      let hues: [Color] = [.red, .orange, .yellow, .green, .teal, .blue, .purple, .pink]
      let h = name.lowercased().unicodeScalars.reduce(UInt32(2166136261)) { ($0 ^ $1.value) &* 16777619 }
      Circle().fill(hues[Int(h % 8)].gradient).frame(width: size, height: size)
        .overlay(Text(String(first).uppercased()).font(.system(size: size * 0.5, weight: .bold)).foregroundStyle(.white))
    } else {
      Image(systemName: "person.crop.circle.fill").resizable().foregroundStyle(.secondary).frame(width: size, height: size)
    }
  }
}
struct TierBadge: View {
  let tier: Int, size: CGFloat
  var body: some View {
    if tier >= 0 && tier < 6 {
      Image(systemName: tier >= 4 ? "diamond.fill" : "shield.fill").resizable().scaledToFit()
        .foregroundStyle(tierColors[tier].gradient).frame(width: size, height: size).help(L(Art.tierNames[tier]))
    } else {
      Image(systemName: "questionmark.circle").resizable().scaledToFit().foregroundStyle(.secondary).frame(width: size, height: size).help(L("No rank yet"))
    }
  }
}

func liveNames(_ m: J) -> String {
  let a = m["a"].a.map { $0["name"].s }, b = m["b"].a.map { $0["name"].s }
  return (a + (b.isEmpty ? [] : ["vs"]) + b).joined(separator: " ")
}
func modeName(_ r: J) -> String {
  if r["native_mode"].s == "squad" { return "Squad Strike" }
  if r["native_mode"].s == "triples" || r["size"].i() == 6 { return r["mode"].i() == 1 ? "3v3" : "FFA" }
  return r["mode"].i() == 1 ? L("Teams") : r["mode"].i() == 2 ? "FFA" : "1v1"
}

// ---------------------------------------------------------------- Play
/// Confirm room privacy and rules before launching.
struct CreateRoomButton: View {
  @State private var creating = false
  var body: some View {
    Button(L("Create room")) { creating = true }
      .sheet(isPresented: $creating) { CreateRoomSheet() }
  }
}

struct CopyRoomButton: View {
  @EnvironmentObject var store: Store
  static func copy(_ code: String, write: (String) -> Bool) -> String {
    if code.isEmpty { return "Your room has no code yet." }
    return write(code) ? "Room code copied." : "Could not copy room code."
  }
  var body: some View {
    if store.lobby["party"]["active"].b {
      Button {
        let result = Self.copy(Core.get("room_share_code")["code"].s) { text in
          NSPasteboard.general.clearContents()
          return NSPasteboard.general.setString(text, forType: .string)
        }
        store.say(result)
      } label: { Label(L("Copy code"), systemImage: "doc.on.doc").labelStyle(.iconOnly) }
        .help(L("Copy code"))
    }
  }
}

/// Rooms, party and chat share the same Play page for every profile.
struct PlayPage: View {
  @EnvironmentObject var store: Store
  @State private var joinText = ""
  var body: some View {
    let l = store.lobby
    VStack(spacing: 0) {
      InviteBanner()
      HSplitView {
        VStack(alignment: .leading, spacing: 10) {
          HStack(alignment: .top, spacing: 14) {
            QueuesBox()
            RankBox()
          }
          // The chat under the rooms, or docked bottom right under the players (Look > Dock the chat bottom right).
          VSplitView {
            GroupBox {
              VStack(alignment: .leading, spacing: 8) {
                // Two rows, so every word fits: the title and counts, then the box and buttons.
                HStack {
                  Text(L("Public rooms")).font(.title3.weight(.semibold)).fixedSize()
                  if l["known"].b { Text(onlineCount(l["online"].i())).foregroundStyle(.secondary).lineLimit(1).minimumScaleFactor(0.8) }
                  if l["preview"].b { Text(L("Preview")).font(.caption).padding(.horizontal, 6).background(.orange.opacity(0.25), in: Capsule()).fixedSize() }
                  Spacer(minLength: 0)
                }
                HStack {
                  TextField(L("Room name, code or invite link"), text: $joinText).textFieldStyle(.roundedBorder).frame(minWidth: 215, maxWidth: .infinity)
                    .onSubmit { join() }
                  Button(L("Join")) { join() }.disabled(joinText.isEmpty)
                  CopyRoomButton()
                  if l["party"]["active"].b && l["party"]["hosting"].b {
                    Button(L("Create room")) { Core.act("party_start") }.disabled(!l["party"]["can_start"].b)
                      .help(L("Everyone's game in your party opens into one room"))
                  } else {
                    CreateRoomButton().fixedSize()
                  }
                }
                RoomsTable()
              }
              .padding(4)
            }
            .frame(minHeight: 145, idealHeight: 260, maxHeight: .infinity)
            if store.dmStyle != 1 {
              GroupBox {
                ChatPanel(channel: $store.railChannel)
              }
              .accessibilityLabel(L("Chat"))
              .frame(minHeight: 146, idealHeight: 300, maxHeight: .infinity)
              .padding(.top, 6)
            }
          }
          .frame(maxHeight: .infinity)
        }
        .padding(16)
        .frame(minWidth: 540, maxWidth: .infinity)
        PlayersPane().frame(minWidth: 230, maxWidth: 380)
      }
    }
    .navigationTitle(L("Play"))
    .toolbar { ToolbarItem(placement: .navigation) { PartyButton() } }
  }
  func join() { Core.act("join_text", ["s": joinText]); joinText = "" }
}

/// Your party in the toolbar (Windows: the party card on top of the rail): who is in, invites, Leave.
struct PartyButton: View {
  @EnvironmentObject var store: Store
  @State private var open = false
  var body: some View {
    let party = store.lobby["party"]
    let count = max(1, party["members"].a.count)
    Button { open.toggle() } label: {
      Label(String(format: L("Party %d/%d"), count, party["capacity"].i(6)), systemImage: party["active"].b ? "person.3.fill" : "person.3")
    }
    .labelStyle(.titleAndIcon)
    .help(L("Your party"))
    .popover(isPresented: $open, arrowEdge: .bottom) { PartyBox().padding(12).frame(width: 320) }
  }
}

struct QueuesBox: View {
  @EnvironmentObject var store: Store
  var body: some View {
    let l = store.lobby, busy = store.app["playing"].b
    GroupBox(L("Queues")) {
      Grid(alignment: .leading, horizontalSpacing: 12, verticalSpacing: 8) {
        ForEach(0..<3, id: \.self) { q in
          GridRow {
            Button { Core.act("queue", ["n": q]) } label: {
              Text(L(["Play unranked", "Play ranked", "Play 2v2"][q]))
                .lineLimit(1).minimumScaleFactor(0.72).allowsTightening(true).frame(width: 124)
            }
            .buttonStyle(.borderedProminent).controlSize(.large).disabled(busy)
            if l["known"].b {
              HStack(spacing: 5) {
                Image(systemName: q == 2 ? "person.2" : "person.3").accessibilityHidden(true)
                Text(L("{} in queue", replacing: l["waiting"][q].i()))
                  .font(.callout).lineLimit(2).minimumScaleFactor(0.8).fixedSize(horizontal: false, vertical: true)
                  .frame(width: 94, alignment: .leading)
              }.foregroundStyle(.secondary)
            }
          }
        }
      }
      .padding(6)
    }
  }
}

struct RankBox: View {
  @EnvironmentObject var store: Store
  var body: some View {
    let l = store.lobby, t = store.sidebarAccount.hasProfile ? l["me_tier"].i(-1) : -1
    GroupBox(L("Your rank")) {
      HStack(spacing: 14) {
        TierBadge(tier: t, size: 54)
        VStack(alignment: .leading, spacing: 3) {
          if !store.sidebarAccount.signedIn {
            Text(L("Not signed in")).font(.headline)
            Text(L("Sign in on YouGame to see your rank")).font(.caption).foregroundStyle(.secondary)
          } else if !store.sidebarAccount.hasProfile {
            Text(L("Waiting for YouGame...")).foregroundStyle(.secondary)
          } else if Art.tierNames.indices.contains(t) && tierColors.indices.contains(t) {
            Text(l["me_label"].s.isEmpty ? L(Art.tierNames[t]) : l["me_label"].s).font(.headline).foregroundStyle(tierColors[t])
            Text("\(l["me"]["rating"].i())").font(.system(size: 28, weight: .semibold, design: .rounded))
            if l["me_wins"].i(-1) >= 0 {
              Text(rankedRecord(l["me_matches"].i(), l["me_wins"].i(), l["me_losses"].i()))
                .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            }
            let h = l["me_history"].ints
            if h.count >= 2 {
              Chart(Array(h.enumerated()), id: \.offset) { p in LineMark(x: .value("n", p.offset), y: .value("rating", p.element)).foregroundStyle(tierColors[t]) }
                .chartXAxis(.hidden).chartYAxis(.hidden).chartYScale(domain: (h.min() ?? 0)...(h.max() ?? 1)).frame(minWidth: 60, maxWidth: 150).frame(height: 26)
            }
          } else {
            Text(L("Unranked")).font(.headline)
            Text(l["me_label"].s.isEmpty ? L("Play ranked to place") : l["me_label"].s).font(.caption).foregroundStyle(.secondary)
          }
        }
        Spacer(minLength: 0)
      }
      .padding(6).frame(maxWidth: .infinity, alignment: .leading)
    }
  }
}

/// The public rooms as cards (Windows RS7): who is in and the open seats, the room, its settings, and Join or Watch.
struct RoomsList: View {
  @EnvironmentObject var store: Store
  var body: some View {
    let rooms = store.lobby["rooms"].a
    if !store.lobby["known"].b || rooms.isEmpty {
      ContentUnavailableView(store.lobby["known"].b ? L("No public rooms right now. Create one!") : store.lobby["rooms_line"].s, systemImage: "rectangle.3.group")
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    } else {
      List(RoomRow.list(rooms)) { row in RoomCard(r: row.r) }
        .listStyle(.inset).alternatingRowBackgrounds()
    }
  }
}
struct RoomsTable: View {
  @EnvironmentObject var store: Store
  var body: some View {
    // The table's six columns and macOS cell margins need more space than
    // the narrow lobby offers. Cards keep Join and Watch visible there.
    GeometryReader { bounds in
      if bounds.size.width < 610 { RoomsList() } else { table }
    }
  }
  @ViewBuilder var table: some View {
    let rooms = store.lobby["rooms"].a
    if !store.lobby["known"].b || rooms.isEmpty {
      ContentUnavailableView(store.lobby["known"].b ? L("No public rooms right now. Create one!") : store.lobby["rooms_line"].s, systemImage: "rectangle.3.group")
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    } else {
      Table(RoomRow.list(rooms)) {
        // Every word shows: a cell too narrow wraps onto a second line instead of ending in "...".
        TableColumn(L("Room")) { (row: RoomRow) in RoomName(r: row.r, wraps: true) }.width(min: 100, ideal: 140)
        TableColumn(L("Host")) { (row: RoomRow) in Text(row.r["host"].s.isEmpty ? row.r["code"].s : row.r["host"].s).foregroundStyle(.secondary).wrapsInCell() }
          .width(min: 54, ideal: 66)
        TableColumn(L("Mode")) { (row: RoomRow) in RoomMode(r: row.r).wrapsInCell() }.width(min: 60, ideal: 84)
        TableColumn(L("Rules")) { (row: RoomRow) in Text(row.r["rules"].s).foregroundStyle(.secondary).wrapsInCell() }.width(min: 60, ideal: 74)
        TableColumn(L("Players")) { (row: RoomRow) in Text("\(row.r["players"].i())/\(row.r["size"].i())").monospacedDigit().fixedSize() }.width(min: 48, ideal: 52)
        TableColumn("") { (row: RoomRow) in RoomButton(r: row.r).fixedSize() }.width(min: 84, ideal: 86)
      }
    }
  }
}
struct RoomCard: View {
  let r: J
  var body: some View {
    HStack(spacing: 10) {
      VStack(alignment: .leading, spacing: 3) {
        RoomName(r: r, wraps: true)
        (Text(r["host"].s.isEmpty ? r["code"].s : r["host"].s).foregroundColor(.secondary) + Text("  ") + Text(modeName(r))
          + (r["build"].i() > 0 ? Text(" " + r["build_name"].s).foregroundColor(.orange) : Text(""))
          + (r["rules"].s.isEmpty ? Text("") : Text("  " + r["rules"].s).foregroundColor(.secondary)))
          .font(.caption).fixedSize(horizontal: false, vertical: true)
      }
      Spacer(minLength: 6)
      Seats(r: r).font(.caption).fixedSize()
      RoomButton(r: r).fixedSize()
    }
    .padding(.vertical, 3)
  }
}
struct RoomRow: Identifiable {
  let r: J
  var id: String { r["code"].s }
  static func list(_ rooms: [J]) -> [RoomRow] {
    let rows = rooms.map { RoomRow(r: $0) }
    let counts = Dictionary(grouping: rows, by: \.id)
    return rows.filter { !$0.id.isEmpty && counts[$0.id]?.count == 1 }
  }
}
extension View {
  /// Text in a table cell that wraps to more lines rather than being cut off.
  func wrapsInCell() -> some View { lineLimit(nil).fixedSize(horizontal: false, vertical: true) }
}
struct RoomName: View {
  let r: J
  var wraps = false
  var body: some View {
    HStack(spacing: 6) {
      HStack(spacing: -4) { ForEach(Array(r["members"].ints.prefix(4).enumerated()), id: \.offset) { m in Avatar(main: m.element, name: r["host"].s, size: 20) } }
      if r["members"].ints.isEmpty { Avatar(main: -1, name: r["host"].s.isEmpty ? r["name"].s : r["host"].s, size: 20) }
      if wraps { Text(r["name"].s).fontWeight(.medium).wrapsInCell() }
      else { Text(r["name"].s).fontWeight(.medium).lineLimit(1).truncationMode(.tail).help(r["name"].s) }
      if r["locked"].b { Image(systemName: "lock.fill").foregroundStyle(.secondary).help(L("Needs a password")) }
    }
  }
}
struct RoomMode: View {
  let r: J
  var body: some View {
    // One text, so a narrow column wraps it instead of cutting the game build's name.
    Text(modeName(r)) + (r["build"].i() > 0 ? Text(" " + r["build_name"].s).foregroundColor(.orange) : Text(""))
  }
}
struct RoomButton: View {
  let r: J
  func select() {
    Core.act("room_join", ["s": r["code"].s, "mode": r["native_mode"].s, "b": r["in_game"].b])
  }
  var body: some View {
    if !r["supported"].isNull && !r["supported"].b { Text(L("Unsupported")).foregroundStyle(.secondary) }
    else if r["in_game"].b { Button(action: select) { Label(L("Watch"), systemImage: "eye") } }
    else if r["players"].i() >= r["size"].i() { Text(L("Full")).foregroundStyle(.secondary) }
    else { Button(L("Join"), action: select) }
  }
}

// ---------------------------------------------------------------- players online, with the Windows player menu
struct PlayerSections {
  struct Row: Identifiable {
    let id: String
    let player: J
  }
  var friends = [Row](), others = [Row](), requests = [Row]()
  var friendCount = 0, incoming = 0
  var isEmpty: Bool { friends.isEmpty && others.isEmpty && requests.isEmpty }

  init(_ lobby: J, friendsOnly: Bool, search: String) {
    // A List shares identities across all of its sections. Two local
    // indices of 0 could show the first friend in place of the current user.
    var seen = Set<String>()
    let query = search.trimmingCharacters(in: .whitespacesAndNewlines)
    for (index, player) in lobby["players"].a.enumerated() {
      let code = player["code"].s
      let id = code.isEmpty ? "slot:\(index)" : "user:" + code.lowercased()
      guard seen.insert(id).inserted else { continue }
      let friend = player["friend"].b || player["link"].i() == 1
      if friend { friendCount += 1 }
      if player["link"].i() == 3 { incoming += 1 }
      guard query.isEmpty || player["name"].s.localizedCaseInsensitiveContains(query)
        || code.localizedCaseInsensitiveContains(query) else { continue }
      let row = Row(id: id, player: player)
      if [2, 3].contains(player["link"].i()) { requests.append(row) }
      else if friend { friends.append(row) }
      else if !friendsOnly { others.append(row) }
    }
  }
}

struct PlayersPane: View {
  @EnvironmentObject var store: Store
  @State private var tab = 0
  @State private var search = ""
  var body: some View {
    let l = store.lobby, players = l["players"].a
    let shown = PlayerSections(l, friendsOnly: tab == 1, search: search)
    // Tabs bottom right (Look > Chats, Windows "Chat tabs in the rail"): the chats under the players; the line between drags.
    VSplitView {
      playerList(l, players, shown).frame(minHeight: 220)
      if store.dmStyle == 1 {
        GroupBox { ChatPanel(channel: $store.railChannel, compact: true) }.padding(6).frame(minHeight: 200, idealHeight: 340)
      }
    }
    .background(.background)
  }
  @ViewBuilder func playerList(_ l: J, _ players: [J], _ shown: PlayerSections) -> some View {
    VStack(spacing: 0) {
      HStack {
        Picker("", selection: $tab) {
          Text(L("Online") + (l["known"].b ? " \(l["online"].i())" : "")).tag(0)
          Text(L("Friends") + " \(shown.friendCount)" + (shown.incoming > 0 ? " +\(shown.incoming)" : "")).tag(1)
        }.pickerStyle(.segmented).controlSize(.small).labelsHidden()
        Toggle("Elo", isOn: Binding(get: { store.app["elo"].b }, set: { Core.act("elo", ["b": $0]) })).toggleStyle(.switch).controlSize(.mini)
          .fixedSize().help(L("Show rating"))
      }
      .padding(.horizontal, 10).padding(.top, 8)
      TextField(L("Search players"), text: $search).textFieldStyle(.roundedBorder).padding(10)
      if !l["known"].b || players.isEmpty {
        ContentUnavailableView(!l["known"].b ? l["players_line"].s : !l["players_known"].b ? L("Sign in to see who's online.") : L("Nobody else is online right now."),
                               systemImage: "person.2.slash").frame(maxHeight: .infinity)
      } else if shown.isEmpty {
        VStack(spacing: 10) {
          Text(tab == 1 ? L("None of your friends are online.") : L("No one here matches “{}”.", replacing: search)).foregroundStyle(.secondary)
          if !search.isEmpty { Button(L("Add “{}” as a friend", replacing: search)) { Core.act("friend", ["s": search.lowercased(), "b": false]) } }
        }.frame(maxHeight: .infinity)
      } else {
        List {
          if !shown.requests.isEmpty { Section(L("Friend requests")) { ForEach(shown.requests) { PlayerRow(p: $0.player) } } }
          if !shown.friends.isEmpty { Section(L("Friends")) { ForEach(shown.friends) { PlayerRow(p: $0.player) } } }
          if !shown.others.isEmpty { Section(L("Everyone")) { ForEach(shown.others) { PlayerRow(p: $0.player) } } }
        }
        .listStyle(.inset)
      }
    }
  }
}

struct PlayerRow: View {
  @EnvironmentObject var store: Store
  let p: J
  var body: some View {
    let t = p["tier"].i(-1)
    HStack(spacing: 8) {
      ZStack(alignment: .bottomTrailing) {
        Avatar(main: p["main"].i(-1), name: p["name"].s, size: 30)
        if !p["hidden"].b { Circle().fill(p["in_match"].b ? Color.orange : Color.green).frame(width: 8, height: 8).overlay(Circle().stroke(.background, lineWidth: 1.5)) }
      }
      VStack(alignment: .leading, spacing: 1) {
        HStack(spacing: 4) {
          Text(p["you"].b ? p["name"].s + " " + L("(you)") : p["name"].s).fontWeight(.medium).lineLimit(1)
            .minimumScaleFactor(0.74).allowsTightening(true).help(p["name"].s)
            .foregroundStyle(p["tag_name"].i() != 0 ? TagLook.color(UInt32(p["tag_name"].i())) : Color.primary)
          if !p["tag"].s.isEmpty { TagView(word: p["tag"].s, style: p["tag_look"].i(86)) }
        }
        Text(Self.status(p, party: store.lobby["party"], elo: store.app["elo"].b))
          .font(.caption).foregroundStyle(p["in_match"].b || !p["watch_room"].s.isEmpty ? .orange : .secondary)
          .fixedSize(horizontal: false, vertical: true)
        if !p["build_name"].s.isEmpty { Text(p["build_name"].s).font(.caption).foregroundStyle(.secondary) }
      }
      Spacer(minLength: 0)
      if !p["watch_room"].s.isEmpty && !p["you"].b {
        Button { store.say(Core.act("watch", ["s": p["watch_room"].s])["say"].s) } label: { Image(systemName: "eye") }.buttonStyle(.borderless).help(L("Watch"))
      } else if !p["party"].s.isEmpty && !p["you"].b { Button(L("Ask to join")) { Core.act("party_join", ["player": p.raw]) }.controlSize(.small) }
      if store.app["elo"].b {
        VStack(spacing: 2) {
          TierBadge(tier: t, size: 18)
          if store.app["elo"].b { Text(p["rating"].i(-1) >= 0 ? "\(p["rating"].i())" : "-").font(.caption.monospacedDigit()).foregroundStyle(.secondary) }
        }
      }
    }
    .contextMenu { if !p["you"].b { PlayerMenu(p: p) } }
  }
  static func status(_ p: J, party: J, elo: Bool) -> String {
    var parts = [String]()
    if !p["hidden"].b || p["you"].b {
      let mate = p["in_match"].b && !p["you"].b && !party["in_match"].b && party["members"].a.contains {
        $0["name"].s.components(separatedBy: "#").first?.lowercased() == p["name"].s.lowercased()
      }
      if !p["watch_room"].s.isEmpty && !p["you"].b { parts.append(L("In match")) }
      else if mate { parts.append(L("In your party")) }
      else if !p["party"].s.isEmpty { parts.append(p["party_locked"].b ? L("In a party (password)") : L("In a party")) }
      else if p["in_match"].b { parts.append(L("In match")) }
      else if !p["searching"].s.isEmpty { parts.append(L("Searching") + " " + p["searching"].s) }
      else { parts.append(L("Online")) }
    }
    let t = p["tier"].i(-1)
    if !Art.tierNames.indices.contains(t) { parts.append(L("No rank yet")) }
    else if !elo { parts.append(L(Art.tierNames[t])) }
    return parts.joined(separator: " · ")
  }
}

/// The player menu (Windows: the Classic menu, and the Beta's PF2 menu): every item of both.
struct PlayerMenu: View {
  @EnvironmentObject var store: Store
  let p: J
  var body: some View {
    let user = p["code"].s
    Button(L("Invite to party")) { Core.act("party_invite", ["player": p.raw]) }
    Button(L("Message")) { Core.act("dm_open", ["player": p.raw]); store.railChannel = user }.disabled(user.isEmpty)
    Button(p["party"].s.isEmpty ? L("Join their party (not in one)") : L("Join their party")) { Core.act("party_join", ["player": p.raw]) }.disabled(p["party"].s.isEmpty)
    if !p["watch_room"].s.isEmpty { Button(L("Watch match")) { store.say(Core.act("watch", ["s": p["watch_room"].s])["say"].s) } }
    Button(String(format: L("Mention %@"), p["name"].s)) { store.railChannel = kAll; store.chatInsert = "@" + p["name"].s + " " }
    Button(L("Challenge in a YouGame room")) { Core.act("challenge", ["s": user]) }
    Button(L("View profile")) { Core.open("https://yougame.co/u/" + user) }.disabled(user.isEmpty)
    Divider()
    switch p["link"].i() {
    case 1: Button(L("Remove friend"), role: .destructive) { Core.open("https://yougame.co/u/" + user); store.say(String(format: L("Remove %@ on their YouGame page."), p["name"].s)) }
    case 2: Button(L("Friend request sent")) {}.disabled(true)
    case 3: Button(L("Accept {}'s friend request", replacing: p["name"].s)) { Core.act("friend", ["s": user, "b": true]) }
    default: Button(L("Add {} as a friend", replacing: p["name"].s)) { Core.act("friend", ["s": user, "b": false]) }.disabled(user.isEmpty)
    }
  }
}

// ---------------------------------------------------------------- party, chat, messages
struct PartyBox: View {
  @EnvironmentObject var store: Store
  var body: some View {
    let party = store.lobby["party"], account = store.sidebarAccount
    GroupBox {
      VStack(alignment: .leading, spacing: 8) {
        HStack {
          Text(L("Your party")).font(.headline).foregroundStyle(.green)
          Text("\(max(1, party["members"].a.count))/\(party["capacity"].i(6))").foregroundStyle(.secondary)
          Spacer()
          if party["active"].b { Button(L("Leave")) { Core.act("party_leave") }.controlSize(.small) }
        }
        HStack(alignment: .top, spacing: 10) {
          if party["active"].b {
            ForEach(party["members"].a.indices, id: \.self) { k in
              let m = party["members"][k]
              slot(Avatar(main: store.chatMain(m), name: m["name"].s, size: 30), m["name"].s, m["name"].s == party["host"].s ? L("Leader") : party["in_match"].b ? L("In a match") : m["ready"].b ? L("Ready") : L("Waiting"))
            }
            ForEach(party["invited"].a.indices, id: \.self) { k in
              let i = party["invited"][k]
              slot(Avatar(main: store.chatMain(i), name: i["name"].s, size: 30).opacity(0.4), i["name"].s, String(format: L("Invited %d:%02d"), i["seconds_left"].i() / 60, i["seconds_left"].i() % 60))
            }
          } else if account.signedIn {
            slot(Avatar(main: account.main, name: account.name, size: 30), account.name, L("Leader"))
          }
          Menu {
            let friends = store.lobby["players"].a.filter { !$0["you"].b && ($0["friend"].b || $0["link"].i() == 1) }
            if friends.isEmpty { Text(L("No friends online yet: add one from Players")) }
            ForEach(friends.indices, id: \.self) { k in Button(friends[k]["name"].s) { Core.act("party_invite", ["player": friends[k].raw]) } }
          } label: { VStack { Image(systemName: "plus.circle").font(.title2); Text(L("Invite")).font(.caption) } }
          .menuStyle(.borderlessButton).menuIndicator(.hidden).fixedSize()
        }
      }
      .padding(4)
    }
  }
  func slot<V: View>(_ avatar: V, _ name: String, _ line: String) -> some View {
    VStack(spacing: 2) { avatar; Text(name).font(.caption).lineLimit(1).frame(maxWidth: 64); Text(line).font(.caption2).foregroundStyle(.secondary) }
  }
}

/// Only the last incoming invitation per conversation is eligible. Older
/// invitations stay in the conversation when this one is dismissed.
struct PartyInvitation {
  struct Key: Hashable {
    let user, code: String
    let at: Date
  }
  let key: Key
  let name: String
  static func latest(_ lobby: J, answered: Set<Key>, now: Date = Date()) -> Self? {
    var newest: PartyInvitation?
    for chat in lobby["dms"].a {
      guard let message = chat["messages"].a.last(where: { !$0["mine"].b && !$0["invite"].s.isEmpty }),
            let stamp = dmTime(message["at"]), stamp.isFinite else { continue }
      let key = Key(user: chat["user"].s, code: message["invite"].s, at: chatDate(stamp))
      guard !key.user.isEmpty, (-60...600).contains(now.timeIntervalSince(key.at)),
            !answered.contains(key), lobby["party"]["code"].s != key.code,
            key.at > (newest?.key.at ?? .distantPast) else { continue }
      newest = Self(key: key, name: chat["name"].s)
    }
    return newest
  }
}

struct InviteBanner: View {
  @EnvironmentObject var store: Store
  @ObservedObject private var settings = SettingsStore.shared
  var compact = false
  static func answer(_ invite: PartyInvitation, in store: Store, accepting: Bool,
                     join: (String, String) -> Void) {
    guard !SettingsStore.shared.muteInvites,
          PartyInvitation.latest(store.lobby, answered: store.answeredInvites)?.key == invite.key else { return }
    store.answeredInvites = store.answeredInvites.filter { $0.at.timeIntervalSinceNow >= -600 }
    store.answeredInvites.insert(invite.key)
    if accepting { join(invite.key.code, invite.name) }
    else { store.say(String(format: L("Declined %@'s invite."), invite.name)) }
  }
  func respond(_ invite: PartyInvitation, accepting: Bool) {
    Self.answer(invite, in: store, accepting: accepting) { code, name in
      Core.act("party_code", ["s": code, "from": name])
    }
  }
  var body: some View {
    if !settings.muteInvites, !store.lobby["dms"].a.isEmpty {
      TimelineView(.periodic(from: .now, by: 5)) { clock in
        if let invite = PartyInvitation.latest(store.lobby, answered: store.answeredInvites, now: clock.date) {
          let layout = compact ? AnyLayout(VStackLayout(spacing: 4)) : AnyLayout(HStackLayout())
          layout {
            Label(String(format: L("Invite from %@"), invite.name), systemImage: "person.2.wave.2")
              .fontWeight(.semibold).lineLimit(1).help(invite.name)
            if !compact {
              Text(L("Join their party")).foregroundStyle(.secondary)
              Spacer()
            }
            HStack(spacing: 6) {
              Button(L("Accept")) { respond(invite, accepting: true) }.buttonStyle(.borderedProminent)
              Button(L("Decline")) { respond(invite, accepting: false) }
            }
            .controlSize(compact ? .small : .regular).fixedSize()
          }
          .padding(compact ? 4 : 10).frame(maxWidth: .infinity)
          .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 10))
          .padding([.horizontal, .top], compact ? 2 : 12).padding(.bottom, 2)
        }
      }
    }
  }
}

/// Create room confirms privacy, size, password, mode, stocks and items.
struct CreateRoomSheet: View {
  @Environment(\.dismiss) private var dismiss
  @State private var privacy = 0
  @State private var size = 6
  @State private var mode = 0
  @State private var stocks = 4
  @State private var items = 0
  @State private var password = ""
  var body: some View {
    VStack(alignment: .leading, spacing: 14) {
      Text(L("Create room")).font(.title2.weight(.semibold))
      Form {
        Picker(L("Privacy"), selection: $privacy) { Text(L("Public")).tag(0); Text(L("Friends")).tag(1); Text(L("Private")).tag(2) }
        Stepper(value: $size, in: 2...6) { HStack { Text(L("Room size")); Spacer(); Text(String(format: L("%d players"), size)).foregroundStyle(.secondary) } }
        SecureField(L("Password"), text: $password, prompt: Text(L("None")))
        Picker(L("Mode"), selection: $mode) { Text(L("Free-for-all")).tag(0); Text(L("Teams")).tag(1) }
        Stepper(value: $stocks, in: 1...99) { HStack { Text(L("Stocks")); Spacer(); Text("\(stocks)").foregroundStyle(.secondary) } }
        Picker(L("Items"), selection: $items) {
          ForEach(0..<6, id: \.self) { Text(L(["Off", "Very low", "Low", "Medium", "High", "Very high"][$0])).tag($0) }
        }
      }
      .formStyle(.grouped)
      HStack {
        Spacer()
        Button(L("Cancel"), role: .cancel) { dismiss() }.keyboardShortcut(.cancelAction)
        Button(L("Create room")) {
          Core.act("create_room_with", ["privacy": privacy, "size": size, "password": String(password.prefix(24)), "mode": mode, "stocks": stocks, "items": items])
          Store.shared.say(L("Starting the game: your room opens with these rules."))
          dismiss()
        }.keyboardShortcut(.defaultAction).buttonStyle(.borderedProminent)
      }
    }
    .onAppear {
      let settings = SettingsStore.shared
      settings.load()
      privacy = settings.values["@privacy"] ?? 0
      size = settings.values["@size"] ?? 6
      mode = settings.values["@mode"] ?? 0
      stocks = settings.values["@stocks"] ?? 4
      items = settings.values["@items"] ?? 0
    }
    .padding(20).frame(width: 440)
  }
}

/// Your mains: up to three, the first is your picture (the Windows mains grid).
struct MainsSheet: View {
  @Environment(\.dismiss) private var dismiss
  @EnvironmentObject var store: Store
  var body: some View {
    let names = Core.get("names").a.map(\.s)
    let mains = store.app["mains"].ints
    let order = names.indices.sorted { names[$0] < names[$1] }
    VStack(alignment: .leading, spacing: 12) {
      HStack {
        Text(L("Your mains")).font(.title2.weight(.semibold))
        Text(mains.isEmpty ? L("pick up to 3") : String(format: L("%d of 3"), mains.count)).foregroundStyle(.secondary)
      }
      LazyVGrid(columns: Array(repeating: GridItem(.fixed(52)), count: 7), spacing: 8) {
        ForEach(order, id: \.self) { ch in
          let at = mains.firstIndex(of: ch)
          Button {
            var m = mains
            if let at { m.remove(at: at) } else { m.insert(ch, at: 0); if m.count > 3 { m.removeLast() } }
            Core.act("mains", ["mains": m])
          } label: { Avatar(main: ch, name: "", size: 36).padding(6) }
          .buttonStyle(.plain)
          .background(RoundedRectangle(cornerRadius: 9).strokeBorder(at == 0 ? Color.yellow : at != nil ? Color.accentColor : .clear, lineWidth: 2))
          .help(names.indices.contains(ch) ? names[ch] : "")
        }
      }
      HStack {
        Text(L("Gold: your picture")).font(.caption).foregroundStyle(.secondary)
        Spacer()
        Button(L("Clear")) { Core.act("mains", ["mains": [Int]()]) }.disabled(mains.isEmpty)
        Button(L("Done")) { dismiss() }.keyboardShortcut(.defaultAction).buttonStyle(.borderedProminent)
      }
    }
    .padding(20)
  }
}

// ---------------------------------------------------------------- Spectate
struct SpectatePage: View {
  @EnvironmentObject var store: Store
  @State private var category = 0
  @State private var search = ""
  static let filters = ["All", "Ranked", "Unranked", "2v2", "Tournament sets"]
  static func matches(_ lobby: J, category: Int, search: String) -> [J] {
    let query = search.trimmingCharacters(in: .whitespacesAndNewlines)
    let names = Set(lobby["players"].a.compactMap { player -> String? in
      guard !query.isEmpty, player["code"].s.localizedCaseInsensitiveContains(query) else { return nil }
      return player["name"].s
    })
    return RoomRow.list(lobby["live"].a).map(\.r).filter { match in
      guard category == 0 || match["kind"].i(-1) == category - 1 else { return false }
      return query.isEmpty || (match["a"].a + match["b"].a).contains {
        names.contains($0["name"].s) || $0["name"].s.localizedCaseInsensitiveContains(query)
      }
    }.sorted { $0["viewers"].i() > $1["viewers"].i() }
  }
  var body: some View {
    let l = store.lobby, live = Self.matches(l, category: category, search: search)
    VStack(alignment: .leading, spacing: 16) {
      HStack(spacing: 10) {
        Picker(L("Match"), selection: $category) {
          ForEach(Self.filters.indices, id: \.self) { i in Text(L(Self.filters[i])).tag(i) }
        }
        .labelsHidden().pickerStyle(.menu).frame(width: 175)
        TextField(L("Search players"), text: $search).textFieldStyle(.roundedBorder)
      }
      if !l["known"].b || live.isEmpty {
        if l["known"].b && !l["live"].a.isEmpty {
          ContentUnavailableView.search
        } else {
          ContentUnavailableView(l["known"].b ? L("No friends' matches are available to watch right now.") : l["live_line"].s, systemImage: "eye.slash")
        }
      } else {
        let top = live[0]
        GroupBox {
          VStack(spacing: 14) {
            HStack {
              Label(L("Live"), systemImage: "record.circle").foregroundStyle(.red).font(.callout.weight(.semibold))
              Text(top["what"].s + (top["game"].s.isEmpty ? "" : " · " + top["game"].s)).foregroundStyle(.secondary)
              Spacer()
              Label("\(top["viewers"].i())", systemImage: "eye").foregroundStyle(.secondary)
            }
            HStack(spacing: 12) {
              side(top["a"].a)
              if !top["a"].a.isEmpty && !top["b"].a.isEmpty { Text("vs").font(.title2).foregroundStyle(.secondary) }
              side(top["b"].a)
            }
            Button { store.say(Core.act("watch", ["s": top["code"].s])["say"].s) } label: { Label(L("Watch"), systemImage: "eye").frame(width: 160) }
              .buttonStyle(.borderedProminent).controlSize(.large)
          }
          .padding(10).frame(maxWidth: .infinity)
        }
        if live.count > 1 {
          Text(L("Live now")).font(.title3.weight(.semibold))
          let rows = RoomRow.list(Array(live.dropFirst()))
          GeometryReader { bounds in
            if bounds.size.width < 610 {
              List(rows) { row in
                HStack {
                  VStack(alignment: .leading, spacing: 2) {
                    Text(liveNames(row.r)).lineLimit(2).help(liveNames(row.r))
                    detail(row.r).font(.caption)
                  }
                  Spacer(minLength: 6)
                  Label("\(row.r["viewers"].i())", systemImage: "eye").fixedSize()
                  watch(row.r).fixedSize()
                }
              }
              .listStyle(.inset).alternatingRowBackgrounds()
            } else {
              Table(rows) {
                TableColumn(L("Players")) { (row: RoomRow) in Text(liveNames(row.r)).wrapsInCell().help(liveNames(row.r)) }
                TableColumn(L("Match")) { (row: RoomRow) in detail(row.r).wrapsInCell() }
                TableColumn(L("Viewers")) { (row: RoomRow) in Label("\(row.r["viewers"].i())", systemImage: "eye") }.width(85)
                TableColumn("") { (row: RoomRow) in watch(row.r) }.width(98)
              }
            }
          }
        }
      }
    }
    .padding(18)
    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .top)
    .navigationTitle(L("Spectate"))
  }
  func detail(_ match: J) -> some View {
    Text(match["what"].s + (match["game"].s.isEmpty ? "" : " · " + match["game"].s)).foregroundStyle(.secondary)
  }
  func watch(_ match: J) -> some View {
    Button(L("Watch")) { store.say(Core.act("watch", ["s": match["code"].s])["say"].s) }
  }
  func side(_ s: [J]) -> some View {
    VStack(spacing: 4) {
      ForEach(s.indices, id: \.self) { k in
        let name = s[k]["name"].s
        HStack {
          Avatar(main: s[k]["main"].i(-1), name: name, size: s.count > 1 ? 28 : 44)
          Text(name).font(.title3.weight(.semibold)).lineLimit(1).minimumScaleFactor(0.75).help(name)
        }
      }
    }
  }
}
