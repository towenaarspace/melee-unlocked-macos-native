// SPDX-License-Identifier: GPL-2.0-or-later
import AppKit
import Foundation
let home = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
try FileManager.default.createDirectory(at: home, withIntermediateDirectories: false)
setenv("HOME", home.path, 1)
setenv("MELEE_YOUGAME_SITE", "http://127.0.0.1:1", 1)
for key in ["MELEE_LAUNCHER_TEST","MELEE_LAUNCHER_TEST_SCRIPT","MELEE_LAUNCHER_TEST_NO_API"] {
  setenv(key, "1", 1)
}
mu_init(CommandLine.argc,CommandLine.unsafeArgv)
MainActor.assumeIsolated {
  NSApplication.shared.setActivationPolicy(.prohibited)
  let app = Store.shared
  app.refresh()
  let store = SettingsStore.shared
  precondition(store.dir.hasPrefix(home.path + "/"))
  let rows = SettingsCatalog.rows
  var failed = 0
  func check(_ ok: Bool,_ key: String,_ test: String) {
    if !ok { print("FAIL",key,test); failed += 1 }
  }
  store.load()
  for row in rows {
    check(SettingsSearch.find(row.label).contains { $0.key == row.key },row.key,"search")
    // Fork: High FPS (on by default) starts its profile with the FPS counters shown.
    let seeded = ["showfps": 1, "showfps_yougame2": 1]
    if !row.key.hasPrefix("!") { check(store.value(row)==(seeded[row.key] ?? row.initial),row.key,"missing") }
  }
  for high in [true,false] {
    for row in rows {
      let v = high ? row.max : row.min
      store.set(row,v)
      app.refresh()
      store.load()
      check(store.value(row)==v,row.key,high ? "max" : "min")
    }
  }
  // Fork: game rows are checked with High FPS off, so the game reads port-settings.ini itself (mac/high_fps.h).
  for local in [true,false] {
    let keys = rows.filter { !$0.key.hasPrefix("!") && $0.key.hasPrefix("@")==local && !SettingsCatalog.regularOnly.contains($0.key) }
    for value in ["bad","-90000","90000"] {
      let lines = keys.map { $0.key + " " + value } + (local ? [] : ["highfps 0"])
      try! lines.joined(separator:"\n").write(toFile:store.path(local),atomically:true,encoding:.utf8)
      store.load()
      for r in keys {
        // Rows saved as words (backend): anything unknown is the first choice.
        let expected = SettingsCatalog.words[r.key] != nil ? r.initial : value=="bad" ? r.initial : value=="90000" ? r.max : r.min
        check(store.value(r)==expected,r.key,"invalid")
      }
    }
  }
  // Fork: High FPS on sends the game rows to port-settings-optimized.ini, seeded with the unlocked frame rate;
  // off brings back port-settings.ini; the backend is saved as a word the game reads.
  if let high = rows.first(where: { $0.key == "highfps" }), let backend = rows.first(where: { $0.key == "backend" }),
     let fps = rows.first(where: { $0.key == "showfps" }) {
    let optimized = store.dir + "/port-settings-optimized.ini"
    try? FileManager.default.removeItem(atPath: optimized)
    try! "highfps 0\nshowfps 0\n".write(toFile:store.path(false),atomically:true,encoding:.utf8)
    store.load()
    check(store.gameFile == store.path(false) && store.value(fps) == 0,"highfps","off reads port-settings.ini")
    store.set(high,1)
    check(store.gameFile == optimized && store.value(high) == 1,"highfps","on reads the optimized profile")
    check(store.value(fps) == 1,"highfps","optimized profile seeded with its defaults")
    store.set(backend,1)
    let text = (try? String(contentsOfFile:optimized,encoding:.utf8)) ?? ""
    check(text.contains("backend vulkan"),"backend","saved as a word in the profile the game reads")
    store.set(high,0)
    check(store.gameFile == store.path(false) && store.value(backend) == 0,"highfps","off reads port-settings.ini again")
  } else { check(false,"highfps","rows present") }
  print("Rows",rows.count,"unique keys",Set(rows.map { $0.key }).count,"failures",failed)
  mu_shutdown()
  exit(failed == 0 ? 0 : 1)
}
