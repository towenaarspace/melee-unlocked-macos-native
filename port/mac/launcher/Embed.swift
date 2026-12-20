// The Mac style's chat inside the Windows style (embed.h): the same SwiftUI chat panel and conversation windows,
// handed to the Qt window as NSViews in the look's colours. The Qt window drives the core; these only read it.
// SPDX-License-Identifier: GPL-2.0-or-later
import AppKit
import SwiftUI

@MainActor
enum EmbedHooks {
  static var accent = Color.accentColor
  static var page = Color.black
  static var raised = Color(white: 0.15)
  static var line = Color(white: 0.3)
  static var drag: (@convention(c) (UnsafePointer<CChar>?, Double, Double, Int32, Int32) -> Void)?
  static var toast: (@convention(c) (UnsafePointer<CChar>?) -> Void)?
  private static var started = false
  private static var last: [String: CGSize] = [:]

  static func start() {
    guard !started else { return }
    started = true
    let store = Store.shared
    store.embedded = true
    store.toastHook = { text in text.withCString { toast?($0) } }
    store.refresh()
    SettingsStore.shared.load()
    Lang.load(code: store.app["language"].s)
  }
  /// A conversation window's header moved: the change since the last call, in window points.
  static func dragged(_ user: String, _ translation: CGSize, ended: Bool) {
    let before = last[user] ?? .zero
    last[user] = ended ? nil : translation
    user.withCString { drag?($0, translation.width - before.width, translation.height - before.height, ended ? 1 : 0, 0) }
  }
  static func dock(_ user: String) { user.withCString { drag?($0, 0, 0, 1, 1) } }
  static func color(_ rgb: UInt32) -> Color {
    Color(red: Double((rgb >> 16) & 255) / 255, green: Double((rgb >> 8) & 255) / 255, blue: Double(rgb & 255) / 255)
  }
  static func host<V: View>(_ view: V) -> UnsafeMutableRawPointer {
    let hosting = NSHostingView(rootView: view.environmentObject(Store.shared).environment(\.colorScheme, .dark).tint(accent))
    hosting.sizingOptions = []   // the Qt window decides its size
    return Unmanaged.passRetained(hosting as NSView).toOpaque()
  }
}

/// The chat panel in the Windows style: beside the rooms, or at the bottom of the rail (the chat tabs style).
struct EmbeddedChat: View {
  @EnvironmentObject var store: Store
  let rail: Bool
  @State private var channel = kAll
  var body: some View {
    VStack(spacing: 0) {
      if !rail { InviteBanner(compact: true) }
      ChatPanel(channel: rail ? $store.railChannel : $channel, compact: rail)
    }
    .background(rail ? EmbedHooks.page : Color.clear)
  }
}

/// One conversation docked along the bottom of the Windows style: its window while open, else its tab.
struct EmbeddedDm: View {
  @EnvironmentObject var store: Store
  let user: String
  var body: some View {
    if let chat = store.lobby["dms"].a.first(where: { $0["user"].s == user }) {
      if chat["expanded"].b { DockedWindow(chat: chat) } else { DockTab(chat: chat).frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .bottom) }
    }
  }
}

@_cdecl("mu_embed_style")
public func muEmbedStyle(_ accent: UInt32, _ page: UInt32, _ raised: UInt32, _ line: UInt32) {
  MainActor.assumeIsolated {
    EmbedHooks.accent = EmbedHooks.color(accent)
    EmbedHooks.page = EmbedHooks.color(page)
    EmbedHooks.raised = EmbedHooks.color(raised)
    EmbedHooks.line = EmbedHooks.color(line)
  }
}
@_cdecl("mu_embed_chat")
public func muEmbedChat(_ rail: Int32) -> UnsafeMutableRawPointer {
  let bits = MainActor.assumeIsolated { () -> UInt in
    EmbedHooks.start()
    return UInt(bitPattern: EmbedHooks.host(EmbeddedChat(rail: rail != 0)))
  }
  return UnsafeMutableRawPointer(bitPattern: bits)!
}
@_cdecl("mu_embed_settings")
public func muEmbedSettings() -> UnsafeMutableRawPointer {
  let bits = MainActor.assumeIsolated { () -> UInt in
    EmbedHooks.start()
    Store.shared.refresh()
    return UInt(bitPattern: EmbedHooks.host(SettingsWindow()))
  }
  return UnsafeMutableRawPointer(bitPattern: bits)!
}
@_cdecl("mu_embed_dm")
public func muEmbedDm(_ user: UnsafePointer<CChar>) -> UnsafeMutableRawPointer {
  let name = String(cString: user)
  let bits = MainActor.assumeIsolated { () -> UInt in
    EmbedHooks.start()
    return UInt(bitPattern: EmbedHooks.host(EmbeddedDm(user: name)))
  }
  return UnsafeMutableRawPointer(bitPattern: bits)!
}
@_cdecl("mu_embed_release")
public func muEmbedRelease(_ view: UnsafeMutableRawPointer) {
  Unmanaged<NSView>.fromOpaque(view).release()
}
@_cdecl("mu_embed_open_channel")
public func muEmbedOpenChannel(_ user: UnsafePointer<CChar>) {
  let name = String(cString: user)
  MainActor.assumeIsolated { Store.shared.railChannel = name }
}
@_cdecl("mu_embed_refresh")
public func muEmbedRefresh() {
  MainActor.assumeIsolated { if Store.shared.embedded { Store.shared.refresh() } }
}
@_cdecl("mu_embed_set_drag")
public func muEmbedSetDrag(_ drag: (@convention(c) (UnsafePointer<CChar>?, Double, Double, Int32, Int32) -> Void)?) {
  MainActor.assumeIsolated { EmbedHooks.drag = drag }
}
@_cdecl("mu_embed_set_toast")
public func muEmbedSetToast(_ toast: (@convention(c) (UnsafePointer<CChar>?) -> Void)?) {
  MainActor.assumeIsolated { EmbedHooks.toast = toast }
}
