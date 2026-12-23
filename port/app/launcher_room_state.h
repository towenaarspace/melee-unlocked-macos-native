// Launcher rendezvous. The running games use their existing arena and match protocol.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <nlohmann/json.hpp>
#include "../runtime/hle/chat_wire.h"
#include <cstdint>
#include <functional>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace launcher::room {
using json = nlohmann::json;
inline const char* variant_name(int variant) {
  static const char* names[] = {"Standard", "Akaneia", "ACE", "20XX Melee 1.03"};
  return variant >= 0 && variant < 4 ? names[variant] : "Unknown";
}
inline bool valid_code(const std::string& code) {
  if (code.size() < 6 || code.size() > 12) return false;
  for (char c : code) if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9')) return false;
  return true;
}
struct Member { std::string name; bool ready = false; std::string user; };   // user: the YouGame account (roster "user"/"id")
// Who may join a room this launcher hosts (owner 12-13): 0 everyone, 1 the host's YouGame friends, 2 only invited players;
// a password on top of any of them.
enum Privacy { kPublic = 0, kFriendsOnly = 1, kInviteOnly = 2 };
struct PartyLine { std::string from, name, body; std::uint64_t at_ms = 0; bool self = false; };
struct State {
  std::string code, me, host, name, arena, error;
  int variant = 0, revision = 0;
  // Which Start the room is on (a random id the host makes, 0 none yet or a host before 1.1.4). A member's game opens
  // once per id, so the host can press Start again after a game, also into the same room code.
  int run = 0;
  bool connected = false, configured = false, started = false, launching = false, launch_due = false;
  std::map<std::string, Member> members;
  // Admission (host only): the room's rule, its password, who was invited, and the friend check the launcher supplies.
  int privacy = kPublic;
  bool listed = false;              // this launcher asked YouGame to list the room it created
  std::string pass;                 // host: the room's password ("" none); guest: the one typed to join it
  std::set<std::string> invited;    // lower-case accounts or names the host invited
  std::function<bool(const std::string& user, const std::string& name)> is_friend;
  std::set<std::string> admitted;   // host: connections let in (they alone get the room and its Start)
  std::vector<json> out;
  std::vector<PartyLine> chat;
  ::chat::wire::RateLimit party_sent{3,5000};
  std::map<std::string, ::chat::wire::RateLimit> party_received;
  // Keep the last completed handoff distinct from a new Start in this party.
  std::string finished_arena;
#ifdef __APPLE__
  std::set<std::string> game_members;
#endif
  bool hosting() const { return connected && !me.empty() && me == host; }
  bool admitted_member(const std::string& id) const { return id == me || admitted.count(id) != 0; }
  bool can_start() const {
    if (!hosting() || started || launching) return false;
    int in = 0;
    for (const auto& member : members) {
      if (!admitted_member(member.first)) continue;   // a refused one is not waited for
      if (!member.second.ready) return false;
      ++in;
    }
    return in >= 1;   // owner 12-13: the host may start alone; anyone let in later is brought into the game room
  }
  static std::string lower(std::string v) { for (char& c : v) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a'); return v; }
  // Host: may this member in? "" yes, else why not (sent to them).
  std::string admission(const Member& m, const std::string& offered_pass) const {
    const bool was_invited = invited.count(lower(m.user)) || invited.count(lower(m.name));
    if (privacy == kFriendsOnly && !was_invited && !(is_friend && is_friend(m.user, m.name)))
      return "This room is for the host's friends only.";
    if (privacy == kInviteOnly && !was_invited) return "This room is private: join it from the host's invite.";
    if (!pass.empty() && offered_pass != pass) return offered_pass.empty() ? "This room needs a password." : "Wrong password.";
    return {};
  }
  // The room's description to every member let in (never a broadcast: a refused one never learns its game room).
  void describe_admitted() { for (const auto& id : admitted) if (members.count(id) && id != me) describe(id); }
  void send(json data, const std::string& to = {}) {
    json frame{{"t", "msg"}, {"d", std::move(data)}};
    if (!to.empty()) frame["to"] = to;
    out.push_back(std::move(frame));
  }
  void describe(const std::string& to = {}) {
#ifdef __APPLE__
    // Once invited into the game, a member must return before another Start.
    if (started && to != me && members.count(to) && game_members.insert(to).second)
      members[to].ready = false;
#endif
    send({{"kind", "mu-launcher-room"}, {"variant", variant}, {"name", name},
          {"arena", arena}, {"started", started}, {"run", run}}, to);
  }
  void add_party_line(const std::string& sender, std::string body, std::uint64_t now, bool self) {
    if (chat.size() >= 80) chat.erase(chat.begin());
    chat.push_back({sender, members.at(sender).name, std::move(body), now, self});
  }
  bool party_say(const std::string& input, std::uint64_t now) {
    if (!connected || !members.count(me) || input.size() > 2000 || out.size() >= 128) return false;
    std::string body = ::chat::wire::sanitize(input);
    if (body.empty() || !party_sent.allow(now)) return false;
    send({{"kind", "mu-launcher-party-chat"}, {"body", body}});
    add_party_line(me, std::move(body), now, true);
    return true;
  }
  json hello() const { json d{{"kind", "mu-launcher-hello"}}; if (!pass.empty()) d["pass"] = pass; return d; }
  void ready(bool available, const std::string& reason = {}) {
    if (members.count(me)) members[me].ready = available;
    send({{"kind", "mu-launcher-ready"}, {"ready", available}, {"reason", reason}}, host);
  }
  // Authenticated sender ids come from Rooms, never from the application's data.
  bool receive(const json& frame, std::uint64_t now = 0) {
    if (!frame.is_object()) return false;
    const std::string type = frame.value("t", std::string());
    if (type == "probe") { out.push_back({{"t", "probe-ack"}, {"n", frame.value("n", json())}}); return false; }
    if (type == "welcome") { me = frame.value("me", std::string()); connected = true; }
    // Only a Rooms control event may establish leadership, never a relayed chat or ready message.
    const bool room_control = type == "welcome" || type == "host" || type == "join" ||
                              type == "leave" || type == "lobby" || type == "roster";
    const bool has_host = room_control && frame.find("host") != frame.end() && frame["host"].is_string();
    const std::string next_host = has_host ? frame["host"].get<std::string>() : host;
    const bool change_host = has_host && !host.empty() && next_host != host;
    if (change_host && (started || launching || launch_due)) {
      error = "The host left the room."; connected = false; return false;
    }
    revision = frame.value("revision", revision);
    const auto players = frame.find("players"), participants = frame.find("participants");
    const bool explicit_roster = players != frame.end() && players->is_array();
    const bool socket_roster = participants != frame.end() && participants->is_array() &&
        std::any_of(participants->begin(), participants->end(), [](const json& player) {
          return player.is_object() && !player.value("connectionId", std::string()).empty();
        });
    const auto roster_data = explicit_roster && !socket_roster ? players : participants;
    if (roster_data != frame.end() && roster_data->is_array()) {
      std::map<std::string, Member> roster;
      for (const auto& player : *roster_data) {
        if (!player.is_object()) continue;
        // Rooms can include both players and participants on a leave update. A player's
        // account id is not the socket id used by welcome.me, host, and the chat relay.
        const std::string fallback = player.value("id", std::string());
        const std::string connection = player.value("connectionId", std::string());
        const std::string& id = connection.empty() ? fallback : connection;
        if (id.empty() || player.value("away", false)) continue;
        roster[id] = {player.value("name", std::string("Player")), members.count(id) && members[id].ready,
                      player.value("user", fallback)};
      }
      members = std::move(roster);
#ifdef __APPLE__
      for (auto it = game_members.begin(); it != game_members.end();) {
        if (!members.count(*it)) it = game_members.erase(it); else ++it;
      }
#endif
      for (auto it = party_received.begin(); it != party_received.end();) {
        if (!members.count(it->first)) it = party_received.erase(it); else ++it;
      }
    }
    if (change_host) {
      // A bare host notification can precede the roster update. Wait for the replacement
      // to appear in the authoritative roster before giving it control of the party.
      if (!connected || !members.count(me) || !members.count(next_host)) return false;
      host = next_host;
      error.clear();
      for (auto& member : members) member.second.ready = false;
      // A new host keeps everyone the old one let in (it has no rule of its own to apply).
      if (hosting()) for (const auto& member : members) admitted.insert(member.first);
      if (hosting() && valid_code(arena)) describe_admitted();
      else if (!hosting()) send(hello(), host);
      return true;  // each remaining launcher reports readiness to the new host
    }
    if (has_host) host = next_host;
    if (type == "welcome") {
      if (!hosting()) send(hello(), host);
      return hosting();
    }
    if (type != "msg" || !frame.count("d") || !frame["d"].is_object()) return false;
    const json& data = frame["d"];
    const std::string from = frame.value("from", std::string()), kind = data.value("kind", std::string());
    if (kind == "mu-launcher-party-chat") {
      if (!connected || !members.count(me) || !members.count(from) || from == me ||
          !data.count("body") || !data["body"].is_string()) return false;
      const auto body = data["body"].get<std::string>();
      if (body.empty() || body.size() > 480 || ::chat::wire::sanitize(body) != body) return false;
      auto limit = party_received.emplace(from, ::chat::wire::RateLimit{5, 5000}).first;
      if (limit->second.allow(now)) add_party_line(from, body, now, false);
      return false;
    }
    if (hosting() && kind == "mu-launcher-hello" && members.count(from) && from != me) {
      const std::string offered = data.value("pass", json()).is_string() ? data["pass"].get<std::string>() : std::string();
      const std::string why = admission(members[from], offered);
      if (why.empty()) { admitted.insert(from); describe(from); }
      else { admitted.erase(from); members[from].ready = false; send({{"kind", "mu-launcher-denied"}, {"why", why}}, from); }
    }
    if (!hosting() && kind == "mu-launcher-denied" && from == host) {   // the host refused this launcher: leave
      const std::string why = data.value("why", json()).is_string() ? data["why"].get<std::string>() : std::string();
      error = why.empty() || why.size() > 120 ? std::string("The host did not let you in.") : why;
      connected = false;
      return false;
    }
#ifdef __APPLE__
    if (hosting() && kind == "mu-launcher-returned" && from != me && members.count(from) &&
        admitted.count(from) && game_members.count(from) && valid_code(arena) &&
        (started || finished_arena == arena) && data.count("arena") &&
        data["arena"].is_string() && data["arena"] == arena) {
      members[from].ready = true;
      return false;
    }
    // Initial setup readiness is not proof a launched participant returned.
    if (hosting() && kind == "mu-launcher-ready" && game_members.count(from) && data.value("ready", false))
      return false;
#endif
    if (hosting() && kind == "mu-launcher-ready" && members.count(from) && admitted.count(from)) {
      members[from].ready = data.value("ready", false);
      if (!members[from].ready) error = data.value("reason", std::string("A player is missing this version."));
      if (started && members[from].ready) describe(from);   // admitted only (checked above)
    }
    if (kind != "mu-launcher-room" || from != host || hosting()) return false;
    const int proposed = data.value("variant", -1);
    const std::string target = data.value("arena", std::string());
    if (proposed < 0 || proposed > 3 || !valid_code(target)) return false;
    // Start (owner 12-13: no more arena): the host's game opens a Friends room and its code replaces the placeholder,
    // with "started", once per Start; any other change of room after configuration is refused. A host that names no
    // Start (before 1.1.4) is told apart by its room, so the room of a game that has ended is not opened again.
    const bool room_started = data.count("started") && data["started"].is_boolean() && data["started"].get<bool>();
    const int proposed_run = data.count("run") && data["run"].is_number_integer() ? data["run"].get<int>() : 0;
    const bool new_start = room_started && (proposed_run > 0 ? proposed_run != run : !started && target != finished_arena);
    if (configured && (variant != proposed || (arena != target && !new_start))) return false;
    const bool first_configuration = !configured;
    configured = true;
    variant = proposed; name = data.value("name", std::string("Room")); arena = target;
    if (new_start) { started = true; launch_due = true; if (proposed_run > 0) run = proposed_run; }
    return first_configuration;
  }
  bool start() {
    if (!can_start()) return false;
#ifdef __APPLE__
    game_members.clear();
#endif
    std::random_device source;
    const int last = run;
    do run = static_cast<int>(source() & 0x3fffffff) + 1; while (run == last);
    launching = true; launch_due = true; error.clear(); return true;
  }
  // This player's game closed: the party is back in the launcher, and its host may press Start again.
  bool game_ended(const std::string& expected) {
    if (!connected || (!started && !launching) || !valid_code(expected) || expected != arena) return false;
#ifdef __APPLE__
    if (!hosting()) send({{"kind", "mu-launcher-returned"}, {"arena", arena}}, host);
#endif
    finished_arena = arena;
    launching = started = launch_due = false;
    return true;
  }
  // Called after the host game has opened its Friends room (its code: friends_room). Guests then join it.
  void host_ready(const std::string& friends_room = {}) {
    if (!hosting() || !launching) return;
    if (valid_code(friends_room)) arena = friends_room;
    launching = false; started = true; describe_admitted();
  }
};
}  // namespace launcher::room
