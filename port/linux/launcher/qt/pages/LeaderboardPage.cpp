// SPDX-License-Identifier: GPL-2.0-or-later
#include "LeaderboardPage.h"
#include "../LobbyPaint.h"
#include "../MeleeText.h"
#include "../SkinPaint.h"
#include "../Theme.h"

#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>

#include <algorithm>

namespace pages {
using namespace theme;

namespace {
constexpr double kLeft = 22, kTop = 92, kRowH = 44;
QString q(const std::string& s) { return QString::fromStdString(s); }
QColor blend(const QColor& a, const QColor& b, double k) {
  return QColor::fromRgbF(float(a.redF() * (1 - k) + b.redF() * k), float(a.greenF() * (1 - k) + b.greenF() * k),
                          float(a.blueF() * (1 - k) + b.blueF() * k));
}
bool same_user(const std::string& a, const std::string& b) { return !a.empty() && QString::compare(q(a), q(b), Qt::CaseInsensitive) == 0; }
}  // namespace

LeaderboardPage::LeaderboardPage(QWidget* parent) : QWidget(parent) {
  setMouseTracking(true);
  setAccessibleName(L10(QStringLiteral("Leaderboard")));
  setMinimumSize(520, int(kTop + 120 + 11 * kRowH + 40));
  search_ = new QLineEdit(this);
  search_->setPlaceholderText(L10(QStringLiteral("Name or code")));
  search_->setAccessibleName(L10(QStringLiteral("Name or code")));
  search_->setMaxLength(40);
  search_->setClearButtonEnabled(true);
  connect(search_, &QLineEdit::textChanged, this, [this] { update(); });
  place_search();
}

void LeaderboardPage::set_data(const core::yglobby::Data& d) {
  data_ = d;
  update();
}

void LeaderboardPage::place_search() {
  const auto& P = pal();
  const double right = width() - 30;
  search_->setGeometry(int(right - 64 - 8 - 100 - 12 - 180), 26, 180, 32);
  search_->setFont(theme::font(Face::F13));
  search_->setStyleSheet(QStringLiteral("QLineEdit { background: %1; color: %2; border: 1px solid %3; border-radius: 7px; padding: 0 8px; }")
                             .arg(darker(P.page, 0.72).name(), P.text.name(), P.line_strong.name()));
}

void LeaderboardPage::resizeEvent(QResizeEvent*) { place_search(); }

void LeaderboardPage::paintEvent(QPaintEvent*) {
  QPainter p(this);
  const auto& P = pal();
  const QColor ink(246, 244, 251), muted(182, 180, 200);
  const QFont f12 = theme::font(Face::F12), f13 = theme::font(Face::F13);
  const double left = kLeft, right = width() - 30, span = right - left;
  melee_text::draw(p, L10(QStringLiteral("Leaderboard")), left - 4, 24.1, 46, Qt::white, 0, 12);
  // All | Friends
  friends_ = QRectF(right - 100, 26, 100, 32);
  all_ = QRectF(friends_.left() - 8 - 64, 26, 64, 32);
  skin::button(p, all_, L10(QStringLiteral("All")), !friends_only_, hot_ == 0, false);
  skin::button(p, friends_, L10(QStringLiteral("Friends")), friends_only_, hot_ == 1, false);
  hline(p, left, 76, span, P.line_strong);

  const QString filter = search_->text().trimmed();
  auto matches = [&](const std::string& name, const std::string& user) {
    return filter.isEmpty() || q(name).contains(filter, Qt::CaseInsensitive) || q(user).contains(filter, Qt::CaseInsensitive);
  };
  auto is_friend = [&](const std::string& user) {
    for (const auto& pl : data_.players) if (same_user(user, pl.code)) return pl.friend_ || pl.link == 1;
    return false;
  };
  auto main_of = [&](const std::string& user) {
    for (const auto& pl : data_.players) if (same_user(user, pl.code)) return pl.main;
    return same_user(user, data_.me.code) ? data_.me.main : -1;
  };
  const double cPos = left + 4, cBadge = left + 50, cPlayer = left + 88, cRec = right - 70, cRate = right - 150, cMain = right - 210;
  double y = kTop;
  tx(p, L10(QStringLiteral("Melee Unlocked")) + QStringLiteral("  ·  ") + L10(QStringLiteral("Ranked singles")) +
            QStringLiteral("  ·  ") + L10(QStringLiteral("Top 10")), left, y, f13, muted, span);
  y += 28;
  tx(p, QStringLiteral("#"), cPos, y, f12, muted, 34, Qt::AlignRight);
  tx(p, L10(QStringLiteral("Player")), cPlayer, y, f12, muted);
  tx(p, L10(QStringLiteral("Main")), cMain, y, f12, muted);
  tx(p, L10(QStringLiteral("Rating")), cRate, y, f12, muted, 70, Qt::AlignRight);
  tx(p, QStringLiteral("W - L"), cRec, y, f12, muted, 66, Qt::AlignRight);
  y += 24;
  hline(p, left, y, span, P.line_strong);
  y += 2;
  const std::string me_user = data_.me_known ? data_.me.code : std::string();
  auto row = [&](const core::yglobby::Standing& r, bool me) {
    if (me) fill_box(p, left, y, span, kRowH, 6, blend(P.page, P.accent, 0.18));
    else hline(p, left, y + kRowH - 1, span, P.soft_page);
    tx(p, r.place > 0 ? QString::number(r.place) : QString(), cPos, y + 13, f13, me ? ink : P.text2, 34, Qt::AlignRight);
    skin::tier_badge(p, core::yglobby::tier_of_rating(r.rating), cBadge, y + 9, 26);
    const double name_w = std::max(60.0, cMain - cPlayer - 110);
    const QString name = q(r.name.empty() ? r.user : r.name);
    melee_text::draw(p, name, cPlayer, y + 15, 20, ink, name_w);
    const double nw = std::min(name_w, melee_text::width(name, 20));
    if (!r.name.empty() && r.user != r.name) tx(p, q(r.user), cPlayer + nw + 10, y + 14, f12, muted, std::max(0.0, cMain - cPlayer - nw - 16));
    if (const int m = main_of(r.user); m >= 0) skin::avatar(p, m, cMain + 8, y + 10, 24);
    tx(p, r.rating >= 0 ? QString::number(r.rating) : QString(), cRate, y + 13, f13, ink, 70, Qt::AlignRight);
    if (r.matches >= r.wins && r.wins >= 0)
      tx(p, QStringLiteral("%1 - %2").arg(r.wins).arg(r.matches - r.wins), cRec, y + 13, f13, P.text2, 66, Qt::AlignRight);
    y += kRowH;
  };
  bool any = false, me_listed = false;
  for (const auto& r : data_.leaders) {
    if (!matches(r.name, r.user) || (friends_only_ && !is_friend(r.user))) continue;
    any = true;
    const bool me = same_user(me_user, r.user);
    me_listed |= me;
    row(r, me);
  }
  if (!any) {
    fill_box(p, left, y + 6, span, 54, 7, darker(P.page, 0.73));
    const QString head = data_.leaders.empty() ? (data_.known ? QStringLiteral("Leaderboard unavailable") : QStringLiteral("Loading the leaderboard..."))
                                               : QStringLiteral("No matches in the top 10");
    melee_text::draw(p, L10(head), left + 16, y + 15, 19, muted, span - 32);
    tx(p, L10(QStringLiteral("Results come from the public YouGame ladder.")), left + 16, y + 36, f12, muted, span - 32);
  } else if (!me_listed && data_.me_known && data_.me.rating >= 0 && filter.isEmpty()) {   // you, under the table
    y += 10;
    hline(p, left, y, span, P.line_strong);
    y += 8;
    row({data_.me.name, data_.me.code, 0, data_.me.rating, -1, -1}, true);
  }
}

void LeaderboardPage::mouseMoveEvent(QMouseEvent* e) {
  const int hot = all_.contains(e->position()) ? 0 : friends_.contains(e->position()) ? 1 : -1;
  setCursor(hot >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
  if (hot != hot_) { hot_ = hot; update(); }
}
void LeaderboardPage::leaveEvent(QEvent*) { if (hot_ != -1) { hot_ = -1; update(); } }
void LeaderboardPage::mousePressEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton) return;
  if (all_.contains(e->position())) friends_only_ = false;
  else if (friends_.contains(e->position())) friends_only_ = true;
  else return;
  update();
}

}  // namespace pages
