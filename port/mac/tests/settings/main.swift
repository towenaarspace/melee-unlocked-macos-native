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
    if !row.key.hasPrefix("!") { check(store.value(row)==row.initial,row.key,"missing") }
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
  for local in [true,false] {
    let keys = rows.filter { !$0.key.hasPrefix("!") && $0.key.hasPrefix("@")==local }
    for value in ["bad","-90000","90000"] {
      try! keys.map { $0.key + " " + value }.joined(separator:"\n").write(toFile:store.path(local),atomically:true,encoding:.utf8)
      store.load()
      for r in keys { check(store.value(r)==(value=="bad" ? r.initial : value=="90000" ? r.max : r.min),r.key,"invalid") }
    }
  }
  print("Rows",rows.count,"unique keys",Set(rows.map { $0.key }).count,"failures",failed)
  mu_shutdown()
  exit(failed == 0 ? 0 : 1)
}
