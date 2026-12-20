// SPDX-License-Identifier: GPL-2.0-or-later
import AppKit
import SwiftUI

@MainActor
func testSidebar() {
  _ = NSApplication.shared
  NSApp.setActivationPolicy(.prohibited)
  setbuf(stdout, nil)
  let env = ProcessInfo.processInfo.environment
  precondition(env["MELEE_LAUNCHER_TEST_NO_API"] == "1" && env["MELEE_LAUNCHER_TEST_SCRIPT"] == "1")
  precondition(env["MELEE_YOUGAME_SITE"]?.hasPrefix("http://127.0.0.1:") == true)
  mu_init(1, CommandLine.unsafeArgv)
  let store = Store.shared
  store.start()
  store.showWhatsNew = false
  store.showCrashPrompt = false
  store.showUpdatePrompt = false
  precondition(store.page == .game && !store.sidebarAccount.signedIn)
  Core.act("yg_connect")
  for _ in 0..<300 {
    RunLoop.main.run(until: Date().addingTimeInterval(0.05))
    store.tick()
    if store.sidebarAccount.signedIn { break }
  }
  precondition(store.page == .game && store.sidebarAccount.signedIn && !store.lobby["me_known"].b)
  print("PASS approved on Game without loading the lobby")
  // The production player authorization can refuse a friend write
  // even when sign-in, the friend list, and direct messages all work.
  for accept in [false, true] {
    let user = accept ? "guest.two" : "host-one"
    Core.act("friend", ["s": user, "b": accept])
    for _ in 0..<100 {
      RunLoop.main.run(until: Date().addingTimeInterval(0.05))
      store.tick()
      if store.showFriendPrompt { break }
    }
    precondition(store.showFriendPrompt && store.friendProfile == user)
    store.showFriendPrompt = false
    store.tick()
    precondition(!store.showFriendPrompt)
  }
  print("PASS refused friend request and acceptance offer the intended profile once")
  for reason in ["The player didn't approve this.", "The player didn’t approve this."] {
    store.say(reason)
    precondition(store.toast.contains("permissions"))
    store.say(reason + " Or share the room code.")
    precondition(store.toast.contains("Copy code"))
  }
  precondition(socialStatus("Rate limited", fallback: "fallback") == "Rate limited")
  for expected in ["shared a room", "approve this"] {
    Core.act("dm_open", ["player": ["code": "qa-peer", "name": "Peer"]])
    func peer() -> J { Core.get("lobby")["dms"].a.first { $0["user"].s == "qa-peer" } ?? J(nil) }
    for _ in 0..<100 where peer()["loading"].b { RunLoop.main.run(until: Date().addingTimeInterval(0.05)) }
    Core.act("dm_send", ["user": "qa-peer", "s": "Undelivered"])
    for _ in 0..<100 {
      RunLoop.main.run(until: Date().addingTimeInterval(0.05))
      if peer()["note"].s.contains(expected) { break }
    }
    precondition(peer()["note"].s.contains(expected) && peer()["messages"].a.isEmpty)
    Core.act("dm_close", ["s": "qa-peer"])
  }
  print("PASS HTTP and application declines never insert a delivered message")
  let stale = J(["me_known":true, "me":["name":"Previous", "code":"OLD#1", "main":2]])
  precondition(!SidebarAccount(app: store.app, lobby: stale).hasProfile)
  precondition(!SidebarAccount(app: J(nil), lobby: stale).signedIn)
  let waiting = J(["yougame":["busy":true], "sign_in":["state":2,"text":"TEST"]])
  precondition(SidebarAccount(app: waiting, lobby: stale).title == "TEST")
  let failure = J(["sign_in":["state":4,"text":"Declined"]])
  precondition(SidebarAccount(app: failure, lobby: stale).subtitle == "Declined")
  let host = NSHostingView(rootView: ContentView().environmentObject(store).environment(\.controlActiveState, .key))
  let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 1040, height: 620),
                        styleMask: [.borderless], backing: .buffered, defer: false)
  window.isReleasedWhenClosed = false
  window.contentView = host
  func settle(_ seconds: Double) {
    host.layoutSubtreeIfNeeded()
    RunLoop.main.run(until: Date().addingTimeInterval(seconds))
    host.layoutSubtreeIfNeeded()
    precondition(!window.isVisible)
  }
  func find(_ view: NSView, _ name: String) -> NSButton? {
    if let b = view as? NSButton, b.identifier?.rawValue == name { return b }
    for child in view.subviews {
      if let b = find(child, name) { return b }
    }
    return nil
  }
  var clicks = 0
  func click(_ p: Page, _ fraction: Double) {
    guard let b = find(host,"sidebar." + p.rawValue), b.isEnabled, !b.isHiddenOrHasHiddenAncestor else {
      fatalError("Missing " + p.rawValue)
    }
    let point = b.convert(NSPoint(x: b.bounds.width * fraction, y: b.bounds.midY), to: nil)
    guard let hit = host.hitTest(host.superview!.convert(point, from: nil)), hit === b else {
      print("Miss", p.rawValue, point, b.bounds, String(describing: host.hitTest(host.superview!.convert(point, from:nil))))
      exit(8)
    }
    // Exercise mouse tracking on the hit-tested button for every transition.
    do {
      func mouse(_ type: NSEvent.EventType) -> NSEvent {
        NSEvent.mouseEvent(with: type, location: point, modifierFlags: [],
          timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: window.windowNumber,
          context: nil, eventNumber: clicks + 1, clickCount: 1, pressure: 1)!
      }
      NSApp.postEvent(mouse(.leftMouseUp), atStart: true)
      hit.mouseDown(with: mouse(.leftMouseDown))
    }
    settle(0.005)
    precondition(store.page == p && store.sidebarAccount.signedIn, "Wrong destination " + p.rawValue)
    clicks += 1
  }
  settle(0.4)
  click(.play, 0.5)
  settle(0.35)
  func editorField(_ view: NSView) -> NSTextField? {
    if let field = view as? NSTextField, field.isEditable {
      if field.placeholderString == L("Message everyone (Tab: next chat)") { return field }
    }
    for child in view.subviews {
      if let field = editorField(child) { return field }
    }
    return nil
  }
  guard let field = editorField(host), field.isEnabled, !field.isHiddenOrHasHiddenAncestor,
        field.visibleRect.width > 80, field.visibleRect.height > 8 else { fatalError("Chat field missing") }
  precondition(window.makeFirstResponder(field))
  guard let editor = field.currentEditor() as? NSTextView else { fatalError("No input focus") }
  editor.insertText("Hello こんにちは 🎮 :wave: :crossed_fingers: :fox: :bailey:", replacementRange: NSRange(location: NSNotFound, length: 0))
  settle(0.05)
  precondition(store.drafts[kAll] == "Hello こんにちは 🎮 :wave: :crossed_fingers: :fox: :bailey:", "Failed typing")
  editor.insertNewline(nil)
  for _ in 0..<100 {
    settle(0.05)
    store.tick()
    if store.lobby["chat"]["lines"].a.contains(where: { $0["body"].s == "Hello こんにちは 🎮 👋 🤞 :fox: :bailey:" }) { break }
  }
  precondition(store.drafts[kAll].isEmpty, "Return did not submit")
  precondition(store.lobby["chat"]["lines"].a.contains(where: { $0["body"].s == "Hello こんにちは 🎮 👋 🤞 :fox: :bailey:" }), "No chat receipt")
  print("PASS typed text, Return and chat receipt")
  click(.game, 0.5)
  click(.spectate, 0.5)
  print("PASS mouse events from Game to Play and Game to Spectate")
  let pages = Page.allCases
  var cases = Set<String>()
  for size in 0..<(Int(env["NAV_SIZES"] ?? "") ?? 48) {
    window.setContentSize(NSSize(width: 1040 + size * 12, height: 620 + size * 5))
    window.appearance = NSAppearance(named: size % 2 == 0 ? .aqua : .darkAqua)
    settle(0.03)
    for step in 1..<pages.count {
      for _ in pages {
        let from = store.page
        let to = pages[(pages.firstIndex(of: from)! + step) % pages.count]
        click(to, [0.08,0.5,0.92][(size + step) % 3])
        cases.insert("\(size)-\(from.rawValue)-\(to.rawValue)")
      }
    }
    precondition(cases.count == (size+1)*42)
    print("PASS", cases.count, "distinct navigation cases")
  }
  print("TOTAL", clicks, "native button actions", cases.count, "unique size and page transitions")
  window.contentView = nil
  mu_shutdown()
}

// Press every picker cell, including aliases found through the search field.
@MainActor
func testPicker() {
  _ = NSApplication.shared
  NSApp.setActivationPolicy(.prohibited)
  setbuf(stdout, nil)
  var received = [String]()
  let host = NSHostingView(rootView: ChatPicker { received.append($0) }.environment(\.controlActiveState, .key))
  let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 330, height: 428),
                        styleMask: [.borderless], backing: .buffered, defer: false)
  window.contentView = host
  defer { window.contentView = nil }
  func settle(_ seconds: Double = 0.02) {
    host.layoutSubtreeIfNeeded()
    RunLoop.main.run(until: Date().addingTimeInterval(seconds))
    host.layoutSubtreeIfNeeded()
    precondition(!window.isVisible)
  }
  func find<T: NSView>(_ view: NSView, _ match: (T) -> Bool) -> T? {
    if let v = view as? T, match(v) { return v }
    for child in view.subviews {
      if let v = find(child, match) { return v }
    }
    return nil
  }
  settle(0.4)
  guard let field: NSTextField = find(host, { $0.isEditable }), window.makeFirstResponder(field),
        let editor = field.currentEditor() as? NSTextView else { fatalError("Missing picker search") }
  precondition(ChatCodes.icons.count == 28 && ChatCodes.order.count == 240 && ChatCodes.names.count == 283)
  for name in ChatCodes.icons + ChatCodes.names {
    let code = ":" + name + ":"
    if !ChatCodes.icons.contains(name) {
      editor.selectAll(nil)
      editor.insertText(name, replacementRange: NSRange(location: NSNotFound, length: 0))
    }
    let before = received.count
    for _ in 0..<20 {
      settle()
      guard let button: NSButton = find(host, { $0.identifier?.rawValue == "picker." + name }),
            button.visibleRect.width > 20 else { continue }
      let point = button.convert(NSPoint(x: 16, y: 16), to: nil)
      precondition(host.hitTest(host.superview!.convert(point, from: nil)) === button, "Wrong target " + code)
      func event(_ type: NSEvent.EventType) -> NSEvent {
        NSEvent.mouseEvent(with: type, location: point, modifierFlags: [], timestamp: ProcessInfo.processInfo.systemUptime,
          windowNumber: window.windowNumber, context: nil, eventNumber: before + 1, clickCount: 1, pressure: 1)!
      }
      NSApp.postEvent(event(.leftMouseUp), atStart: true)
      button.mouseDown(with: event(.leftMouseDown))
      settle(0.002)
      break
    }
    precondition(received.count == before + 1 && received.last == (ChatCodes.emoji(name) ?? code), "Wrong output " + code)
  }
  print("PASS picker presses", received.count, Set(received).count, "unique outputs")
}

MainActor.assumeIsolated {
  testPicker()
  testSidebar()
}
