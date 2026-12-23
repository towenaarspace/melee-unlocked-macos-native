// The in-game PC settings (F1) in the player's language.
//
// The language is the launcher's: launcher.ini's language= line beside the game (the launcher writes it when the
// player picks one), else the system's display language. Translations are plain UTF-8 files,
// lang/pc-settings/<code>.txt beside the game: one "English text = translation" per line, # starts a comment, \n in
// a translation is a line break. Text a file does not have, or English, shows as written in the code, so nothing
// can go blank, and a new setting appears in English until its line is added.
//
// What goes through it: page names, section headers, each setting row's label and its choices (pc_settings_visuals.inl
// draws them; ImGui ids and the search keep the English, so a row is the same row in every language, and a search
// finds it by either wording), and every other fixed text in the settings: buttons, tooltips, hints, popups and
// status lines. Format strings keep their placeholders, in the same order, in every language.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace settings_lang {

// The languages the launcher offers (launcher_lang.h), by their file names.
inline const char* const kCodes[] = {"es", "pt-BR", "fr", "de", "ru", "ja", "zh-Hans", "ko"};

inline std::string trim(const std::string& s) {
  const size_t a = s.find_first_not_of(" \t\r");
  if (a == std::string::npos) return {};
  const size_t b = s.find_last_not_of(" \t\r");
  return s.substr(a, b - a + 1);
}

// "es-ES" / "pt_BR.UTF-8" / "zh_CN" / "ja" ... to one of kCodes, or "en".
inline std::string normalize(std::string tag) {
  for (char& c : tag) if (c == '_') c = '-';
  if (const size_t dot = tag.find_first_of(".@"); dot != std::string::npos) tag.resize(dot);
  std::string lower;
  for (char c : tag) lower += (char)std::tolower((unsigned char)c);
  if (lower.rfind("pt", 0) == 0) return "pt-BR";
  if (lower.rfind("zh", 0) == 0) return "zh-Hans";
  for (const char* code : kCodes)
    if (lower.rfind(code, 0) == 0 && (lower.size() == std::strlen(code) || lower[std::strlen(code)] == '-')) return code;
  return "en";
}

// launcher.ini's language= line in `folder` ("" when there is none: the launcher then follows the system too).
inline std::string launcher_choice(const std::string& folder) {
  std::ifstream in(folder.empty() ? std::string("launcher.ini") : folder + "/launcher.ini", std::ios::binary);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.rfind("language=", 0) == 0) return trim(line.substr(9));
  }
  return {};
}

inline std::string system_language() {
#ifdef _WIN32
  wchar_t name[LOCALE_NAME_MAX_LENGTH] = {};
  if (GetUserDefaultLocaleName(name, LOCALE_NAME_MAX_LENGTH) > 0) {
    std::string tag;
    for (const wchar_t* p = name; *p; ++p) tag += (char)*p;
    return normalize(tag);
  }
  return "en";
#else
  for (const char* var : {"LANGUAGE", "LC_ALL", "LC_MESSAGES", "LANG"})
    if (const char* v = std::getenv(var); v && *v && std::strcmp(v, "C") != 0 && std::strcmp(v, "POSIX") != 0) {
      std::string first(v);
      if (const size_t colon = first.find(':'); colon != std::string::npos) first.resize(colon);   // LANGUAGE lists several
      return normalize(first);
    }
  return "en";
#endif
}

inline std::string unescape(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '\\' && i + 1 < s.size() && s[i + 1] == 'n') { out += '\n'; ++i; }
    else out += s[i];
  }
  return out;
}

using Table = std::unordered_map<std::string, std::string>;

// One file into `out`. The English side may hold " = " only as the separator: the first one splits the line.
inline bool read_file(const std::string& path, Table& out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  std::string line;
  bool first = true;
  while (std::getline(in, line)) {
    if (first && line.size() >= 3 && (unsigned char)line[0] == 0xEF && (unsigned char)line[1] == 0xBB && (unsigned char)line[2] == 0xBF)
      line.erase(0, 3);
    first = false;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const std::string t = trim(line);
    if (t.empty() || t[0] == '#') continue;
    const size_t eq = t.find(" = ");
    if (eq == std::string::npos) continue;
    const std::string key = unescape(trim(t.substr(0, eq))), value = unescape(trim(t.substr(eq + 3)));
    if (!key.empty() && !value.empty()) out[key] = value;
  }
  return true;
}

struct State {
  std::mutex mutex;
  std::string code = "en";
  Table table;
  std::unordered_map<std::string, std::string> composed;   // "label##suffix" and "shown###label" forms, kept alive
  std::unordered_set<const char*> shown;   // every translation handed out: asking for one again returns it as it is
  bool loaded = false;
};
inline State& state() { static State s; return s; }

// Picks the language and reads its file, from `folder` (the game's own; "" is the working folder). Called once when
// the settings panel starts; later calls change nothing.
inline void init(const std::string& folder = "") {
  State& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  if (s.loaded) return;
  s.loaded = true;
  std::string code = launcher_choice(folder);
  code = code.empty() ? system_language() : normalize(code);
  if (code == "en") return;
  Table table;
  const std::string base = folder.empty() ? std::string("lang/pc-settings/") : folder + "/lang/pc-settings/";
  if (!read_file(base + code + ".txt", table)) return;
  s.code = code;
  s.table = std::move(table);
  for (const auto& entry : s.table) s.shown.insert(entry.second.c_str());
}

inline const std::string& code() { return state().code; }
inline bool cjk() { const std::string& c = code(); return c == "ja" || c == "ko" || c == "zh-Hans"; }

// The text to show for `english`: its translation, else `english` itself. An ImGui id suffix ("Name##page") is kept
// after the translated name. The pointer stays valid for the life of the process.
inline const char* translated(const char* english) {
  if (!english || !*english) return english;
  State& s = state();
  if (s.table.empty()) return english;
  // Already shown text (a helper that translates its own argument, called with a translation): kept, so a translation
  // that happens to be another row's English is never translated twice.
  if (s.shown.count(english)) return english;
  const char* hash = std::strstr(english, "##");
  if (!hash) {
    const auto it = s.table.find(english);
    return it != s.table.end() ? it->second.c_str() : english;
  }
  if (hash == english) return english;   // an id only, nothing shown
  const auto it = s.table.find(std::string(english, hash));
  if (it == s.table.end()) return english;
  std::lock_guard<std::mutex> lock(s.mutex);
  auto& kept = s.composed[english];
  if (kept.empty()) { kept = it->second + hash; s.shown.insert(kept.c_str()); }
  return kept.c_str();
}

// text(), with the shortcuts named as this computer has them: the Mac's Command stands in for Ctrl, with Shift where
// macOS keeps the plain one (Command+H hides, Command+M minimizes). The language files keep the Ctrl names.
inline const char* text(const char* english) {
  const char* shown = translated(english);
#ifdef __APPLE__
  if (shown && std::strstr(shown, "Ctrl+")) {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    auto& kept = s.composed[std::string("\x02") + shown];
    if (kept.empty()) {
      kept = shown;
      for (size_t at = 0; (at = kept.find("Ctrl+", at)) != std::string::npos;) {
        const char key = at + 5 < kept.size() ? kept[at + 5] : 0;
        const char* name = key == 'H' || key == 'M' ? "Shift+Cmd+" : "Cmd+";
        kept.replace(at, 5, name);
        at += std::strlen(name);
      }
      s.shown.insert(kept.c_str());
    }
    return kept.c_str();
  }
#endif
  return shown;
}

// For an ImGui widget that draws its own label: the translation shown, the English kept as the id
// ("Spanish###English"), so the widget's state does not depend on the language.
inline const char* widget_label(const char* english) {
  if (!english || std::strstr(english, "###")) return english;   // already "Shown###id": its id stays as it is
  const char* shown = text(english);
  if (shown == english) return english;
  State& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  const std::string key = std::string("\x01") + english;
  auto& kept = s.composed[key];
  if (kept.empty()) {
    const char* hash = std::strstr(shown, "##");
    kept = std::string(shown, hash ? hash : shown + std::strlen(shown)) + "###" + english;
    s.shown.insert(kept.c_str());
  }
  return kept.c_str();
}

// A list of choices, translated, for a combo: the same order and count. Kept per list (by its address, rebuilt when
// the list there holds other text, as a list built on the stack each frame may).
inline const char* const* items(const char* const items_in[], int count) {
  State& s = state();
  if (s.table.empty() || count <= 0) return items_in;
  struct Kept { std::vector<const char*> from, shown; };
  static std::mutex lists_mutex;
  static std::unordered_map<const void*, Kept> lists;
  std::lock_guard<std::mutex> lock(lists_mutex);
  Kept& kept = lists[items_in];
  if (kept.from.size() != size_t(count) || !std::equal(kept.from.begin(), kept.from.end(), items_in)) {
    kept.from.assign(items_in, items_in + count);
    kept.shown.clear();
    for (int i = 0; i < count; ++i) kept.shown.push_back(text(items_in[i]));
  }
  return kept.shown.data();
}

}  // namespace settings_lang
