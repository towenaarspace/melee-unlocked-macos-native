// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI

/// Ask for the disc before starting a game on first use.
@MainActor func playMelee(_ store: Store, pick: () -> String? = {
  pickFile(L("Choose your Melee NTSC 1.02 disc image"), ["iso", "gcm", "rvz", "wia"])
}) {
  guard !store.app["playing"].b else { return }
  if !store.app["iso_ok"].b {
    guard let path = pick() else { return }
    Core.act("choose_disc", ["s": path])
    guard store.app["iso_ok"].b else { return }
  }
  Core.act("play")
}
