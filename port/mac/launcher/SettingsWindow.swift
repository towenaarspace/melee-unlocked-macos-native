// The launcher's settings window (owner 12-18: the new Windows settings, done the Mac way): every setting of the
// Windows launcher's settings page (port/app/launcher_hub.inl rows[], copied below in the same order, with the same keys,
// ranges and choices), as a standard Mac settings window: pages in a sidebar, each a grouped Form of switches, sliders
// and menus. Search is instant and forgiving (the game's own matcher, settings_search.h through the bridge): it finds a
// setting as people type it, typos and other words included, across every page, and each result can be changed right
// there. The game's classic settings panel stays one click away ("Classic settings", as Windows' More options).
// Game settings are the "key value" lines of port-settings.ini, room and chat ones (@) of launcher-social.ini, both in
// the launcher's folder, written whole and swapped in as Windows does; launcher ones (!) go through the core.
// SPDX-License-Identifier: GPL-2.0-or-later
import AppKit
import SwiftUI

struct SettingRow: Identifiable, Hashable {
  let group: Int, section: String, label: String, key: String
  let initial: Int, min: Int, max: Int, step: Int
  let choices: [String]?
  var id: String { "\(group)|\(key)" }
  var isSwitch: Bool { choices == nil && min == 0 && max == 1 }
}

enum SettingsCatalog {
  // Friends, Match history and Leaderboard have their own pages.
  static let tabs = ["Game", "Video", "Controls", "Audio & voice", "Practice", "Social", "Rulesets", "Friends", "Match history",
                     "Notifications", "Leaderboard", "Launcher", "All settings"]
  static let shown = Array(0...11)
  static let symbols = [0: "gamecontroller", 1: "display", 2: "dpad", 3: "speaker.wave.2", 4: "figure.boxing", 5: "bubble.left.and.bubble.right",
                        6: "person.3", 7: "person.2", 8: "clock", 9: "bell.badge", 10: "trophy", 11: "macwindow"]
  // The Mac has no Windows pointer: its two rows are left out.
  static let rows: [SettingRow] = all.filter { $0.key != "!pointer" && $0.key != "!left" }
  static let all: [SettingRow] = [
  SettingRow(group: 0, section: "Game", label: "Unlock all", key: "unlock_all", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 0, section: "Game", label: "Results screen", key: "results_screen", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 0, section: "Game", label: "Freeze Final Destination", key: "freeze_fd", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 0, section: "Game", label: "PAL stock icons", key: "palstockicons", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 0, section: "Input delay", label: "Automatic online delay", key: "onlinedelayauto", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 0, section: "Input delay", label: "Online frames", key: "onlinedelay", initial: 2, min: 1, max: 9, step: 1, choices: nil),
  SettingRow(group: 0, section: "Input delay", label: "Early inputs", key: "early_inputs3", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 0, section: "Input delay", label: "Offline delay", key: "offline_delay", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 0, section: "Input delay", label: "Delay in frames", key: "offline_delay_frames", initial: 2, min: 1, max: 9, step: 1, choices: nil),
  SettingRow(group: 0, section: "Feedback", label: "L-cancel flash", key: "lcancel_flash_mode", initial: 0, min: 0, max: 6, step: 1, choices: ["Off", "Miss red", "TE miss", "TE success", "TE both", "Success green", "Red + green"]),
  SettingRow(group: 0, section: "Feedback", label: "L-cancel indicator", key: "lcancelindicator", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 0, section: "Feedback", label: "Disable screen shake", key: "noscreenshake", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 0, section: "Feedback", label: "Screen shake %", key: "screenshake", initial: 100, min: 0, max: 200, step: 5, choices: nil),
  SettingRow(group: 0, section: "Replays", label: "Slippi spectator server", key: "slippi_spectator", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 0, section: "Replays", label: "Record voice in replays", key: "voice_record_replays", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 1, section: "Display", label: "Fullscreen", key: "fullscreen", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 1, section: "Display", label: "Widescreen", key: "widescreen", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 1, section: "Display", label: "Show FPS", key: "showfps", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 1, section: "Display", label: "Show FPS on YouGame", key: "showfps_yougame2", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  // Fork: the game's frame rate cap (the in-game panel's "Frame rate", ini key fps) and VSync, plus the Mac renderer.
  SettingRow(group: 1, section: "Performance", label: "Frame rate", key: "fps", initial: 0, min: 0, max: 9, step: 1, choices: ["Match monitor", "Unlocked", "60", "120", "144", "165", "200", "240", "360", "480"]),
  SettingRow(group: 1, section: "Performance", label: "VSync", key: "vsync", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 1, section: "Performance", label: "Graphics backend", key: "backend", initial: 0, min: 0, max: 2, step: 1, choices: ["Metal", "Vulkan", "OpenGL"]),
  SettingRow(group: 1, section: "Statistics", label: "Show ping", key: "showping", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 1, section: "Statistics", label: "Live ping", key: "liveping", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 1, section: "Statistics", label: "Show clock", key: "showclock", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 1, section: "Statistics", label: "Video memory", key: "showvram", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 1, section: "Statistics", label: "Network overlay", key: "netoverlay", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 1, section: "HUD", label: "Stock size %", key: "stockhudscale", initial: 100, min: 75, max: 175, step: 5, choices: nil),
  SettingRow(group: 1, section: "HUD", label: "Damage size %", key: "damagehudscale", initial: 100, min: 75, max: 175, step: 5, choices: nil),
  SettingRow(group: 1, section: "High dynamic range", label: "HDR output", key: "hdroutput", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 1, section: "High dynamic range", label: "Paper white", key: "hdrpaperwhite", initial: 200, min: 80, max: 500, step: 10, choices: nil),
  SettingRow(group: 1, section: "High dynamic range", label: "Peak brightness", key: "hdrpeak", initial: 0, min: 0, max: 10000, step: 100, choices: nil),
  SettingRow(group: 1, section: "Visibility", label: "Hide KO explosions", key: "hide_ko_explosions", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 1, section: "Visibility", label: "Hide HUD emblems", key: "hide_hud_emblems", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 1, section: "Visibility", label: "Hide percentages", key: "hide_percents", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 1, section: "Lighting", label: "Reflection strength", key: "rtxreflstrength", initial: 100, min: 0, max: 200, step: 5, choices: nil),
  SettingRow(group: 1, section: "Lighting", label: "Shadow strength", key: "rtxshadowstrength", initial: 100, min: 0, max: 200, step: 5, choices: nil),
  SettingRow(group: 1, section: "Lighting", label: "Bounce strength", key: "rtxbouncestrength", initial: 100, min: 0, max: 200, step: 5, choices: nil),
  SettingRow(group: 2, section: "Controller", label: "Disable tap jump", key: "tapjumpoff", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 2, section: "Controller", label: "Rumble", key: "rumble", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 2, section: "Controller", label: "Stick modifier %", key: "stick_modifier_percent", initial: 50, min: 10, max: 100, step: 5, choices: nil),
  SettingRow(group: 2, section: "C-stick", label: "Tilt stick", key: "tiltstick", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 2, section: "C-stick", label: "Tilt dash attack", key: "tiltdash", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 2, section: "C-stick", label: "Tilt item throws", key: "tiltitem", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 2, section: "Timing", label: "Early inputs", key: "early_inputs3", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 2, section: "Timing", label: "Automatic L-cancel", key: "autolcancel", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 3, section: "Audio", label: "Master volume", key: "volume", initial: 70, min: 0, max: 100, step: 5, choices: nil),
  SettingRow(group: 3, section: "Audio", label: "Music volume", key: "music", initial: 100, min: 0, max: 100, step: 5, choices: nil),
  SettingRow(group: 3, section: "Audio", label: "Mute character voices", key: "mute_voices", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 3, section: "Audio", label: "Music packs", key: "musicpacks", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 3, section: "Audio", label: "Audio buffer (ms)", key: "audio_buffer_ms", initial: 40, min: 5, max: 120, step: 5, choices: nil),
  SettingRow(group: 3, section: "Voice chat", label: "Microphone", key: "voice_mode", initial: 0, min: 0, max: 1, step: 1, choices: ["Push to talk", "Open mic"]),
  SettingRow(group: 3, section: "Voice chat", label: "Open mic threshold", key: "voice_threshold", initial: 35, min: 0, max: 100, step: 5, choices: nil),
  SettingRow(group: 3, section: "Voice chat", label: "D-pad down to talk", key: "voice_dpad_down", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 3, section: "Voice chat", label: "Enable voice chat", key: "voice_enabled", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 3, section: "Voice chat", label: "Mute microphone", key: "voice_muted", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 3, section: "Voice chat", label: "Microphone gain", key: "voice_gain", initial: 100, min: 0, max: 400, step: 5, choices: nil),
  SettingRow(group: 3, section: "Voice chat", label: "Voice volume", key: "voice_volume", initial: 100, min: 0, max: 200, step: 5, choices: nil),
  SettingRow(group: 3, section: "Voice chat", label: "Proximity audio", key: "voice_proximity", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 3, section: "Voice indicators", label: "Talking fighter icon", key: "voice_talk_icons", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 3, section: "Voice indicators", label: "Room door icons", key: "voice_door_icons", initial: 0, min: 0, max: 2, step: 1, choices: ["Badge", "Alt", "Off"]),
  SettingRow(group: 4, section: "Training", label: "Training HUD", key: "training_hud", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 4, section: "Training", label: "20XX CPU", key: "cpu_20xx", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 4, section: "Training", label: "Practice D-pad", key: "practicedpad", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 4, section: "Lab", label: "Attack hitboxes", key: "arcade_hitboxes", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 4, section: "Lab", label: "Projectile hitboxes", key: "arcade_projectile_hitboxes", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 4, section: "Lab", label: "Hitboxes behind fighters", key: "arcade_hitboxes_behind", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 4, section: "Lab", label: "Combo counter", key: "arcade_combo_counter", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 4, section: "Lab", label: "2D camera", key: "arcade_camera_2d", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 4, section: "CPU behavior", label: "No taunts", key: "cpu_notaunt", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 4, section: "CPU behavior", label: "L-cancel", key: "cpu_lcancel", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 4, section: "CPU behavior", label: "No rapid jab", key: "cpu_nojab", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 4, section: "CPU behavior", label: "No transformations", key: "cpu_notransform", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 5, section: "Chat", label: "Chat access", key: "chat_mode", initial: 0, min: 0, max: 2, step: 1, choices: ["Everyone", "Friends + room", "Off"]),
  SettingRow(group: 5, section: "Chat", label: "Public chat in matches", key: "chat_public_in_game", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 5, section: "Chat", label: "Filter words", key: "chat_hide_words", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 5, section: "Chat", label: "Timestamps", key: "chat_time", initial: 1, min: 0, max: 2, step: 1, choices: ["Off", "Minutes", "Seconds"]),
  SettingRow(group: 5, section: "Chat", label: "Message size", key: "chat_feed_size", initial: 1, min: 0, max: 2, step: 1, choices: ["Small", "Normal", "Large"]),
  SettingRow(group: 5, section: "Chat", label: "Controller keyboard", key: "chat_pad_layout", initial: 0, min: 0, max: 1, step: 1, choices: ["Wheel", "Grid"]),
  SettingRow(group: 5, section: "Chat", label: "In-match feed", key: "chat_feed_scope", initial: 1, min: 0, max: 2, step: 1, choices: ["Match", "+ Friends", "Everything"]),
  SettingRow(group: 5, section: "Overlays", label: "Chat on character select", key: "chat_css_show", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 5, section: "Overlays", label: "Hide all chat HUD", key: "chat_hud_all", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 5, section: "Overlays", label: "Chat panel", key: "chat_hud_chat", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 5, section: "Overlays", label: "Players", key: "chat_hud_players", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 5, section: "Overlays", label: "Party", key: "chat_hud_party", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 5, section: "Overlays", label: "Room seats", key: "chat_room_seats", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 6, section: "Room", label: "Privacy", key: "@privacy", initial: 0, min: 0, max: 2, step: 1, choices: ["Public", "Friends", "Private"]),
  SettingRow(group: 6, section: "Room", label: "Player limit", key: "@size", initial: 6, min: 2, max: 6, step: 1, choices: nil),
  SettingRow(group: 6, section: "Rules", label: "Mode", key: "@mode", initial: 0, min: 0, max: 1, step: 1, choices: ["Free-for-all", "Teams"]),
  SettingRow(group: 6, section: "Rules", label: "Stocks", key: "@stocks", initial: 4, min: 1, max: 99, step: 1, choices: nil),
  SettingRow(group: 6, section: "Rules", label: "Items", key: "@items", initial: 0, min: 0, max: 5, step: 1, choices: ["Off", "Very low", "Low", "Medium", "High", "Very high"]),
  SettingRow(group: 11, section: "Appearance", label: "Launcher palette", key: "!edition", initial: 1, min: 0, max: 3, step: 1, choices: ["Melee Blue", "Orchid", "Slate", "Classic"]),
  SettingRow(group: 11, section: "Appearance", label: "Pointer", key: "!pointer", initial: 0, min: 0, max: 2, step: 1, choices: ["3D hand", "Flat hand", "Windows"]),
  SettingRow(group: 11, section: "Appearance", label: "Left-handed pointer", key: "!left", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 11, section: "Players", label: "Show rating", key: "!elo", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 11, section: "Chat", label: "Message timestamps", key: "!times", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 11, section: "Chat", label: "Direct messages", key: "!dm", initial: 0, min: 0, max: 1, step: 1, choices: ["Windows", "Side panel"]),
  SettingRow(group: 11, section: "Chat", label: "Hide public chat", key: "@public", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 11, section: "Chat", label: "Mute chat badges", key: "@chat", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 9, section: "Launcher", label: "Hide public chat", key: "@public", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 9, section: "Launcher", label: "Mute chat badges", key: "@chat", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 9, section: "Launcher", label: "Mute invite banners", key: "@invites", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 9, section: "In game", label: "Chat access", key: "chat_mode", initial: 0, min: 0, max: 2, step: 1, choices: ["Everyone", "Friends + room", "Off"]),
  SettingRow(group: 9, section: "In game", label: "Public chat in matches", key: "chat_public_in_game", initial: 1, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 9, section: "Voice chat", label: "Enable voice chat", key: "voice_enabled", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 9, section: "Voice chat", label: "Mute microphone", key: "voice_muted", initial: 0, min: 0, max: 1, step: 1, choices: nil),
  SettingRow(group: 9, section: "Voice chat", label: "Voice volume", key: "voice_volume", initial: 100, min: 0, max: 200, step: 5, choices: nil)
  ]
  /// Fork: rows saved as words, not numbers (the row's value is the index).
  static let words: [String: [String]] = [
    "backend": ["metal", "vulkan", "opengl"],
    "fps": ["-1", "0", "60", "120", "144", "165", "200", "240", "360", "480"]]
  /// Fork: rows kept in port-settings.ini even while High FPS sends the game to port-settings-optimized.ini.
  static let regularOnly: Set<String> = ["highfps"]
  /// Windows' palettes (launcher.cpp edition_color): Launcher palette sets the look colour.
  static let editionColors = [0x4C5FD5, 0xBA58CD, 0x47AFB9, 0x6C5FC0]
}

enum RoomPreset: String, CaseIterable {
  case singles = "Singles", doubles = "Doubles", party = "Party"
  var values: [String: Int] {
    ["@size": self == .singles ? 2 : self == .doubles ? 4 : 6, "@mode": self == .doubles ? 1 : 0,
     "@stocks": 4, "@items": self == .party ? 3 : 0]
  }
}

/// The values, read from and written to the two files (and the core for launcher rows).
@MainActor
final class SettingsStore: ObservableObject {
  static let shared = SettingsStore()
  @Published var values: [String: Int] = [:]
  @Published var message = ""
  var dir: String { Store.shared.app["dir"].s }
  func path(_ local: Bool) -> String { dir + (local ? "/launcher-social.ini" : "/port-settings.ini") }
  /// The file the game reads: port-settings-optimized.ini while High FPS is on (mac/high_fps.h), else port-settings.ini.
  var gameFile: String {
    let p = Core.act("game_settings_file")["path"].s
    return p.isEmpty ? path(false) : p
  }
  func file(_ key: String) -> String {
    key.hasPrefix("@") ? path(true) : SettingsCatalog.regularOnly.contains(key) ? path(false) : gameFile
  }
  var muteInvites: Bool { values["@invites"] == 1 }
  func hidesChat(_ channel: String) -> Bool { channel == kAll && values["@public"] == 1 }
  func unreadBadge(_ chat: J) -> Int { values["@chat"] == 1 ? 0 : chat["unread"].i() }

  func load() {
    var v: [String: Int] = [:]
    for r in SettingsCatalog.all { v[r.key] = r.initial }
    // highfps from the regular profile, the game's rows from the file the game reads (they differ while High FPS
    // is on), room and chat rows from the social file.
    let passes: [(String, (String) -> Bool)] = [
      (path(false), { SettingsCatalog.regularOnly.contains($0) }),
      (gameFile, { !$0.hasPrefix("@") && !SettingsCatalog.regularOnly.contains($0) }),
      (path(true), { $0.hasPrefix("@") })]
    for (file, accepts) in passes {
      let text = (try? String(contentsOfFile: file, encoding: .utf8)) ?? ""
      for line in text.split(whereSeparator: \.isNewline) {
        let parts = line.split(whereSeparator: \.isWhitespace)
        guard parts.count >= 2 else { continue }
        let key = String(parts[0]), word = parts[1].trimmingCharacters(in: .whitespaces)
        guard v[key] != nil, accepts(key) else { continue }
        if let words = SettingsCatalog.words[key] {
          // Older builds wrote d3d11/d3d12 for OpenGL and the automatic choice.
          v[key] = words.firstIndex(of: word) ?? (word == "d3d11" ? 2 : 0)
        } else if let n = Int(word) { v[key] = n }
      }
    }
    for r in SettingsCatalog.all { v[r.key] = Swift.min(Swift.max(v[r.key] ?? r.initial, r.min), r.max) }
    let a = Store.shared.app
    let colour = a["skin_color"].i()
    v["!edition"] = SettingsCatalog.editionColors.firstIndex(of: colour) ?? -1
    v["!elo"] = a["elo"].b ? 1 : 0
    v["!times"] = a["chat_times"].b ? 1 : 0
    v["!dm"] = a["dm_style"].i()
    values = v
  }

  func value(_ r: SettingRow) -> Int { values[r.key] ?? r.initial }

  func set(_ r: SettingRow, _ n0: Int) {
    let n = Swift.min(Swift.max(n0, r.min), r.max)
    guard values[r.key] != n else { return }
    if r.key.hasPrefix("!") {
      switch r.key {
      case "!edition": Core.act("skin_color", ["n": SettingsCatalog.editionColors[n]])
      case "!elo": Core.act("elo", ["b": n != 0])
      case "!times": Core.act("ini", ["key": "chattimes", "s": n != 0 ? "" : "0"])
      case "!dm": Core.act("ini", ["key": "dmstyle", "s": n == 1 ? "1" : ""])
      default: break
      }
      values[r.key] = n; say("Saved"); return
    }
    let local = r.key.hasPrefix("@")
    if !local && Store.shared.app["playing"].b { say("Close the game before editing its settings."); return }
    write([r.key: n], to: file(r.key), local: local)
    // Turning High FPS on or off changes which file the other rows come from.
    if r.key == "highfps" { load(); say("Saved for your next game") }
  }
  func apply(_ preset: RoomPreset) { write(preset.values, to: path(true), local: true) }
  // Save all the keys of one preset together, preserving privacy and all
  // unrelated rows even if a write fails.
  private func write(_ changes: [String: Int], to file: String, local: Bool) {
    let text: String
    do { text = try String(contentsOfFile: file, encoding: .utf8) }
    catch CocoaError.fileReadNoSuchFile { text = "" }
    catch { say("Could not read settings."); return }
    var lines = text.split(omittingEmptySubsequences: false, whereSeparator: \.isNewline).map(String.init)
    while lines.last == "" { lines.removeLast() }
    lines.removeAll { line in
      guard let key = line.split(whereSeparator: \.isWhitespace).first else { return false }
      return changes[String(key)] != nil
    }
    for key in changes.keys.sorted() {
      let n = changes[key]!
      if let words = SettingsCatalog.words[key], words.indices.contains(n) { lines.append("\(key) \(words[n])") }
      else { lines.append("\(key) \(n)") }
    }
    do {
      try (lines.joined(separator: "\n") + "\n").write(toFile: file, atomically: true, encoding: .utf8)
      values.merge(changes) { _, replacement in replacement }
      say(local ? "Saved" : "Saved for your next game")
    } catch {
      say("Could not save settings.")
    }
  }
  private var clear: DispatchWorkItem?
  func say(_ s: String) {
    message = L(s)
    clear?.cancel()
    let w = DispatchWorkItem { [weak self] in self?.message = "" }
    clear = w
    DispatchQueue.main.asyncAfter(deadline: .now() + 2.5, execute: w)
  }
}

/// The search: the game's matcher over the label, its section and page, and its key (as Windows searches).
enum SettingsSearch {
  static func find(_ query: String) -> [SettingRow] {
    let q = query.trimmingCharacters(in: .whitespaces)
    guard !q.isEmpty else { return [] }
    var seen = Set<String>()
    return SettingsCatalog.rows.filter { r in
      guard SettingsCatalog.shown.contains(r.group), !seen.contains(r.key) else { return false }
      let text = L(r.label) + " " + r.label + " " + r.section + " " + SettingsCatalog.tabs[r.group] + " " + r.key
      if mu_settings_match(q, text) != 0 { seen.insert(r.key); return true }
      return false
    }
  }
}

struct SettingsWindow: View {
  @EnvironmentObject var store: Store
  @ObservedObject var settings = SettingsStore.shared
  @State private var resetPage = false
  @State private var tab: Int? = 0
  @State private var query = ""
  @FocusState private var searching: Bool
  private var resetButton: some View {
    Button(L("Reset page")) { resetPage = true }
      .disabled(!query.isEmpty || store.app["playing"].b || [7, 8, 10].contains(tab ?? 0))
      .confirmationDialog(L("Restore defaults for this page?"), isPresented: $resetPage) {
        Button(L("Restore defaults"), role: .destructive) {
          for row in SettingsCatalog.rows where row.group == (tab ?? 0) {
            settings.set(row, row.initial)
          }
        }
      }
  }
  private var classicButton: some View {
    Button { Core.act("settings") } label: { Label(L("Classic settings"), systemImage: "slider.horizontal.3").labelStyle(.titleAndIcon) }
      .help(L("The game's own settings panel, with every option"))
  }
  private var panes: some View {
    // A sidebar wide enough for every page's name (a split view in a Settings window is squeezed narrower than asked).
    HStack(spacing: 0) {
      VStack(spacing: 0) {
        HStack(spacing: 6) {
          Image(systemName: "magnifyingglass").foregroundStyle(.secondary)
          TextField(L("Search settings"), text: $query).textFieldStyle(.plain).focused($searching)
          if !query.isEmpty { Button { query = "" } label: { Image(systemName: "xmark.circle.fill") }.buttonStyle(.borderless).foregroundStyle(.secondary) }
        }
        .padding(.horizontal, 8).padding(.vertical, 6)
        .background(.quaternary.opacity(0.6), in: RoundedRectangle(cornerRadius: 7))
        .padding(.horizontal, 10).padding(.top, 10).padding(.bottom, 4)
        List(selection: Binding(get: { query.isEmpty ? tab : nil }, set: { if let t = $0 { tab = t; query = "" } })) {
          ForEach(SettingsCatalog.shown, id: \.self) { g in
            Label(L(SettingsCatalog.tabs[g]), systemImage: SettingsCatalog.symbols[g] ?? "gearshape")
              .fixedSize(horizontal: false, vertical: true).tag(Optional(g))
          }
        }
        .listStyle(.sidebar)
      }
      .frame(width: 230)
      Divider()
      Group {
        if !query.trimmingCharacters(in: .whitespaces).isEmpty { SettingsResults(query: query) }
        else { SettingsPage(group: tab ?? 0) }
      }
      .frame(minWidth: 480, maxWidth: .infinity)
    }
  }
  var body: some View {
    VStack(spacing: 0) {
      panes
      // A Qt-hosted NSView has no SwiftUI window toolbar.
      if store.embedded {
        Divider()
        HStack {
          Text(settings.message).foregroundStyle(.secondary)
          Spacer()
          resetButton
          classicButton
        }.padding(10)
      }
    }
    .toolbar {
      if !store.embedded {
        ToolbarItem(placement: .status) {
          if !settings.message.isEmpty { Text(settings.message).foregroundStyle(.secondary).fixedSize() }
        }
        ToolbarItem(placement: .automatic) { resetButton }
        ToolbarItem(placement: .primaryAction) { classicButton }
      }
    }
    .navigationTitle(L("Settings"))
    .onAppear { settings.load(); searching = SettingsFocus.shared.searchFirst; SettingsFocus.shared.searchFirst = false }
    .onChange(of: store.app["skin_color"].i()) { _, _ in settings.load() }
    // ⌘F, as in every Mac app: straight to the search.
    .background(Button("") { searching = true }.keyboardShortcut("f", modifiers: .command).hidden())
  }
}

/// ⌘K (Find a setting...) opens the window with the search box ready.
@MainActor final class SettingsFocus { static let shared = SettingsFocus(); var searchFirst = false }

struct SettingsPage: View {
  let group: Int
  var body: some View {
    if [7, 8, 10].contains(group) {
      LobbyPage(group: group, data: Core.get("lobby_pages"))
        .id(group)
    } else {
      settings
    }
  }
  var settings: some View {
    let rows = SettingsCatalog.rows.filter { $0.group == group }
    let sections = rows.reduce(into: [String]()) { if !$0.contains($1.section) { $0.append($1.section) } }
    return Form {
      if group == 6 {
        Section {
          HStack {
            ForEach(RoomPreset.allCases, id: \.self) { preset in
              Button(L(preset.rawValue)) { SettingsStore.shared.apply(preset) }
            }
          }
        }
      }
      ForEach(sections, id: \.self) { s in
        Section(L(s)) { ForEach(rows.filter { $0.section == s }) { SettingControl(row: $0) } }
      }
    }
    .formStyle(.grouped)
    .navigationTitle(L(SettingsCatalog.tabs[group]))
  }
}

struct SettingsResults: View {
  let query: String
  var body: some View {
    let found = SettingsSearch.find(query)
    Form {
      if found.isEmpty {
        ContentUnavailableView.search(text: query)
      } else {
        let pages = found.reduce(into: [Int]()) { if !$0.contains($1.group) { $0.append($1.group) } }
        ForEach(pages, id: \.self) { g in
          Section(L(SettingsCatalog.tabs[g])) { ForEach(found.filter { $0.group == g }) { SettingControl(row: $0, showSection: true) } }
        }
      }
    }
    .formStyle(.grouped)
    .navigationTitle(L("Search settings"))
  }
}

/// One setting: a switch, a menu of its choices, or a slider with its value.
struct SettingControl: View {
  let row: SettingRow
  var showSection = false
  @ObservedObject var settings = SettingsStore.shared
  var binding: Binding<Int> {
    Binding(get: { settings.value(row) }, set: { settings.set(row, $0) })
  }
  var body: some View {
    let title = showSection ? L(row.label) + "  ·  " + L(row.section) : L(row.label)
    if row.isSwitch {
      Toggle(title, isOn: Binding(get: { binding.wrappedValue != 0 }, set: { binding.wrappedValue = $0 ? 1 : 0 })).toggleStyle(.switch)
    } else if let choices = row.choices {
      Picker(title, selection: binding) {
        if row.key == "!edition" && binding.wrappedValue == -1 { Text(L("Custom")).tag(-1).disabled(true) }
        ForEach(Array(choices.enumerated()), id: \.offset) { k, c in Text(L(c)).tag(row.min + k) }
      }
    } else {
      LabeledContent(title) {
        HStack {
          Slider(value: Binding(get: { Double(binding.wrappedValue) }, set: { binding.wrappedValue = Int(($0 / Double(row.step)).rounded()) * row.step }),
                 in: Double(row.min)...Double(row.max), step: Double(row.step)).frame(minWidth: 160, maxWidth: 240)
          Text("\(binding.wrappedValue)").monospacedDigit().frame(minWidth: 44, alignment: .trailing)
        }
      }
    }
  }
}
