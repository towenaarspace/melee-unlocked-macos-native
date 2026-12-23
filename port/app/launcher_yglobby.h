// The Multiplayer Lobby page on YouGame: who is online (friends first, each with their rank badge and, when
// they are in a match, an eye to watch it), the live match bar, the three queues with how many are waiting
// and playing, and the public rooms and live games. Drawn by hand like the rest of the launcher (a child
// window over the content column, composed in a memory DC).
//
// YouGame does not yet answer its Social calls for a program the app did not start (the app says notYet),
// so the page shows honest empty states then. launcher.ini lobbypreview=1 (test builds) fills it with
// sample data instead, marked "Preview" in the header, to try the page.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "launcher_room_snapshot.h"
#include <windows.h>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace launcher::room { struct State; }

namespace launcher::yglobby {

// What YouGame says (or the sample data with lobbypreview=1). build: 0 vanilla, 1 Akaneia 1.0.1, 2 ACE 2.0.1, 3 another mod.
// main: the character's index (stock icon), -1 when YouGame does not say. rating -1: unranked.
struct Player { std::wstring name, code; int main = -1; bool in_match = false, friend_ = false; int rating = -1; int build = 0; std::string avatar;
                int link = 0;      // 0 not friends, 1 friends, 2 you asked them, 3 they asked you
                bool you = false;
                bool hidden = false;     // this account is missing from the service's roster, not a privacy setting
                std::wstring party;      // the host code of the public lobby they host (the board), or empty
                std::wstring searching;      // "Ranked" etc. while they search (search:<user>), empty otherwise
                std::wstring watch_room;  // supplied by YouGame's permission-filtered friends live list
                bool wii = false; };      // on Melee for the Wii (platform:<user> = "wii"): the Wii badge by the name
struct Room { std::wstring name, host, rules; std::vector<int> members; int mode = 0; int players = 1, size = 2;
              bool in_game = false; int viewers = 0; int build = 0; std::wstring code;
              bool supported = true; std::wstring native_mode; std::vector<std::wstring> member_names;
              int attributes = -1;
              bool shared = false; std::wstring home; std::string owner; };   // told by its host's launcher, not by YouGame's list (add_unlisted_rooms)
struct Side { int main; std::wstring name; };
struct Live { std::vector<Side> a, b; int kind = 0; std::wstring what, game; int viewers = 0; int build = 0; std::wstring code; };
struct Standing { std::wstring name, user; int place, rating, wins, matches; };
struct RankedResult { std::wstring at, result; int rating, change; };
struct Data {
  std::vector<RankedResult> results;
  std::vector<Standing> leaders;
  bool known = false;
  int online = 0, in_match = 0, in_rooms = 0, waiting[3] = {}, playing[3] = {};
  std::vector<Player> players;
  std::vector<Player> offline_friends;   // YouGame friends not online now (owner 12-12: the Friends tab lists them too)
  std::vector<Room> rooms;
  std::vector<Live> live;
  Player me;
  bool me_known = false;
  bool me_listed = false;       // YouGame's players list had you in it (your game is open): Online counts you then
  bool players_known = false;   // the list of who is online came (it needs a sign-in, or the YouGame app)
  int me_matches = -1, me_wins = -1, me_losses = -1;   // ranked matches YouGame counted (-1 unknown); wins and losses when known
  std::wstring me_label;                               // YouGame's rank label ("Placements 0/5", "Gold II")
  int me_tier = -1;                                    // YouGame's own tier for you, 0 Bronze to 5 Challenger (-1 unplaced)
  std::vector<int> me_history;                         // your ratings as this launcher saw them, oldest first
};

struct Callbacks {
  std::function<void(int what)> play;    // 0 unranked, 1 ranked, 2 2v2, 6 create Friends room, 8 join Friends room
  std::function<void()> changed;         // a setting the launcher saves (Show Elo) changed
  std::string version;                   // this launcher's version, said in hello to the YouGame app
  std::function<void()> sign_in;          // the launcher's own YouGame sign-in window (set after init)
  std::function<std::wstring(const std::string&)> watch;  // starts the game or hands the request to the one already open
};
void init(HWND owner, const Callbacks& callbacks);
void open();    // shows the page over the content column (the launcher sizes the window for page 2)
void hide();
bool shown();

// Settings kept in launcher.ini by the launcher.
void set_preview(bool on);   // lobbypreview=1
bool preview();
void set_elo(bool on);       // lobbyelo=1: the rating under or beside each badge
bool elo();
// A typed or pasted room code as YouGame writes it (lowercase letters and digits), or empty when it can't be one
// (YouGame's codes are 6 to 12 of them).
std::wstring room_code(const std::wstring& typed);
// True when a button that starts the game or opens YouGame was pressed under a second ago (a double click).
bool repeat_press();
void settings_changed();
// YouGame sign-in by code (the device flow): the lobby's own sign-in, the YouGame app closed or not.
enum class CodeSignIn { kOff, kStarting, kWaiting, kSignedIn, kFailed };
CodeSignIn code_sign_in(std::wstring* user_code_or_reason);   // the code to show while waiting; why, when it failed
void start_code_sign_in();    // a new code; yougame.co/link opens with it filled in
std::string code_access_token(bool force);   // the code sign-in's access token, "" when none (launcher_yougame's token session)
void open_code_link();        // the link again (the code already shown)
void sign_out_code();
// A friend request (or accepting theirs) sent to YouGame with the sign-in by code; `done` gets what to tell the
// player, on another thread. Not signed in: the sign-in starts.
void friend_action(const std::string& username, bool accept, std::function<void(const std::wstring&)> done);
void fit();   // the launcher window changed size
void refresh();
void refresh_history();
bool me_pending();   // the YouGame app runs and its answer for you has not come yet   // a lobby setting changed outside the page (the skin): the launcher saves it
void set_seen_mains(std::map<std::string, int> seen);   // other players' last characters in your replays (lower-case name or code)
// What you are playing right now (a character 0-25, -1 none), asked by the worker at most every few seconds: shared
// as playing:<username> in the player-mains world, so everyone's list shows it beside you while you are in a match.
void set_playing_probe(std::function<int()> probe);
std::string take_join_lobby();
std::string take_join_friends_room(int* players);
// The password asked for the room take_join_friends_room gave (empty: none): passed to the game (12-11).
std::string take_join_friends_pass();
// Password rooms (12-11): whether a room is known to need one (its host's lock mark, or an invite that says so), and
// an invite's mark of it.
bool room_locked(const std::string& code);
void note_room_locked(const std::string& code);
// The launcher's password box (owner 12-11); false: Cancel. A party's password for its game's launch.
bool ask_room_password(std::string* out);
void set_party_pass(const std::string& code, const std::string& pass);
std::string party_pass(const std::string& code);
// Challenge on a player (owner 12-01: "make a real room and invite the person I'm challenging"): their code from the names
// the launchers share, then the game starts with this player's lobby open and that player invited (play(7)). False when
// their code is not known (the lobby still opens; they type its code). take_challenge: the code for play(7).
bool invite_with_rules(const std::string& user, int mode, int stocks, int items, int privacy, int seats);
bool challenge(const std::string& username, std::wstring* say);
std::string take_challenge();
// This player's lobby in the game (User/lobby-now.json, written by the game): the same lobby both launcher looks show.
using GameLobbyMember = launcher::room_snapshot::Member;
using GameLobby = launcher::room_snapshot::Lobby;
GameLobby game_lobby();
// Called on the UI timer: each new thing to log about the public rooms this PC hosts (YouGame lists it, or does not).
// missing: the host should hear it.
struct ListingNote { std::string log; bool missing = false; };
std::vector<ListingNote> listing_notes();
room::State game_party();
bool game_party_send(const std::string& session, const std::string& body);
int take_public_want();   // play(6): 1 public, 0 private
void set_sign_in(std::function<void()> f);
void set_board_file(const std::wstring& path);   // the game User/lobby-board.txt: the key of the public lobbies board
void set_my_main(int character, bool picked = false);   // main=N in launcher.ini when picked (-1: none); else a guess from your replays
bool main_picked();
int my_main();
// A typed name, lobby short code or creator's name to a YouGame player code; "" when nothing matches.
// The game bridge may refresh the username directory off the window thread.
std::string resolve_online_name(const std::string& typed, bool* lobby = nullptr);
std::string resolve_name(const std::string& typed, bool* lobby = nullptr);   // lobby: a listed lobby's code or creator
bool pick_main(HWND owner, POINT screen);   // the character menu; true when the pick changed

// For another view of the same lobby (the Brawl Online skin): its data, how the YouGame source is doing
// (0 loading, 1 answering, 2 not opened to the launcher yet, 3 not reachable), and its actions.
Data current();
std::string hosted_friends_room();
void game_room_gone();   // this PC's game closed: its room file goes too
bool room_settings_public();
// Reactions on a public chat line (owner 12-13, as Discord): each emoji, who reacted, and whether you did; a toggle adds or
// takes off yours (shown at once, everyone's at the next refresh).
struct Reaction { std::string emoji; std::vector<std::string> users; bool mine = false; };
std::vector<Reaction> reactions(const std::string& message_id);
// Owner 12-14 (as Discord): a public line's edit by its author (body replaced, "(edited)"), and the line it replies to.
bool edited_body(const std::string& id, const std::wstring& author_username, std::wstring* body);
std::string reply_parent(const std::string& id, const std::wstring& author_username);
void edit_message(const std::string& id, const std::wstring& body);
void toggle_reaction(const std::string& message_id, const std::string& emoji);          // the Create room dialog's privacy is Public   // the Friends room this PC's game hosts now, "" otherwise
int source_state();
void game_wants_view();
bool game_running();
int main_of_user(const std::wstring& username);
void set_game_running(bool on);   // while a game this launcher started runs, the lobby stays fresh for its YouGame page   // the game's YouGame page asked for the lobby (muLobbyView): keep it fresh for 15 s
void attach_view(HWND view);   // the worker also runs while this window is in view, and posts WM_APP + 1 to it
// Feedback belongs to the invoking view; absent a sink, it goes to the native lobby page.
void join_text(const std::wstring& input, void (*feedback)(const std::wstring&) = nullptr);
void join(const std::wstring& code, int players = 0, void (*feedback)(const std::wstring&) = nullptr);
void set_watch(std::function<std::wstring(const std::string&)> fn);
std::wstring watch(const std::wstring& code);
void create_room(bool is_public);
void bind_room_options(const std::string& code);   // the party just opened by Create room: the dialog's choices are its own
void start_party_room(const std::string& code);    // the host's Start: its game opens the party's room with them
// The Create room dialog's rules for the next create (teams 0/1, stocks 1-99, items 0-4 or 0xFF off); taken once.
void set_room_rules_want(int teams, int stocks, int items);
std::string take_room_rules_want();   // "teams,stocks,items", or empty
// Create room's privacy (0 public, 1 friends, 2 private), size (2-6) and password (empty: none), for the game's start.
void set_room_settings_want(int privacy, int size, const std::string& pass);
std::string take_room_settings_want();   // "privacy,size,passhex", or empty
void play(int queue);
void open_yougame_page();
// The page's own art for other views: a rank badge by rating (? ring when unranked), a character's stock icon (a plain
// avatar for -1). Sizes in pixels.
void draw_badge(HDC dc, int rating, int x, int y, int px);
// Your own tier (0 Bronze to 5 Challenger, -1 none): YouGame's word for it when it sent one, else from the rating.
int my_tier(const Data& d);
void draw_tier_badge(HDC dc, int tier, int x, int y, int px);
void draw_stock(HDC dc, int main, int x, int y, int px, const std::wstring& name = std::wstring());   // no main: the name's letter
bool draw_avatar(HDC dc, const std::string& url, int x, int y, int px);   // a round profile picture, once it has loaded
int tier_of_rating(int rating);   // -1 unranked, 0 bronze .. 5 challenger
bool is_dev(const Player& p);   // Melee Unlocked's developer account (by YouGame's unique username): a DEV tag beside the name
// The tag beside a name ("DEV") and its look, or null: by YouGame's unique username, so nobody can take it by
// naming themselves.
struct NameTag { const wchar_t* word; int style; COLORREF name = 0; };   // name: the holder's name in that colour (0 the usual)
const NameTag* tag_of(const Player& p);
COLORREF chat_name_colour(const Player& p, COLORREF fallback);
// The tag drawn in r (pixels): its look (animated looks move with the clock; tag_animating() says to repaint).
void draw_tag(HDC dc, RECT r, const NameTag& tag, HFONT f, COLORREF bg);
double tag_lead(const NameTag& tag, double h);   // extra width before the word (a heart), in h's units
bool tag_animating();
bool tag_beside_badge();   // the tag beside the rank badge (row centre) instead of after the name

// ---- Direct messages (owner 12-04: Brawl Online's Facebook-style chat windows). YouGame's own chats with a player
// (sdk.md "Direct messages": GET/POST /api/chats/<username>/messages, GET /api/chats/unread), through this launcher's
// sign-in. Messages stay in memory only: never logged, never saved, never sent anywhere else.
struct DmMessage { std::string from, text, at; bool mine = false; };
struct DmChat {
  std::string user;            // YouGame username (the chat's address)
  std::wstring name, code;     // shown in the header
  int main = -1; std::string avatar;
  std::vector<DmMessage> messages;
  bool expanded = true;        // the window is open (else only its tab at the bottom)
  int unread = 0;
  std::wstring note;           // YouGame's refusal or the sign-in line, shown in the window
  bool loading = false;
};
std::vector<DmChat> dm_chats();                       // the open chats, oldest first
void dm_open(const std::string& user, const std::wstring& name, const std::wstring& code, int main, const std::string& avatar);
void dm_close(const std::string& user);
void dm_toggle(const std::string& user);              // the tab: open or fold its window
void dm_send(const std::string& user, const std::wstring& text);
#ifdef __APPLE__
void dm_send_checked(const std::string& user, const std::wstring& text, std::function<void(bool)> complete);
#endif
int dm_style();                                       // 0 Facebook-style windows at the bottom (default), 1 tabs in the rail
void set_dm_style(int style);
// New messages to this player while a game this launcher started runs, taken by the game (muDmInbox): direct
// messages (user = the sender's YouGame user, the thread a reply goes to) and others' public lines (owner 12-06).
struct GameInboxLine { bool pub = false; std::string user, name, text; };
std::vector<GameInboxLine> dm_take_inbox();
// The game's public chat (YouGame's #general for Melee Unlocked, /api/games/<slug>/chat; owner 12-06). Polled while
// the launcher is open; send answers YouGame's refusal as given ("sign_in", "muted", "banned").
// sender: the YouGame username (owner 12-14: "Message" on a chat name opened "Player not found" with the game's u- id);
// from: the game's own id for them (u-...), what the game's chat uses.
struct PublicLine { std::string id; std::wstring name, body; long long at = 0; bool mine = false;
                    std::wstring sender, from; int main = -1; };
struct PublicChat { std::vector<PublicLine> lines; std::wstring note; bool signed_in = false, loaded = false;
                    bool more = false;   // YouGame has older lines than these (scrolling up asks for them) };
};
// Owner 12-11 ("scroll chat up basically infinitely"): the next older page of public chat, in the background.
void public_chat_more();
PublicChat public_chat();
void public_chat_send(const std::wstring& text, const std::string& reply_to = std::string());
// Removes your own public line (YouGame DELETE /api/games/<slug>/chat?message=<id>; owner 12-14: within 1 minute).
void public_chat_delete(const std::string& id);

}  // namespace launcher::yglobby
