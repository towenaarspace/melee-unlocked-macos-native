// SPDX-License-Identifier: GPL-2.0-or-later
#include "Dialogs.h"
#include "DesktopEntry.h"
#include "Theme.h"
#include "launcher_beta.h"
#include "launcher_core.h"
#ifdef __APPLE__
#include "../../../mac/launcher/qt_note.h"
#include "../../../mac/launcher/qt_room.h"
#include <QApplication>
#endif

#include <QCheckBox>
#include <QCursor>
#include <QDate>
#include <QDesktopServices>
#include <QDialog>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QUrl>
#include <QDialogButtonBox>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTextBrowser>
#include <QVBoxLayout>
#include <QComboBox>
#include <QHBoxLayout>
#include <algorithm>
#include <cstring>
#include <QGridLayout>
#include <QToolButton>
#include "pages/ReplaysPage.h"
#include <QFormLayout>
#include <QLineEdit>
#include <QSpinBox>

using theme::L10;
using theme::L10a;

namespace dialogs {
namespace {
QString html_escape(const std::string& s) {
#ifdef __APPLE__
  return mac_note_html(QString::fromStdString(s));
#else
  return QString::fromStdString(s).toHtmlEscaped();
#endif
}
bool g_open = false;   // one prompt at a time
}  // namespace

void whats_new(QWidget* parent) {
  QDialog d(parent);
  d.setWindowTitle(L10(QStringLiteral("What's new")));
  d.resize(620, 560);
  auto* text = new QTextBrowser(&d);
  text->setOpenExternalLinks(true);
  QString html;
  const auto releases = core::updates::whats_new();
  if (releases.empty()) html = QStringLiteral("<p>The changelog is still loading or could not be reached. Try again shortly.</p>");
  for (const auto& r : releases) {
    html += QStringLiteral("<h2>%1</h2>").arg(html_escape("Melee Unlocked " + r.version + (r.published.empty() ? "" : "  (" + r.published + ")")));
    bool list = false;
    for (const auto& line : r.notes) {
      const bool bullet = line.kind == core::updates::NoteLine::Kind::Bullet;
      if (bullet != list) { html += bullet ? QStringLiteral("<ul>") : QStringLiteral("</ul>"); list = bullet; }
      if (line.kind == core::updates::NoteLine::Kind::Heading) html += QStringLiteral("<h3>%1</h3>").arg(html_escape(line.text));
      else if (bullet) html += QStringLiteral("<li>%1</li>").arg(html_escape(line.text));
      else html += QStringLiteral("<p>%1</p>").arg(html_escape(line.text));
    }
    if (list) html += QStringLiteral("</ul>");
    if (r.notes.empty()) html += QStringLiteral("<p>(no notes)</p>");
  }
  text->setHtml(html);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &d);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
  auto* layout = new QVBoxLayout(&d);
  layout->addWidget(text);
  layout->addWidget(buttons);
  d.exec();
}

void send_logs(QWidget* parent) {
  QDialog d(parent);
  d.setWindowTitle(L10(QStringLiteral("Send recent game logs")));
  auto* label = new QLabel(L10(QStringLiteral("Sends the game's recent logs to the developer. Tell us what happened (optional):")), &d);
  label->setWordWrap(true);
  auto* note = new QPlainTextEdit(&d);
  note->setMinimumSize(440, 120);
  auto* buttons = new QDialogButtonBox(&d);
  buttons->addButton(L10(QStringLiteral("Send")), QDialogButtonBox::AcceptRole);
  buttons->addButton(QDialogButtonBox::Cancel);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
  auto* layout = new QVBoxLayout(&d);
  layout->addWidget(label);
  layout->addWidget(note);
  layout->addWidget(buttons);
  if (d.exec() == QDialog::Accepted) core::crash::send_report(note->toPlainText().toStdString());
}

void prompts(QWidget* parent) {
  if (g_open) return;
#ifdef __APPLE__
  // Defer the prompt until the window can take it. Its pending state is
  // consumed exactly once, including during an automatic update.
  if (QApplication::activeModalWidget() || core::game::playing() || core::crash::sending()) return;
  const bool can_update = core::crash::offer().empty() && core::updates::row().button_enabled;
#else
  constexpr bool can_update = true;
#endif
  g_open = true;
  if (can_update && core::versions::auto_update() && !core::game::playing() && core::updates::take_prompt()) {
    core::updates::install();   // Install updates automatically: no question, while no game runs
  } else if (can_update && !core::versions::auto_update() && core::updates::take_prompt()) {
    // The Windows launcher's words. Nothing installs without a Yes.
    QMessageBox box(QMessageBox::Question, L10(QStringLiteral("Update available")),
                    L10a(QStringLiteral("Melee Unlocked %1 is available (you have %2)."))
                        .arg(QString::fromStdString(core::updates::latest_version()), QString::fromStdString(core::updates::current_version())),
                    QMessageBox::Yes | QMessageBox::No, parent);
#ifdef __APPLE__
    box.setInformativeText(L10(QStringLiteral("Update and restart now? Your settings, saves and replays are kept. "
                                              "You can also update later from the Build page.")));
#else
    box.setInformativeText(QStringLiteral("Update now? The game folder is updated in place; settings, saves and replays are kept.\n\n"
                                          "No keeps this version; the Update button stays on the Play page."));
#endif
    box.setDefaultButton(QMessageBox::No);
    auto* automatic = new QCheckBox(L10(QStringLiteral("Install updates automatically from now on")), &box);
    box.setCheckBox(automatic);
    if (box.exec() == QMessageBox::Yes) {
      if (automatic->isChecked()) core::versions::set_auto_update(true);
      core::updates::install();
    }
  } else if (const std::string offer = core::crash::offer(); !offer.empty()) {
    QMessageBox box(QMessageBox::Warning, L10(QStringLiteral("Melee Unlocked")), QString::fromStdString(offer), QMessageBox::NoButton, parent);
    QPushButton* send = box.addButton(L10(QStringLiteral("Send")), QMessageBox::AcceptRole);
    box.addButton(L10(QStringLiteral("Not now")), QMessageBox::RejectRole);
    box.exec();
    if (box.clickedButton() == send) core::crash::send_report(std::string());
    core::crash::clear_offer();
  } else if (can_update && core::updates::take_notes_prompt()) {
    whats_new(parent);
#ifndef __APPLE__
  } else if (desktop_entry::offer_due()) {
    desktop_entry::offer(parent);
#endif
  }
  g_open = false;
}

void choose_version_menu(QWidget* parent) {
  QMenu menu(parent);
  const auto versions = core::versions::list();
  const QString active = QString::fromStdString(core::versions::active_label());
  if (!active.isEmpty()) {
    menu.addAction(L10(QStringLiteral("Back to the current install (Source Port)")), [] { core::versions::choose(std::string()); });
    menu.addSeparator();
  }
  QAction* automatic = menu.addAction(L10(QStringLiteral("Install updates automatically")));
  automatic->setCheckable(true);
  automatic->setChecked(core::versions::auto_update());
  QObject::connect(automatic, &QAction::toggled, [](bool on) { core::versions::set_auto_update(on); });
  if (launcher::beta::kShips) {
    QAction* beta = menu.addAction(L10(QStringLiteral("Beta: new lobby system (restarts the launcher)")));
    beta->setCheckable(true);
    beta->setChecked(core::settings::options().lobby_beta);
    QObject::connect(beta, &QAction::toggled, [](bool on) {
      auto o = core::settings::options();
      o.lobby_beta = on;
      core::settings::set_options(o);
    });
  }
  menu.addSeparator();
  QAction* current = menu.addAction(L10(QStringLiteral("Current install")), [] { core::versions::choose(std::string()); });
  current->setCheckable(true);
  current->setChecked(active.isEmpty());
  menu.addSeparator();
  auto pick = [parent](const core::versions::Version& v) {
    if (!v.installed) {
      QMessageBox box(QMessageBox::Question, L10(QStringLiteral("Choose game version")),
                      QStringLiteral("Install and select Melee Unlocked %1?\n\nIt will be kept in Versions beside the current build. "
                                     "Your ISO, settings, saves, and replays stay shared.").arg(QString::fromStdString(v.version)),
                      QMessageBox::Yes | QMessageBox::No, parent);
      box.setDefaultButton(QMessageBox::No);
      if (box.exec() != QMessageBox::Yes) return;
    }
    core::versions::choose(v.version);
  };
  QMenu* installed = menu.addMenu(L10(QStringLiteral("Installed versions")));
  std::vector<core::versions::Version> catalog;
  for (const auto& v : versions) {
    if (v.current) continue;
    catalog.push_back(v);
    if (!v.installed) continue;
    QAction* a = installed->addAction(QStringLiteral("v%1").arg(QString::fromStdString(v.version)), [pick, v] { pick(v); });
    a->setCheckable(true);
    a->setChecked(v.active);
  }
  installed->setEnabled(!installed->isEmpty());
  if (catalog.empty()) {
    menu.addAction(L10(QStringLiteral("Version history is still loading or could not be reached. Try again shortly.")))->setEnabled(false);
  }
  for (size_t i = 0; i < catalog.size(); i += 10) {
    QMenu* group = menu.addMenu(i == 0 ? L10(QStringLiteral("Recent releases"))
                                       : L10a(QStringLiteral("Older releases %1-%2")).arg(i + 1).arg(i + 10));
    for (size_t k = i; k < std::min(catalog.size(), i + 10); ++k) {
      const auto& v = catalog[k];
      const QDate date = QDate::fromString(QString::fromStdString(v.published), Qt::ISODate);
      QString text = QStringLiteral("v%1").arg(QString::fromStdString(v.version));
      if (date.isValid()) text += QLatin1Char('\t') + QLocale(QLocale::English).toString(date, QStringLiteral("MMM d, yyyy"));
      QAction* a = group->addAction(text, [pick, v] { pick(v); });
      a->setCheckable(true);
      a->setChecked(v.active);
    }
  }
  menu.exec(QCursor::pos());
}

bool slippi_menu(QWidget* parent) {
  QMenu menu(parent);
  bool open_game = false;
  const auto accounts = core::slippi::saved();
  for (size_t i = 0; i < accounts.size() && i < 30; ++i) {
    const auto& a = accounts[i];
    QAction* act = menu.addAction(QStringLiteral("%1  (%2)").arg(QString::fromStdString(a.name.empty() ? "?" : a.name),
                                                                 QString::fromStdString(a.code)),
                                  [&open_game, uid = a.uid] { core::slippi::use(uid); open_game = true; });
    act->setCheckable(true);
    act->setChecked(a.current);
  }
  if (accounts.empty()) menu.addAction(L10(QStringLiteral("No Slippi account yet")))->setEnabled(false);
  menu.addSeparator();
  menu.addAction(L10(QStringLiteral("Use the Slippi Launcher's account")), [&open_game] { core::slippi::use_slippi_launcher(); open_game = true; })
      ->setEnabled(core::slippi::has_own());
  menu.addAction(L10(QStringLiteral("Another account: log in once in the Slippi Launcher")))->setEnabled(false);
  menu.addAction(L10(QStringLiteral("Show my account")), [&open_game] { open_game = true; });
  menu.exec(QCursor::pos());
  return open_game;
}

void yougame_connect(QWidget* parent) {
  if (!core::yougame::state().signed_in) { core::yougame::connect_code(); return; }
  if (QMessageBox::question(parent, L10(QStringLiteral("YouGame")), L10(QStringLiteral("Disconnect your YouGame account from this launcher?")),
                            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes)
    core::yougame::disconnect();
}

void yougame_menu(QWidget* parent) {
  QMenu menu(parent);
  menu.addAction(L10(QStringLiteral("Open YouGame")), [] { QDesktopServices::openUrl(QUrl(QString::fromStdString(core::yougame::game_page()))); });
  menu.addAction(L10(QStringLiteral("Disconnect (switch account)")), [parent] { yougame_connect(parent); });
  menu.exec(QCursor::pos());
}

void use_disc(QWidget* parent, const QString& file) {
  if (file.isEmpty()) return;
  const QString ext = QFileInfo(file).suffix().toLower();
  if (ext != QStringLiteral("rvz") && ext != QStringLiteral("wia")) {
    std::string why;
    if (!core::settings::verify_iso(file.toStdString(), &why)) {
      QMessageBox::warning(parent, L10(QStringLiteral("Melee Unlocked")),
                           QStringLiteral("This disc can't be used: %1.\n\nMelee Unlocked needs your Melee NTSC 1.02 ISO (a full, unmodified "
                                          "disc image). Press Browse and pick that file.").arg(QString::fromStdString(why)));
      return;
    }
  }
  core::settings::choose_disc(file.toStdString());
}

void browse(QWidget* parent) {
  const QString start = QString::fromStdString(core::settings::iso().empty() ? core::settings::dir() : core::settings::iso());
  use_disc(parent, QFileDialog::getOpenFileName(parent, L10(QStringLiteral("Choose your Melee NTSC 1.02 disc image")), start,
                                                L10(QStringLiteral("GameCube disc image (*.iso *.gcm *.rvz *.wia);;All files (*)"))));
}


void create_room(QWidget* parent) {
  QDialog d(parent);
  d.setWindowTitle(L10(QStringLiteral("Create room")));
  auto* form = new QFormLayout;
  auto* privacy = new QComboBox(&d);
  privacy->addItems({L10(QStringLiteral("Public")), L10(QStringLiteral("Friends")), L10(QStringLiteral("Private"))});
  privacy->setCurrentIndex(1);
  auto* size = new QComboBox(&d);
  for (int n = 2; n <= 6; ++n) size->addItem(L10a(QStringLiteral("%1 players")).arg(n), n);
  size->setCurrentIndex(4);   // 6 players (12-18: 3v3 fits; a 4 limit closed seats 5 and 6)
  auto* pass = new QLineEdit(&d);
  pass->setPlaceholderText(L10(QStringLiteral("None")));
  pass->setMaxLength(24);
  auto* mode = new QComboBox(&d);
  mode->addItems({L10(QStringLiteral("Free-for-all")), L10(QStringLiteral("Teams"))});
  auto* stocks = new QSpinBox(&d);
  stocks->setRange(1, 99);
  stocks->setValue(4);
  auto* items = new QComboBox(&d);
  items->addItems({L10(QStringLiteral("Off")), L10(QStringLiteral("Very low")), L10(QStringLiteral("Low")), L10(QStringLiteral("Medium")),
                   L10(QStringLiteral("High")), L10(QStringLiteral("Very high"))});
#ifdef __APPLE__
  mac_room::Rules::read(QString::fromStdString(core::settings::dir()) + QStringLiteral("/launcher-social.ini"))
      .apply(privacy, size, mode, stocks, items);
#endif
  form->addRow(L10(QStringLiteral("Privacy")), privacy);
  form->addRow(L10(QStringLiteral("Room size")), size);
  form->addRow(L10(QStringLiteral("Password")), pass);
  form->addRow(L10(QStringLiteral("Mode")), mode);
  form->addRow(L10(QStringLiteral("Stocks")), stocks);
  form->addRow(L10(QStringLiteral("Items")), items);
  auto* buttons = new QDialogButtonBox(&d);
  buttons->addButton(L10(QStringLiteral("Cancel")), QDialogButtonBox::RejectRole);
  buttons->addButton(L10(QStringLiteral("Create room")), QDialogButtonBox::AcceptRole)->setDefault(true);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
  auto* col = new QVBoxLayout(&d);
  col->addLayout(form);
  col->addWidget(buttons);
  if (d.exec() != QDialog::Accepted) return;
  core::yglobby::create_room_with(privacy->currentIndex(), size->currentData().toInt(), pass->text().toStdString(),
                                  mode->currentIndex(), stocks->value(), items->currentIndex());
}

bool room_password(QWidget* parent, std::string* out) {
  QDialog d(parent);
  d.setWindowTitle(L10(QStringLiteral("Room password")));
  auto* col = new QVBoxLayout(&d);
  col->addWidget(new QLabel(L10(QStringLiteral("This room needs a password.")), &d));
  auto* pass = new QLineEdit(&d);
  pass->setEchoMode(QLineEdit::Password);
  pass->setMaxLength(24);
  col->addWidget(pass);
  auto* buttons = new QDialogButtonBox(&d);
  QPushButton* join = buttons->addButton(L10(QStringLiteral("Join")), QDialogButtonBox::AcceptRole);
  join->setDefault(true);
  join->setEnabled(false);
  buttons->addButton(L10(QStringLiteral("Cancel")), QDialogButtonBox::RejectRole);
  QObject::connect(pass, &QLineEdit::textChanged, join, [join](const QString& t) { join->setEnabled(!t.isEmpty()); });
  QObject::connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
  col->addWidget(buttons);
  pass->setFocus();
  if (d.exec() != QDialog::Accepted || pass->text().isEmpty()) return false;
  *out = pass->text().toStdString();
  return true;
}

void pick_mains(QWidget* parent) {
  QDialog d(parent, Qt::Popup);
  d.setWindowTitle(L10(QStringLiteral("Your mains")));
  const auto& P = theme::pal();
  auto* col = new QVBoxLayout(&d);
  auto* head = new QLabel(L10(QStringLiteral("Your mains")), &d);
  head->setFont(theme::font(theme::Face::F13b));
  col->addWidget(head);
  auto* grid = new QGridLayout;
  grid->setSpacing(4);
  col->addLayout(grid);
  int order[26];
  for (int i = 0; i < 26; ++i) order[i] = i;
  std::sort(order, order + 26, [](int a, int b) { return std::strcmp(core::yglobby::kCharacterNames[a], core::yglobby::kCharacterNames[b]) < 0; });
  std::vector<int> mains = core::yglobby::my_mains();
  std::vector<QToolButton*> cells;
  auto restyle = [&] {
    for (int k = 0; k < 26; ++k) {
      const int ch = order[k];
      const auto it = std::find(mains.begin(), mains.end(), ch);
      const QString edge = it == mains.end() ? QStringLiteral("transparent") : it == mains.begin() ? QStringLiteral("#F0C24A") : P.accent.name();
      cells[size_t(k)]->setStyleSheet(QStringLiteral("QToolButton { border: 2px solid %1; border-radius: 9px; background: %2; }"
                                                     "QToolButton:hover { background: %3; }").arg(edge, P.page.name(), P.raised.name()));
    }
  };
  for (int k = 0; k < 26; ++k) {
    auto* b = new QToolButton(&d);
    const int ch = order[k];
    b->setIcon(QIcon(QPixmap::fromImage(pages::stock_icon(ch, 0, 34))));
    b->setIconSize(QSize(34, 34));
    b->setFixedSize(46, 46);
    b->setToolTip(QString::fromUtf8(core::yglobby::kCharacterNames[ch]));
    b->setAccessibleName(b->toolTip());
    QObject::connect(b, &QToolButton::clicked, &d, [&, ch] {
      const auto it = std::find(mains.begin(), mains.end(), ch);
      if (it != mains.end()) mains.erase(it);                                              // one of yours: off
      else { mains.insert(mains.begin(), ch); if (mains.size() > 3) mains.resize(3); }   // new: your picture
      core::yglobby::set_my_mains(mains);
      restyle();
    });
    grid->addWidget(b, k / 7, k % 7);
    cells.push_back(b);
  }
  auto* foot = new QHBoxLayout;
  auto* clear = new QPushButton(L10(QStringLiteral("Clear")), &d);
  auto* done = new QPushButton(L10(QStringLiteral("Done")), &d);
  foot->addWidget(clear);
  foot->addStretch(1);
  foot->addWidget(done);
  col->addLayout(foot);
  QObject::connect(clear, &QPushButton::clicked, &d, [&] { mains.clear(); core::yglobby::set_my_mains(mains); restyle(); });
  QObject::connect(done, &QPushButton::clicked, &d, &QDialog::accept);
  restyle();
  d.adjustSize();
  QPoint at = QCursor::pos() + QPoint(-d.width() / 2, 8);
  d.move(at);
  d.exec();
}

}  // namespace dialogs
