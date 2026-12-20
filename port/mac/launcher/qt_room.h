// The same per-profile room defaults that the native Settings window writes.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QComboBox>
#include <QFile>
#include <QSpinBox>
#include <QStringList>
#include <algorithm>

namespace mac_room {
struct Rules {
  int privacy = 1;
  int size = 6;
  int mode = 0;
  int stocks = 4;
  int items = 0;

  static Rules read(const QString& path) {
    Rules rules;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return rules;
    while (!file.atEnd()) {
      const auto parts = QString::fromUtf8(file.readLine()).simplified().split(QLatin1Char(' '));
      if (parts.size() < 2) continue;
      bool ok = false;
      const auto n = parts.at(1).toLongLong(&ok);
      if (!ok) continue;
      const auto& key = parts.at(0);
      if (key == QLatin1String("@privacy")) rules.privacy = int(std::clamp(n, 0LL, 2LL));
      if (key == QLatin1String("@size")) rules.size = int(std::clamp(n, 2LL, 6LL));
      if (key == QLatin1String("@mode")) rules.mode = int(std::clamp(n, 0LL, 1LL));
      if (key == QLatin1String("@stocks")) rules.stocks = int(std::clamp(n, 1LL, 99LL));
      if (key == QLatin1String("@items")) rules.items = int(std::clamp(n, 0LL, 5LL));
    }
    return rules;
  }

  void apply(QComboBox* privacy_box, QComboBox* size_box, QComboBox* mode_box,
             QSpinBox* stocks_box, QComboBox* items_box) const {
    privacy_box->setCurrentIndex(privacy);
    size_box->setCurrentIndex(size_box->findData(size));
    mode_box->setCurrentIndex(mode);
    stocks_box->setValue(stocks);
    items_box->setCurrentIndex(items);
  }
};
}  // namespace mac_room
