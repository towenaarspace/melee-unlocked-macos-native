// The Mac-style launcher's bridge to the launcher core (bridge.h): snapshots as JSON, actions as JSON.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "launcher_emoji.h"
#include "../../runtime/hle/chat_wire.h"
#include "bridge.h"
#include "launcher_core.h"
#include "launcher_skin_palette.h"
#include "../high_fps.h"
#include "../../runtime/gx/settings_search.h"
#include <nlohmann/json.hpp>
#include <cstdlib>
#include <cstring>
#include <string>

using nlohmann::json;
namespace yg = core::yglobby;
// The shared declaration lives in a Windows UI header.
namespace launcher::yglobby { std::string take_friend_prompt(); int main_of_user(const std::wstring& username); }

namespace {
char* out(const json& j) {
  const std::string s = j.dump(-1, ' ', false, json::error_handler_t::replace);
  char* p = static_cast<char*>(std::malloc(s.size() + 1));
  std::memcpy(p, s.c_str(), s.size() + 1);
  return p;
}
const char* tone(core::Tone t) { return t == core::Tone::Ok ? "ok" : t == core::Tone::Warn ? "warn" : t == core::Tone::Bad ? "bad" : "dim"; }
const char* mtone(core::mods::Tone t) {
  using T = core::mods::Tone;
  return t == T::Ok ? "ok" : t == T::Warn ? "warn" : t == T::Text ? "text" : t == T::Faint ? "faint" : "dim";
}
json player(const yg::Player& p) {
  return {{"name", p.name}, {"code", p.code}, {"avatar", p.avatar}, {"party", p.party}, {"searching", p.searching},
          {"watch_room", p.watch_room}, {"main", p.main}, {"rating", p.rating}, {"build", p.build}, {"build_name", yg::build_name(p.build)}, {"link", p.link},
          {"in_match", p.in_match}, {"friend", p.friend_}, {"you", p.you}, {"hidden", p.hidden}, {"tag", p.tag},
          {"party_locked", p.party_locked}, {"wii", p.wii}, {"tier", yg::tier_of_rating(p.rating)},
          {"tag_look", p.tag_look ? p.tag_look : p.wii ? 400 : !p.tag.empty() ? 86 : 0}, {"tag_name", p.tag_name}};
}
yg::Player player_of(const json& j) {
  yg::Player p;
  p.name = j.value("name", ""); p.code = j.value("code", ""); p.avatar = j.value("avatar", ""); p.party = j.value("party", "");
  p.watch_room = j.value("watch_room", ""); p.main = j.value("main", -1); p.rating = j.value("rating", -1);
  p.link = j.value("link", 0); p.friend_ = j.value("friend", false); p.you = j.value("you", false);
  return p;
}
json room(const yg::Room& r) {
  return {{"name", r.name}, {"host", r.host}, {"rules", r.rules}, {"code", r.code}, {"native_mode", r.native_mode},
          {"members", r.members}, {"member_names", r.member_names}, {"mode", r.mode}, {"players", r.players}, {"size", r.size},
          {"viewers", r.viewers}, {"build", r.build}, {"build_name", yg::build_name(r.build)}, {"in_game", r.in_game},
          {"supported", r.supported}, {"locked", yg::room_locked(r.code)}};
}

json app(bool prompts) {
  const auto o = core::settings::options();
  const auto yg_state = core::yougame::state();
  const auto acc = core::slippi::account();
  const auto up = core::updates::row();
  const auto crash = core::crash::offer();
  const bool can_prompt = prompts && crash.empty() && !core::crash::sending() && !core::game::playing() && up.button_enabled;
  const auto profile = prompts && crash.empty() && !core::game::playing()
      ? launcher::yglobby::take_friend_prompt() : std::string();
  const bool update = can_prompt && profile.empty() && core::updates::take_prompt();
  const auto ch = core::game::choices();
  std::string why; const std::string iso = core::settings::iso();
  const bool iso_ok = !iso.empty() && core::settings::verify_iso(iso, &why);
  json langs = json::array();
  for (const auto& l : core::lang::languages()) langs.push_back({{"code", l.code}, {"native", l.native}});
  std::string code_or_reason; const auto si = yg::sign_in_state(&code_or_reason);
  return {
    {"version", core::version()}, {"status", core::status::text()}, {"dir", core::settings::dir()},
    {"iso", iso}, {"iso_ok", iso_ok}, {"iso_why", why}, {"iso_changed", core::settings::take_iso_changed()},
    {"playing", core::game::playing()}, {"busy", core::busy()},
    {"options", {{"save_replays", o.save_replays}, {"compress_replays", o.compress_replays}, {"yg_extension", o.yg_extension},
                 {"lobby_beta", o.lobby_beta}, {"sb_downloads", o.sb_downloads}, {"replay_as_played", o.replay_as_played},
                 {"replay_hide_short", o.replay_hide_short}, {"replay_sort", o.replay_sort}, {"replay_folder", o.replay_folder}}},
    {"replay_dir", core::replays::replay_dir()},
    {"yougame", {{"coming_soon", yg_state.coming_soon}, {"signed_in", yg_state.signed_in}, {"app", yg_state.app},
                 {"busy", yg_state.busy}, {"name", yg_state.name}, {"code", yg_state.code}, {"message", yg_state.message}}},
    {"sign_in", {{"state", (int)si}, {"text", code_or_reason}}},
    {"slippi", {{"ok", acc.ok}, {"name", acc.name}, {"code", acc.code}, {"message", acc.message}, {"has_own", core::slippi::has_own()}}},
    {"update", {{"text", up.text}, {"tone", tone(up.tone)}, {"button", up.button}, {"enabled", up.button_enabled},
                {"latest", core::updates::latest_version()}}},
    {"choices", {{"vanilla", ch.vanilla}, {"vanilla_own_code", ch.vanilla_own_code}, {"cpu_build", (int)ch.cpu_build},
                 {"compat_present", core::game::compat_build_present()}}},
    {"versions", {{"installing", core::versions::installing()}, {"message", core::versions::message()},
                  {"active", core::versions::active_label()}, {"auto_update", core::versions::auto_update()}}},
    {"crash_offer", crash}, {"sending", core::crash::sending()},
    {"mods_summary", core::mods::summary()},
    {"language", core::lang::current()}, {"languages", langs},
    {"preview", yg::preview()}, {"elo", yg::elo()}, {"mains", yg::my_mains()},
    {"friend_profile", profile},
    {"update_prompt", update}, {"notes_prompt", can_prompt && profile.empty() && !update && core::updates::take_notes_prompt()},
    {"exit", core::exit_requested()}, {"restart", core::restart_requested()},
    {"mac_style", core::settings::ini_value("macstyle") != "0"},
    {"skin_color", core::look::skin_color()}, {"skin_color_set", core::look::has_skin_color()},
    // the Windows Look menu's Chats: dmstyle=1 tabs bottom right (else windows docked along the bottom), chattimes=0
    {"dm_style", core::settings::ini_value("dmstyle") == "1" ? 1 : 0}, {"chat_times", core::settings::ini_value("chattimes") != "0"},
  };
}
json lobby() {
  const auto d = yg::current();
  json players = json::array(), rooms = json::array(), live = json::array();
  for (const auto& p : d.players) players.push_back(player(p));
  for (const auto& r : d.rooms) rooms.push_back(room(r));
  for (const auto& l : d.live) {
    json a = json::array(), b = json::array();
    for (const auto& s : l.a) a.push_back({{"main", s.main}, {"name", s.name}});
    for (const auto& s : l.b) b.push_back({{"main", s.main}, {"name", s.name}});
    live.push_back({{"a", a}, {"b", b}, {"kind", l.kind}, {"viewers", l.viewers}, {"build", l.build}, {"what", l.what},
                    {"game", l.game}, {"code", l.code}});
  }
  const auto party = yg::party();
  json members = json::array(), invited = json::array();
  for (const auto& m : party.members) members.push_back({{"name", m.name}, {"ready", m.ready}});
  for (const auto& i : party.invited) invited.push_back({{"user", i.user}, {"name", i.name}, {"seconds_left", i.seconds_left}});
  json party_chat = json::array();
  for (const auto& m : party.chat) party_chat.push_back({{"name", m.name}, {"body", m.body}, {"at", m.at_ms}, {"mine", m.mine},
                                                          {"invite", yg::invite_code_in(m.body)}});
  const auto pc = yg::public_chat();
  json lines = json::array();
  for (const auto& l : pc.lines) {
    json reacts = json::array();
    for (const auto& r : l.reactions) reacts.push_back({{"emoji", r.emoji}, {"users", r.users}, {"mine", r.mine}});
    lines.push_back({{"id", l.id}, {"name", l.name}, {"body", l.body}, {"sender", l.sender}, {"at", l.at}, {"mine", l.mine},
                     {"main", l.main}, {"edited", l.edited}, {"reply_to", l.reply_to}, {"reactions", reacts},
                     {"invite", yg::invite_code_in(l.body)}});
  }
  json dms = json::array();
  for (const auto& c : yg::dm_chats()) {
    json msgs = json::array();
    for (const auto& m : c.messages) msgs.push_back({{"from", m.from}, {"text", m.text}, {"at", m.at}, {"mine", m.mine},
                                                     {"invite", yg::invite_code_in(m.text)}});
    dms.push_back({{"user", c.user}, {"name", c.name}, {"code", c.code}, {"avatar", c.avatar}, {"note", c.note}, {"main", c.main},
                   {"unread", c.unread}, {"expanded", c.expanded}, {"loading", c.loading}, {"messages", msgs}});
  }
  json history = d.me_history;
  return {
    {"known", d.known}, {"preview", d.preview}, {"online", d.online}, {"in_match", d.in_match}, {"in_rooms", d.in_rooms},
    {"waiting", {d.waiting[0], d.waiting[1], d.waiting[2]}}, {"playing", {d.playing[0], d.playing[1], d.playing[2]}},
    {"players", players}, {"rooms", rooms}, {"live", live}, {"me", player(d.me)}, {"me_known", d.me_known},
    {"players_known", d.players_known}, {"me_matches", d.me_matches}, {"me_wins", d.me_wins}, {"me_losses", d.me_losses},
    {"me_tier", d.me_tier >= 0 ? d.me_tier : yg::tier_of_rating(d.me.rating)}, {"me_label", d.me_label}, {"me_history", history},
    {"source", yg::source()}, {"rooms_line", yg::status_line("public rooms")}, {"live_line", yg::status_line("matches being played")},
    {"players_line", yg::status_line("who's online")}, {"feedback", yg::take_feedback()},
    {"party", {{"active", party.active}, {"hosting", party.hosting}, {"can_start", party.can_start}, {"starting", party.starting},
               {"in_match", party.in_match}, {"capacity", party.capacity}, {"code", party.code}, {"host", party.host},
               {"members", members}, {"invited", invited}, {"chat_open", party.chat_open}, {"chat", party_chat}}},
    {"chat", {{"lines", lines}, {"note", pc.note}, {"signed_in", pc.signed_in}, {"loaded", pc.loaded}, {"more", pc.more}}},
    {"dms", dms},
  };
}
json replays(const json& a) {
  const auto rows = core::replays::snapshot(a.value("filter", ""), a.value("hide_short", false),
                                            (core::replays::Sort)std::clamp(a.value("sort", 0), 0, 3));
  json list = json::array();
  for (const auto& r : rows) {
    json sides = json::array();
    for (const auto& s : r.sides) sides.push_back({{"character", s.character}, {"costume", s.costume}, {"port", s.port},
                                                   {"name", s.name}, {"code", s.code}, {"winner", s.winner}});
    list.push_back({{"index", r.index}, {"path", r.path}, {"file_name", r.file_name}, {"date", r.date}, {"players", r.players},
                    {"stage", r.stage}, {"seconds", r.seconds}, {"sides", sides}, {"compressed", r.compressed},
                    {"duration", r.duration}, {"queued", core::replays::queued(r.path)}, {"trace", core::replays::has_trace(r.path)}});
  }
  const auto b = core::replays::batch();
  return {{"rows", list}, {"total", core::replays::total()}, {"scanning", core::replays::scanning()}, {"queue", core::replays::queue().size()},
          {"live", core::replays::live_watching()}, {"exporting", core::replays::exporting_video()}, {"video_folder", core::replays::video_folder()},
          {"batch", {{"running", b.running}, {"compress", b.compress}, {"done", b.done}, {"total", b.total}, {"failed", b.failed}}}};
}
json stats() {
  const auto s = core::replays::stats();
  json rows = json::array();
  if (s.info.stats_loaded && s.info.players.size() == 2)
    for (const auto& r : launcher::replay_stats::overall_rows(s.info))
      rows.push_back({{"label", r.label}, {"a", r.value[0]}, {"b", r.value[1]}, {"better", r.better}, {"section", r.section}});
  json players = json::array();
  for (const auto& p : s.info.players) players.push_back({{"character", p.character}, {"name", p.name}, {"code", p.code}, {"port", p.port}});
  return {{"loading", s.loading}, {"path", s.path}, {"stage", s.info.stage}, {"date", s.info.start_at}, {"players", players}, {"rows", rows},
          {"trace", {{"present", s.trace.present}, {"rollbacks", s.trace.rollbacks}, {"waits", s.trace.waits}, {"seconds", s.trace.seconds}}}};
}
json mods() {
  json cards = json::array();
  auto button = [](const core::mods::Button& b) { return json{{"label", b.label}, {"shown", b.shown}, {"enabled", b.enabled}, {"accent", b.accent}}; };
  for (const auto& c : core::mods::cards())
    cards.push_back({{"id", c.id}, {"name", c.name}, {"latest", c.latest}, {"credits", c.credits}, {"check", c.check},
                     {"external", c.external}, {"state", c.state}, {"state_tone", mtone(c.state_tone)}, {"line", c.line},
                     {"line_tone", mtone(c.line_tone)}, {"percent", c.percent}, {"primary", button(c.primary)}, {"second", button(c.second)},
                     {"remove", button(c.remove)}, {"toggle", button(c.toggle)}, {"fifth", button(c.fifth)}, {"on", c.on}});
  core::mods::Tone t = core::mods::Tone::Dim;
  const std::string footer = core::mods::footer(&t);
  json own = json::array();
  for (const auto& m : core::mods::list()) own.push_back({{"path", m.path}, {"file_name", m.file_name}, {"stem", m.stem}, {"kind", m.kind}});
  return {{"cards", cards}, {"footer", footer}, {"footer_tone", mtone(t)}, {"busy", core::mods::busy()}, {"own", own},
          {"unpacking", core::mods::unpacking()}, {"percent", core::mods::unpack_percent()}, {"dir", core::mods::mods_dir()}};
}
json lobby_pages() {
  const auto pages = yg::lobby_pages();
  json online = json::array(), offline = json::array(), history = json::array(), leaders = json::array();
  for (const auto& p : pages.friends) online.push_back(player(p));
  for (const auto& p : pages.offline) offline.push_back(player(p));
  for (const auto& r : pages.results)
    history.push_back({{"at", r.at}, {"result", r.result}, {"rating", r.rating}, {"change", r.change}});
  for (const auto& l : pages.leaders)
    leaders.push_back({{"name", l.name}, {"user", l.user}, {"place", l.place}, {"rating", l.rating},
                       {"wins", l.wins}, {"matches", l.matches}, {"tier", yg::tier_of_rating(l.rating)}});
  return {{"online", online}, {"offline", offline}, {"history", history}, {"leaders", leaders}};
}
json friends() {
  json rooms = json::array();
  for (const auto& r : core::friends::rooms())
    rooms.push_back({{"name", r.name}, {"code", r.code}, {"host", r.host}, {"mode_label", r.mode_label}, {"rules", r.rules},
                     {"players", r.players}, {"size", r.size}, {"joinable", r.joinable}});
  const auto g = core::friends::current_game_room();
  const auto w = core::friends::watch_poll();
  json matches = json::array();
  for (const auto& m : w.matches) matches.push_back({{"room", m.room}, {"name", m.name}, {"mode", m.mode}});
  return {{"rooms", rooms}, {"status", core::friends::rooms_status()}, {"loading", core::friends::rooms_loading()},
          {"game_room", {{"active", g.active}, {"name", g.name}, {"code", g.code}, {"summary", g.summary}, {"members", g.members}, {"status", g.status}}},
          {"watch", {{"shown", w.shown}, {"loading", w.loading}, {"failed", w.failed}, {"matches", matches}}}};
}
json whatsnew() {
  json rel = json::array();
  for (const auto& r : core::updates::whats_new()) {
    json notes = json::array();
    for (const auto& n : r.notes) notes.push_back({{"kind", n.kind == core::updates::NoteLine::Kind::Heading ? "heading" : n.kind == core::updates::NoteLine::Kind::Bullet ? "bullet" : "text"}, {"text", n.text}});
    rel.push_back({{"version", r.version}, {"published", r.published}, {"notes", notes}});
  }
  return rel;
}
json versions() {
  json v = json::array();
  for (const auto& x : core::versions::list())
    v.push_back({{"version", x.version}, {"published", x.published}, {"installed", x.installed}, {"active", x.active}, {"current", x.current}});
  return v;
}
json slippi() {
  json v = json::array();
  for (const auto& s : core::slippi::saved()) v.push_back({{"uid", s.uid}, {"name", s.name}, {"code", s.code}, {"current", s.current}});
  return v;
}

json act(const json& j) {
  const std::string op = j.value("op", "");
  const std::string s = j.value("s", "");
  const int n = j.value("n", 0);
  const bool b = j.value("b", false);
  auto opts = core::settings::options();
  // ---- the game
  if (op == "play") core::game::play();
  // High FPS (fork, mac/high_fps.h): the settings file the game reads, for the settings window.
  else if (op == "game_settings_file")
    return {{"path", mac_high_fps::active_profile(core::settings::dir() + "/port-settings.ini").string()}};
  // An Animelee or Diet Melee look from its official patch archive (the Mods page's Import).
  else if (op == "mod_import_look") core::mods::import_look(s, j.value("path", ""));
  else if (op == "play_args") core::game::play(j.value("args", std::vector<std::string>{}));
  else if (op == "settings") core::game::open_settings(s);
  else if (op == "choose_disc") core::settings::choose_disc(s);
  else if (op == "skin_color") {
    if (n < 0) core::look::reset_skin_color();
    else core::look::set_skin_color(uint32_t(n));
  }
  else if (op == "verify_iso") { std::string why; const bool ok = core::settings::verify_iso(s, &why); return {{"ok", ok}, {"why", why}}; }
  else if (op == "set_iso") core::settings::set_iso(s);
  else if (op == "choices") { auto c = core::game::choices(); c.vanilla = j.value("vanilla", c.vanilla); c.vanilla_own_code = j.value("vanilla_own_code", c.vanilla_own_code);
    c.cpu_build = (core::game::CpuBuild)j.value("cpu_build", (int)c.cpu_build); core::game::set_choices(c); }
  else if (op == "option") {
    if (s == "save_replays") opts.save_replays = b; else if (s == "compress_replays") opts.compress_replays = b;
    else if (s == "yg_extension") opts.yg_extension = b; else if (s == "lobby_beta") opts.lobby_beta = b;
    else if (s == "sb_downloads") opts.sb_downloads = b; else if (s == "replay_as_played") opts.replay_as_played = b;
    else if (s == "replay_hide_short") opts.replay_hide_short = b; else if (s == "replay_sort") opts.replay_sort = n;
    core::settings::set_options(opts);
  }
  else if (op == "replay_folder") core::settings::set_replay_folder(s);
  else if (op == "ini") core::settings::set_ini_value(j.value("key", ""), s);
  else if (op == "open") core::open_path(s);
  else if (op == "link") core::links::open(s);
  else if (op == "status") core::status::set(s);
  // ---- accounts
  else if (op == "yg_connect") core::yougame::connect_code();
  else if (op == "yg_app") core::yougame::connect_app();
  else if (op == "yg_disconnect") core::yougame::disconnect();
  else if (op == "yg_page") core::open_path(core::yougame::game_page());
  else if (op == "slippi_use") core::slippi::use(s);
  else if (op == "slippi_launcher") core::slippi::use_slippi_launcher();
  // ---- updates and versions
  else if (op == "update_press") core::updates::press();
  else if (op == "update_install") core::updates::install();
  else if (op == "version") core::versions::choose(s);
  else if (op == "auto_update") core::versions::set_auto_update(b);
  else if (op == "language") core::lang::set(s);
  // ---- replays
  else if (op == "replays_refresh") core::replays::refresh();
  else if (op == "replay_watch") core::replays::start(s);
  else if (op == "replay_queue") core::replays::toggle_queue(s);
  else if (op == "replay_queue_play") core::replays::play_queue();
  else if (op == "replay_queue_clear") core::replays::clear_queue();
  else if (op == "replay_live") core::replays::live_toggle();
  else if (op == "replay_browse") core::replays::browse(s);
  else if (op == "replay_show") core::replays::show_in_folder(s);
  else if (op == "replay_uncompress") core::replays::uncompress(s);
  else if (op == "replay_batch") core::replays::start_batch(b);
  else if (op == "replay_batch_cancel") core::replays::cancel_batch();
  else if (op == "replay_stats") core::replays::load_stats(s);
  else if (op == "replay_export") core::replays::export_video(s);
  else if (op == "replay_export_cancel") core::replays::cancel_video_export();
  else if (op == "replay_delete") { std::string why; const bool ok = core::replays::remove(s, &why); return {{"ok", ok}, {"why", why}}; }
  // ---- mods
  else if (op == "mod_press") core::mods::press(s, (core::mods::Slot)n);
  else if (op == "mod_install") core::mods::install_file(s);
  else if (op == "mod_link") core::mods::link_file(s);
  else if (op == "mod_rescan") core::mods::rescan();
  else if (op == "mod_add") core::mods::add_file(s);
  else if (op == "mod_play") { if (auto m = core::mods::find(s)) core::mods::play(*m); }
  // ---- crash reports
  else if (op == "report") core::crash::send_report(s);
  else if (op == "crash_clear") core::crash::clear_offer();
  // ---- the lobby
  else if (op == "lobby_view") yg::set_view(b);
  else if (op == "queue") yg::play(n);
  else if (op == "room_join") {
    yg::Room selected;
    selected.code = s;
    selected.native_mode = j.value("mode", "");
    selected.in_game = b;
    yg::join_room(selected);
  }
  else if (op == "watch") return {{"say", yg::watch(s)}};
  else if (op == "join_text") yg::join_text(s);
  else if (op == "create_room") yg::create_room(b);
  else if (op == "create_room_with") yg::create_room_with(j.value("privacy", 1), j.value("size", 6), j.value("password", ""), j.value("mode", 0), j.value("stocks", 4), j.value("items", 0));
  else if (op == "challenge") yg::challenge(s);
  else if (op == "sign_in") yg::start_sign_in();
  else if (op == "sign_in_link") yg::open_sign_in_link();
  else if (op == "sign_out") yg::sign_out();
  else if (op == "friend") yg::friend_action(s, b);
  else if (op == "elo") yg::set_elo(b);
  else if (op == "preview") yg::set_preview(b);
  else if (op == "mains") yg::set_my_mains(j.value("mains", std::vector<int>{}));
  else if (op == "dm_open") yg::dm_open(player_of(j.value("player", json::object())));
  else if (op == "dm_close") yg::dm_close(s);
  else if (op == "dm_toggle") yg::dm_toggle(s);
  else if (op == "dm_send") yg::dm_send(j.value("user", ""), s);
  else if (op == "chat_send") yg::public_chat_send(s, j.value("reply_to", ""));
  else if (op == "chat_more") yg::public_chat_more();
  else if (op == "chat_delete") yg::public_chat_delete(s);
  else if (op == "chat_edit") yg::edit_message(j.value("id", ""), s);
  else if (op == "chat_react") yg::toggle_reaction(j.value("id", ""), s);
  else if (op == "party_invite") yg::party_invite(player_of(j.value("player", json::object())));
  else if (op == "party_leave") yg::party_leave();
  else if (op == "party_chat") { if (!yg::party_chat_send(s)) return {{"say", "Your party's chat is not open yet."}}; }
  else if (op == "party_start") yg::party_start();
  else if (op == "party_join") yg::party_join(player_of(j.value("player", json::object())));
  else if (op == "party_code") yg::join_party_code(s, j.value("from", ""));
  // ---- Friends rooms (the game's own) and the P2P lobby
  else if (op == "friends_refresh") core::friends::refresh_rooms(n);
  else if (op == "friends_create") core::friends::create(b);
  else if (op == "friends_join") core::friends::join(s, n ? n : 4);
  else if (op == "friends_watch") core::friends::watch(s);
  else return {{"error", "unknown op " + op}};
  return json::object();
}
int (*g_prompt)(char*, int) = nullptr;
// The Brawl Online style's colours (launcher_skin_palette.h, shared with Windows and the Qt style) from the look colour.
json skin() {
  namespace sp = launcher::skin_palette;
  const uint32_t c = core::look::skin_color();
  const auto P = sp::make({uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)});
  auto rgb = [](sp::Rgb x) { return (x.r << 16) | (x.g << 8) | x.b; };
  return {{"color", c}, {"page", rgb(P.page)}, {"page_top", rgb(P.page_top)}, {"shell", rgb(P.shell)}, {"raised", rgb(P.raised)},
          {"line_strong", rgb(P.line_strong)}, {"accent", rgb(P.accent)}, {"accent_hi", rgb(P.accent_hi)}, {"accent2", rgb(P.accent2)},
          {"text", rgb(P.text)}, {"text2", rgb(P.text2)}, {"dim", rgb(P.dim)}};
}
}  // namespace

extern "C" {
int mu_run_cli(int argc, char** argv) { const auto c = core::run_cli(argc, argv); return c ? *c : -1; }
void mu_init(int argc, char** argv) { core::init(argc, argv); }
void mu_set_wake(void (*wake)(void)) { if (wake) core::set_wake([wake] { wake(); }); else core::set_wake(nullptr); }
int mu_tick(void) { return core::tick().game_ended ? 1 : 0; }
int mu_busy(void) { return core::busy() ? 1 : 0; }
void mu_shutdown(void) { core::shutdown(); }
int mu_exit_requested(void) { return core::exit_requested() ? 1 : 0; }
int mu_restart_requested(void) { return core::restart_requested() ? 1 : 0; }
void mu_restart_self(int, char** argv) { core::restart_self(argv); }
char* mu_get(const char* topic, const char* arg) {
  const std::string t = topic ? topic : "";
  const json a = arg && *arg ? json::parse(arg, nullptr, false) : json::object();
  try {
    if (t == "app" || t == "app_snapshot") return out(app(t == "app"));
    // Embedded chat and settings never consume Qt's prompts.
    if (t == "chat_app") {
      const auto o = core::settings::options();
      return out({{"options", {{"lobby_beta", o.lobby_beta}, {"yg_extension", o.yg_extension}}}, {"elo", yg::elo()},
                  {"dir", core::settings::dir()}, {"language", core::lang::current()},
                  {"playing", core::game::playing()}, {"skin_color", core::look::skin_color()},
                  {"skin_color_set", core::look::has_skin_color()},
                  {"dm_style", core::settings::ini_value("dmstyle") == "1" ? 1 : 0},
                  {"chat_times", core::settings::ini_value("chattimes") != "0"}});
    }
    if (t == "lobby") return out(lobby());
    if (t == "replays") return out(replays(a.is_object() ? a : json::object()));
    if (t == "stats") return out(stats());
    if (t == "mods") return out(mods());
    if (t == "friends") return out(friends());
    if (t == "lobby_pages") return out(lobby_pages());
    if (t == "room_share_code") return out({{"code", yg::room_share_code()}});
    if (t == "whatsnew") return out(whatsnew());
    if (t == "versions") return out(versions());
    if (t == "slippi") return out(slippi());
    // The chat's :codes: as Windows draws them (launcher_emoji.h, chat_wire.h icon_codes): fighters as their stock
    // icons, Melee Unlocked's own emotes, and named emoji as the emoji.
    if (t == "chat_main") {
      const std::string user = a.value("user", "");
      return out({{"main", launcher::yglobby::main_of_user(std::wstring(user.begin(), user.end()))}});
    }
    if (t == "chat_codes") {
      json order = json::array();
      json fighters = json::object(), emoji = json::object();
      for (const auto& c : chat::wire::icon_codes()) fighters[c.code] = c.character;
      auto utf8 = [](const wchar_t* w) {
        std::string o;
        for (; *w; ++w) {
          const uint32_t c = uint32_t(*w);
          if (c < 0x80) o += char(c);
          else if (c < 0x800) { o += char(0xC0 | (c >> 6)); o += char(0x80 | (c & 63)); }
          else if (c < 0x10000) { o += char(0xE0 | (c >> 12)); o += char(0x80 | ((c >> 6) & 63)); o += char(0x80 | (c & 63)); }
          else { o += char(0xF0 | (c >> 18)); o += char(0x80 | ((c >> 12) & 63)); o += char(0x80 | ((c >> 6) & 63)); o += char(0x80 | (c & 63)); }
        }
        return o;
      };
      for (const auto& e : launcher::emoji::kAll) { order.push_back(e.name); emoji[e.name] = utf8(e.glyph); }
      for (const auto& e : launcher::emoji::kAliases) if (!emoji.count(e.name)) emoji[e.name] = utf8(e.glyph);
      return out({{"fighters", fighters}, {"emotes", {"walter", "bailey"}}, {"emoji", emoji}, {"order", order}});
    }
    if (t == "skin") return out(skin());
    if (t == "names") { json n = json::array(); for (const char* c : yg::kCharacterNames) n.push_back(c); return out(n); }
  } catch (const std::exception& e) {
    return out({{"error", e.what()}});
  }
  return out({{"error", "unknown topic " + t}});
}
char* mu_do(const char* text) {
  const json j = json::parse(text ? text : "{}", nullptr, false);
  if (!j.is_object()) return out({{"error", "not an object"}});
  try { return out(act(j)); } catch (const std::exception& e) { return out({{"error", e.what()}}); }
}
void mu_free(char* p) { std::free(p); }
void mu_set_password_prompt(int (*prompt)(char*, int)) {
  g_prompt = prompt;
  if (!prompt) { yg::set_password_prompt(nullptr); return; }
  yg::set_password_prompt([](std::string* password) {
    char buf[64] = {};
    if (!g_prompt || !g_prompt(buf, sizeof buf)) return false;
    *password = buf;
    return true;
  });
}
}

extern "C" int mu_settings_match(const char* query, const char* name) {
  return query && name && settings_search::matches(query, name) ? 1 : 0;
}
