// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <filesystem>
#include <mach-o/dyld.h>
#include <nlohmann/json.hpp>
#include <unistd.h>
#include <vector>

namespace mac_update {
inline constexpr const char* asset_suffix = "-macos-universal.zip";

// Stable release tags are vX.Y.Z. Skip auxiliary releases (parts, content)
// and order by version even when a Mac asset was attached after publication.
inline bool version_key(const std::string& tag, std::array<int, 3>& key) {
  if (tag.empty() || tag.front() != 'v') return false;
  size_t i = 1;
  for (int& part : key) {
    if (i != 1 && (i == tag.size() || tag[i++] != '.')) return false;
    const size_t start = i;
    part = 0;
    while (i < tag.size() && tag[i] >= '0' && tag[i] <= '9') {
      if (i - start == 9) return false;
      part = part * 10 + tag[i++] - '0';
    }
    if (i == start || (i - start > 1 && tag[start] == '0')) return false;
  }
  return i == tag.size();
}

// Only GitHub's releases API supplies an asset digest. Its Atom feed can
// announce a version, but must never trigger a download or automatic install.
inline nlohmann::json stable_releases(const nlohmann::json& releases,
                                      bool (*allowed_url)(const std::string&),
                                      std::string (*digest)(const nlohmann::json&)) {
  using json = nlohmann::json;
  using Key = std::array<int, 3>;
  std::vector<std::pair<Key, json>> ready;
  Key newest{};
  std::string latest;
  for (const auto& r : releases) {
    if (!r.is_object() || !r.count("tag_name") || !r["tag_name"].is_string() ||
        (r.count("draft") && r["draft"] != false) ||
        (r.count("prerelease") && r["prerelease"] != false)) continue;
    const auto tag = r["tag_name"].get<std::string>();
    Key key;
    if (!version_key(tag, key)) continue;
    if (latest.empty() || key > newest) { newest = key; latest = tag; }
    if (!r.count("assets") || !r["assets"].is_array()) continue;
    const auto name = "MeleeUnlocked-" + tag.substr(1) + asset_suffix;
    const auto tail = "/releases/download/" + tag + "/" + name;
    for (const auto& a : r["assets"]) {
      if (!a.is_object() || !a.count("name") || a["name"] != name ||
          !a.count("browser_download_url") || !a["browser_download_url"].is_string() ||
          !a.count("size") || !a["size"].is_number_integer() || a["size"] < 1000000 ||
          (a.count("state") && a["state"] != "uploaded") || digest(a).empty()) continue;
      const auto url = a["browser_download_url"].get<std::string>();
      if (!allowed_url(url) || url.size() <= tail.size() || url.find("/releases/download/") != url.size() - tail.size() ||
          url.compare(url.size() - tail.size(), tail.size(), tail) != 0) continue;
      json item = {{"tag_name", tag}, {"assets", json::array({a})}};
      for (const char* field : {"published_at", "body"})
        if (r.count(field) && r[field].is_string()) item[field] = r[field];
      ready.emplace_back(key, std::move(item));
      break;
    }
  }
  std::sort(ready.begin(), ready.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
  json result = json::array();
  for (auto& entry : ready) result.push_back(std::move(entry.second));
  if (ready.empty() && !latest.empty()) result.push_back({{"tag_name", latest}});
  return result;
}

inline std::filesystem::path current_app() {
  char exe[8192];
  uint32_t size = sizeof exe;
  if (_NSGetExecutablePath(exe, &size)) return {};
  std::error_code ec;
  auto path = std::filesystem::canonical(exe, ec);
  if (ec || path.parent_path().filename() != "MacOS") return {};
  auto app = path.parent_path().parent_path().parent_path();
  return app.extension() == ".app" ? app : std::filesystem::path{};
}
}
