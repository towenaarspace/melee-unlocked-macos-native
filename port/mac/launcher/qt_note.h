// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QRegularExpression>
#include <QUrl>

// Leave HTML as literal text. Only explicitly linked HTTPS destinations
// become clickable in the legacy launcher's release notes.
inline QString mac_note_html(const QString& text) {
  static const QRegularExpression link(QStringLiteral(R"(\[([^\[\]\n]+)\]\(([^()\s]+)\))"));
  QString html;
  qsizetype pos = 0;
  auto matches = link.globalMatch(text);
  while (matches.hasNext()) {
    const auto m = matches.next();
    html += text.mid(pos, m.capturedStart() - pos).toHtmlEscaped();
    const auto label = m.captured(1).toHtmlEscaped();
    const QUrl url(m.captured(2), QUrl::StrictMode);
    if (url.isValid() && url.scheme() == QStringLiteral("https") && !url.host().isEmpty() && url.userInfo().isEmpty())
      html += QStringLiteral("<a href=\"%1\">%2</a>").arg(url.toString(QUrl::FullyEncoded).toHtmlEscaped(), label);
    else
      html += label;
    pos = m.capturedEnd();
  }
  return html + text.mid(pos).toHtmlEscaped();
}
