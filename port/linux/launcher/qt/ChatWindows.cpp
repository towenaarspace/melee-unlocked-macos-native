// SPDX-License-Identifier: GPL-2.0-or-later
#include "ChatWindows.h"
#include "SwiftChat.h"
#include "Theme.h"
#include "ChatText.h"

#include <QFrame>
#include <algorithm>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QScrollBar>
#include <QTextBrowser>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

using theme::L10;
using theme::L10a;

namespace {
constexpr int kW = 280, kOpenH = 320, kFoldH = 36, kGap = 10;
QString q(const std::string& s) { return QString::fromStdString(s); }
QString bare(const std::string& s) { const auto h = s.find('#'); return q(h != std::string::npos && h > 0 ? s.substr(0, h) : s); }
}  // namespace

ChatWindows::ChatWindows(QWidget* host) : QObject(host), host_(host) {
  if (swift_chat::available())
    swift_chat::on_drag([this](const std::string& user, double dx, double dy, bool double_click) {
      if (double_click) offsets_.erase(user);
      else offsets_[user] += QPointF(dx, dy);
      place_swift(user);
    });
}

// Windows' docked chats (launcher_skin_beta.inl beta_dms): newest on the right along the bottom, an open window over
// its place, a folded one as its tab.
void ChatWindows::update_swift(const std::vector<core::yglobby::DmChat>& chats, int right, int bottom, bool shown) {
  for (auto it = swift_.begin(); it != swift_.end();) {
    const bool open = std::any_of(chats.begin(), chats.end(), [&](const auto& c) { return c.user == it->first; });
    if (open) { ++it; continue; }
    it->second.view->deleteLater();
    offsets_.erase(it->first);
    it = swift_.erase(it);
  }
  int x = right;
  for (auto c = chats.rbegin(); c != chats.rend(); ++c) {
    SwiftBox& b = swift_[c->user];
    if (!b.view) b.view = swift_chat::conversation(host_, c->user);
    if (!b.view) continue;
    const int w = c->expanded ? 300 : 200, h = c->expanded ? 380 : 40;
    x -= w;
    b.open = c->expanded;
    b.base = QRect(x, bottom - h, w, h);
    x -= kGap;
    if (!shown || x + w < 0) { b.view->hide(); continue; }
    place_swift(c->user);
    b.view->show();
    b.view->raise();
  }
}
void ChatWindows::place_swift(const std::string& user) {
  auto it = swift_.find(user);
  if (it == swift_.end() || !it->second.view) return;
  QRect r = it->second.base;
  if (it->second.open) {   // only an open window moves; kept inside the window
    const QPointF off = offsets_.count(user) ? offsets_[user] : QPointF();
    r.translate(off.toPoint());
    r.moveLeft(std::clamp(r.left(), 0, std::max(0, host_->width() - r.width())));
    r.moveTop(std::clamp(r.top(), 0, std::max(0, host_->height() - r.height())));
  }
  it->second.view->setGeometry(r);
}

ChatWindows::Box& ChatWindows::box_for(const core::yglobby::DmChat& chat) {
  auto found = boxes_.find(chat.user);
  if (found != boxes_.end()) return found->second;
  const auto& P = theme::pal();
  Box b;
  b.frame = new QFrame(host_);
  b.frame->setObjectName(QStringLiteral("chatwin"));
  b.frame->setStyleSheet(QStringLiteral(
      "#chatwin { background: %1; border: 1px solid %2; border-radius: 10px; }"
      "QLabel { color: %3; background: transparent; }"
      "QToolButton { color: %4; background: transparent; border: none; font-size: 15px; padding: 0 4px; }"
      "QToolButton:hover { color: %3; }"
      "QTextBrowser { background: transparent; color: %3; border: none; }"
      "QLineEdit { background: %5; color: %3; border: 1px solid %2; border-radius: 7px; padding: 5px 8px; }")
      .arg(P.raised.name(), P.line_strong.name(), P.text.name(), P.dim.name(), P.page.name()));
  auto* col = new QVBoxLayout(b.frame);
  col->setContentsMargins(12, 6, 8, 10);
  col->setSpacing(6);
  auto* head = new QHBoxLayout;
  b.title = new QLabel(b.frame);
  b.title->setFont(theme::font(theme::Face::F13b));
  b.fold = new QToolButton(b.frame);
  b.fold->setText(QStringLiteral("–"));
  b.fold->setAccessibleName(L10(QStringLiteral("Minimise")));
  b.close = new QToolButton(b.frame);
  b.close->setText(QStringLiteral("×"));
  b.close->setAccessibleName(L10(QStringLiteral("Close")));
  head->addWidget(b.title, 1);
  head->addWidget(b.fold);
  head->addWidget(b.close);
  col->addLayout(head);
  b.view = new chat_text::ChatView(b.frame);   // the codes in a message (:walter:, :fox:) as their icons
  b.view->setOpenLinks(false);
  b.view->setFont(theme::font(theme::Face::F13));
  col->addWidget(b.view, 1);
  b.edit = new QLineEdit(b.frame);
  b.edit->setPlaceholderText(L10(QStringLiteral("Message")));
  b.edit->setMaxLength(500);
  b.edit->setFont(theme::font(theme::Face::F13));
  // The emoji and fighter picker at the right end of the Message box (launcher_skin_beta.inl picker_button).
  b.pick = new QToolButton(b.frame);
  b.pick->setText(QStringLiteral("\U0001F642"));
  b.pick->setAccessibleName(L10(QStringLiteral("Emoji")));
  b.pick->setToolTip(L10(QStringLiteral("Emoji")));
  auto* typing = new QHBoxLayout;
  typing->setSpacing(4);
  typing->addWidget(b.edit, 1);
  typing->addWidget(b.pick);
  col->addLayout(typing);
  {
    QPointer<QLineEdit> box(b.edit);
    QToolButton* pick = b.pick;
    connect(b.pick, &QToolButton::clicked, this, [box, pick] {
      chat_text::open_picker(pick, pick->mapToGlobal(QPoint(pick->width(), 0)), [box](const QString& add) { if (box) box->insert(add); });
    });
  }
  const std::string user = chat.user;
  connect(b.fold, &QToolButton::clicked, this, [user] { core::yglobby::dm_toggle(user); });
  connect(b.close, &QToolButton::clicked, this, [user] { core::yglobby::dm_close(user); });
  QLineEdit* edit = b.edit;
  connect(b.edit, &QLineEdit::returnPressed, this, [user, edit] {
    const QString t = edit->text().trimmed();
    if (t.isEmpty()) return;
    core::yglobby::dm_send(user, t.toStdString());
    edit->clear();
  });
  connect(b.view, &QTextBrowser::anchorClicked, this, [](const QUrl& url) {
    if (url.scheme() == QLatin1String("party")) core::yglobby::join_party_code(url.path().toStdString(), url.fragment().toStdString());
  });
  return boxes_.emplace(chat.user, b).first->second;
}

void ChatWindows::update(const std::vector<core::yglobby::DmChat>& chats, int right, int bottom, bool shown) {
  if (swift_chat::available()) { update_swift(chats, right, bottom, shown); return; }
  // Gone conversations lose their windows.
  for (auto it = boxes_.begin(); it != boxes_.end();) {
    const bool open = std::any_of(chats.begin(), chats.end(), [&](const auto& c) { return c.user == it->first; });
    if (open) { ++it; continue; }
    it->second.frame->deleteLater();
    it = boxes_.erase(it);
  }
  int x = right;
  const auto& P = theme::pal();
  for (auto c = chats.rbegin(); c != chats.rend(); ++c) {
    Box& b = box_for(*c);
    const int h = c->expanded ? kOpenH : kFoldH;
    x -= kW;
    if (!shown || x < 0) { b.frame->hide(); continue; }
    b.frame->setGeometry(x, bottom - h, kW, h);
    x -= kGap;
    QString title = bare(c->name.empty() ? c->code : c->name);
    if (c->unread > 0 && !c->expanded) title += QStringLiteral("  (%1)").arg(c->unread);
    b.title->setText(title);
    b.fold->setText(c->expanded ? QStringLiteral("–") : QStringLiteral("□"));
    b.view->setVisible(c->expanded);
    b.edit->setVisible(c->expanded);
    b.pick->setVisible(c->expanded);
    if (c->expanded) {
      QString html;
      if (c->loading && c->messages.empty()) html = QStringLiteral("<p style='color:%1'>Loading the messages...</p>").arg(P.dim.name());
      for (const auto& m : c->messages) {
        const QString who = m.mine ? L10(QStringLiteral("You")) : bare(c->name);
        html += QStringLiteral("<p style='margin:0 0 4px 0'><b style='color:%1'>%2</b> %3")
                    .arg((m.mine ? QColor(0x6B, 0xD3, 0x8B) : P.accent).name(), who.toHtmlEscaped(), chat_text::ChatView::html(m.text));
        const std::string code = core::yglobby::invite_code_in(m.text);
        if (!code.empty() && !m.mine) {
          html += QStringLiteral(" <a style='color:%1' href='party:%2#%3'>Join</a>")
                      .arg(P.accent.name(), q(code), QString::fromUtf8(QUrl::toPercentEncoding(q(c->name))));
          if (core::yglobby::room_locked(code))   // the invite said so (1.0.72): Join asks for it first
            html += QStringLiteral(" <span style='color:%1'>\u00B7 %2</span>").arg(P.dim.name(), L10(QStringLiteral("Password needed")).toHtmlEscaped());
        }
        html += QStringLiteral("</p>");
      }
      if (!c->note.empty()) html += QStringLiteral("<p style='color:%1'>%2</p>").arg(P.dim.name(), q(c->note).toHtmlEscaped());
      if (html != b.shown) {   // new lines: follow them, unless the reader scrolled back to older ones
        QScrollBar* bar = b.view->verticalScrollBar();
        const bool at_end = b.shown.isEmpty() || bar->value() >= bar->maximum() - 4;
        const int was = bar->value();
        b.shown = html;
        b.view->setHtml(html);
        if (at_end) b.view->moveCursor(QTextCursor::End);
        else bar->setValue(was);
      }
    }
    b.frame->show();
    b.frame->raise();
  }
}
