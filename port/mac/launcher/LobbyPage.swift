// Windows' Friends, Match history and Leaderboard pages, using the same
// lobby snapshots as the player list. Opening a page does not start a session.
// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI

struct LobbyPage: View {
  let group: Int
  let data: J
  @State private var query = ""
  @State private var friendsOnly = false
  @State private var refreshed: J?
  var snapshot: J { refreshed ?? data }
  var body: some View {
    VStack(alignment: .leading, spacing: 10) {
      HStack {
        Text(L(SettingsCatalog.tabs[group])).font(.title2.bold())
        Spacer()
        Button { refreshed = Core.get("lobby_pages") } label: {
          Label(L("Refresh"), systemImage: "arrow.clockwise")
        }
      }
      if group != 8 {
        TextField(L("Search players"), text: $query).textFieldStyle(.roundedBorder)
      }
      switch group {
      case 7: friends
      case 8: history
      default: leaderboard
      }
    }
    .padding(14)
    .navigationTitle(L(SettingsCatalog.tabs[group]))
  }

  static func filter(_ rows: [J], search: String) -> [J] {
    let q = search.trimmingCharacters(in: .whitespacesAndNewlines)
    if q.isEmpty { return rows }
    return rows.filter { row in
      ["name", "code", "user"].contains { row[$0].s.localizedCaseInsensitiveContains(q) }
    }
  }

  @ViewBuilder var friends: some View {
    let online = Self.filter(snapshot["online"].a, search: query)
    let offline = Self.filter(snapshot["offline"].a, search: query)
    if online.isEmpty && offline.isEmpty {
      ContentUnavailableView(L("No friends found"), systemImage: "person.2")
    } else {
      List {
        if !online.isEmpty {
          Section(L("Online")) {
            ForEach(online, id: \.friendID) { p in
              HStack {
                PlayerRow(p: p)
                Menu { PlayerMenu(p: p) } label: { Image(systemName: "ellipsis.circle") }
                  .menuStyle(.borderlessButton).menuIndicator(.hidden).fixedSize().help(L("More"))
              }
            }
          }
        }
        if !offline.isEmpty {
          Section(L("Offline")) {
            ForEach(offline, id: \.friendID) { p in
              HStack {
                Avatar(main: p["main"].i(-1), name: p["name"].s, size: 28)
                VStack(alignment: .leading) {
                  Text(p["name"].s)
                  Text(p["code"].s).font(.caption).foregroundStyle(.secondary)
                }
                Spacer()
                TierBadge(tier: p["tier"].i(-1), size: 18)
              }
            }
          }
        }
      }
    }
  }

  @ViewBuilder var history: some View {
    let results = snapshot["history"].a
    if results.isEmpty {
      ContentUnavailableView(L("No ranked matches yet"), systemImage: "clock")
    } else {
      let won = results.filter { $0["result"].s == "win" }.count
      let lost = results.filter { $0["result"].s == "loss" }.count
      Text(rankedRecord(results.count, won, lost))
        .font(.headline)
      List(results.indices, id: \.self) { index in
        let row = results[index]
        let win = row["result"].s == "win"
        let loss = row["result"].s == "loss"
        HStack(spacing: 10) {
          Text(L(win ? "Victory" : loss ? "Defeat" : "Draw")).fontWeight(.semibold)
            .foregroundStyle(win ? Color.green : loss ? Color.red : Color.secondary)
          if let time = dmTime(row["at"]) {
            Text(chatDate(time).formatted(date: .abbreviated, time: .shortened)).foregroundStyle(.secondary)
          } else {
            Text(row["at"].s).foregroundStyle(.secondary)
          }
          Spacer()
          if row["rating"].i(-1) >= 0 { Text("\(row["rating"].i())").monospacedDigit() }
          let change = row["change"].i(Int(Int32.min))
          if change != Int(Int32.min) {
            Text(change > 0 ? "+\(change)" : "\(change)").monospacedDigit()
              .foregroundStyle(change > 0 ? Color.green : change < 0 ? Color.red : Color.secondary)
          }
        }
      }
    }
  }

  static func standings(_ data: J, search: String, friendsOnly: Bool) -> [J] {
    let all = filter(data["leaders"].a, search: search)
    guard friendsOnly else { return all }
    let friends = Set((data["online"].a + data["offline"].a).map { $0["code"].s.lowercased() }.filter { !$0.isEmpty })
    return all.filter { friends.contains($0["user"].s.lowercased()) }
  }

  @ViewBuilder var leaderboard: some View {
    Picker("", selection: $friendsOnly) {
      Text(L("All")).tag(false)
      Text(L("Friends")).tag(true)
    }.pickerStyle(.segmented).labelsHidden()
    let rows = Self.standings(snapshot, search: query, friendsOnly: friendsOnly)
    if rows.isEmpty {
      ContentUnavailableView(L(snapshot["leaders"].a.isEmpty ? "Leaderboard unavailable" : "No matches in the top 10"),
                             systemImage: "trophy")
    } else {
      List(rows.indices, id: \.self) { index in
        let p = rows[index]
        HStack(spacing: 12) {
          Text("#\(p["place"].i())").monospacedDigit().foregroundStyle(.secondary)
          TierBadge(tier: p["tier"].i(-1), size: 22)
          VStack(alignment: .leading) {
            Text(p["name"].s).fontWeight(.medium)
            Text(p["user"].s).font(.caption).foregroundStyle(.secondary)
          }
          Spacer()
          Text("\(p["wins"].i())/\(p["matches"].i())").monospacedDigit().help(L("Wins"))
          Text("\(p["rating"].i())").monospacedDigit().fontWeight(.semibold)
        }
      }
    }
  }
}

private extension J {
  var friendID: String { self["code"].s.isEmpty ? self["name"].s : self["code"].s }
}
