// SPDX-License-Identifier: GPL-2.0-or-later
// In-process native UI checks. The NSWindows are detached and never shown.
// Read accessibility data only from each fixture's own view hierarchy.
import AppKit
import SwiftUI

@MainActor
enum LayoutTests {
  static let store = Store.shared
  static var failures = 0, checked = 0, pressed = 0, bound = 0
  static var destination = URL(fileURLWithPath: "")
  static var short = false
  static var sizes = [CGSize(width: 1040, height: 620), CGSize(width: 2560, height: 1440)]

  final class Measure {
    var size = CGSize.zero
  }
  struct Element {
    var role: String
    var label: String
    var node: NSAccessibilityProtocol
  }

  static func children(_ root: NSView) -> [Element] {
    var nodes = [Element]()
    var seen = Set<ObjectIdentifier>()
    func visit(_ item: Any) {
      guard let node = item as? NSAccessibilityProtocol,
            seen.insert(ObjectIdentifier(node)).inserted, seen.count <= 2000 else { return }
      let role = node.accessibilityRole()?.rawValue ?? ""
      let label = node.accessibilityLabel() ?? node.accessibilityTitle() ?? node.accessibilityHelp() ?? ""
      if !role.isEmpty { nodes.append(Element(role: role, label: label, node: node)) }
      for child in node.accessibilityChildren() ?? [] { visit(child) }
      if let view = node as? NSView { for child in view.subviews { visit(child) } }
    }
    visit(root)
    return nodes
  }

  static func capture(_ view: NSView, name: String) {
    let bounds = view.bounds
    guard let layer = view.layer, let bitmap = CGContext(data: nil, width: Int(bounds.width),
          height: Int(bounds.height), bitsPerComponent: 8, bytesPerRow: 0,
          space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)
    else { print("FAIL bitmap", name); failures += 1; return }
    bitmap.translateBy(x: 0, y: bounds.height)
    bitmap.scaleBy(x: 1, y: -1)
    view.effectiveAppearance.performAsCurrentDrawingAppearance {
      Screenshots.flattenGlass(view)
      bitmap.setFillColor(NSColor.windowBackgroundColor.cgColor)
      bitmap.fill(bounds)
      layer.render(in: bitmap)
    }
    guard let image = bitmap.makeImage(),
          let png = NSBitmapImageRep(cgImage: image).representation(using: .png, properties: [:]),
          png.count > 5000 else { print("FAIL empty bitmap", name); failures += 1; return }
    do { try png.write(to: destination.appendingPathComponent(name + ".png")) }
    catch { print("FAIL saving", name); failures += 1 }
  }

  static func exercise(_ nodes: [Element], _ name: String) {
    let target: String
    let state: () -> Bool
    if name.hasSuffix("-build") {
      target = "Update automatically"
      state = { store.app["versions"]["auto_update"].b }
    } else if name.hasSuffix("-game") {
      target = "Save my replays"
      state = { store.app["options"]["save_replays"].b }
    } else if name.hasSuffix("-settings") {
      target = "Unlock all"
      state = { SettingsStore.shared.values["unlock_all"] == 1 }
    } else { return }
    // In a detached SwiftUI form, the labels and switches are separate
    // views. Find the actual right-column switches in their visual order.
    let switches = nodes.compactMap { $0.node as? NSSwitch }.filter {
      $0.convert($0.bounds, to: nil).midX > 300
    }.sorted { $0.convert($0.bounds, to: nil).midY > $1.convert($1.bounds, to: nil).midY }
    let index = name.hasSuffix("-game") ? 2 : 0
    guard switches.indices.contains(index) else {
      print("FAIL switch missing", name, target, switches.count)
      failures += 1
      return
    }
    let action = switches[index]
    let initial = state()
    for wanted in [!initial, initial] {
      action.state = wanted ? .on : .off
      if !action.sendAction(action.action, to: action.target) { print("FAIL press", name, target); failures += 1; break }
      RunLoop.main.run(until: Date().addingTimeInterval(0.025))
      if state() != wanted { print("FAIL changed state", name, target, wanted); failures += 1; break }
      print("PRESS", name, target, wanted)
      pressed += 1
    }
  }

  static func widgets() {
    store.page = .game
    let model = SettingsStore.shared
    for row in SettingsCatalog.rows {
      autoreleasepool {
        let name = "widget-\(row.group)-\(row.key)"
        let control = SettingControl(row: row)
        let host = NSHostingView(rootView: Form { control }.formStyle(.grouped)
          .environmentObject(store).frame(width: 620, height: 160))
        let window = NSWindow(contentRect: CGRect(x: 0, y: 0, width: 620, height: 160),
                              styleMask: [.borderless], backing: .buffered, defer: false)
        window.isReleasedWhenClosed = false
        window.ignoresMouseEvents = true
        window.contentView = host
        defer { window.contentView = nil; window.close() }
        host.layoutSubtreeIfNeeded()
        RunLoop.main.run(until: Date().addingTimeInterval(0.04))
        let nodes = children(host)
        let before = model.value(row)
        let desired = before == row.max ? row.min : row.max
        var ok = false
        var usedBinding = false
        if row.isSwitch, let action = nodes.compactMap({ $0.node as? NSSwitch }).first {
          action.state = desired == 0 ? .off : .on
          ok = action.sendAction(action.action, to: action.target)
        } else if let choices = row.choices {
          if let action = nodes.compactMap({ $0.node as? NSPopUpButton }).first, let menu = action.menu {
            // A SwiftUI picker populates its menu lazily. Ask its delegate
            // to supply the items, without opening or tracking the menu.
            menu.delegate?.menuNeedsUpdate?(menu)
            menu.update()
            let index = menu.indexOfItem(withTitle: L(choices[desired - row.min]))
            if index >= 0 {
              menu.performActionForItem(at: index)
              ok = true
            } else if menu.items.isEmpty && action.isEnabled && control.binding.wrappedValue == before {
              // SwiftUI does not materialize some menus until opened. Keep
              // them closed and count the actual Picker binding separately.
              control.binding.wrappedValue = desired
              usedBinding = true
              ok = true
            } else { print("Missing menu item", name, menu.items.map(\.title)) }
          } else { print("Missing popup", name) }
        } else if let action = nodes.compactMap({ $0.node as? NSSlider }).first {
          action.doubleValue = desired == row.max ? action.maxValue : action.minValue
          ok = action.sendAction(action.action, to: action.target)
        }
        RunLoop.main.run(until: Date().addingTimeInterval(0.025))
        if row.key.hasPrefix("!") { store.refresh() }
        model.load()
        checked += 1
        if !ok || model.value(row) != desired {
          print("FAIL", name, "wanted", desired, "got", model.value(row), "action", ok)
          failures += 1
        } else if usedBinding { print("BIND", name, desired); bound += 1 }
        else { print("PRESS", name, desired); pressed += 1 }
        guard !window.isVisible else { exit(3) }
      }
    }
  }

  static func embeddedSettings() {
    // Exercise the NSView handed to the Qt launcher without activating Qt
    // or starting a launcher session. The first lobby does not use chat.
    let raw = muEmbedSettings()
    let host = Unmanaged<NSView>.fromOpaque(raw).takeUnretainedValue()
    let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 720, height: 562),
                          styleMask: [.borderless], backing: .buffered, defer: false)
    window.isReleasedWhenClosed = false
    window.ignoresMouseEvents = true
    window.appearance = NSAppearance(named: .darkAqua)
    host.wantsLayer = true
    window.contentView = host
    defer { window.contentView = nil; window.close(); muEmbedRelease(raw) }
    for _ in 0..<3 {
      host.layoutSubtreeIfNeeded()
      host.displayIfNeeded()
      RunLoop.main.run(until: Date().addingTimeInterval(0.04))
    }
    CATransaction.flush()
    let nodes = children(host)
    guard !window.isVisible, store.embedded, store.lobby.isNull, !store.app["options"]["lobby_beta"].b,
          store.app["dir"].s == ProcessInfo.processInfo.environment["HOME"],
          store.app["playing"].v is NSNumber, store.app["skin_color"].i() == 0x4C5FD5,
          host.bounds.width == 720, host.bounds.height == 562 else { print("FAIL embedded state"); exit(3) }
    checked += 1
    capture(host, name: "embedded-settings")
    exercise(nodes, "embedded-settings")
    guard !window.isVisible else { exit(3) }
  }

  static func draw<V: View>(_ view: V, size: CGSize, dark: Bool, name: String, save: Bool, interactive: Bool) {
    autoreleasepool {
      let measure = Measure()
      let measured = view.environmentObject(store)
        .environment(\.controlActiveState, .key)
        .onGeometryChange(for: CGSize.self, of: { $0.size }) { measure.size = $0 }
        .frame(width: size.width, height: size.height)
      let host = NSHostingView(rootView: measured)
      host.wantsLayer = true
      let window = NSWindow(contentRect: CGRect(origin: .zero, size: size), styleMask: [.borderless],
                            backing: .buffered, defer: false)
      window.isReleasedWhenClosed = false
      window.ignoresMouseEvents = true
      window.appearance = NSAppearance(named: dark ? .darkAqua : .aqua)
      window.contentView = host
      defer { window.contentView = nil; window.close() }
      for _ in 0..<3 {
        host.layoutSubtreeIfNeeded()
        host.displayIfNeeded()
        RunLoop.main.run(until: Date().addingTimeInterval(short ? 0.04 : 0.012))
      }
      CATransaction.flush()
      guard !window.isVisible else { exit(3) }
      let nodes = interactive ? children(host) : []
      let got = measure.size
      let overflow = got.width > size.width + 1 || got.height > size.height + 1
      if got.width < 1 || got.height < 1 || overflow {
        print("FAIL size", name, got)
        failures += 1
      }
      checked += 1
      print("LAYOUT", name, Int(got.width), Int(got.height), "ax", nodes.count)
      if save { capture(host, name: name) }
      if interactive { exercise(nodes, name) }
      guard !window.isVisible else { exit(3) }
    }
  }

  static func run(into directory: URL, mode: String) {
    _ = NSApplication.shared
    NSApp.setActivationPolicy(.prohibited)
    setbuf(stdout, nil)
    destination = directory
    short = mode == "quick" || mode == "localized"
    fixture_prepare()
    store.showWhatsNew = true
    store.app = Core.get("app_snapshot")
    SettingsStore.shared.load()
    guard store.app["dir"].s == ProcessInfo.processInfo.environment["HOME"] else { exit(2) }
    // Qt requests a smaller settings snapshot after the host is attached.
    let languages = store.app["languages"].a.map { $0["code"].s }
    guard languages.count == 9, Set(languages).count == 9 else { exit(2) }
    let invite: [String: Any] = ["user": "kirbo", "name": "Kirbo", "expanded": false,
                                 "messages": [["invite": "TEST", "at": Date().timeIntervalSince1970]]]
    if mode == "embedded" {
      embeddedSettings()
      store.lobby = J(["chat": ["signed_in": true, "loaded": true], "dms": [invite]])
      for language in languages {
        Lang.load(code: language)
        for width in [180, 208, 279, 344] {
          store.answeredInvites = []
          let name = "embedded-invite-\(language)-\(width)"
          draw(EmbeddedChat(rail: false), size: CGSize(width: width, height: 166), dark: true,
               name: name, save: true, interactive: false)
          guard let shown = PartyInvitation.latest(store.lobby, answered: []) else { exit(4) }
          var calls: [String] = []
          let record: (String, String) -> Void = { calls.append($0 + "-" + $1) }
          let accept = width > 208
          InviteBanner.answer(shown, in: store, accepting: accept, join: record)
          InviteBanner.answer(shown, in: store, accepting: true, join: record)
          if calls != (accept ? ["TEST-Kirbo"] : []) || store.answeredInvites != [shown.key] {
            print("FAIL invitation handler", name)
            failures += 1
          } else { print("HANDLER", name, accept ? "Accept" : "Decline", "repeat ignored") }
        }
      }
      print("TOTAL", checked, "embedded views", pressed, "actions", failures, "failures")
      if failures != 0 || pressed != 2 || checked != 1 + languages.count * 4 { exit(1) }
      return
    }
    if mode == "widgets" {
      widgets()
      print("TOTAL", checked, "detached controls", pressed, "actions", bound, "picker bindings", failures, "failures")
      if failures != 0 || checked == 0 { exit(1) }
      return
    }
    if mode == "quick" {
      draw(ChatPicker { _ in }, size: CGSize(width: 330, height: 428), dark: true, name: "picker", save: true, interactive: false)
    }
    let app = store.app.raw
    let me: [String: Any] = ["name": "LINUXTESTER", "code": "LINUXTESTER", "you": true,
                             "tier": 2, "rating": 1612, "main": -1]
    let friend: [String: Any] = ["name": "Kirbo", "code": "kirbo", "friend": true, "in_match": true,
                                 "main": 4, "tier": 4, "rating": 2004]
    let other: [String: Any] = ["name": "Sandy", "code": "sandy", "tier": 3, "rating": 1712, "main": -1]
    let room: [String: Any] = ["name": "A long room name for friends", "code": "ROOM01", "host": "Rival",
                              "mode": 2, "native_mode": "ffa", "rules": "Standard", "players": 2, "size": 6, "supported": true]
    let guest: [String: Any] = ["known": true, "rooms": [room], "online": 128, "waiting": [19, 7, 4],
                                "me_known": false, "chat": ["signed_in": false], "party": ["active": false]]
    let roster = guest.merging(["me": me, "me_known": true, "me_tier": 2, "me_wins": 7, "me_losses": 5,
                                "me_matches": 12, "players_known": true, "players": [friend, me, other]]) { _, new in new }
    let live: [[String: Any]] = [
      ["a": [other, friend], "b": [me, other], "what": "Doubles", "game": "Game 3", "code": "D", "kind": 2, "viewers": 35],
      ["a": [other], "b": [me], "what": "Ranked", "code": "R", "kind": 0, "viewers": 10]]
    for code in languages where short ? mode == "localized" || code == "en" : mode == "all" || mode == code {
      Lang.load(code: code)
      if code != "en" && Lang.table.isEmpty { print("FAIL language", code); failures += 1; continue }
      for dark in [false, true] where !short || !dark {
        let appearance = dark ? "dark" : "light"
        for (index, size) in sizes.enumerated() where !short || index == 0 {
          let suffix = index == 0 ? "small" : "large"
          let prefix = "\(code)-\(appearance)-\(suffix)"
          let interactive = code == "en" && !dark && index == 0
          let save = index == 0 && (short || ["en", "de", "ru", "ja"].contains(code))
          let panel = index == 0 ? CGSize(width: 720, height: 520) : CGSize(width: 1180, height: 900)
          store.page = .game
          draw(SettingsWindow(), size: panel, dark: dark, name: prefix+"-settings", save: save, interactive: interactive)
          for group in SettingsCatalog.shown where !short {
            draw(SettingsPage(group: group), size: CGSize(width: panel.width-231, height: panel.height),
                 dark: dark, name: prefix+"-settings-\(group)", save: save && group == 9, interactive: false)
          }
          for section in ["play", "play-guest", "spectate", "game", "replays", "mods", "build", "report"]
              where !short || ["play", "play-guest", "spectate", "game", "build"].contains(section) {
            if section == "play-guest" || section == "play" || section == "spectate" {
              var state = app
              // Plain model data only. Never start a session or request a login code.
              let populated = section != "play-guest"
              if populated { state["yougame"] = me.merging(["signed_in": true]) { _, new in new } }
              var data = populated ? roster.merging(["chat": ["signed_in": true, "loaded": true]]) { _, new in new } : guest
              if section == "play" {
                data["chat"] = ["signed_in": true, "loaded": true, "lines": [
                  ["name":"Kirbo", "id":"test", "sender":"kirbo", "main":-1, "body":"Hello :wave: :fox: :walter: :bailey:", "at":Date().timeIntervalSince1970]
                ]]
              }
              if section == "spectate" { data["live"] = live }
              if section == "play" && dark { data["dms"] = [invite] }
              store.lobby = J(data)
              store.app = J(state)
            }
            store.page = Page(rawValue: section) ?? .play
            let name = prefix + "-mac-" + section
            draw(StyleRoot(), size: size, dark: dark, name: name,
                 save: save && (short || ["play", "play-guest", "spectate", "game"].contains(section)), interactive: interactive)
          }
        }
      }
    }
    print("TOTAL", checked, "detached views", pressed, "presses", failures, "failures")
    if failures != 0 || checked == 0 { exit(1) }
  }
}
