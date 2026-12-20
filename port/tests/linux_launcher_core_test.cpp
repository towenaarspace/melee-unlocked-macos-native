// The Linux launcher's UI-free core (port/linux/launcher/core): launcher.ini round
// trip with the Windows key names, lines it does not read kept on save, the disc check, the replay list's search
// and hide-short rule, --play --mod name lookup, and the Friends join box's answer to input it cannot use.
// Includes only launcher_core.h: no compat layer, as a Qt file would.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "launcher_core.h"
#include "core_internal.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>
#include <unistd.h>

namespace fs = std::filesystem;

namespace {
int g_failures = 0;
#define CHECK(cond)                                                                    \
  do {                                                                                 \
    if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_failures; } \
  } while (0)

std::vector<std::string> read_lines(const fs::path& p) {
  std::ifstream f(p);
  std::vector<std::string> out;
  for (std::string line; std::getline(f, line);) out.push_back(line);
  return out;
}
bool has_line(const std::vector<std::string>& lines, const std::string& want) {
  for (const auto& l : lines) if (l == want) return true;
  return false;
}
void write_file(const fs::path& p, const std::string& text) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary | std::ios::trunc) << text;
}
// A disc image header: game id, version byte, the NKit tag at 0x200, then the size (sparse).
void write_disc(const fs::path& p, const char* id, char version, bool nkit, unsigned long long size) {
  {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    std::string hdr(0x204, '\0');
    hdr.replace(0, 6, id);
    hdr[7] = version;
    if (nkit) hdr.replace(0x200, 4, "NKIT");
    f << hdr;
  }
  fs::resize_file(p, size);
}

void test_ini_round_trip(const fs::path& dir) {
  const fs::path iso = dir / "melee.iso";
  write_disc(iso, "GALE01", 2, false, 1459978240ull);
  // As the Windows launcher writes it: its own keys this launcher does not read, in among the shared ones.
  write_file(dir / "launcher.ini",
             "iso=" + iso.string() + "\n"
             "accent=#8E54EF\n"
             "savereplays=0\n"
             "skinsize=1300,760\n"
             "skincolor=#3A7F5C\n"
             "dmstyle=1\n"
             "engine=1\n"
             "cpubuild=2\n"
             "vanilla=1\n"
             "vanillaowncode=1\n"
             "autoupdate=1\n"
             "notesseen=1.0.60\n"
             "activeversion=../escape\n"
             "compressreplays=1\n"
             "sbdownloads=1\n"
             "replaysort=2\n"
             "replayhideshort=1\n"
             "language=fr\n"
             "\n");
  core::settings::set_dir(dir.string());
  core::settings::load_ini();
  CHECK(core::settings::iso() == iso.string());
  auto o = core::settings::options();
  CHECK(!o.save_replays);
  CHECK(o.compress_replays);
  CHECK(o.sb_downloads);   // Stage Builder's "Opponent stages", Windows' key
  CHECK(o.replay_sort == 2);
  CHECK(o.replay_hide_short);
  CHECK(!o.replay_as_played);
  CHECK(o.replay_folder.empty());
  // The Brawl Online look's keys, in Windows' format.
  CHECK(core::look::skin_color() == 0x3A7F5Cu);
  CHECK(core::look::skin_size().w == 1300 && core::look::skin_size().h == 760);
  // The Game page's keys, in Windows' format.
  auto c = core::game::choices();
  CHECK(c.vanilla && c.vanilla_own_code && c.cpu_build == core::game::CpuBuild::Compatibility);
  CHECK(core::versions::auto_update());
  CHECK(core::versions::list().size() >= 1 && core::versions::list()[0].active);   // an unsafe folder is never used

  o.save_replays = true;           // savereplays=0 must go, not be kept as an unread line
  o.replay_as_played = true;
  o.replay_sort = 9;               // clamped to 3
  o.replay_folder = (dir / "Elsewhere").string();
  core::settings::set_options(o);
  CHECK(!core::restart_requested());   // the beta switch did not change
  CHECK(has_line(read_lines(dir / "launcher.ini"), "sbdownloads=1"));   // kept, read as a known line
  o.sb_downloads = false;              // "Opponent stages" off: its line goes, and no restart
  core::settings::set_options(o);
  CHECK(!core::restart_requested());
  CHECK(!has_line(read_lines(dir / "launcher.ini"), "sbdownloads=1"));
  CHECK(!core::settings::options().sb_downloads);

  const auto lines = read_lines(dir / "launcher.ini");
  CHECK(has_line(lines, "accent=#8E54EF"));
  CHECK(has_line(lines, "dmstyle=1"));
  CHECK(has_line(lines, "engine=1"));
  CHECK(has_line(lines, "cpubuild=2"));
  CHECK(has_line(lines, "vanilla=1"));
  CHECK(has_line(lines, "vanillaowncode=1"));
  CHECK(has_line(lines, "autoupdate=1"));
  CHECK(has_line(lines, "notesseen=1.0.60"));
  CHECK(!has_line(lines, "activeversion=../escape"));
  CHECK(has_line(lines, "skinsize=1300,760"));
  CHECK(has_line(lines, "skincolor=#3A7F5C"));
  CHECK(has_line(lines, "language=fr"));
  CHECK(!has_line(lines, "savereplays=0"));
  CHECK(has_line(lines, "replayasplayed=1"));
  CHECK(has_line(lines, "replaysort=3"));
  CHECK(has_line(lines, "replaydir=" + (dir / "Elsewhere").string()));
  int iso_lines = 0;
  for (const auto& l : lines) if (l.rfind("iso=", 0) == 0) ++iso_lines;
  CHECK(iso_lines == 1);
  CHECK((fs::status(dir / "launcher.ini").permissions() & fs::perms::group_read) == fs::perms::none);

  // Loading again reads the file alone (no state left from before), and a second save keeps the unknown lines once.
  core::settings::load_ini();
  o = core::settings::options();
  CHECK(o.save_replays && o.replay_as_played && o.replay_sort == 3);
  core::settings::save_ini();
  int accents = 0;
  for (const auto& l : read_lines(dir / "launcher.ini")) if (l == "accent=#8E54EF") ++accents;
  CHECK(accents == 1);

  // Vanilla off keeps the own-code choice, as Windows does.
  c.vanilla = false;
  core::game::set_choices(c);
  CHECK(!has_line(read_lines(dir / "launcher.ini"), "vanilla=1"));
  CHECK(has_line(read_lines(dir / "launcher.ini"), "vanillaowncode=1"));

  // The default replay folder typed in by hand is stored as no line at all.
  core::settings::set_replay_folder(dir.string() + "/Replays");
  CHECK(core::settings::options().replay_folder.empty());
  CHECK(core::replays::replay_dir() == dir.string() + "/Replays");

  // A saved disc that is gone falls back to melee.iso beside the launcher.
  write_file(dir / "launcher.ini", "iso=" + (dir / "gone.iso").string() + "\n");
  core::settings::load_ini();
  CHECK(core::settings::iso() == iso.string());
}

void test_verify_iso(const fs::path& dir) {
  std::string why;
  CHECK(!core::settings::verify_iso((dir / "missing.iso").string(), &why));
  CHECK(why == "cannot open the file");
  write_disc(dir / "pal.iso", "GALP01", 2, false, 1459978240ull);
  CHECK(!core::settings::verify_iso((dir / "pal.iso").string(), &why));
  CHECK(why.find("not a Melee NTSC disc (game id GALP01)") == 0);
  write_disc(dir / "v100.iso", "GALE01", 0, false, 1459978240ull);
  CHECK(!core::settings::verify_iso((dir / "v100.iso").string(), &why));
  CHECK(why == "Melee NTSC 1.00; version 1.02 is required");
  write_disc(dir / "nkit.iso", "GALE01", 2, true, 1459978240ull);
  CHECK(!core::settings::verify_iso((dir / "nkit.iso").string(), &why));
  CHECK(why.find("an NKit image") == 0);
  write_disc(dir / "small.iso", "GALE01", 2, false, 500000000ull);
  CHECK(!core::settings::verify_iso((dir / "small.iso").string(), &why));
  CHECK(why == "too small to be a full disc image (500 MB)");
  write_disc(dir / "good.iso", "GALE01", 2, false, 1459978240ull);
  CHECK(core::settings::verify_iso((dir / "good.iso").string(), &why));
}

void test_replay_filter(const fs::path& dir) {
  // Files that are not real replays still list (as the Windows launcher does) with no length.
  write_file(dir / "Replays" / "Game_20261201T120000.slp", "not a replay");
  write_file(dir / "Replays" / "sub" / "Game_20261202T120000.slpz", "not a replay");
  write_file(dir / "Replays" / "notes.txt", "not listed");
  core::replays::refresh();
  for (int i = 0; i < 500 && core::replays::scanning(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  CHECK(!core::replays::scanning());
  const auto all = core::replays::snapshot("", false);
  CHECK(all.size() == 2);
  const auto found = core::replays::snapshot("20261202", false);
  CHECK(found.size() == 1 && found[0].file_name == "Game_20261202T120000.slpz");
  CHECK(core::replays::snapshot("GAME_2026", false).size() == 2);   // any case
  CHECK(core::replays::snapshot("nothing like this", false).empty());
  CHECK(core::replays::snapshot("", true).size() == 2);              // no length read: never hidden on a guess
  CHECK(core::replays::snapshot("game 1202", false).size() == 1);    // every word must be found
  CHECK(core::replays::total() == 2);

  // The shared rules (launcher_replay_stats.h): short games, length sorts, clocks, the Overall table.
  {
    namespace rs = launcher::replay_stats;
    launcher::replay::Info r;
    r.last_frame = -123;
    CHECK(!rs::is_short(r) && rs::duration(r).empty());
    r.last_frame = 1000;
    CHECK(rs::is_short(r) && rs::duration(r) == "0m 18s");
    r.last_frame = 10917;   // (10917 + 123) / 60 = 184 s
    CHECK(!rs::is_short(r) && rs::duration(r) == "3m 04s" && rs::clock(3600) == "1:00");
    CHECK(rs::length_before(5000, -123, false) && !rs::length_before(-123, 5000, true));   // unknown last either way
    CHECK(rs::length_before(5000, 4000, true) && rs::length_before(4000, 5000, false));
    CHECK(rs::search_words("  Fox  BATTLEfield ") == std::vector<std::string>({"fox", "battlefield"}));
    r.players.resize(2);
    r.players[0].kills = 3; r.players[1].kills = 1;
    r.players[0].openings = 9; r.players[1].openings = 4;
    r.players[0].neutral_wins = 3; r.players[1].neutral_wins = 1;
    const auto rows = rs::overall_rows(r);
    CHECK(rows.size() == 17 && rows[0].section && rows[0].label == "Offense");
    CHECK(rows[1].label == "Kills" && rows[1].better == 0);
    CHECK(rows[4].label == "Openings / Kill" && rows[4].value[0] == "3.0" && rows[4].value[1] == "4.0" && rows[4].better == 0);
    CHECK(rows[9].label == "Neutral Wins" && rows[9].value[0] == "3 (75%)" && rows[9].value[1] == "1 (25%)");
    CHECK(rows[7].better == -1);   // Actions rows mark nothing
  }

  // The queue toggles.
  CHECK(!core::replays::queued(all[0].path));
  core::replays::toggle_queue(all[0].path);
  CHECK(core::replays::queued(all[0].path) && core::replays::queue().size() == 1);
  core::replays::toggle_queue(all[0].path);
  CHECK(core::replays::queue().empty());
  // Sort orders keep every replay; least recent is the reverse of most recent.
  const auto newest = core::replays::snapshot("", false, core::replays::Sort::MostRecent);
  const auto oldest = core::replays::snapshot("", false, core::replays::Sort::LeastRecent);
  CHECK(newest.size() == 2 && oldest.size() == 2 && newest[0].path == oldest[1].path);
  CHECK(newest[0].compressed != newest[1].compressed);   // one .slp, one .slpz

  // Compress all: files that are not finished replays are left alone and counted.
  core::replays::start_batch(true);
  for (int i = 0; i < 500 && core::replays::batch().running; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  const auto b = core::replays::batch();
  CHECK(!b.running && b.total == 1 && b.failed == 1);
  CHECK(fs::exists(dir / "Replays" / "Game_20261201T120000.slp"));
  for (int i = 0; i < 500 && core::replays::scanning(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));

  // Delete goes to the trash (here the test's own home), never removed outright.
  const fs::path victim = dir / "Replays" / "Game_20261201T120000.slp";
  std::string why;
  CHECK(core::replays::remove(victim.string(), &why));
  CHECK(!fs::exists(victim));
  bool in_trash = false;
  std::error_code ec;
  for (fs::recursive_directory_iterator it(dir / ".local" / "share" / "Trash", ec), end; !ec && it != end; it.increment(ec))
    if (it->path().filename() == victim.filename()) in_trash = true;
  CHECK(in_trash);
  for (int i = 0; i < 500 && core::replays::scanning(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
}

void test_mod_lookup(const fs::path& dir) {
  write_file(dir / "Mods" / "Discs" / "Akaneia.iso", "x");
  write_file(dir / "Mods" / "Discs" / "readme.txt", "x");
  write_file(dir / "Mods" / "Saves" / "TrainingModeCE.GCI", "x");
  const auto akaneia = core::mods::find("akan");
  CHECK(akaneia && akaneia->stem == "Akaneia" && akaneia->kind == "disc");
  const auto te = core::mods::find("trainingmodece");
  CHECK(te && te->kind == "te");
  CHECK(!core::mods::find("20XX"));
  CHECK(core::mods::list().size() == 2);
}

void test_friends_join(const fs::path&) {
  core::friends::join("!!", 4);
  CHECK(core::status::text() == "Enter a connect code, public room name, Friends room code, or invite link.");
}
}  // namespace

// The mod manager (core/mods_core.cpp): the catalog's cards carry the Windows wording, and a file that is not the
// verified release is refused with nothing left in Mods.
void wait_mods() {
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  for (int i = 0; i < 300 && core::mods::busy(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
}
void test_mod_manager(const fs::path& dir) {
  setenv("MELEE_LAUNCHER_TEST_NO_API", "1", 1);
  core::settings::set_dir(dir.string());
  core::mods::rescan();
  wait_mods();
  auto cards = core::mods::cards();
  auto card = [&](const std::string& id) {
    for (const auto& c : cards)
      if (c.id == id) return c;
    return core::mods::Card{};
  };
  CHECK(card("builtin-20xx-melee-103").name == "20XX Melee 1.03");
  CHECK(card("builtin-20xx-melee-103").primary.label == "Turn on");
  CHECK(card("te").primary.label == "Get" && card("te").primary.enabled);
  CHECK(card("te").remove.shown && !card("te").remove.enabled);
  CHECK(card("hackpack").primary.label == "Not supported yet" && !card("hackpack").primary.enabled);
  CHECK(card("shffl").primary.label == "Not supported yet");
  CHECK(card("melee3d").second.label == "Add file...");
  CHECK(core::mods::summary() == "Mods: none active");
  // The built-in switch writes the game's melee103 setting and keeps the other lines.
  { std::ofstream(dir / "port-settings.ini") << "volume 70\n"; }
  core::mods::press("builtin-20xx-melee-103", core::mods::Slot::Toggle);
  cards = core::mods::cards();
  CHECK(card("builtin-20xx-melee-103").on);
  {
    std::ifstream in(dir / "port-settings.ini");
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(text.find("volume 70") != std::string::npos && text.find("melee103 1") != std::string::npos);
  }
  // A patch that is not the catalog's: refused, nothing built.
  const fs::path patch = dir / "not-a-mod.xdelta";
  { std::ofstream(patch, std::ios::binary) << "VCD\xc4 not the verified patch"; }
  auto count = [&](const fs::path& d) {
    std::error_code e;
    size_t n = 0;
    if (fs::is_directory(d, e))
      for (auto it = fs::recursive_directory_iterator(d, e); !e && it != fs::recursive_directory_iterator(); it.increment(e)) ++n;
    return n;
  };
  const size_t before = count(dir / "Mods");
  core::mods::install_file(patch.string());
  wait_mods();
  core::mods::Tone tone;
  CHECK(core::mods::footer(&tone) == "This archive is not in the verified catalog. Drop a finished .iso or .gci instead.");
  CHECK(count(dir / "Mods") == before);
  unsetenv("MELEE_LAUNCHER_TEST_NO_API");
}

// The YouGame lobby (launcher_yglobby.cpp, compiled unchanged): lobbypreview=1's sample data comes through by value,
// and its launcher.ini line is kept as Windows writes it.
void test_lobby(const fs::path& dir) {
  core::settings::set_dir(dir.string());
  core::yglobby::set_preview(true);
  const auto d = core::yglobby::current();
  CHECK(d.preview && d.known);
  CHECK(!d.players.empty() && !d.rooms.empty() && !d.live.empty());
  CHECK(d.online > 0);
  CHECK(core::yglobby::tier_of_rating(1350) == 3 && std::string(core::yglobby::tier_name(3)) == "Platinum");
  {
    std::ifstream in(dir / "launcher.ini");
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(text.find("lobbypreview=1") != std::string::npos);
  }
  core::settings::load_ini();
  CHECK(core::yglobby::preview());
  core::yglobby::set_preview(false);
  core::settings::load_ini();
  CHECK(!core::yglobby::preview());
  CHECK(core::yglobby::status_line("public rooms").find("public rooms") != std::string::npos);
  // Your mains: up to three, no repeats, kept in lobby-profile.json beside its other fields.
  { std::ofstream(dir / "lobby-profile.json") << "{\"keep\": 7}"; }
  core::yglobby::set_my_mains({2, 9, 2, 20, 13});
  CHECK((core::yglobby::my_mains() == std::vector<int>{2, 9, 20}));
  CHECK(core::yglobby::my_main() == 2 && core::yglobby::main_picked());
  {
    std::ifstream in(dir / "lobby-profile.json");
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(text.find("\"keep\"") != std::string::npos && text.find("mains") != std::string::npos);
  }
  core::yglobby::set_my_mains({});
  CHECK(core::yglobby::my_mains().empty() && !core::yglobby::main_picked());
}

// meleeunlocked://play/<mode>, as Windows' link_play_mode reads it: case ignored, quoted or with a trailing slash.
void test_links() {
  CHECK(core::links::play_mode("meleeunlocked://play/ranked") == "ranked");
  CHECK(core::links::play_mode("\"MeleeUnlocked://Play/Unranked/\"") == "unranked");
  CHECK(core::links::play_mode("meleeunlocked://play/ranked-doubles?x=1") == "ranked-doubles");
  CHECK(core::links::play_mode("meleeunlocked://play/friends") == "friends");
  CHECK(core::links::play_mode("meleeunlocked://play/rm -rf").empty());
  CHECK(core::links::play_mode("meleeunlocked://watch/ranked").empty());
  CHECK(core::links::play_mode("https://yougame.co").empty());
  CHECK(!core::links::open("meleeunlocked://play/nothing"));
}

// language= picks lang/<code>.txt beside the launcher, matched by the English wording; no line follows the desktop.
void test_language(const fs::path& dir) {
  core::settings::set_dir(dir.string());
  fs::create_directories(dir / "lang");
  { std::ofstream(dir / "lang" / "de.txt") << "@Play = Spielen\n@Not installed = Nicht installiert\n"; }
  { std::ofstream(dir / "launcher.ini") << "language=de\nsomething=kept\n"; }
  core::settings::load_ini();
  CHECK(core::lang::current() == "de");
  CHECK(core::lang::tx("Play") == "Spielen");
  CHECK(core::lang::tx("No such line") == "No such line");
  bool listed = false;
  for (const auto& l : core::lang::languages()) listed |= l.code == "ja" && !l.native.empty();
  CHECK(listed);
  { std::ofstream(dir / "launcher.ini") << "something=kept\n"; }
  setenv("LANG", "C.UTF-8", 1);
  core::settings::load_ini();
  CHECK(core::lang::current() == "en" && core::lang::tx("Play") == "Play");
}

// The older Linux sign-in by code moves once to the lobby's (one sign-in, as on Windows), owner-only.
void test_signin_move(const fs::path& dir) {
  unsetenv("MELEE_YOUGAME_SITE");
  const fs::path old = dir / ".config" / "melee-unlocked" / "yougame-signin";
  fs::create_directories(old.parent_path());
  { std::ofstream(old) << "refresh-token-for-test"; }
  core::internal::move_codeflow_signin();
  const fs::path now = dir / ".local/share/Melee Unlocked/yougame-signin.bin";
  std::string moved;
  { std::ifstream in(now); std::getline(in, moved); }
  CHECK(moved == "refresh-token-for-test");
  CHECK(!fs::exists(old));
  CHECK((fs::status(now.parent_path()).permissions() & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
  CHECK((fs::status(now).permissions() & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
  // A sign-in already there is never replaced.
  { std::ofstream(old) << "older"; }
  core::internal::move_codeflow_signin();
  { std::ifstream in(now); std::getline(in, moved); }
  CHECK(moved == "refresh-token-for-test");
}

// A switch made in the Slippi Launcher reaches this install (Windows 1.0.71): the first look only notes the Slippi
// Launcher's account; after a switch there, this install's own sign-in is kept in the list and no longer used.
void test_slippi_follow(const fs::path& dir) {
  const fs::path install = dir / "follow";
  fs::create_directories(install);
  core::settings::set_dir(install.string());
  const fs::path theirs = dir / ".config" / "Slippi Launcher" / "netplay" / "User" / "Slippi" / "user.json";
  auto account = [](const std::string& uid, const std::string& code) {
    return "{\"uid\":\"" + uid + "\",\"displayName\":\"" + uid + "\",\"connectCode\":\"" + code + "\",\"playKey\":\"k\"}";
  };
  write_file(theirs, account("first", "FRST#1"));
  CHECK(core::slippi::account().code == "FRST#1");
  // Picked in Melee Unlocked's own menu: this install's sign-in.
  write_file(install / "User" / "Slippi" / "user.json", account("own", "OWN#2"));
  CHECK(core::slippi::account().code == "OWN#2");
  // The Slippi Launcher switches: this install follows it, and its own account stays in the list.
  write_file(theirs, account("second", "SCND#3"));
  CHECK(core::slippi::account().code == "SCND#3");
  CHECK(!fs::exists(install / "User" / "Slippi" / "user.json"));
  bool own_kept = false, first_kept = false;
  for (const auto& a : core::slippi::saved()) { own_kept |= a.code == "OWN#2"; first_kept |= a.code == "FRST#1"; }
  CHECK(own_kept);
  CHECK(first_kept);
  // No switch since: a sign-in picked again is kept.
  write_file(install / "User" / "Slippi" / "user.json", account("own", "OWN#2"));
  CHECK(core::slippi::account().code == "OWN#2");
  core::settings::set_dir(dir.string());
}

// Room passwords (1.0.72): an invite that says "(password)" marks its room, and its Join card asks the window's
// password box first; Cancel joins nothing. (Join with a password opens the party, which needs YouGame: not here.)
void test_room_password() {
  using namespace core::yglobby;
  const std::string locked = invite_code_in("Join my party in Melee Unlocked (party code mfseimi0001) (password)");
  const std::string open = invite_code_in("Join my party in Melee Unlocked (party code mfkirbo0001)");
  CHECK(locked == "mfseimi0001" && open == "mfkirbo0001");
  CHECK(room_locked("mfseimi0001") && room_locked("MFSEIMI0001") && !room_locked("mfkirbo0001") && !room_locked(""));
  int asked = 0;
  set_password_prompt([&](std::string*) { ++asked; return false; });   // Cancel
  join_party_code("mfseimi0001", "Seimi");
  CHECK(asked == 1);
  set_password_prompt(nullptr);
  std::printf("room password: ok\n");
}

// Lunar Melee auto-upload: off with no line (the player turns it on), lunarupload=1 when on, kept by a save and a load.
void test_lunar_setting(const fs::path& dir) {
  core::settings::set_dir(dir.string());
  core::settings::load_ini();
  CHECK(!core::lunar::auto_upload());
  CHECK(!has_line(read_lines(dir / "launcher.ini"), "lunarupload=1"));
  core::lunar::set_auto_upload(true);
  CHECK(core::lunar::auto_upload());
  CHECK(has_line(read_lines(dir / "launcher.ini"), "lunarupload=1"));
  core::settings::save_ini();
  core::settings::load_ini();
  CHECK(core::lunar::auto_upload());
  core::lunar::set_auto_upload(false);
  CHECK(!core::lunar::auto_upload());
  CHECK(!has_line(read_lines(dir / "launcher.ini"), "lunarupload=1"));
  // Before the uploader starts (no init in this test): nothing is known, nothing is sent.
  CHECK(core::lunar::state((dir / "Replays/Game_1.slp").string()) == core::lunar::State::None);
  CHECK(!core::lunar::upload((dir / "Replays/Game_1.slp").string()));
  // The upload key: only lunar_up_ keys, in its own file (owner only), never in launcher.ini; empty removes it.
  const fs::path key = dir / "User" / "lunar-upload-key.txt";
  CHECK(!core::lunar::set_key("not a key"));
  CHECK(!fs::exists(key));
  CHECK(core::lunar::set_key("  lunar_up_testkey123\n"));
  CHECK(read_lines(key).size() == 1 && read_lines(key)[0] == "lunar_up_testkey123");
  CHECK((fs::status(key).permissions() & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
  core::settings::save_ini();
  for (const auto& line : read_lines(dir / "launcher.ini")) CHECK(line.find("lunar_up_") == std::string::npos);
  CHECK(core::lunar::set_key(""));
  CHECK(!fs::exists(key));
  std::printf("lunar setting: ok\n");
}

int main() {
  const fs::path dir = fs::temp_directory_path() / ("mu_launcher_core_test_" + std::to_string(::getpid()));
  fs::remove_all(dir);
  fs::create_directories(dir);
  // Keep the player's own Slippi Launcher folders out of the replay scan.
  setenv("HOME", dir.c_str(), 1);
  setenv("XDG_CONFIG_HOME", (dir / ".config").c_str(), 1);
  unsetenv("APPDATA");
  unsetenv("LOCALAPPDATA");
  unsetenv("XDG_DATA_HOME");
  setenv("GIO_USE_VFS", "local", 1);   // gio trash works on files only, inside the test's home
  test_ini_round_trip(dir);
  test_verify_iso(dir);
  test_replay_filter(dir);
  test_mod_lookup(dir);
  test_friends_join(dir);
  test_mod_manager(dir);
  test_lobby(dir);
  test_signin_move(dir);
  test_language(dir);
  test_links();
  test_slippi_follow(dir);
  test_room_password();
  test_lunar_setting(dir);
  core::settings::set_dir(dir.string());
  const auto current = core::internal::launch_build((dir / "melee_source").string());
  CHECK(current.version == core::versions::list().front().version);
  CHECK(current.library == (dir / "melee_game.so").string());
  const auto legacy = dir / "Versions/1.0.70-legacy";
  const auto compat = core::internal::launch_build((legacy / "melee_source_compat").string());
  CHECK(compat.version == "1.0.70" && compat.library == (legacy / "melee_game_compat.so").string());
  CHECK(core::internal::launch_build((dir / "Versions/1.0.75-test.abc-legacy/melee_source").string()).version == "1.0.75-test.abc");
  core::settings::load_ini();
  auto lobby = core::settings::options();
  CHECK(!lobby.lobby_beta && !core::restart_requested());
  lobby.lobby_beta = true;
  core::settings::set_options(lobby);
  CHECK(core::restart_requested());
  CHECK(has_line(read_lines(dir / "launcher.ini"), "lobbybeta=1"));
  core::settings::load_ini();
  CHECK(core::settings::options().lobby_beta);
  lobby.lobby_beta = false;
  core::settings::set_options(lobby);
  core::settings::load_ini();
  CHECK(!core::settings::options().lobby_beta);
  CHECK(!has_line(read_lines(dir / "launcher.ini"), "lobbybeta=1"));
  fs::remove_all(dir);
  if (g_failures) { std::fprintf(stderr, "%d check(s) failed\n", g_failures); return 1; }
  std::printf("linux_launcher_core_test: all checks passed\n");
  return 0;
}
