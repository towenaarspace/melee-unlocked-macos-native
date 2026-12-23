// Melee Unlocked Launcher for Linux: the UI-free core. Everything the launcher does (launcher.ini, the disc check,
// starting the game, replays, crash reports, mods, Friends rooms, YouGame, updates, the P2P lobby) lives behind
// this header; a front end (Qt, or the older ImGui one) only draws and calls in.
//
// Rules:
//  - Plain C++17. Includes no Win32, compat, SDL, GL, ImGui, Qt or nlohmann header, so a Qt file can include it
//    without the compat force-include.
//  - Snapshots are returned by value. The UI never holds a core mutex.
//  - Request functions may start worker threads. Workers call the wake callback (set_wake) when the UI should
//    refresh; the UI must not touch its widgets from that callback's thread.
//  - Everything except the wake callback is called from the UI thread.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include "launcher_replay_data.h"   // plain: the replay summary and match stats (port/app)
#include "launcher_trace_view.h"    // plain: the network and timing overview (port/app)
#include "launcher_replay_stats.h"  // plain: search, sorts, clocks and the Overall stats rows (port/app)
#include <optional>
#include <string>
#include <vector>

namespace core {

// Status colours, replacing ImVec4s in the old front end.
enum class Tone { Ok, Warn, Bad, Dim };

const char* version();   // MELEE_PORT_VERSION

// --update and --play (window-free). Call first in main(): a value means exit with that code; nullopt means no
// command-line mode was asked for, go on and open the window.
std::optional<int> run_cli(int argc, char** argv);
// The windowed start: the YouGame bridge, the sign-in restore, the first replay and mod scans, the update check.
void init(int argc, char** argv);
// Once per frame or timer tick on the UI thread: game exit (queue, live watch, crash offer, SIGILL, YouGame's older
// release), live watch, the P2P lobby and its accepted matches, RVZ/WIA unpack, saving the YouGame session.
struct TickResult {
  bool game_ended = false;   // the game just closed: raise the launcher window
};
TickResult tick();
bool busy();                 // game running, live watch, replay scan or report upload: tick more often
void shutdown();             // leave the lobby, stop the updater
void set_wake(std::function<void()> wake);   // called from worker threads
void wake();
bool exit_requested();       // the updater handed over to update.sh, or the beta switch changed
bool restart_requested();    // start this launcher again after the window closes (beta switch)
void restart_self(char** argv);   // execv /proc/self/exe; returns only when that failed
void open_path(const std::string& path_or_url);   // xdg-open (the Qt front end uses QDesktopServices instead)

namespace status {
void set(const std::string& text);
std::string text();
}  // namespace status

namespace settings {
struct Options {
  bool save_replays = true;
  bool compress_replays = false;   // compressreplays=1
  bool yg_extension = false;       // ygextension=1
  bool lobby_beta = false;         // lobbybeta=1; changing it restarts the launcher
  bool sb_downloads = false;       // sbdownloads=1: Stage Builder "Opponent stages" (MELEE_SB_DOWNLOADS from the next start)
  bool replay_as_played = false;   // replayasplayed=1
  bool replay_hide_short = false;  // replayhideshort=1
  int replay_sort = 0;             // replaysort=0..3
  std::string replay_folder;       // replaydir=; empty = <dir>/Replays
};
const std::string& dir();                 // the folder the launcher and the game are in
void set_dir(const std::string& dir);     // tests: work in a temp folder
std::string exe_dir();
// A launcher.ini line this launcher has no field for (kept in order with the other unknown lines); set saves.
std::string ini_value(const std::string& key);
void set_ini_value(const std::string& key, const std::string& value);
std::string ini_path();
void load_ini();
void save_ini();
std::string iso();
void set_iso(const std::string& path);    // saves
bool take_iso_changed();                  // the disc changed outside the UI (unpack finished): refresh the field
Options options();
void set_options(const Options& options); // saves; a changed lobby_beta requests a restart
void set_replay_folder(const std::string& folder);   // <dir>/Replays itself is saved as the default (no line)
// The same check as the Windows launcher's: Melee NTSC 1.02 and a full image (not an NKit one).
bool verify_iso(const std::string& path, std::string* why);
// Browse...: an RVZ/WIA image is unpacked to Disc/<name>.iso, anything else becomes the disc.
void choose_disc(const std::string& picked);
}  // namespace settings

// The Brawl Online look (launcher_skin.cpp on Windows): its colour, its window size, and Melee's own art from the
// player's disc (launcher_melee_assets: the menu font and the rules box frame). The palette maths is in the plain
// header port/app/launcher_skin_palette.h.
namespace look {
uint32_t skin_color();                    // 0xRRGGBB: skincolor=, or the default (Melee blue; the beta's colour with lobbybeta)
void set_skin_color(uint32_t rgb);        // saves skincolor=
#ifdef __APPLE__
bool has_skin_color();
void reset_skin_color();                  // use the default across lobby changes
#endif
struct Size { int w = 0, h = 0; };
Size skin_size();                         // skinsize= at 96 dpi, or 1264x711
void set_skin_size(int w, int h);         // saves; ignored outside Windows' limits (948x420 to 8000x5000)
struct Image { int w = 0, h = 0; std::vector<uint32_t> bgra; };   // straight BGRA, top row first
struct Glyph { int index = -1, left = 0, right = 0; };            // a cell in the sheet (32 a row, 32x32), its side margins
struct MeleeArt {
  bool font_ok = false;
  Image font_sheet;                       // white with alpha
  Glyph glyph[128];                       // by ASCII code; index -1 = Melee has no glyph for it
  Image button_rim, button_fill;          // 48x32, white; empty without a 1.02 disc
  Image hand;                             // the character select hand, 56x80, white with soft edges
  Image hand_pose[3];                     // 72x96: 0 pointing, 1 the grab, 2 open; empty when missing
};
// Read once per disc (a few milliseconds), then shared. Never null; font_ok false and empty images without a disc.
std::shared_ptr<const MeleeArt> melee_art();
}  // namespace look

namespace game {
bool cpu_has_avx2();
std::string game_exe();
bool playing();
// A game process running at all (Windows looks for any game window): this launcher's, another launcher's, a
// --play start. same_folder: only a game started from this launcher's folder (it reads this folder's requests).
bool running_anywhere(bool same_folder);
bool check_ready();                       // sets the status when it cannot start
void play(const std::vector<std::string>& extra = {});
void open_settings(const std::string& tab = std::string());
// The Game page's GAME BUILD choices (launcher.ini vanilla=, vanillaowncode=, cpubuild=). Play with no extra
// arguments is the plain Play: only it gets the Vanilla flags (never a mod, a room, a watch or a lobby match).
enum class CpuBuild { Auto = 0, Avx2 = 1, Compatibility = 2 };
struct Choices {
  bool vanilla = false, vanilla_own_code = false;
  CpuBuild cpu_build = CpuBuild::Auto;
};
Choices choices();
void set_choices(const Choices& c);   // saves
bool compat_build_present();          // melee_source_compat is beside the game
}  // namespace game
// Choose version: older releases side by side in Versions/<v>-legacy, the one Play starts (activeversion=), and
// Update automatically (autoupdate=1).
namespace versions {
struct Version {
  std::string version, published;
  bool installed = false;   // this install, or its Versions folder is complete
  bool active = false;      // the one Play starts
  bool current = false;     // this install
};
std::vector<Version> list();          // this install first, then the published releases newest first
void choose(const std::string& version);   // this install's version or an empty string goes back to it; others install first
bool installing();
std::string message();                // the install's progress or result
std::string active_label();            // the older release Play starts, empty for this install
bool auto_update();
void set_auto_update(bool on);
}  // namespace versions

namespace slippi {
struct Account {
  bool ok = false;
  std::string name, code;
  std::string message;   // the whole line shown on the Play page
};
Account account();
// The status line's Slippi menu: the accounts this install has seen (User/Slippi/accounts), the current one ticked.
struct Saved { std::string uid, name, code; bool current = false; };
std::vector<Saved> saved();
bool has_own();                       // this install has its own User/Slippi/user.json
bool use(const std::string& uid);     // refused while the game runs (status says why)
bool use_slippi_launcher();           // forget this install's own sign-in: the Slippi Launcher's is read again
}  // namespace slippi

namespace replays {
struct Side {             // one player of a replay, for its card
  int character = -1, costume = 0, port = 1;
  std::string name, code;
  bool winner = false;
};
struct Row {
  size_t index = 0;       // place in the full, unfiltered list (stable id for the UI)
  std::string path, file_name, date, players, stage;
  int seconds = 0;
  std::vector<Side> sides;
  bool compressed = false;   // .slpz
  int frames = -123;         // last frame; -123 = not known
  int stage_id = 0;
  std::string duration;      // "3m 07s", empty when not known
};
enum class Sort { MostRecent = 0, LeastRecent = 1, Longest = 2, Shortest = 3 };   // replaysort=0..3
void refresh();
bool scanning();
std::string replay_dir();
// The list, newest game first, after the search text and the hide-short rule (under 30 seconds).
std::vector<Row> snapshot(const std::string& filter, bool hide_short, Sort sort = Sort::MostRecent);
// Delete: to the desktop's trash (gio, else the freedesktop trash in the home folder), never removed outright.
bool remove(const std::string& path, std::string* why);
size_t total();                              // every replay found, before the search and filters
void browse(const std::string& path);        // Browse...: this file is listed whatever the search says
bool has_trace(const std::string& path);     // a .trace beside it ("Show it as it was played")
void clear_queue();
void show_in_folder(const std::string& path);
bool uncompress(const std::string& path);   // one .slpz back to .slp beside it
// Compress all (.slp to .slpz) or Uncompress all (.slpz to .slp), on a worker thread.
struct Batch {
  bool running = false, compress = true;
  int done = 0, total = 0, failed = 0;
};
void start_batch(bool compress);
void cancel_batch();
Batch batch();
// Stats: read on a worker thread (the match with its stats, and the .trace beside it when there is one).
struct Stats {
  bool loading = false;
  std::string path;
  launcher::replay::Info info;
  launcher::trace::Overview trace;
};
void load_stats(const std::string& path);
Stats stats();
enum class Start { Started, Skipped, Failed };
Start start(const std::string& path);
std::vector<std::string> queue();
bool queued(const std::string& path);
void toggle_queue(const std::string& path);
void play_queue();
bool live_watching();
void live_toggle();
// Export video: the replay plays once into a work folder, then is saved as an MP4 (H.264 + AAC) in video_folder()
// (~/Videos/Melee Unlocked, else Videos beside the replays). Progress and the outcome go to the status line.
void export_video(const std::string& path);
bool exporting_video();
bool rendering_video();        // the replay is still being played into the work folder (the game is running, hidden)
void cancel_video_export();    // stop that game; the export ends as cancelled
std::string video_folder();
}  // namespace replays

// Lunar Melee (lunarmelee.com) uploads (lunar_core.cpp, over port/app/lunar_upload.h): with auto-upload on (off by
// default; launcher.ini lunarupload=1 turns it on) each match finished from then on goes to Lunar; earlier replays only
// when the player picks one. With it off, upload() sends one replay the player picked. Nothing is sent until
// the player gives their own upload key (made on their lunarmelee.com Account page, User/lunar-upload-key.txt).
namespace lunar {
enum class State { None, Queued, Uploading, Sent, InLunar, Rejected, Failed };
bool auto_upload();
void set_auto_upload(bool on);             // saves
bool upload(const std::string& path);     // first in the queue; false when it is already in Lunar or queued
State state(const std::string& path);
std::string reason(const std::string& path);   // why Lunar refused it
std::string status();                     // one line for the Replays page
bool busy();
bool has_key();                           // a key is set and Lunar has not refused it
bool key_refused();                       // Lunar answered 401 to the key
bool paused();                            // Lunar refused the uploads (403, 404, ...): waiting, or an upload by hand
bool set_key(const std::string& text);    // pasted text; empty removes the key. False: it is not an upload key
const char* key_page();                   // where the player makes a key
}  // namespace lunar

namespace crash {
bool sending();
void send_report(const std::string& note);
std::string offer();   // non-empty: ask the player whether to send the crash report
void clear_offer();
}  // namespace crash

namespace mods {
struct Mod {
  std::string path, file_name, stem;
  std::string kind;      // "disc" (Mods/Discs .iso/.gcm) or "te" (Mods/Saves .gci)
};
std::vector<Mod> list();
void refresh();
void play(const Mod& mod);
void add_file(const std::string& picked);   // copy into Mods/, unpacking RVZ/WIA first
std::optional<Mod> find(const std::string& name);   // --play --mod: exact stem, then any part, any case
bool unpacking();
int unpack_percent();

// The mod manager (Windows launcher_mods.inl): the catalog's cards, Get / Update / Remove / On-Off, the player's own
// files, all as Windows words them. Installs run on worker threads; cards() is a snapshot for the page.
enum class Tone { Text, Dim, Faint, Ok, Warn };
struct Button {
  std::string label;
  bool shown = false, enabled = false, accent = false;
};
struct Card {
  std::string id, name, latest, credits;   // latest: "Latest 1.2" (empty when the catalog has no version)
  bool check = false, external = false;    // the green check (installed / built-in On); an external tool's mark
  std::string state; Tone state_tone = Tone::Dim;   // "✓ Installed 3.1 | Source Port | On"
  std::string line; Tone line_tone = Tone::Dim;     // what is happening now, else what runs it
  int percent = -1;                                 // download or unpack progress, -1 for none
  Button primary, second, remove, toggle, fifth;    // Get/Play/Cancel, Update/Add file..., Remove, On/Off, Choose skins
  bool on = false;                                  // the toggle's state
};
enum class Slot { Primary, Second, Remove, Toggle, Fifth };
std::vector<Card> cards();
void press(const std::string& id, Slot slot);
void install_file(const std::string& path);     // a dropped or picked mod file (.zip .7z .xdelta .iso .gcm .rvz .wia .gci)
void link_file(const std::string& path);        // "Use it where it is": the disc stays where it is (Mods/links.txt)
void rescan();                                  // Refresh: the scan, and the catalog again
std::string footer(Tone* tone);                 // the drop note, a drop's status, or the tools warning
bool busy();                                    // an install or a scan is running
std::string summary();                          // "Mods: none active" / "Mod (1) active: ACE"
std::string mods_dir();
}  // namespace mods

namespace friends {
struct Room {
  std::string name, code, host, mode, mode_label, rules;
  int players = 0, size = 0;
  bool joinable = false;
};
// The Friends room the running game is in (User/lobby-now.json, fresh within 10 seconds).
struct GameRoom {
  bool active = false;
  std::string name, code, summary, members, status;
};
GameRoom current_game_room();
void refresh_rooms(int max_age_seconds = 0);
bool rooms_loading();
std::vector<Room> rooms();
std::string rooms_status();
void create(bool public_room);
// The join box: a code, a public room's name or an invite link, resolved as Windows does (select_join). The
// status line says why when it cannot join.
void join(const std::string& input, int seats);
int join_listed(const Room& room);          // Join on a listed room; returns the seats it used
struct WatchMatch { std::string room, name, mode; };
struct WatchState {
  bool shown = false;   // the beta lobby is on and YouGame is connected
  bool loading = false, failed = false;
  std::vector<WatchMatch> matches;
};
WatchState watch_poll();                    // polls YouGame every 20 seconds while called
void watch(const std::string& room);
std::string lobby_view_json();              // the game's in-game lobby view (set_lobby_view)
}  // namespace friends

namespace yougame {
struct State {
  bool coming_soon = false;   // built with MELEE_YOUGAME_COMING_SOON
  bool signed_in = false, app = false, busy = false;
  std::string name, code;
  std::string message;        // sign-in progress or error; shown while not signed in
};
State state();
void connect_code();          // sign-in by device code (opens yougame.co/link)
void connect_app();           // take the YouGame app's account
void disconnect();
std::string game_page();
}  // namespace yougame

namespace updates {
struct Row {
  std::string text;           // "Version 1.0.67. <updater message>"
  Tone tone = Tone::Dim;
  std::string button;
  bool button_enabled = true;
};
Row row();
void press();                 // the row's button
bool take_prompt();           // true once per launch when an update is available and no game runs (1.0.73)
std::string latest_version();
bool available();             // the updater found a newer release than this copy (not a plain string compare)
std::string current_version(); // this copy's version as the updater compares it (the Mac one with its revision)
void install();               // download, check, unpack, update.sh
struct NoteLine {
  enum class Kind { Heading, Bullet, Text } kind = Kind::Text;
  std::string text;
};
struct Release {
  std::string version, published;
  std::vector<NoteLine> notes;   // markdown cleaned up, the repeated Install section left out
};
std::vector<Release> whats_new();
int from_command_line();      // --update
bool take_notes_prompt();     // true once on the first start of a new version (notesseen=), when its notes are known
}  // namespace updates

namespace lobby {
struct Player { std::string id, name, code, build; int ping_ms = -1; };
struct Request { std::string id, state, other; bool incoming = false; };
struct ChatLine { std::string name, text; };
struct State {
  bool online = false;
  std::string problem;        // why going online failed
  std::string self, invite;
  std::vector<Player> players;   // without this player
  std::vector<Request> requests;
  std::vector<ChatLine> chat;
};
State state();
void go_online();
void leave();
void challenge(const std::string& player_id);
void accept(const std::string& request_id);
void cancel(const std::string& request_id);
void send_chat(const std::string& text);
int character();              // the character a lobby match starts with (Fox by default)
void set_character(int character);
}  // namespace lobby


// The YouGame lobby (port/app/launcher_yglobby.cpp, the Windows file compiled unchanged): who is online, the queues,
// public rooms, live games, your rank, the sign-in by code, direct messages and the game's public chat. Text is UTF-8.
// The launcher's language (launcher_lang.h, shared with Windows): lang/<code>.txt, matched by the English wording.
namespace lang {
struct Language { std::string code, native; };   // native: how the menu names it, in that language
std::vector<Language> languages();
std::string current();
std::string tx(const std::string& english);       // the English text in the chosen language (unchanged when none)
std::string tr(const std::string& key);           // a keyed line (launcher_lang_en.inl)
void set(const std::string& code);                // saves language= and starts the launcher again, as Windows does
}  // namespace lang

// meleeunlocked://play/<mode> (Windows link_play_mode): ranked, unranked, doubles, ranked-doubles or friends.
namespace links {
std::string play_mode(const std::string& arg);   // the mode, or empty when it is not such a link
// Starts the game on that mode (Ranked and Unranked with your main), or hands it to the game already open.
// false: not a meleeunlocked://play link.
bool open(const std::string& link);
}  // namespace links

// The launcher with a controller (Windows launcher_pad.cpp): the official GameCube adapter through libusb (the game's
// own reader, port/linux/gc_adapter.cpp), else the first SDL2 game controller. Read only while the launcher is in
// front and no game runs, so the game always gets the adapter.
namespace pad {
struct State {
  bool ok = false;
  uint16_t buttons = 0;              // GameCube bits: D-pad left 1, right 2, down 4, up 8, A 0x100, B 0x200, Start 0x1000
  float x = 0, y = 0, cx = 0, cy = 0;   // the stick and the C-stick, -1 to 1, y up
};
void set_active(bool on);            // off lets the adapter go (closed, so the game can claim it)
State read();
}  // namespace pad

namespace yglobby {
// build: 0 vanilla, 1 Akaneia 1.0.1, 2 ACE 2.0.1, 3 20XX Melee 1.03. main: a character (stock icon), -1 none.
// rating -1: unranked. link: 0 not friends, 1 friends, 2 you asked them, 3 they asked you.
struct Player {
  std::string name, code, avatar, party, searching, watch_room;
  int main = -1, rating = -1, build = 0, link = 0;
  bool in_match = false, friend_ = false, you = false, hidden = false;
  std::string tag;   // "DEV" beside Melee Unlocked's developer account, else empty
  int tag_look = 0;            // its look (port/app/launcher_tag_look.h: the Windows animations), 0 none
  uint32_t tag_name = 0;       // the holder's name colour (0xRRGGBB), 0 the usual
  bool party_locked = false;   // their room needs a password (1.0.72): "In a party (password)"
  bool wii = false;            // on Melee for the Wii (1.0.73): tag is "Wii", drawn as a Wii channel plate
};
struct Room {
  std::string name, host, rules, code, native_mode;
  std::vector<int> members;
  std::vector<std::string> member_names;
  int mode = 0, players = 1, size = 2, viewers = 0, build = 0;   // mode: 0 1v1, 1 Teams, 2 FFA
  bool in_game = false, supported = true;
};
struct Side { int main = -1; std::string name; };
struct Live { std::vector<Side> a, b; int kind = 0, viewers = 0, build = 0; std::string what, game, code; };
// One row of YouGame's public ladder for the game (the Leaderboard page): -1 where YouGame did not say.
struct Standing { std::string name, user; int place = -1, rating = -1, wins = -1, matches = -1; };
struct Data {
  bool known = false, preview = false;
  int online = 0, in_match = 0, in_rooms = 0, waiting[3] = {}, playing[3] = {};
  std::vector<Player> players;    // you first while signed in, then by rating
  std::vector<Room> rooms;
  std::vector<Live> live;         // most watched first
  Player me;
  bool me_known = false, players_known = false;
  int me_matches = -1, me_wins = -1, me_losses = -1, me_tier = -1;   // tier: 0 Bronze to 5 Challenger
  std::string me_label;
  std::vector<int> me_history;    // your ratings as this launcher saw them, oldest first
  std::vector<Standing> leaders;  // the ladder's top 10 (asked for while a lobby view or the Leaderboard is shown)
};
// 0 loading, 1 answering, 2 not opened to the launcher yet, 3 not reachable.
int source();
Data current();
#ifdef __APPLE__
// Read the Windows launcher's existing ladder, results and friend snapshot.
// This accessor neither starts a request nor changes the shared lobby state.
struct LobbyPages {
  struct Result { std::string at, result; int rating, change; };
  struct Standing { std::string name, user; int place, rating, wins, matches; };
  std::vector<Player> friends, offline;
  std::vector<Result> results;
  std::vector<Standing> leaders;
};
LobbyPages lobby_pages();
// Resolve the currently shareable code only after a deliberate Copy action.
std::string room_share_code();
#endif
// The Windows status line for a missing list ("public rooms", "live games"): "Loading public rooms from YouGame..."
std::string status_line(const std::string& what);
void set_view(bool on_screen);   // a lobby view is on screen: the worker asks YouGame while it is (and wakes the tick)
int tier_of_rating(int rating);  // -1 unranked, 0 Bronze .. 5 Challenger
const char* tier_name(int tier);
const char* build_name(int build);   // "" for vanilla
// The queues, rooms and watching. queue: 0 unranked, 1 ranked, 2 2v2.
void play(int queue);
void join_room(const Room& room);    // Join on a listed public room
std::string watch(const std::string& code);   // Watch on a live game or an in-game room; what to tell the player
void join_text(const std::string& input);     // the "Friends room code or username" box
void create_room(bool is_public);
bool challenge(const std::string& username);
std::string take_feedback();         // what a join, watch or challenge said, once
// The sign-in by code (the device flow): yougame.co/link opens with the code filled in.
enum class SignIn { Off, Starting, Waiting, SignedIn, Failed };
SignIn sign_in_state(std::string* code_or_reason);
void start_sign_in();
void open_sign_in_link();
void sign_out();
void friend_action(const std::string& username, bool accept);   // the answer arrives through take_feedback()
// lobbypreview=1 and lobbyelo=1 in launcher.ini, as the Windows launcher writes them; your mains as the lobby saves them.
bool preview();
void set_preview(bool on);
bool elo();
void set_elo(bool on);
int my_main();
bool main_picked();
void set_my_main(int character);
// Your mains, up to three, the first is your picture (the Windows mains grid); saved in lobby-profile.json and
// published to everyone's list as Windows does.
std::vector<int> my_mains();
void set_my_mains(const std::vector<int>& mains);
extern const char* const kCharacterNames[26];   // by character id, as the mains grid names them
// Direct messages and the public chat, as YouGame keeps them (in memory only).
struct DmMessage { std::string from, text, at; bool mine = false; };
struct DmChat { std::string user, name, code, avatar, note; int main = -1, unread = 0; bool expanded = true, loading = false;
                std::vector<DmMessage> messages; };
std::vector<DmChat> dm_chats();
void dm_open(const Player& p);
void dm_close(const std::string& user);
void dm_toggle(const std::string& user);
void dm_send(const std::string& user, const std::string& text);
// Reactions, edits and replies are the Windows chat's (world keys, launcher_yglobby reactions / edited_body / reply_parent).
struct Reaction { std::string emoji; std::vector<std::string> users; bool mine = false; };
struct PublicLine { std::string id, name, body, sender; long long at = 0; bool mine = false; int main = -1;
                    bool edited = false; std::string reply_to; std::vector<Reaction> reactions; };
struct PublicChat { std::vector<PublicLine> lines; std::string note; bool signed_in = false, loaded = false, more = false; };
PublicChat public_chat();
void public_chat_send(const std::string& text, const std::string& reply_to = std::string());
void public_chat_more();                                   // the next older page, in the background
void public_chat_delete(const std::string& id);            // your own line (YouGame allows it within a minute)
void edit_message(const std::string& id, const std::string& body);
void toggle_reaction(const std::string& id, const std::string& emoji);
// The Beta lobby's party (launcher_skin_beta.inl beta_party): the game's room while the game holds one, else the
// launcher's own YouGame room (launcher_room.cpp). Invites wait as "Invited" for ten minutes or until that player is in.
struct PartyMember { std::string name; bool ready = false; };
struct PartyInvite { std::string user, name; int seconds_left = 0; };
struct PartyLine { std::string name, body; long long at_ms = 0; bool mine = false; };   // the party's own chat (Windows' Party tab)
struct Party {
  bool active = false, hosting = false, can_start = false, starting = false, in_match = false;
  int capacity = 6;
  std::string code, host;
  std::vector<PartyMember> members;
  std::vector<PartyInvite> invited;
  bool chat_open = false;            // the party has a chat now (a connected room)
  std::vector<PartyLine> chat;
};
Party party();
void party_invite(const Player& p);   // their chat gets the party invite with a Join button; says what happened
void party_leave();
bool party_chat_send(const std::string& text);   // false: no party chat now, or sent too fast
void party_start();                   // the leader's Create room: everyone's game opens into one room
void party_join(const Player& p);     // Join their party
std::string invite_code_in(const std::string& text);   // a chat line's party code ("(party code X)"), else empty
void join_party_code(const std::string& code, const std::string& from);   // a chat's Join card on a party invite
// The Beta's Create room dialog (beta_create_go): privacy 0 Public, 1 Friends, 2 Private; size 2-6; mode 0 Free-for-all,
// 1 Teams; stocks 1-99; items 0 off, 1-5 Very low to Very high. The game opens into the room with these rules.
void create_room_with(int privacy, int size, const std::string& password, int mode, int stocks, int items);
// Room passwords (1.0.72): whether a room is known to need one (its host's mark, or an invite that said so), and the
// window's password box, which a join or a party's Join card asks before the game starts. The prompt runs on the UI
// thread and returns false on Cancel; without one, a room that needs a password is not joined.
bool room_locked(const std::string& code);
void set_password_prompt(std::function<bool(std::string* password)> prompt);
}  // namespace yglobby

}  // namespace core

#ifdef __APPLE__
namespace core::mods { void import_look(const std::string&,const std::string&); }
#endif
