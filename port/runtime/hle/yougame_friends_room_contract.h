// Shared validation for native Friends room codes and supported seat counts.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstdint>
#include <algorithm>
#include <string>
#include <vector>
#include "yougame_lobby_wire.h"

namespace yougame::friends_room_contract {

inline bool valid_seats(int seats) {
  return seats == 2 || seats == 4 || seats == 6;
}

inline bool friends_lobby_seats(int seats) {
  return seats == 4 || seats == 6;
}

inline bool declared_mode(const std::string& mode) {
  return mode == "singles" || mode == "ffa" || mode == "squad";
}

inline int launcher_join_seats(const std::string& mode, int listed_size) {
  if (mode == "ffa" || mode == "squad") return 6;  // Friends v2 joins use the six-seat room profile, including Squad's two-player match.
  return mode == "singles" && valid_seats(listed_size) ? listed_size : 0;
}

inline bool valid_code(const std::string& code) {
  if (code.size() < 6 || code.size() > 12) return false;
  for (unsigned char c : code)
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return false;
  return true;
}

inline bool valid_join(const std::string& code, int seats) {
  return valid_code(code) && valid_seats(seats);
}

// One route for a typed code under YouGame (owner 12-03): every player's Friends room has a fixed code made
// from their YouGame connect code, so a friend who types that code (or their name) joins it. The same on the
// game and the launcher, for any build: a different build is refused by the room with its own words.
inline std::string home_room(const std::string& connect_code) {
  uint64_t h = 1469598103934665603ull;   // FNV-1a 64
  for (const char* p = "mu-friends-home:"; *p; ++p) { h ^= (unsigned char)*p; h *= 1099511628211ull; }
  bool any = false;
  for (char c : connect_code) {
    if (c == ' ') continue;
    any = true;
    h ^= (unsigned char)(c >= 'a' && c <= 'z' ? c - 32 : c);
    h *= 1099511628211ull;
  }
  if (!any) return {};
  static const char kDigits[] = "abcdefghijklmnopqrstuvwxyz0123456789";
  std::string room = "mf";
  for (int i = 0; i < 10; ++i) { room += kDigits[h % 36]; h /= 36; }
  return room;
}

// A home room YouGame keeps set up for another configuration (12-07, a tester's home on production: "403
// lobby_mismatch" on every open, so its owner could not host and nobody could join them): the owner holds this
// room instead, made from the home's code and the lobby key it plays with, and a friend whose join of the home is
// refused the same way tries this one with their own key. The same key meets here; another key still hears no.
inline bool is_home_room(const std::string& room) {
  if (room.size() != 12 || room[0] != 'm' || room[1] != 'f') return false;
  for (size_t i = 2; i < room.size(); ++i)
    if (!((room[i] >= 'a' && room[i] <= 'z') || (room[i] >= '0' && room[i] <= '9'))) return false;
  return true;
}
inline std::string keyed_home_room(const std::string& home, const std::string& lobby_key) {
  if (!is_home_room(home) || lobby_key.empty()) return {};
  uint64_t h = 1469598103934665603ull;   // FNV-1a 64
  for (const char* p = "mu-friends-home-keyed:"; *p; ++p) { h ^= (unsigned char)*p; h *= 1099511628211ull; }
  for (char c : home) { h ^= (unsigned char)c; h *= 1099511628211ull; }
  h ^= (unsigned char)':'; h *= 1099511628211ull;
  for (char c : lobby_key) { h ^= (unsigned char)c; h *= 1099511628211ull; }
  static const char kDigits[] = "abcdefghijklmnopqrstuvwxyz0123456789";
  std::string room = "mk";   // never "mf": a keyed room is not tried again as a home
  for (int i = 0; i < 10; ++i) { room += kDigits[h % 36]; h /= 36; }
  return room;
}

// Friends v2 hosts and guests use a one-local-player network admission profile.
// Earlier launcher holds could have pinned both the canonical home and its legacy keyed
// copy to a different profile. A deterministic, scoped recovery room joins both ends.
// 12-08 (owner: Create room said "The lobby closed"): the copy is also keyed by the game's Friends mode declaration,
// which YouGame keeps with a room. 1.0.65 declared more modes than the builds that first made these copies, so the
// old copy refused with lobby_mismatch for good. Builds that declare the same modes still meet in the same copy.
inline std::string declaration_fingerprint() {
  const std::string d = yougame::lobby::friends_declaration_json().dump();
  uint64_t h = 1469598103934665603ull;
  for (char c : d) { h ^= (unsigned char)c; h *= 1099511628211ull; }
  static const char kDigits[] = "0123456789abcdef";
  std::string out;
  for (int i = 0; i < 8; ++i) { out += kDigits[h & 15]; h >>= 4; }
  return out;
}
inline std::string admission_home(const std::string& home, const std::string& lobby_key) {
  return lobby_key.empty() ? std::string() : keyed_home_room(home, lobby_key + ":lp1:" + declaration_fingerprint());
}

// 12-22 ("we cant connect no matter what we do"): YouGame keeps a room with the kind of build that first opened it. The
// releases it knows share one kind; a version it does not know yet (the first minutes after a release) is a kind of its
// own, and either refuses the other's rooms with lobby_mismatch, for good. A player's own room and its one copy could both be
// held that way. So there are more, tried in this order by the host and by a friend who typed the host's code: two
// builds of one kind are refused by the same rooms and open the same one. The last is this version's alone.
inline std::vector<std::string> admission_copies(const std::string& home, const std::string& lobby_key,
                                                 const std::string& version) {
  std::vector<std::string> out;
  for (const std::string& key : {lobby_key, lobby_key + ":2", lobby_key + ":3", lobby_key + ":v" + version})
    if (std::string room = lobby_key.empty() ? std::string() : admission_home(home, key); !room.empty()) out.push_back(std::move(room));
  return out;
}

// The first code of the player's room that is not one of `skip` (locked by an old password), "" when none is left. Host and
// friend are refused by the same codes, so they skip to the same one.
inline std::string open_admission_room(const std::string& home, const std::string& lobby_key, const std::string& version,
                                       const std::vector<std::string>& skip) {
  std::vector<std::string> all = admission_copies(home, lobby_key, version);
  all.insert(all.begin(), home);
  for (const std::string& room : all)
    if (std::find(skip.begin(), skip.end(), room) == skip.end()) return room;
  return {};
}

inline bool same_admission_home(const std::string& actual, const std::string& requested,
                                const std::string& lobby_key, const std::string& version = {}) {
  if (actual.empty() || requested.empty()) return false;
  if (actual == requested) return true;
  for (const std::string& copy : admission_copies(requested, lobby_key, version)) if (actual == copy) return true;
  return false;
}

}  // namespace yougame::friends_room_contract
