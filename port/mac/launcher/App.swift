// The window, its sidebar and toolbar, the menu bar's commands, and the hidden page captures.
// SPDX-License-Identifier: GPL-2.0-or-later
import AppKit
import QuartzCore
import SwiftUI

struct MeleeUnlockedApp: App {
  @NSApplicationDelegateAdaptor(AppDelegate.self) var delegate
  @StateObject private var store = Store.shared
  var body: some Scene {
    Window("Melee Unlocked", id: "main") {
      StyleRoot().environmentObject(store)
        .frame(minWidth: 1040, minHeight: 620)
    }
    .defaultSize(width: 1240, height: 780)
    .commands { LauncherCommands(store: store) }
    // A conversation in a window of its own (any chat's window button): it goes anywhere on the screen.
    WindowGroup(L("Chat"), id: "chat", for: String.self) { $channel in
      ChatWindowView(channel: channel ?? kAll).environmentObject(store)
    }
    .defaultSize(width: 380, height: 520)
    // The launcher's settings (SettingsWindow.swift): Melee Unlocked > Settings... (⌘,), as every Mac app.
    Settings {
      SettingsWindow().environmentObject(store).frame(minWidth: 720, minHeight: 520)
    }
  }
}

final class AppDelegate: NSObject, NSApplicationDelegate {
  func applicationDidFinishLaunching(_ n: Notification) { MainActor.assumeIsolated { Store.shared.start() } }
  func applicationShouldTerminateAfterLastWindowClosed(_ app: NSApplication) -> Bool { true }
  func applicationWillTerminate(_ n: Notification) {
    mu_shutdown()
    if mu_restart_requested() != 0 { mu_restart_self(CommandLine.argc, CommandLine.unsafeArgv) }
  }
  // meleeunlocked://play/<mode> links (Walter's Play buttons) arrive as Apple Events on the Mac.
  static func playLink(_ url: URL) -> String? {
    let link = url.absoluteString.lowercased()
    switch link {
    case "meleeunlocked://play/ranked", "meleeunlocked://play/unranked",
         "meleeunlocked://play/doubles", "meleeunlocked://play/ranked-doubles", "meleeunlocked://play/friends":
      return link
    default: return nil
    }
  }
  func application(_ app: NSApplication, open urls: [URL]) {
    MainActor.assumeIsolated {
      for url in urls {
        if let link = Self.playLink(url) { Core.act("link", ["s": link]) }
      }
    }
  }
}

struct LauncherCommands: Commands {
  @ObservedObject var store: Store
  @Environment(\.openSettings) private var openSettings
  @Environment(\.openWindow) private var openWindow
  var body: some Commands {
    CommandGroup(replacing: .newItem) {
      Button(L("Open replay...")) { openReplay() }.keyboardShortcut("o", modifiers: [.command])
    }
    // The sidebar's pages in its order: Command+1 to Command+6.
    CommandMenu(L("Go")) {
      ForEach(Array(Page.shortcuts.enumerated()), id: \.element) { n, page in
        Button(page.title) { store.page = page; openWindow(id: "main"); store.refresh() }
          .keyboardShortcut(KeyEquivalent(Character(String(n + 1))), modifiers: [.command])
      }
      Divider()
      // Always enabled: the menu bar learns of a page change too late to disable it by page.
      Button(L("Refresh")) { if store.page == .replays { Core.act("replays_refresh") }; store.refresh() }
        .keyboardShortcut("r", modifiers: [.command])
    }
    CommandMenu(L("Look")) {
      Button(L("Launcher color...")) { LauncherColor.shared.show(store.app["skin_color"].i()) }
      Button(L("Default color")) { Core.act("skin_color", ["n": -1]) }.disabled(!store.app["skin_color_set"].b)
      Divider()
      // Windows' Look menu "Chats": the conversations as windows docked along the bottom, or as tabs bottom right.
      Section(L("Chats")) {
        // Windows' "Chat tabs in the rail": the chat docked bottom right, under the players (dmstyle=1, shared with the
        // Windows style); else under the rooms. Any conversation also opens as a window of its own.
        Toggle(L("Dock the chat bottom right"), isOn: Binding(get: { store.dmStyle == 1 }, set: { Core.act("ini", ["key": "dmstyle", "s": $0 ? "1" : ""]) }))
        Toggle(L("Show chat timestamps"), isOn: Binding(get: { store.chatTimes }, set: { Core.act("ini", ["key": "chattimes", "s": $0 ? "" : "0"]) }))
      }
      Divider()
      Menu(L("Language")) {
        ForEach(store.app["languages"].a.indices, id: \.self) { k in
          let l = store.app["languages"][k]
          Button((l["code"].s == store.app["language"].s ? "✓ " : "") + l["native"].s) { Core.act("language", ["s": l["code"].s]) }
        }
      }
    }
    CommandMenu(L("Game")) {
      Button(L("Play Melee")) { playMelee(store) }.keyboardShortcut("p", modifiers: [.command])
        .disabled(store.app["playing"].b)
      // Find a setting: the settings window with its search ready (as Spotlight: type and it is there).
      Button(L("Find a setting...")) { SettingsFocus.shared.searchFirst = true; openSettings() }.keyboardShortcut("k", modifiers: [.command])
      // The game's own settings panel, kept for every option it has (Windows: More options).
      Button(L("Classic settings...")) { Core.act("settings") }.keyboardShortcut(",", modifiers: [.command, .shift])
      Button(L("Choose skins...")) { Core.act("settings", ["s": "mods"]) }
      Divider()
      Button(L("Open the game folder")) { Core.open(store.app["dir"].s) }
    }
    CommandGroup(replacing: .help) {
      Button(L("Report a problem...")) { store.page = .report }
      Button(L("What's new")) { store.showWhatsNew = true }
      Button(L("Community Discord")) { Core.open("https://discord.gg/nw9h5uj4K9") }
      Button(L("GitHub issues")) { Core.open("https://github.com/hero88go/melee-unlocked/issues") }
    }
  }
}

/// A file dropped anywhere on the window (Windows' dropEvent): a mod download or save goes to the Mods page (on the
/// Mods page every file is a mod); a disc image becomes the disc, once checked as the Windows style checks it.
@MainActor func dropFile(_ path: String, store: Store) {
  let ext = (path as NSString).pathExtension.lowercased()
  let mods = ["zip", "7z", "xdelta", "gci"], discs = ["iso", "gcm", "rvz", "wia"]
  guard mods.contains(ext) || discs.contains(ext) else { return }
  if mods.contains(ext) || store.page == .mods {
    Core.act("mod_install", ["s": path]); store.page = .mods
  } else {
    if ext != "rvz" && ext != "wia" {
      let check = Core.act("verify_iso", ["s": path])
      if !check["ok"].b {
        let a = NSAlert()
        a.messageText = L("This disc can't be used")
        a.informativeText = check["why"].s + "\n\n" + L("Melee Unlocked needs your Melee NTSC 1.02 ISO (a full, unmodified disc image).")
        a.runModal()
        return
      }
    }
    Core.act("choose_disc", ["s": path])
  }
}

/// The system colour panel for the launcher colour; each change is saved (the Windows style's wheel does the same).
@MainActor final class LauncherColor: NSObject {
  static let shared = LauncherColor()
  func show(_ rgb: Int) {
    let p = NSColorPanel.shared
    p.showsAlpha = false
    p.color = NSColor(srgbRed: CGFloat((rgb >> 16) & 255) / 255, green: CGFloat((rgb >> 8) & 255) / 255, blue: CGFloat(rgb & 255) / 255, alpha: 1)
    p.setTarget(self); p.setAction(#selector(changed(_:)))
    p.orderFront(nil)
  }
  @objc func changed(_ p: NSColorPanel) {
    guard let c = p.color.usingColorSpace(.sRGB) else { return }
    let v = Int((c.redComponent * 255).rounded()) << 16 | Int((c.greenComponent * 255).rounded()) << 8 | Int((c.blueComponent * 255).rounded())
    Core.act("skin_color", ["n": v])
  }
}

struct StyleRoot: View {
  @EnvironmentObject var store: Store
  var body: some View {
    ContentView()
    .alert(L("Melee Unlocked stopped with an error. Send the crash report to the developer?"), isPresented: $store.showCrashPrompt) {
      Button(L("Send")) { Core.act("report", ["s": ""]); Core.act("crash_clear"); store.showCrashPrompt = false }
      Button(L("Not now"), role: .cancel) { Core.act("crash_clear") }
    }
    .alert(L("Finish on YouGame"), isPresented: $store.showFriendPrompt) {
      Button(L("View profile")) { Core.open("https://yougame.co/u/" + store.friendProfile) }
      Button(L("Cancel"), role: .cancel) {}
    } message: {
      Text(L("YouGame declined this request in the launcher. Open @{} in your browser and choose Add friend or Accept friend.", replacing: store.friendProfile))
    }
    .alert(L("Update available"), isPresented: $store.showUpdatePrompt) {
      Button(L("Update and restart")) { Core.act("update_install") }
      Button(L("Install updates automatically from now on")) {
        Core.act("auto_update", ["b": true])
        Core.act("update_install")
      }
      Button(L("Not now"), role: .cancel) {}
    } message: {
      Text(String(format: L("Melee Unlocked %@ is available (you have %@). Settings, saves and replays are kept."), store.app["update"]["latest"].s, store.app["version"].s))
    }
    .sheet(isPresented: $store.showWhatsNew) { WhatsNewSheet() }
  }
}

struct ContentView: View {
  @EnvironmentObject var store: Store
  private var accent: Color? {
    guard store.app["skin_color_set"].b else { return nil }
    let c = store.app["skin_color"].i()
    return Color(.sRGB, red: Double(c >> 16) / 255, green: Double(c >> 8 & 255) / 255, blue: Double(c & 255) / 255)
  }
  var body: some View {
    // Reserve the status bar's height outside both columns. The glass
    // sidebar otherwise extends below a safe-area inset and clips the card.
    VStack(spacing: 0) {
      NavigationSplitView {
        Sidebar().navigationSplitViewColumnWidth(min: 190, ideal: 220, max: 300)
      } detail: {
        // A minimum here counts the sidebar's width twice on macOS 26.
        PageView(page: store.page).frame(minWidth: 0, maxWidth: .infinity)
      }
      StatusBar()
    }
    .tint(accent)
    .overlay(alignment: .top) { ToastView() }
    .toolbar {
      ToolbarItem(placement: .primaryAction) {
        Button { playMelee(store) } label: { Label(store.app["playing"].b ? L("Running") : L("Play Melee"), systemImage: "play.fill") }
          .buttonStyle(.borderedProminent).disabled(store.app["playing"].b)
          .help(L("Start Melee (every mode, online too, from its own menus)"))
      }
      ToolbarItem(placement: .primaryAction) {
        SettingsLink { Label(L("Settings"), systemImage: "gearshape") }.help(L("Settings"))
      }
    }
    .onDrop(of: [.fileURL], isTargeted: nil) { items in
      guard items.count == 1 else { return false }
      _ = items[0].loadObject(ofClass: URL.self) { url, _ in
        if let url, url.isFileURL { DispatchQueue.main.async { MainActor.assumeIsolated { dropFile(url.path, store: Store.shared) } } }
      }
      return true
    }
  }
}

struct PageView: View {
  let page: Page
  var body: some View {
    switch page {
    case .play: PlayPage()
    case .spectate: SpectatePage()
    case .game: GamePage()
    case .replays: ReplaysPage()
    case .mods: ModsPage()
    case .build: BuildPage()
    case .report: ReportPage()
    }
  }
}

// Give each row its own full-width native target. Navigation should not
// depend on List selection or whether the online lobby has loaded.
struct NativeButtonTarget: NSViewRepresentable {
  let identifier: String
  let label: String
  var selected = false
  let choose: () -> Void

  final class RowButton: NSButton {
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }
  }
  final class Target: NSObject {
    var choose: () -> Void = {}
    @objc func press(_ sender: NSButton) { choose() }
  }
  func makeCoordinator() -> Target { Target() }
  func makeNSView(context: Context) -> NSButton {
    let button = RowButton(title: "", target: context.coordinator, action: #selector(Target.press(_:)))
    button.isBordered = false
    button.setButtonType(.momentaryChange)
    button.focusRingType = .exterior
    button.setContentHuggingPriority(.defaultLow, for: .horizontal)
    return button
  }
  func updateNSView(_ button: NSButton, context: Context) {
    button.identifier = NSUserInterfaceItemIdentifier(identifier)
    button.setAccessibilityLabel(label)
    button.setAccessibilitySelected(selected)
    context.coordinator.choose = choose
  }
}

struct Sidebar: View {
  @EnvironmentObject var store: Store

  private func group(_ title: String, _ pages: [Page]) -> some View {
    VStack(alignment: .leading, spacing: 1) {
      Text(title).font(.caption.bold()).foregroundStyle(.secondary).padding(.horizontal, 6)
      ForEach(pages) { p in
        let current = store.page == p
        HStack(spacing: 8) {
          Image(systemName: p.symbol).frame(width: 20)
          Text(p.title).lineLimit(1)
          Spacer(minLength: 0)
          if p == .spectate, !store.lobby["live"].a.isEmpty {
            Text(String(store.lobby["live"].a.count)).font(.caption)
          }
        }
        .padding(.horizontal, 9).frame(maxWidth: .infinity, minHeight: 32)
        .foregroundStyle(current ? Color.white : Color.primary)
        .background(current ? Color.accentColor : Color.clear, in: RoundedRectangle(cornerRadius: 8))
        .accessibilityHidden(true)
        .overlay {
          NativeButtonTarget(identifier: "sidebar." + p.rawValue, label: p.title, selected: current) {
            store.page = p
            store.refresh()
          }.frame(maxWidth: .infinity, maxHeight: .infinity)
        }
      }
    }
  }
  var body: some View {
    VStack(spacing: 0) {
      ScrollView {
        VStack(alignment: .leading, spacing: 14) {
          group(L("Online"), [.play, .spectate])
          group("Melee", [.game, .replays, .mods, .build])
          group(L("Help"), [.report])
        }.padding(8)
      }.frame(minHeight: 330)
      // Bailey takes what the window leaves under the pages (as on the Windows sidebar): smaller in a shorter
      // window, gone when there is no room, never taller than 130 points.
      GeometryReader { g in RailPicture(height: min(130, g.size.height)).frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .bottom) }
        .frame(minHeight: 0, maxHeight: 140)
      AccountCard().padding(10)
    }
    .frame(maxWidth: .infinity)
  }
}

/// Bailey (or your own picture) above your account card, as on the Windows launcher's sidebar; a click changes her.
struct RailPicture: View {
  @EnvironmentObject var store: Store
  let height: CGFloat
  var body: some View {
    let dir = store.app["dir"].s
    let _ = store.railVersion
    if height >= 50, let img = Rail.image(dir) {
      Image(nsImage: img).resizable().interpolation(.high).scaledToFit().frame(maxWidth: 150, maxHeight: height)
        .frame(maxWidth: .infinity)
        .contentShape(Rectangle())
        .onTapGesture { menu(dir) }   // a click: the Windows launcher's menu on her
        .help(L("Choose a picture..."))
    }
  }
}

extension RailPicture {
  func menu(_ dir: String) {
    let m = NSMenu()
    let choose = NSMenuItem(title: L("Choose a picture..."), action: nil, keyEquivalent: ""); m.addItem(choose)
    let back = NSMenuItem(title: L("Bring back Bailey"), action: nil, keyEquivalent: "")
    if Rail.customPath(dir) != nil { m.addItem(back) }
    let target = MenuTarget(); choose.target = target; back.target = target
    choose.action = #selector(MenuTarget.pick(_:)); back.action = #selector(MenuTarget.pick(_:))
    choose.tag = 1; back.tag = 2
    m.popUp(positioning: nil, at: NSEvent.mouseLocation, in: nil)
    if target.picked == 1, Rail.choose(dir) { store.railVersion += 1 }
    if target.picked == 2 { Rail.bringBack(dir); store.railVersion += 1 }
  }
}
final class MenuTarget: NSObject {
  var picked = 0
  @objc func pick(_ item: NSMenuItem) { picked = item.tag }
}

/// Your YouGame account at the foot of the sidebar: you, your rank and your mains; else sign in by code.
struct AccountCard: View {
  @EnvironmentObject var store: Store
  @State private var mains = false
  var body: some View {
    let l = store.lobby, account = store.sidebarAccount
    VStack(alignment: .leading, spacing: 8) {
      HStack(spacing: 10) {
        if account.signedIn {
          Button { mains = true } label: { Avatar(main: account.main, name: account.name, size: 32) }.buttonStyle(.plain).disabled(!account.hasProfile).help(L("Your mains"))
          VStack(alignment: .leading, spacing: 1) {
            Text(account.name).font(.headline).lineLimit(1)
            Text(account.code.isEmpty ? L("Connected") : account.code).font(.caption).foregroundStyle(.secondary).lineLimit(1)
          }
          Spacer()
          if account.hasProfile { TierBadge(tier: l["me_tier"].i(-1), size: 22) }
        } else {
          Image(systemName: "person.crop.circle").font(.title2).foregroundStyle(.secondary)
          VStack(alignment: .leading, spacing: 1) {
            Text(account.title).font(.headline).lineLimit(1)
            Text(account.subtitle).font(.caption).foregroundStyle(.secondary).lineLimit(2)
              .help(account.subtitle)
          }
          Spacer(minLength: 0)
          if account.busy {
            ProgressView().controlSize(.small)
          } else {
            Button(L("Sign in")) { Core.act("yg_connect") }.controlSize(.small)
          }
        }
      }
      .padding(8).frame(maxWidth: .infinity, alignment: .leading).background(.quaternary.opacity(0.5), in: RoundedRectangle(cornerRadius: 8))
      .contentShape(Rectangle())
      .contextMenu { if account.signedIn { Button(L("Open my YouGame page")) { Core.act("yg_page") }; Button(L("Sign out")) { Core.act("yg_disconnect") } } }
    }
    .sheet(isPresented: $mains) { MainsSheet() }
  }
}

/// The bottom bar (the Windows status line): accounts, mods, version, the YouGame extension, language and updates.
struct StatusBar: View {
  @EnvironmentObject var store: Store
  var body: some View {
    let a = store.app
    VStack(spacing: 0) {
      Divider()
      HStack(spacing: 14) {
        Menu {
          Text(a["slippi"]["message"].s)
          let saved = Core.get("slippi").a
          ForEach(saved.indices, id: \.self) { k in
            Button((saved[k]["current"].b ? "✓ " : "") + saved[k]["name"].s + "  (" + saved[k]["code"].s + ")") { Core.act("slippi_use", ["s": saved[k]["uid"].s]) }
          }
          if saved.isEmpty { Text(L("No Slippi account yet")) }
          Divider()
          Button(L("Use the Slippi Launcher's account")) { Core.act("slippi_launcher") }.disabled(!a["slippi"]["has_own"].b)
          Button(L("Show my account")) { store.page = .game }
        } label: { dotLabel("Slippi", a["slippi"]["ok"].b ? a["slippi"]["code"].s : L("Sign in"), ok: a["slippi"]["ok"].b) }
        .menuStyle(.borderlessButton).fixedSize()
        Menu {
          if a["yougame"]["signed_in"].b {
            Button(L("Open YouGame")) { Core.act("yg_page") }
            Button(L("Disconnect (switch account)")) { Core.act("yg_disconnect") }
          } else {
            Button(L("Connect with a code")) { Core.act("yg_connect") }
            Button(L("Use the YouGame app")) { Core.act("yg_app") }
          }
        } label: { dotLabel("YouGame", a["yougame"]["signed_in"].b ? (a["yougame"]["code"].s.isEmpty ? a["yougame"]["name"].s : a["yougame"]["code"].s) : L("Connect"), ok: a["yougame"]["signed_in"].b) }
        .menuStyle(.borderlessButton).fixedSize()
        Button { store.page = .mods } label: { dotLabel(L("Mods"), a["mods_summary"].s.replacingOccurrences(of: "Mods: ", with: ""), ok: !a["mods_summary"].s.contains("none")) }
          .buttonStyle(.plain)
        Text(a["version"].s).foregroundStyle(.secondary)
        Text(store.app["status"].s).foregroundStyle(.secondary).lineLimit(1).truncationMode(.tail).layoutPriority(-1)
        Spacer(minLength: 0)
        Toggle(L("Launch with YouGame extension"), isOn: Binding(get: { a["options"]["yg_extension"].b }, set: { Core.act("option", ["s": "yg_extension", "b": $0]) }))
          .toggleStyle(.checkbox)
        Button { Core.act("update_press") } label: { Label(a["update"]["button"].s.isEmpty ? L("Check for updates") : L(a["update"]["button"].s), systemImage: "arrow.down.circle") }
          .buttonStyle(.link).disabled(!a["update"]["enabled"].b)
      }
      .font(.callout).padding(.horizontal, 14).padding(.vertical, 6)
      // Never wider than the window: the line gives way (its status text first) instead of widening the page.
      .frame(minWidth: 0, maxWidth: .infinity, alignment: .leading).clipped()
    }
    .background(.bar)
  }
  func dotLabel(_ title: String, _ value: String, ok: Bool) -> some View {
    HStack(spacing: 5) {
      Circle().fill(ok ? Color.green : Color.secondary).frame(width: 7, height: 7)
      Text(title).foregroundStyle(.secondary)
      Text(value).lineLimit(1)
    }
  }
}

struct ToastView: View {
  @EnvironmentObject var store: Store
  var body: some View {
    if !store.toast.isEmpty {
      Text(store.toast).padding(.horizontal, 14).padding(.vertical, 8)
        .background(.regularMaterial, in: Capsule()).shadow(radius: 4).padding(.top, 8)
        .transition(.move(edge: .top).combined(with: .opacity))
    }
  }
}

/// Render a test page into an offscreen bitmap without ordering a window.
@MainActor
enum Screenshots {
  // A detached window has no desktop behind its glass. The glass compositor
  // emits a solid mask when asked to render into a bitmap. Keep the actual
  // sidebar's content layer and use an opaque background for this capture.
  static func flattenGlass(_ view: NSView) {
    #if compiler(>=6.2)
    if #available(macOS 26.0, *), let glass = view as? NSGlassEffectView,
       let container = glass.layer, let content = glass.contentView?.layer {
      var branch = content
      while let parent = branch.superlayer, parent !== container { branch = parent }
      if branch.superlayer === container {
        for child in container.sublayers ?? [] where child !== branch { child.isHidden = true }
        container.backgroundColor = NSColor.windowBackgroundColor.cgColor
        container.cornerRadius = glass.cornerRadius
      }
    }
    #endif
    for child in view.subviews { flattenGlass(child) }
  }

  static func run(into dir: URL) {
    _ = NSApplication.shared
    NSApp.setActivationPolicy(.prohibited)
    try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    let store = Store.shared
    store.start()
    print("Initial launcher page: " + store.page.rawValue)
    for _ in 0..<20 { RunLoop.main.run(until: Date().addingTimeInterval(0.1)); store.tick() }
    let bounds = NSRect(x: 0, y: 0, width: 1180, height: 760)
    for page in Page.allCases {
      store.page = page
      store.refresh()
      let view = StyleRoot().environmentObject(store).environment(\.controlActiveState, .key)
        .frame(width: bounds.width, height: bounds.height)
      let host = NSHostingView(rootView: view)
      host.wantsLayer = true
      let window = NSWindow(contentRect: bounds, styleMask: [.borderless],
                            backing: .buffered, defer: false)
      window.isReleasedWhenClosed = false
      window.ignoresMouseEvents = true
      window.title = "Melee Unlocked"
      window.appearance = NSAppearance(named: .aqua)
      window.contentView = host
      for _ in 0..<10 {
        host.layoutSubtreeIfNeeded()
        host.displayIfNeeded()
        RunLoop.main.run(until: Date().addingTimeInterval(0.05))
      }
      precondition(!window.isVisible)
      CATransaction.flush()
      guard let layer = host.layer, let bitmap = CGContext(data: nil, width: Int(bounds.width * 2),
          height: Int(bounds.height * 2), bitsPerComponent: 8, bytesPerRow: 0,
          space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)
      else { fatalError("Could not create a bitmap for \(page.rawValue)") }
      // cacheDisplay drops the vibrancy and compositing layers used by
      // navigation split views, including the whole sidebar on macOS 26.
      bitmap.translateBy(x: 0, y: bounds.height * 2)
      bitmap.scaleBy(x: 2, y: -2)
      host.effectiveAppearance.performAsCurrentDrawingAppearance {
        flattenGlass(host)
        bitmap.setFillColor(NSColor.windowBackgroundColor.cgColor)
        bitmap.fill(bounds)
        layer.render(in: bitmap)
      }
      guard let image = bitmap.makeImage(),
            let png = NSBitmapImageRep(cgImage: image).representation(using: .png, properties: [:])
      else { fatalError("Could not encode \(page.rawValue)") }
      try! png.write(to: dir.appendingPathComponent(page.rawValue + ".png"))
      window.close()
    }
    mu_shutdown()
  }
}
