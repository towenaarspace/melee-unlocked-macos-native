// SPDX-License-Identifier: GPL-2.0-or-later
// QtCore only. Never initialize a GUI application or launch a URL.
#include "../../launcher/qt_note.h"
#include <cassert>
#include <cstdio>

int main() {
  const auto notes = mac_note_html(QStringLiteral(
      "感谢 × [@towenaarspace](https://github.com/towenaarspace) "
      "[PR #170](https://github.com/Hero88go/melee-unlocked/pull/170)"));
  assert(notes == QStringLiteral(
      "感谢 × <a href=\"https://github.com/towenaarspace\">@towenaarspace</a> "
      "<a href=\"https://github.com/Hero88go/melee-unlocked/pull/170\">PR #170</a>"));
  const auto unsafe = mac_note_html(QStringLiteral(
      "<img> [Local](file:///tmp/abc) [Play](meleeunlocked://play/ranked) "
      "[Web](http://example.test) [User](https://admin@example.test)"));
  assert(unsafe == QStringLiteral("&lt;img&gt; Local Play Web User"));
  assert(mac_note_html(QStringLiteral("[<b>](https://example.test/?a=1&b=2)")) ==
         QStringLiteral("<a href=\"https://example.test/?a=1&amp;b=2\">&lt;b&gt;</a>"));
  std::puts("PASS Qt notes: contributor links, Unicode, escaped HTML and safe URL filtering");
}
