// Game, Replays, Mods, Build and Report a problem in the Mac style: standard forms, tables and buttons over the
// same core calls the Windows style makes.
// SPDX-License-Identifier: GPL-2.0-or-later
import AppKit
import SwiftUI
import UniformTypeIdentifiers

@MainActor func openReplay() {
  guard let path = pickFile(L("Open a replay"), ["slp", "slpz"]) else { return }
  Core.act("replay_browse", ["s": path]); Core.act("replay_watch", ["s": path])
}
func pickFile(_ title: String, _ types: [String]) -> String? {
  let p = NSOpenPanel(); p.title = title; p.canChooseDirectories = false; p.allowsMultipleSelection = false
  p.allowedContentTypes = types.compactMap { UTType(filenameExtension: $0) }
  return p.runModal() == .OK ? p.url?.path : nil
}
func pickFolder(_ title: String) -> String? {
  let p = NSOpenPanel(); p.title = title; p.canChooseFiles = false; p.canChooseDirectories = true
  return p.runModal() == .OK ? p.url?.path : nil
}
func toneColor(_ t: String) -> Color { t == "ok" ? .green : t == "warn" ? .orange : t == "bad" ? .red : t == "text" ? .primary : .secondary }

// ---------------------------------------------------------------- Game (the Windows Play tab)
struct GamePage: View {
  @EnvironmentObject var store: Store
  @State private var iso = ""
  var body: some View {
    let a = store.app, o = a["options"]
    Form {
      Section(L("Melee NTSC 1.02 disc image")) {
        HStack {
          TextField("", text: $iso, prompt: Text(L("Choose your disc image"))).onSubmit { Core.act("set_iso", ["s": iso]) }
          Button(L("Browse...")) {
            if let p = pickFile(L("Choose your Melee NTSC 1.02 disc image"), ["iso", "gcm", "rvz", "wia"]) { Core.act("choose_disc", ["s": p]) }
          }
        }
        if !a["iso"].s.isEmpty {
          Label(a["iso_ok"].b ? L("Disc image OK") : String(format: L("This disc image is %@."), a["iso_why"].s),
                systemImage: a["iso_ok"].b ? "checkmark.circle.fill" : "exclamationmark.triangle.fill")
            .foregroundStyle(a["iso_ok"].b ? .green : .orange)
        }
      }
      Section(L("Game build")) {
        Picker(L("Game build"), selection: Binding(get: { a["choices"]["vanilla"].b ? 1 : 0 }, set: { Core.act("choices", ["vanilla": $0 == 1]) })) {
          Text("Source Port").tag(0); Text("Vanilla").tag(1)
        }.pickerStyle(.segmented)
        if a["choices"]["vanilla"].b {
          Toggle(L("Use my own codes with Vanilla"), isOn: Binding(get: { a["choices"]["vanilla_own_code"].b }, set: { Core.act("choices", ["vanilla_own_code": $0]) }))
        }
        if !a["versions"]["active"].s.isEmpty { LabeledContent(L("Plays"), value: a["versions"]["active"].s) }
        HStack {
          Button {
            if iso != a["iso"].s { Core.act("set_iso", ["s": iso]) }
            playMelee(store)
          } label: { Text(a["playing"].b ? L("Running") : L("Play")).frame(minWidth: 160) }
            .buttonStyle(.borderedProminent).controlSize(.large).disabled(a["playing"].b)
          SettingsLink { Text(L("Settings")) }
          Button(L("Choose skins")) { Core.act("settings", ["s": "mods"]) }
          Button(L("Choose version...")) { store.page = .build }
        }
      }
      Section(L("Accounts")) {
        LabeledContent("Slippi") {
          Text(a["slippi"]["message"].s).foregroundStyle(a["slippi"]["ok"].b ? Color.primary : .orange).multilineTextAlignment(.trailing)
        }
        if !a["slippi"]["ok"].b { Button(L("Get Slippi Launcher")) { Core.open("https://slippi.gg/downloads") } }
        LabeledContent("YouGame") {
          HStack {
            Text(a["yougame"]["signed_in"].b ? a["yougame"]["name"].s + (a["yougame"]["code"].s.isEmpty ? "" : " (\(a["yougame"]["code"].s))") : L("Not connected"))
            if a["yougame"]["signed_in"].b {
              Button(L("Disconnect")) { Core.act("yg_disconnect") }
            } else {
              Button(L("Connect")) { Core.act("yg_connect") }.disabled(a["yougame"]["busy"].b)
              Button(L("Use YouGame app")) { Core.act("yg_app") }.disabled(a["yougame"]["busy"].b)
            }
            Button(L("Open YouGame")) { Core.act("yg_page") }
          }
        }
        if !a["yougame"]["signed_in"].b && !a["yougame"]["message"].s.isEmpty { Text(a["yougame"]["message"].s).font(.callout).foregroundStyle(.secondary) }
        Toggle(L("Launch with YouGame extension"), isOn: Binding(get: { o["yg_extension"].b }, set: { Core.act("option", ["s": "yg_extension", "b": $0]) }))
        Toggle(L("Opponent stages (Stage Builder)"), isOn: Binding(get: { o["sb_downloads"].b }, set: { Core.act("option", ["s": "sb_downloads", "b": $0]) }))
      }
      Section(L("Replays")) {
        Toggle(L("Save my replays"), isOn: Binding(get: { o["save_replays"].b }, set: { Core.act("option", ["s": "save_replays", "b": $0]) }))
        Toggle(L("Keep replays compressed (.slpz)"), isOn: Binding(get: { o["compress_replays"].b }, set: { Core.act("option", ["s": "compress_replays", "b": $0]) }))
        LabeledContent(L("Replay folder")) {
          HStack {
            Text(a["replay_dir"].s).lineLimit(1).truncationMode(.middle).foregroundStyle(.secondary)
            Button(L("Choose...")) { if let f = pickFolder(L("Replay folder")) { Core.act("replay_folder", ["s": f]) } }
            Button(L("Default")) { Core.act("replay_folder", ["s": ""]) }
          }
        }
      }
      Section(L("Mods")) {
        LabeledContent(L("Mods"), value: a["mods_summary"].s)
        Button(L("Open Mods folder")) { openModsFolder(store) }
      }
      Section {
        Text(L("F1 opens settings in game. GameCube adapters work automatically.")).font(.callout).foregroundStyle(.secondary)
        HStack {
          Button(L("Send recent game logs")) { store.page = .report }
          Button(L("Open the game folder")) { Core.open(a["dir"].s) }
        }
      }
    }
    .formStyle(.grouped)
    .navigationTitle(L("Game"))
    .onAppear { iso = a["iso"].s }
    .onChange(of: a["iso"].s) { _, v in iso = v }
  }
}

// ---------------------------------------------------------------- Replays
struct ReplayRow: Identifiable {
  let id: Int
  let date, stage, duration: String
  let sides: [J]
  let compressed, queued: Bool
}
func replayRows(_ rows: [J]) -> [ReplayRow] {
  rows.indices.map { k in
    let r = rows[k]
    return ReplayRow(id: k, date: r["date"].s, stage: r["stage"].s, duration: r["duration"].s, sides: r["sides"].a,
                     compressed: r["compressed"].b, queued: r["queued"].b)
  }
}
struct ReplayPlayers: View {
  let sides: [J]
  var body: some View {
    HStack(spacing: 6) {
      ForEach(sides.indices, id: \.self) { s in
        let side: J = sides[s]
        if s > 0 { Text("vs").foregroundStyle(.secondary) }
        Avatar(main: side["character"].i(-1), name: side["name"].s, size: 18)
        Text(side["name"].s.isEmpty ? side["code"].s : side["name"].s).fontWeight(side["winner"].b ? .semibold : .regular)
      }
    }
  }
}
struct ReplayMarks: View {
  let compressed, queued: Bool
  var body: some View {
    HStack(spacing: 4) {
      if compressed { Image(systemName: "archivebox").foregroundStyle(.secondary).help(".slpz") }
      if queued { Image(systemName: "list.number").foregroundStyle(.secondary) }
    }
  }
}
struct ReplaysPage: View {
  @EnvironmentObject var store: Store
  @State private var selection: Set<Int> = []
  @State private var statsShown = false
  @State private var historyShown = false
  @FocusState private var searching: Bool
  var body: some View {
    let r = store.replays, rows = r["rows"].a, o = store.app["options"]
    VStack(spacing: 0) {
      Table(replayRows(rows), selection: $selection) {
        TableColumn(L("Date"), value: \ReplayRow.date).width(min: 120, ideal: 150)
        TableColumn(L("Players")) { (row: ReplayRow) in ReplayPlayers(sides: row.sides) }
        TableColumn(L("Stage"), value: \ReplayRow.stage).width(min: 100, ideal: 150)
        TableColumn(L("Length"), value: \ReplayRow.duration).width(70)
        TableColumn("") { (row: ReplayRow) in ReplayMarks(compressed: row.compressed, queued: row.queued) }.width(40)
      }
      .contextMenu(forSelectionType: Int.self) { sel in
        if let k = sel.first, k < rows.count { menu(rows[k]) }
      } primaryAction: { sel in
        if let k = sel.first, k < rows.count { Core.act("replay_watch", ["s": rows[k]["path"].s]) }
      }
      .overlay {
        if rows.isEmpty { ContentUnavailableView(r["scanning"].b ? L("Reading replays...") : L("No replays yet"), systemImage: "film") }
      }
      if r["exporting"].b {
        HStack {
          ProgressView().controlSize(.small)
          Text(L("Exporting video...")).foregroundStyle(.secondary)
          Spacer()
          Button(L("Cancel")) { Core.act("replay_export_cancel") }
        }.padding(8)
      }
      if r["batch"]["running"].b {
        HStack {
          ProgressView(value: Double(r["batch"]["done"].i()), total: Double(max(1, r["batch"]["total"].i())))
          Button(L("Cancel")) { Core.act("replay_batch_cancel") }
        }.padding(8)
      }
    }
    .navigationTitle(L("Replays"))
    .navigationSubtitle(String(format: L("%d of %d"), rows.count, r["total"].i()))
    .searchable(text: $store.replayFilter, prompt: L("Search players, codes, stages"))
    .searchFocused($searching)
    .background(Button("") { searching = true }.keyboardShortcut("f", modifiers: .command).hidden())
    .onChange(of: store.replayFilter) { _, _ in store.refresh() }
    .toolbar {
      ToolbarItemGroup {
        Button { Core.act("replay_live") } label: { Label(r["live"].b ? L("Stop watching live") : L("Watch live"), systemImage: "dot.radiowaves.left.and.right") }
        Button { Core.act("replay_queue_play") } label: { Label(String(format: L("Watch queue (%d)"), r["queue"].i()), systemImage: "list.number") }.disabled(r["queue"].i() == 0)
        Button { openReplay() } label: { Label(L("Open replay..."), systemImage: "folder") }
        Menu {
          Picker(L("Sort"), selection: Binding(get: { o["replay_sort"].i() }, set: { Core.act("option", ["s": "replay_sort", "n": $0]) })) {
            ForEach(0..<4, id: \.self) { Text(L(["Most recent", "Least recent", "Longest game", "Shortest game"][$0])).tag($0) }
          }
          Toggle(L("Hide short games"), isOn: Binding(get: { o["replay_hide_short"].b }, set: { Core.act("option", ["s": "replay_hide_short", "b": $0]) }))
          Toggle(L("Show it as it was played"), isOn: Binding(get: { o["replay_as_played"].b }, set: { Core.act("option", ["s": "replay_as_played", "b": $0]) }))
          Divider()
          Button(L("Compress all (.slpz)")) { Core.act("replay_batch", ["b": true]) }
          Button(L("Uncompress all")) { Core.act("replay_batch", ["b": false]) }
          Button(L("Clear queue")) { Core.act("replay_queue_clear") }
          Divider()
          Button(L("Refresh")) { Core.act("replays_refresh") }
          Button(L("Match history")) { historyShown = true }
          Button(L("Open the replay folder")) { Core.open(store.app["replay_dir"].s) }
          Button(L("Open the video folder")) { Core.open(r["video_folder"].s) }
        } label: { Label(L("More"), systemImage: "ellipsis.circle") }
      }
    }
    .sheet(isPresented: $statsShown) { StatsSheet() }
    .sheet(isPresented: $historyShown) {
      VStack {
        LobbyPage(group: 8, data: Core.get("lobby_pages"))
        Button(L("Done")) { historyShown = false }.keyboardShortcut(.defaultAction).padding(.bottom)
      }.frame(width: 590, height: 460)
    }
  }
  @ViewBuilder func menu(_ row: J) -> some View {
    let path = row["path"].s
    Button(L("Watch")) { Core.act("replay_watch", ["s": path]) }
    Button(row["queued"].b ? L("Unqueue") : L("Queue")) { Core.act("replay_queue", ["s": path]) }
    Button(L("Stats")) { Core.act("replay_stats", ["s": path]); statsShown = true }
    // Windows' Export video: the game plays the replay once and saves an MP4 in the video folder.
    Button(L("Export video (MP4)")) { Core.act("replay_export", ["s": path]) }.disabled(store.replays["exporting"].b)
    Divider()
    Button(L("Show in Finder")) { Core.act("replay_show", ["s": path]) }
    if row["compressed"].b { Button(L("Uncompress")) { Core.act("replay_uncompress", ["s": path]) } }
    Button(L("Move to Trash"), role: .destructive) {
      let answer = Core.act("replay_delete", ["s": path]); if !answer["ok"].b { store.say(answer["why"].s) }
    }
  }
}

struct StatsSheet: View {
  @Environment(\.dismiss) private var dismiss
  @EnvironmentObject var store: Store
  var body: some View {
    let s = store.stats
    VStack(alignment: .leading, spacing: 12) {
      HStack {
        Text(L("Stats")).font(.title2.weight(.semibold))
        Text(s["stage"].s + " · " + s["date"].s).foregroundStyle(.secondary)
        Spacer()
        Button(L("Done")) { dismiss() }.keyboardShortcut(.defaultAction)
      }
      if s["loading"].b { ProgressView().frame(maxWidth: .infinity) }
      else if s["rows"].a.isEmpty { Text(L("Stats are shown for one-on-one matches.")).foregroundStyle(.secondary) }
      else {
        let p = s["players"].a
        Grid(alignment: .leading, horizontalSpacing: 24, verticalSpacing: 6) {
          GridRow {
            Text("")
            ForEach(p.indices, id: \.self) { k in HStack { Avatar(main: p[k]["character"].i(-1), name: p[k]["name"].s, size: 20); Text(p[k]["name"].s.isEmpty ? p[k]["code"].s : p[k]["name"].s).bold() } }
          }
          ForEach(s["rows"].a.indices, id: \.self) { k in
            let row = s["rows"][k]
            if row["section"].b { GridRow { Text(L(row["label"].s)).font(.headline).gridCellColumns(3) } }
            else {
              GridRow {
                Text(L(row["label"].s)).foregroundStyle(.secondary)
                Text(row["a"].s).fontWeight(row["better"].i(-1) == 0 ? .bold : .regular).monospacedDigit()
                Text(row["b"].s).fontWeight(row["better"].i(-1) == 1 ? .bold : .regular).monospacedDigit()
              }
            }
          }
        }
        if s["trace"]["present"].b {
          Text(String(format: L("Network: %d rollbacks, %d waits over %.0f s"), s["trace"]["rollbacks"].i(), s["trace"]["waits"].i(), s["trace"]["seconds"].d))
            .font(.callout).foregroundStyle(.secondary)
        }
      }
    }
    .padding(20).frame(minWidth: 520, minHeight: 420, alignment: .topLeading)
  }
}

// ---------------------------------------------------------------- Mods (the Windows mod manager)
@MainActor func openModsFolder(_ store: Store) {
  let dir = store.app["dir"].s
  guard !dir.isEmpty else { return }
  let path = (dir as NSString).appendingPathComponent("Mods")
  do {
    try FileManager.default.createDirectory(atPath: path, withIntermediateDirectories: true)
    Core.open(path)
  } catch { store.say("Could not open the Mods folder.") }
}

struct ModsPage: View {
  @EnvironmentObject var store: Store
  var body: some View {
    let m = store.mods
    VStack(spacing: 0) {
      List {
        let cards = m["cards"].a.indices.map { m["cards"][$0] }
        let looks = cards.filter { macLookIDs.contains($0["id"].s) }
        if !looks.isEmpty {
          // Fork: Animelee and Diet Melee (mac_looks.inl), applied at Play. One look is active at a time.
          Section(L("Looks")) {
            ForEach(looks.indices, id: \.self) { k in ModCard(c: looks[k]) }
          }
        }
        Section(L("Get downloads each mod from its official release and builds it from your own Melee disc.")) {
          let rest = cards.filter { !macLookIDs.contains($0["id"].s) }
          ForEach(rest.indices, id: \.self) { k in ModCard(c: rest[k]) }
        }
        if !m["own"].a.isEmpty {
          Section(L("Your own files")) {
            ForEach(m["own"].a.indices, id: \.self) { k in
              let f = m["own"][k]
              HStack {
                Image(systemName: f["kind"].s == "te" ? "doc" : "opticaldisc").foregroundStyle(.secondary)
                Text(f["file_name"].s)
                Text(f["kind"].s == "te" ? L("training save") : L("mod disc")).foregroundStyle(.secondary)
                Spacer()
                Button(L("Play")) { Core.act("mod_play", ["s": f["stem"].s]) }.disabled(store.app["playing"].b)
              }
            }
          }
        }
      }
      if !m["footer"].s.isEmpty || m["unpacking"].b {
        HStack {
          if m["unpacking"].b { ProgressView(value: Double(m["percent"].i()), total: 100).frame(width: 160) }
          Text(m["footer"].s).font(.callout).foregroundStyle(toneColor(m["footer_tone"].s))
          Spacer()
        }.padding(10)
      }
    }
    .navigationTitle(L("Mods"))
    .toolbar {
      ToolbarItemGroup {
        Button { if let p = pickFile(L("Add a mod"), ["zip", "7z", "xdelta", "iso", "gcm", "rvz", "wia", "gci"]) { Core.act("mod_install", ["s": p]) } } label: { Label(L("Add file..."), systemImage: "plus") }
        Button { if let p = pickFile(L("Use a mod disc where it is"), ["iso", "gcm"]) { Core.act("mod_link", ["s": p]) } } label: { Label(L("Use it where it is"), systemImage: "link") }
        Button { openModsFolder(store) } label: { Label(L("Open Mods folder"), systemImage: "folder") }
        Button { Core.act("mod_rescan") } label: { Label(L("Refresh"), systemImage: "arrow.clockwise") }.disabled(m["busy"].b)
      }
    }
    .onDrop(of: [.fileURL], isTargeted: nil) { items in
      for item in items { _ = item.loadObject(ofClass: URL.self) { url, _ in if let url { DispatchQueue.main.async { Core.act("mod_install", ["s": url.path]) } } } }
      return true
    }
  }
}
/// Fork: the Mac looks (mac_looks.inl), whose Import takes a patch archive and whose Remove deletes a built disc.
let macLookIDs: Set<String> = ["animelee", "animelee-dbz", "diet-classic", "diet-64", "diet-crystal"]
@MainActor func pressMod(_ c: J, _ slot: Int) {
  let id = c["id"].s
  if macLookIDs.contains(id) && slot == 1 {
    if let p = pickFile(L("Choose the official patch archive"), ["zip", "gz", "tgz"]) { Core.act("mod_import_look", ["s": id, "path": p]) }
    return
  }
  if macLookIDs.contains(id) && slot == 2 {
    let a = NSAlert()
    a.messageText = L("Remove look")
    a.informativeText = String(format: L("Remove %@ from this Mac? Your original ISO and saves will stay in place."), c["name"].s)
    a.addButton(withTitle: L("Remove")); a.addButton(withTitle: L("Cancel"))
    if a.runModal() != .alertFirstButtonReturn { return }
  }
  Core.act("mod_press", ["s": id, "n": slot])
}
struct ModCard: View {
  let c: J
  var body: some View {
    VStack(alignment: .leading, spacing: 6) {
      HStack(alignment: .firstTextBaseline) {
        Image(systemName: c["check"].b ? "checkmark.circle.fill" : "circle").foregroundStyle(c["check"].b ? .green : .secondary)
        Text(c["name"].s).font(.headline)
        if !c["latest"].s.isEmpty { Text(c["latest"].s).font(.caption).foregroundStyle(.secondary) }
        Spacer()
        if c["toggle"]["shown"].b {
          Toggle(L(c["toggle"]["label"].s), isOn: Binding(get: { c["on"].b }, set: { _ in Core.act("mod_press", ["s": c["id"].s, "n": 3]) }))
            .toggleStyle(.switch).controlSize(.small).disabled(!c["toggle"]["enabled"].b)
        }
      }
      if !c["credits"].s.isEmpty { Text(c["credits"].s).font(.caption).foregroundStyle(.secondary) }
      Text(c["state"].s).font(.callout).foregroundStyle(toneColor(c["state_tone"].s))
      if !c["line"].s.isEmpty { Text(c["line"].s).font(.caption).foregroundStyle(toneColor(c["line_tone"].s)) }
      if c["percent"].i(-1) >= 0 { ProgressView(value: Double(c["percent"].i()), total: 100) }
      HStack {
        Spacer()
        ForEach([("primary", 0), ("second", 1), ("fifth", 4), ("remove", 2)], id: \.1) { key, slot in
          let b = c[key]
          if b["shown"].b {
            if b["accent"].b {
              Button(L(b["label"].s)) { pressMod(c, slot) }.buttonStyle(.borderedProminent).disabled(!b["enabled"].b)
            } else {
              Button(L(b["label"].s)) { pressMod(c, slot) }.disabled(!b["enabled"].b)
            }
          }
        }
      }
    }
    .padding(.vertical, 6)
  }
}

// ---------------------------------------------------------------- Build: versions, updates, what's new
struct BuildPage: View {
  @EnvironmentObject var store: Store
  var body: some View {
    let a = store.app, versions = Core.get("versions").a
    Form {
      Section(L("Updates")) {
        HStack {
          Text(a["update"]["text"].s).foregroundStyle(toneColor(a["update"]["tone"].s))
          Spacer()
          Button(L(a["update"]["button"].s)) { Core.act("update_press") }.disabled(!a["update"]["enabled"].b)
        }
        Toggle(L("Update automatically"), isOn: Binding(get: { a["versions"]["auto_update"].b }, set: { Core.act("auto_update", ["b": $0]) }))
      }
      Section(L("Choose version")) {
        if a["versions"]["installing"].b || !a["versions"]["message"].s.isEmpty { Text(a["versions"]["message"].s).foregroundStyle(.secondary) }
        ForEach(versions.indices, id: \.self) { k in
          let v = versions[k]
          HStack {
            Image(systemName: v["active"].b ? "checkmark.circle.fill" : "circle").foregroundStyle(v["active"].b ? .green : .secondary)
            Text("Melee Unlocked " + v["version"].s).fontWeight(v["current"].b ? .semibold : .regular)
            if v["current"].b { Text(L("this install")).foregroundStyle(.secondary) }
            Text(v["published"].s).foregroundStyle(.secondary)
            Spacer()
            Button(v["installed"].b ? L("Use") : L("Get and use")) { Core.act("version", ["s": v["current"].b ? "" : v["version"].s]) }
              .disabled(v["active"].b || a["versions"]["installing"].b)
          }
        }
      }
      Section(L("What's new")) { WhatsNewList() }
    }
    .formStyle(.grouped)
    .navigationTitle(L("Build"))
  }
}
struct WhatsNewList: View {
  @State private var expanded: Set<Int> = [0]

  // The core separates headings and bullets. Render GitHub's inline links
  // while keeping local file paths and app-launch URLs as ordinary text.
  static func note(_ source: String) -> AttributedString {
    var result = (try? AttributedString(markdown: source, options: .init(interpretedSyntax: .inlineOnlyPreservingWhitespace)))
      ?? AttributedString(source)
    for run in result.runs {
      if let url = run.link, url.scheme?.lowercased() != "https" || (url.host ?? "").isEmpty || url.user != nil || url.password != nil {
        result[run.range].link = nil
      }
    }
    return result
  }

  var body: some View {
    let releases = Core.get("whatsnew").a
    if releases.isEmpty { Text(L("No release notes available.")).foregroundStyle(.secondary) }
    ForEach(releases.indices, id: \.self) { k in
      let r = releases[k]
      DisclosureGroup("v" + r["version"].s + "   " + r["published"].s, isExpanded: Binding(
        get: { expanded.contains(k) },
        set: { if $0 { expanded.insert(k) } else { expanded.remove(k) } }
      )) {
        VStack(alignment: .leading, spacing: 4) {
          ForEach(r["notes"].a.indices, id: \.self) { n in
            let line = r["notes"][n]
            let note = Text(Self.note(line["text"].s))
            switch line["kind"].s {
            case "heading": note.font(.headline).padding(.top, 4)
            case "bullet": HStack(alignment: .firstTextBaseline) { Text("•"); note }
            default: note
            }
          }
        }
        .fixedSize(horizontal: false, vertical: true).textSelection(.enabled).frame(maxWidth: .infinity, alignment: .leading)
      }
    }
  }
}
struct WhatsNewSheet: View {
  @Environment(\.dismiss) private var dismiss
  var body: some View {
    VStack(alignment: .leading) {
      HStack { Text(L("What's new")).font(.title2.weight(.semibold)); Spacer(); Button(L("Done")) { dismiss() }.keyboardShortcut(.defaultAction) }
      Form { WhatsNewList() }.formStyle(.grouped)
    }
    .padding(20).frame(width: 560, height: 520)
  }
}

// ---------------------------------------------------------------- Report a problem (Send logs)
struct ReportPage: View {
  @EnvironmentObject var store: Store
  @State private var note = ""
  var body: some View {
    Form {
      Section {
        Text(L("Report a problem: your note and the game's log go to the developer. Nothing else on your Mac is read.")).foregroundStyle(.secondary)
        TextEditor(text: $note).frame(minHeight: 160).font(.body)
        HStack {
          Spacer()
          Button(store.app["sending"].b ? L("Sending...") : L("Send logs")) { Core.act("report", ["s": note]); note = "" }
            .buttonStyle(.borderedProminent).disabled(store.app["sending"].b)
        }
      }
      Section {
        Text(L("GameCube adapter: plug it in before starting the game; Melee Unlocked reads it directly, with no driver to install.")).foregroundStyle(.secondary)
        HStack {
          Button(L("Open the game folder")) { Core.open(store.app["dir"].s) }
          Button(L("GitHub issues")) { Core.open("https://github.com/hero88go/melee-unlocked/issues") }
          Button(L("Community Discord")) { Core.open("https://discord.gg/nw9h5uj4K9") }
        }
      }
    }
    .formStyle(.grouped)
    .navigationTitle(L("Report a problem"))
  }
}
