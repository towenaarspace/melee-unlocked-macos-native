// The mod manager for the Linux launcher: Windows' launcher_mods.inl without its drawing. The catalog (the Windows
// launcher's own built-in list, read out of launcher_mods.inl at build time, then the published list), the game's scan
// (runtime/host/mod_scan, Mods/.cache/detected.json), and Get / Update / Remove / On-Off through the shared
// launcher_mod_catalog functions. The words are the Windows launcher's.
//
// Where Linux differs:
//  - The tools are native: <game>/tools/xdelta3 and tools/7za (the release carries them, tools/package_linux_release.py),
//    else the system's xdelta3 and 7zz/7zr/7za/7z. The catalog pins the Windows xdelta3.exe, which a Linux program can
//    never match, so the pinned patch and the official output hash are what is checked here (as on Windows, a disc
//    that does not come out byte for byte as the official one is refused).
//  - One Game Build, the Source Port: a mod that only runs on the Static Recomp is "Not supported yet".
//  - Game plugins (SHFFL, Perfect Pivot) are Windows DLLs: listed, not offered.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "launcher_core.h"
#ifdef __APPLE__
#include "../../../mac/platform_paths.h"
#endif
#include "core_internal.h"

#include "disc_rvz.h"
#include "disc_music_export.h"
#include "launcher_mod_catalog.h"
#include "launcher_stage_builder.h"
#include "mod_scan.h"
#include "updater.h"

#include <curl/curl.h>
#include <nlohmann/json.hpp>
#ifdef __APPLE__
#include <signal.h>
#include <CommonCrypto/CommonDigest.h>   // the Mac's own digests (as port/mac/bcrypt_apple.inl): no OpenSSL to ship
#else
#include <openssl/evp.h>
#endif
#include <fcntl.h>
#include <spawn.h>
#include <signal.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>

extern char** environ;

#include "mod_catalog_builtin.inc"

namespace core::internal {
namespace {
namespace fs = std::filesystem;
namespace cat = launcher::mod_catalog;
using launcher::mod_catalog::CatalogMod;
using launcher::mod_catalog::Installed;
using Json = nlohmann::json;

constexpr const char* kCatalogUrl = "https://raw.githubusercontent.com/Hero88go/melee-unlocked/main/mods-catalog-2.json";
constexpr const char* kVanillaMd5 = "0e63d4223b01d9aba596259dc155a174";
constexpr uint64_t kGiB = 1024ull * 1024 * 1024, kMiB = 1024ull * 1024;
constexpr uint64_t kDiscBytes = 1800 * kMiB;   // the largest built disc (ACE) is 1.72 GB
constexpr uint64_t kSizeFromServer = ~0ull;
constexpr const char* kBuiltin20xx = "builtin-20xx-melee-103";
const char* const kCancelled = "Cancelled. Nothing was installed.";

std::string mods_path() { return g_dir + "/Mods"; }
std::string settings_path() {
#ifdef __APPLE__
  if(std::getenv("MELEE_HIGH_REFRESH")) {
    const fs::path profile=g_dir+"/port-settings-optimized.ini";
    std::error_code ec;
    if(!fs::exists(profile,ec)) {
      fs::path seed=g_dir+"/port-settings-high-refresh.ini";
      if(!fs::exists(seed,ec)) seed=g_dir+"/port-settings.ini";
      // Match first-run defaults in the High FPS host, even when a mod is selected before Play.
      static std::mutex seedMutex;
      std::lock_guard<std::mutex> guard(seedMutex);
      if(!fs::exists(profile,ec)) {
        std::ifstream src(seed);
        if(!src && fs::exists(seed,ec)) return profile.string();
        const auto staged=profile.string()+".init-"+std::to_string(getpid());
        std::ofstream out(staged);
        for(std::string line;std::getline(src,line);) {
          auto k=line.substr(0,line.find(' '));
          if(k!="scale" && k!="ssaa" && k!="vsync" && k!="vsyncchoice" && k!="fps" &&
             k!="showfps" && k!="showfps_yougame2") out<<line<<"\n";
        }
        out<<"scale 2\nssaa 1\nvsync 0\nvsyncchoice 1\nfps -1\nshowfps 1\nshowfps_yougame2 1\n";
        out.close();
        if(out && !src.bad()) fs::create_hard_link(staged,profile,ec);
        fs::remove(staged,ec);
      }
    }
    return profile.string();
  }
#endif
  return g_dir + "/port-settings.ini"; }
std::string lower(std::string s) { for (char& c : s) c = char(std::tolower((unsigned char)c)); return s; }
bool ends_with(const std::string& s, const char* suffix) {
  const size_t n = std::strlen(suffix);
  return s.size() >= n && lower(s.substr(s.size() - n)) == suffix;
}

std::vector<CatalogMod> parse_list(const char* text) {
  std::vector<CatalogMod> mods;
  std::string error;
  cat::parse(text, &mods, &error);
  return mods;
}
std::vector<CatalogMod> builtin_catalog() {
  auto mods = parse_list(kBuiltinCatalog);
  for (auto& m : parse_list(kBuiltinPlugins)) mods.push_back(std::move(m));
  return mods;
}

std::mutex g_mutex, g_install_mutex;
std::vector<CatalogMod> g_catalog = builtin_catalog();
std::map<std::string, std::string> g_status;   // id -> status line
std::map<std::string, int> g_percent;          // id -> progress while downloading or unpacking
std::map<std::string, std::shared_ptr<std::atomic<bool>>> g_jobs;   // id -> cancel flag while busy
std::atomic<int> g_scans{0};
std::string g_pending_disc;                    // a 1.02 disc an install unpacked: the UI thread makes it the game disc

void set_status(const std::string& id, const std::string& text) {
  { std::lock_guard<std::mutex> lock(g_mutex); g_status[id] = text; }
  core::wake();
}
void set_percent(const std::string& id, int percent) {
  { std::lock_guard<std::mutex> lock(g_mutex); if (percent < 0) g_percent.erase(id); else g_percent[id] = percent; }
  core::wake();
}
std::shared_ptr<std::atomic<bool>> begin_job(const std::string& id) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_jobs.count(id)) return nullptr;
  auto flag = std::make_shared<std::atomic<bool>>(false);
  g_jobs[id] = flag;
  return flag;
}
void end_job(const std::string& id) {
  { std::lock_guard<std::mutex> lock(g_mutex); g_jobs.erase(id); g_percent.erase(id); }
  core::wake();
}
bool is_busy(const std::string& id) { std::lock_guard<std::mutex> lock(g_mutex); return g_jobs.count(id) != 0; }
bool cancelled(const std::atomic<bool>* cancel) { return cancel && cancel->load(); }

std::string size_text(uint64_t bytes) {
  char buf[32];
  if (bytes >= kGiB) std::snprintf(buf, sizeof buf, "%.1f GB", bytes / (double)kGiB);
  else std::snprintf(buf, sizeof buf, "%.0f MB", bytes / (double)kMiB);
  return buf;
}
bool enough_space(uint64_t need, std::string* why) {
  struct statvfs st {};
  std::error_code ec;
  fs::create_directories(mods_path(), ec);
  if (statvfs(mods_path().c_str(), &st) != 0) { *why = "Could not check free disk space. Nothing was installed."; return false; }
  const uint64_t free_bytes = uint64_t(st.f_bavail) * st.f_frsize;
  if (free_bytes >= need) return true;
  *why = "Not enough free disk space: this needs " + size_text(need) + " and the drive has " + size_text(free_bytes) +
         ". Nothing was installed.";
  return false;
}
std::string md5_file(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  if (!in) return {};
  std::vector<char> buf(4 << 20);
  unsigned char d[16];
  unsigned int n = 16;
#ifdef __APPLE__
  CC_MD5_CTX ctx; CC_MD5_Init(&ctx);
  while (in) {
    in.read(buf.data(), (std::streamsize)buf.size());
    if (in.gcount() > 0) CC_MD5_Update(&ctx, buf.data(), (CC_LONG)in.gcount());
  }
  CC_MD5_Final(d, &ctx);
#else
  EVP_MD_CTX* ctx = EVP_MD_CTX_new();
  EVP_DigestInit_ex(ctx, EVP_md5(), nullptr);
  while (in) {
    in.read(buf.data(), (std::streamsize)buf.size());
    if (in.gcount() > 0) EVP_DigestUpdate(ctx, buf.data(), size_t(in.gcount()));
  }
  EVP_DigestFinal_ex(ctx, d, &n);
  EVP_MD_CTX_free(ctx);
#endif
  static const char* hex = "0123456789abcdef";
  std::string out;
  for (unsigned i = 0; i < n; ++i) { out += hex[d[i] >> 4]; out += hex[d[i] & 15]; }
  return out;
}
bool is_game_disc(const fs::path& path) {
  if (md5_file(path) == kVanillaMd5) return true;
  // Scrubbed images keep the game files while replacing unused padding: the scanner checks those files.
  source_port::mods::ScanOptions options;
  options.mods_dir = fs::u8path(mods_path());
  return source_port::mods::identify_vanilla(path, options).kind == source_port::mods::Kind::Vanilla;
}
bool vanilla_iso_ok(const std::string& iso, std::string* why) {
  std::error_code ec;
  if (iso.empty() || !fs::is_regular_file(fs::u8path(iso), ec)) { *why = "Choose your Melee disc image on the Play page first."; return false; }
  // A whole-disc MD5 other than the redump's can still hold the untouched game (a re-dump with other padding): the
  // scanner checks its files. The finished disc is held to the official hash either way.
  if (!is_game_disc(fs::u8path(iso))) {
    *why = "Your disc plays, but it is not a clean Melee NTSC 1.02 copy (it was trimmed, compressed or modified), and mods "
           "are built from a clean one. If it came from a .rvz or .nkit file, convert it back to a full .iso, or dump your disc again.";
    return false;
  }
  return true;
}

// ---- tools: the release's own (tools/), else the system's ----
std::string find_program(const char* name) {
  const char* path = std::getenv("PATH");
#ifdef __APPLE__
  // An app opened from Finder gets a short PATH: Homebrew's folders are looked in too.
  std::stringstream dirs(std::string(path ? path : "/usr/bin:/bin") + ":/opt/homebrew/bin:/usr/local/bin");
#else
  std::stringstream dirs(path ? path : "/usr/local/bin:/usr/bin:/bin");
#endif
  for (std::string dir; std::getline(dirs, dir, ':');) {
    const std::string full = dir + "/" + name;
    if (!dir.empty() && access(full.c_str(), X_OK) == 0) return full;
  }
  return {};
}
std::string tool(const char* shipped, std::initializer_list<const char*> system) {
  const std::string own = g_dir + "/tools/" + shipped;
  if (access(own.c_str(), X_OK) == 0) return own;
#ifdef __APPLE__
  // The Mac app carries its own (Contents/Resources/tools, port/mac/build_mod_tools.py).
  if (const std::string bundled = release_dir() + "/tools/" + shipped; access(bundled.c_str(), X_OK) == 0) return bundled;
#endif
  for (const char* name : system)
    if (auto found = find_program(name); !found.empty()) return found;
  return {};
}
std::string xdelta_tool() {
#ifdef __APPLE__
  auto bundled=mac_host::executable().parent_path()/"xdelta3";
  if(access(bundled.c_str(),X_OK)==0) return bundled.string();
#endif
  return tool("xdelta3", {"xdelta3"}); }
// A full 7-Zip first: 7zr opens only .7z, and a mod such as the ACE build comes as a .zip (owner 12-12, SteamOS). An older
// release's own tools/7zr is still used when nothing else is there.
std::string sevenzip_tool() {
  std::string t = tool("7za", {"7zz", "7za", "7z"});
  if (t.empty()) t = tool("7zr", {"7zr"});
#ifdef __APPLE__
  // Every Mac has bsdtar (libarchive with liblzma): it unpacks .7z as 7-Zip does, so no 7-Zip is needed.
  if (t.empty() && access("/usr/bin/bsdtar", X_OK) == 0) t = "/usr/bin/bsdtar";
#endif
  return t;
}
// The tool's own words for "unpack <archive> into <folder>": 7-Zip's, or bsdtar's.
std::vector<std::string> unpack_command(const std::string& tool, const fs::path& archive, const fs::path& into) {
  if (fs::path(tool).filename() == "bsdtar") return {tool, "-x", "-f", archive.string(), "-C", into.string()};
  return {tool, "x", "-y", "-bd", "-o" + into.string(), archive.string()};
}
bool tools_present() { return !xdelta_tool().empty() && !sevenzip_tool().empty(); }

// Runs a program with no window and waits. Its exit code, or -1 when it could not start, was cancelled or ran past
// the timeout.
int run_tool(const std::vector<std::string>& argv, const std::atomic<bool>* cancel, int timeout_s = 30 * 60) {
  std::vector<char*> args;
  for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
  args.push_back(nullptr);
  posix_spawn_file_actions_t files;
  posix_spawn_file_actions_init(&files);
  posix_spawn_file_actions_addopen(&files, 1, "/dev/null", O_WRONLY, 0);
  posix_spawn_file_actions_addopen(&files, 2, "/dev/null", O_WRONLY, 0);
  pid_t pid = 0;
  const int started = posix_spawn(&pid, args[0], &files, nullptr, args.data(), environ);
  posix_spawn_file_actions_destroy(&files);
  if (started != 0) return -1;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeout_s);
  int st = 0;
  for (;;) {
    const pid_t r = waitpid(pid, &st, WNOHANG);
    if (r == pid) return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    if (r < 0) return -1;
    if (cancelled(cancel) || std::chrono::steady_clock::now() > deadline) {
      kill(pid, SIGKILL);
      waitpid(pid, &st, 0);
      return -1;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}
// xdelta3 on the player's verified disc: the patch must be the pinned one; the output is checked by the caller.
bool apply_patch(const fs::path& patch, const std::string& patch_hash, const fs::path& source, const fs::path& output,
                 std::string* error, const std::atomic<bool>* cancel) {
  if (cancelled(cancel)) { *error = kCancelled; return false; }
  if (!cat::valid_sha256(patch_hash) || cat::sha256_file(patch) != lower(patch_hash)) {
    *error = "The patch or its tool did not match the verified catalog. Nothing was installed.";
    return false;
  }
  const std::string xdelta = xdelta_tool();
  if (xdelta.empty()) {
    *error = "The xdelta3 tool is missing (tools/xdelta3 in the game folder, or xdelta3 from your system's packages).";
    return false;
  }
  std::error_code ec;
  if (fs::exists(output, ec)) { *error = "The patch output already exists."; return false; }
  const int code = run_tool({xdelta, "-d", "-s", fs::absolute(source).string(), fs::absolute(patch).string(),
                             fs::absolute(output).string()}, cancel);
  if (code != 0 || !fs::is_regular_file(output, ec)) {
    fs::remove(output, ec);
    *error = cancelled(cancel) ? kCancelled : "The mod patcher failed. Your installed disc was kept.";
    return false;
  }
  return true;
}

// ---- HTTPS (libcurl): GitHub's release API and the release files ----
struct Get {
  std::string* body = nullptr;
  std::ofstream* out = nullptr;
  uint64_t got = 0, expected = 0;
  std::string id;
  const std::atomic<bool>* cancel = nullptr;
  std::chrono::steady_clock::time_point last{};
};
size_t on_data(char* data, size_t size, size_t n, void* user) {
  auto* g = static_cast<Get*>(user);
  const size_t bytes = size * n;
  g->got += bytes;
  if (g->body) {
    if (g->got > (1u << 20)) return 0;   // the API answer and the catalog are small
    g->body->append(data, bytes);
  } else {
    if (g->got > g->expected) return 0;
    g->out->write(data, std::streamsize(bytes));
    if (!*g->out) return 0;
  }
  return bytes;
}
int on_progress(void* user, curl_off_t total, curl_off_t now, curl_off_t, curl_off_t) {
  auto* g = static_cast<Get*>(user);
  if (cancelled(g->cancel)) return 1;
  if (!g->id.empty() && g->expected && std::chrono::steady_clock::now() - g->last > std::chrono::milliseconds(300)) {
    g->last = std::chrono::steady_clock::now();
    (void)total;
    const int percent = int(uint64_t(now) * 100 / g->expected);
    set_percent(g->id, percent);
    set_status(g->id, "Downloading... " + std::to_string(percent) + "% (" + size_text(uint64_t(now)) + " / " +
                          size_text(g->expected) + ")");
  }
  return 0;
}
// GET over HTTPS only, following HTTPS redirects. `to_file` empty: the body (at most 1 MB) in *body. For a file,
// `expected` is its exact size, or kSizeFromServer for the answer's Content-Length (at most 2 GiB).
bool https_get(const std::string& url, std::string* body, const fs::path& to_file = {}, const std::string& id = {},
               uint64_t expected = 0, const std::atomic<bool>* cancel = nullptr) {
  if (url.rfind("https://", 0) != 0) return false;
  CURL* c = curl_easy_init();
  if (!c) return false;
  Get g;
  g.body = to_file.empty() ? body : nullptr;
  g.id = id;
  g.cancel = cancel;
  std::ofstream out;
  if (!to_file.empty()) {
    if (expected == kSizeFromServer) {   // a HEAD first, for the size
      CURL* h = curl_easy_init();
      curl_easy_setopt(h, CURLOPT_URL, url.c_str());
      curl_easy_setopt(h, CURLOPT_NOBODY, 1L);
      curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 1L);
      curl_easy_setopt(h, CURLOPT_PROTOCOLS_STR, "https");
      curl_easy_setopt(h, CURLOPT_REDIR_PROTOCOLS_STR, "https");
      curl_easy_setopt(h, CURLOPT_USERAGENT, "MeleeUnlocked-Launcher");
      curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, 10L);
      curl_off_t length = -1;
      long code = 0;
      if (curl_easy_perform(h) == CURLE_OK) {
        curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &code);
        curl_easy_getinfo(h, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &length);
      }
      curl_easy_cleanup(h);
      if (code != 200 || length <= 0 || uint64_t(length) > 2 * kGiB) { curl_easy_cleanup(c); return false; }
      expected = uint64_t(length);
    }
    out.open(to_file, std::ios::binary);
    if (!out) { curl_easy_cleanup(c); return false; }
    g.out = &out;
  }
  g.expected = expected;
  struct curl_slist* headers = curl_slist_append(nullptr, "Accept: application/vnd.github+json");
  curl_easy_setopt(c, CURLOPT_URL, url.c_str());
  curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
  curl_easy_setopt(c, CURLOPT_USERAGENT, "MeleeUnlocked-Launcher");
  curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(c, CURLOPT_MAXREDIRS, 6L);
  curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "https");
  curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "https");
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
  curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
  curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
  curl_easy_setopt(c, CURLOPT_WRITEDATA, &g);
  curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
  curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, on_progress);
  curl_easy_setopt(c, CURLOPT_XFERINFODATA, &g);
  long code = 0;
  const bool done = curl_easy_perform(c) == CURLE_OK;
  curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
  curl_slist_free_all(headers);
  curl_easy_cleanup(c);
  bool ok = done && code == 200;
  if (!to_file.empty()) {
    out.close();
    ok = ok && bool(out) && g.got == expected;
  }
  return ok;
}

// ---- what is installed: the game's scan, read from detected.json ----
std::map<std::string, Installed> installed() {
  std::ifstream in(fs::u8path(mods_path() + "/.cache/detected.json"), std::ios::binary);
  const std::string contents((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  std::vector<CatalogMod> catalog;
  { std::lock_guard<std::mutex> lock(g_mutex); catalog = g_catalog; }
  std::map<std::string, Installed> out;
  for (auto m : cat::detected(contents)) {
    const fs::path path = fs::u8path(m.path);
    m.path = (path.is_absolute() ? path : fs::u8path(g_dir) / path).u8string();
    std::error_code ec;
    if (!fs::is_regular_file(fs::u8path(m.path), ec)) continue;
    for (const auto& c : catalog)
      if (!c.output_sha256.empty() && lower(c.output_sha256) == lower(m.hash)) {
        m.id = c.id;
        if (m.version.empty() || m.name.rfind("m-ex mod", 0) == 0) { m.name = c.name; m.version = c.version; }
      }
    if (out.count(m.id)) {
      if (out[m.id].hash == m.hash) continue;
      m.id = m.hash.substr(0, 16);
      if (!cat::valid_id(m.id) || out.count(m.id)) continue;
    }
    out[m.id] = std::move(m);
  }
  return out;
}
// The Linux launcher starts the Source Port only.
bool runs_here(const Installed& m) { return cat::play_engine(m, "source") == "source"; }
// Not offered: the mods whose every build the scanner sends to the Static Recomp (mod_scan.cpp: the 20XX Hack Pack and
// Melee 3D). Akaneia and ACE builds can be native in the Source Port; the scan decides once one is installed.
bool offered_here(const CatalogMod& m) { return m.id != "hackpack" && m.id != "melee3d"; }
// A catalog note that names only the Static Recomp is Windows' engine line; on Linux the scan says it after install.
std::string linux_note(const CatalogMod& m) {
  if (m.note.find("Static Recomp") == std::string::npos) return m.note;
  return "The scan says whether this build plays on the Source Port once it is installed.";
}

int disc_skins(const std::string& disc_path, std::string* sets) {
  std::ifstream in(fs::u8path(mods_path() + "/.cache/disc-skins.txt"), std::ios::binary);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const size_t first = line.find('\t');
    if (first == std::string::npos) continue;
    const size_t second = line.find('\t', first + 1);
    std::error_code ec;
    if (!fs::equivalent(fs::u8path(line.substr(0, first)), fs::u8path(disc_path), ec) || ec) continue;
    if (sets) *sets = second == std::string::npos ? std::string() : line.substr(second + 1);
    return std::atoi(line.c_str() + first + 1);
  }
  return 0;
}
std::string sets_text(const std::string& sets) {
  if (sets.empty()) return {};
  std::string text;
  size_t at = 0;
  while (at <= sets.size()) {
    const size_t comma = sets.find(',', at);
    const std::string one = sets.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
    if (!text.empty()) text += comma == std::string::npos ? " and " : ", ";
    text += one;
    if (comma == std::string::npos) break;
    at = comma + 1;
  }
  return text + (sets.find(',') == std::string::npos ? " set" : " sets");
}

// The 20XX Hack Pack's music in every mode: once per installed disc (host/disc_music_export.h).
void hackpack_music_once() {
  const auto mods = installed();
  const auto hp = mods.find("hackpack");
  if (hp == mods.end() || hp->second.path.empty() || g_iso.empty() || hp->second.hash.size() < 16) return;
  const fs::path packs = fs::u8path(g_dir) / "MusicPacks";
  const fs::path marker = packs / (".music-from-hackpack-" + hp->second.hash.substr(0, 16));
  std::error_code ec;
  if (fs::exists(marker, ec)) return;
  static std::atomic<bool> running{false};
  if (running.exchange(true)) return;
  std::thread([disc = hp->second.path, iso = g_iso, packs, marker] {
    const auto r = host::disc_music::export_music(disc, iso, packs.string());
    if (r.ok) {
      std::ofstream(marker) << r.copied << " copied, " << r.kept << " kept, " << r.same << " same\n";
      if (r.copied) set_status("hackpack", "The 20XX Hack Pack's music now plays in every mode, online too.");
    }
    running = false;
  }).detach();
}
void scan_installed() {
  struct Running { Running() { ++g_scans; core::wake(); } ~Running() { --g_scans; core::wake(); } } running;
  source_port::mods::ScanOptions options;
  options.mods_dir = fs::u8path(mods_path());
  options.base_iso = fs::u8path(g_iso);
  options.source_port = true;
  std::map<std::string, int> choices;
  {
    std::ifstream in(fs::u8path(settings_path()));
    for (std::string line; std::getline(in, line);) {
      std::istringstream row(line);
      std::string key, value;
      row >> key >> std::ws;
      std::getline(row, value);
      source_port::mods::parse_choice(key, value, &choices);
    }
  }
  const auto previous_choices = choices;
  auto found = source_port::mods::scan(options, &choices);
  // The scanner writes a path inside the working folder relative to it; the game (started in the game folder) and
  // installed() read them relative to the game folder. Rebase them on it when the two differ.
  {
    std::error_code ec;
    const fs::path game = fs::weakly_canonical(fs::u8path(g_dir), ec);
    for (auto& item : found.items) {
      if (!item.path.is_relative()) continue;
      const fs::path abs = fs::weakly_canonical(fs::absolute(item.path, ec), ec);
      const fs::path rel = abs.lexically_relative(game);
      item.path = !rel.empty() && rel.native().rfind("..", 0) != 0 ? rel : abs;
    }
  }
  for (const auto& choice : choices) {
    const auto previous = previous_choices.find(choice.first);
    if (previous != previous_choices.end() && previous->second == choice.second) continue;
    std::string error;
    if (!cat::enable_pack(fs::u8path(settings_path()), choice.first, choice.second != 0, &error)) set_status("drop", error);
  }
  source_port::mods::write_detected_json(options.mods_dir / ".cache/detected.json", found, options.source_port);
  hackpack_music_once();
}
void rescan_now() { std::lock_guard<std::mutex> lock(g_install_mutex); scan_installed(); }
void enable_installed(const std::string& id) {
  const auto found = installed();
  const auto it = found.find(id);
  if (it == found.end() || it->second.enabled || !runs_here(it->second)) return;
  std::string error;
  if (cat::enable_pack(fs::u8path(settings_path()), it->second.key, true, &error)) scan_installed();
}
bool place(const fs::path& staged, const fs::path& to, std::string* error) {
  std::error_code ec;
  fs::create_directories(to.parent_path(), ec);
  fs::rename(staged, to, ec);
  if (!ec) return true;
  if (cat::copy_pack(staged, to, true, error)) { fs::remove(staged, ec); return true; }
  return false;
}
fs::path find_file(const fs::path& dir, const std::string& suffix) {
  std::error_code ec;
  fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
  for (; !ec && it != end; it.increment(ec)) {
    if (it->is_symlink(ec)) { it.disable_recursion_pending(); continue; }
    if (it->is_regular_file(ec) && ends_with(it->path().filename().string(), suffix.c_str())) return it->path();
  }
  return {};
}
std::string unique_suffix() {
  return std::to_string(getpid()) + "-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
}

// A file dropped, picked with Add file..., or downloaded by Get (id set): unpack, verify, build and place it.
void install_file_job(const fs::path& file, const std::string& id, const std::string& iso, const std::atomic<bool>* cancel) {
  std::lock_guard<std::mutex> operation(g_install_mutex);
  const std::string key = id.empty() ? "drop" : id;
  if (cancelled(cancel)) { set_status(key, kCancelled); return; }
  const std::string name = file.filename().string();
  const fs::path mods = fs::u8path(mods_path());
  std::string error;
  std::error_code ec;
  const std::string previous = [&] {
    const auto f = installed();
    const auto it = f.find(id);
    return it == f.end() ? std::string() : it->second.path;
  }();
  // Dolphin's RVZ or WIA image: unpacked once to the full ISO it was made from. The 1.02 disc becomes the game disc;
  // a modded disc goes into Mods as a finished .iso.
  if (disc_rvz::detect(file) != disc_rvz::Format::NotCompressed) {
    disc_rvz::Info info;
    if (!disc_rvz::probe(file, &info, &error)) { set_status(key, error); return; }
    if (!enough_space(info.iso_size + 256 * kMiB, &error)) { set_status(key, error); return; }
    const fs::path staged = mods / ".downloads" / ("rvz-" + unique_suffix() + ".iso");
    fs::create_directories(staged.parent_path(), ec);
    set_status(key, info.format == disc_rvz::Format::NKit
                        ? std::string("Restoring the full Melee 1.02 disc from the NKit image...")
                        : std::string("Unpacking the ") +
                              (info.format == disc_rvz::Format::Rvz ? "RVZ" : info.format == disc_rvz::Format::Ciso ? "CISO" : "WIA") +
                              " disc image to a full ISO...");
    int shown = -1;
    const bool converted = disc_rvz::convert(file, staged, [&](uint64_t done, uint64_t total) {
      const int percent = total ? int(done * 100 / total) : 0;
      if (percent != shown) { shown = percent; set_percent(key, percent); }
      return !cancelled(cancel);
    }, &error);
    set_percent(key, -1);
    if (!converted) { set_status(key, cancelled(cancel) ? kCancelled : error); return; }
    struct Drop { fs::path p; ~Drop() { std::error_code e; fs::remove(p, e); } } drop{staged};
    fs::path base = file.stem();
    if (info.format == disc_rvz::Format::NKit && base.extension() == ".nkit") base = base.stem();
    base += ".iso";
    if (is_game_disc(staged)) {
      const fs::path target = fs::u8path(g_dir) / "Disc" / base;
      if (!place(staged, target, &error)) { set_status(key, error); return; }
      { std::lock_guard<std::mutex> lock(g_mutex); g_pending_disc = target.u8string(); }
      set_status(key, "Melee 1.02 unpacked from the image. It is now your game disc.");
      return;
    }
    fs::path out = mods / "Discs" / base;
    for (unsigned n = 2; fs::exists(out, ec); ++n) out = mods / "Discs" / (base.stem().string() + " (" + std::to_string(n) + ").iso");
    if (!place(staged, out, &error)) { set_status(key, error); return; }
    scan_installed();
    if (!id.empty()) enable_installed(id);
    set_status(key, "Unpacked and added to Mods. Online compatibility is unverified; different builds can desync.");
    return;
  }
  if (ends_with(name, ".gci") || ends_with(name, ".iso") || ends_with(name, ".gcm")) {
    set_status(key, "Copying into Mods...");
    if (cancelled(cancel)) { set_status(key, kCancelled); return; }
    fs::path out = mods / (ends_with(name, ".gci") ? "Saves" : "Discs") / file.filename();
    if (id.empty() && fs::exists(out, ec) && !fs::equivalent(file, out, ec) && cat::sha256_file(file) != cat::sha256_file(out)) {
      const fs::path original = out;
      for (unsigned n = 2; fs::exists(out, ec); ++n)
        out = original.parent_path() / (original.stem().string() + " (" + std::to_string(n) + ")" + original.extension().string());
    }
    if (!cat::copy_pack(file, out, true, &error, cancel)) { set_status(key, error); return; }
    scan_installed();
    if (!id.empty()) enable_installed(id);
    if (id.empty())
      for (const auto& entry : installed()) {
        std::error_code same;
        if (entry.second.enabled || !fs::equivalent(fs::u8path(entry.second.path), out, same)) continue;
        if (entry.second.copy) {
          set_status(key, "Added to Mods, switched off. " + entry.second.message +
                              " Your game disc has to be the original Melee NTSC 1.02 ISO.");
          return;
        }
      }
    set_status(key, id.empty() ? "Added to Mods. Online compatibility is unverified; different builds can desync." : "Installed and turned on.");
    return;
  }
  std::vector<CatalogMod> catalog;
  { std::lock_guard<std::mutex> lock(g_mutex); catalog = g_catalog; }
  set_status(key, "Checking the file...");
  const std::string hash = cat::sha256_file(file);
  if (cancelled(cancel)) { set_status(key, kCancelled); return; }
  const bool bare_patch = ends_with(name, ".xdelta");
  const CatalogMod* match = bare_patch ? nullptr : cat::matching_archive(catalog, hash);
  if (bare_patch)
    for (const auto& m : catalog)
      if (!m.patch_sha256.empty() && lower(m.patch_sha256) == hash) match = &m;
  if (!match || (!id.empty() && match->id != id)) {
    set_status(key, "This archive is not in the verified catalog. Drop a finished .iso or .gci instead.");
    return;
  }
  const CatalogMod mod = *match;
  if (!cat::valid_sha256(mod.patch_sha256)) {
    set_status(key, "This archive's patcher has not been verified yet. Build it yourself and drop the finished .iso here.");
    return;
  }
  if (!bare_patch && !ends_with(name, ".zip") && !ends_with(name, ".7z")) {
    set_status(key, "Drop the complete verified archive or a finished disc.");
    return;
  }
  set_status(key, "Checking your Melee disc...");
  if (!vanilla_iso_ok(iso, &error)) { set_status(key, error); return; }
  const uint64_t file_size = fs::file_size(file, ec);
  if (!enough_space((bare_patch ? 0 : file_size + file_size / 8) + kDiscBytes + 256 * kMiB, &error)) { set_status(key, error); return; }
  const fs::path work = mods / ".downloads" / (mod.id + "-extract-" + unique_suffix());
  fs::create_directories(work, ec);
  if (ec) { set_status(key, "Could not create the mod build folder."); return; }
  struct Cleanup { fs::path dir; ~Cleanup() { std::error_code e; fs::remove_all(dir, e); } } cleanup{work};
  fs::path patch = bare_patch ? file : fs::path();
  if (!bare_patch) {
    set_status(key, "Unpacking the verified archive...");
    int code = -1;
    if (ends_with(name, ".7z")) {
      const std::string seven = sevenzip_tool();
      if (seven.empty()) {
        set_status(key, "The 7-Zip tool is missing (tools/7za in the game folder, or 7zip from your system's packages).");
        return;
      }
      code = run_tool(unpack_command(seven, file, work), cancel);
    } else {
      code = host::updater::unpack_download(file.u8string(), work.u8string()) ? 0 : -1;
    }
    if (cancelled(cancel)) { set_status(key, kCancelled); return; }
    if (code != 0) { set_status(key, "The archive could not be unpacked. Nothing was installed."); return; }
    patch = find_file(work, ".xdelta");
  }
  if (patch.empty()) { set_status(key, "The verified patch was not found. Nothing was installed."); return; }
  const fs::path staged = work / "result.iso";
  set_status(key, "Building the modded disc from your Melee disc...");
  if (!apply_patch(patch, mod.patch_sha256, fs::u8path(iso), staged, &error, cancel)) { set_status(key, error); return; }
  set_status(key, "Checking the finished disc...");
  // No output pin at all: nothing proves the result, so it is not installed (Windows relies on its pinned tool).
  if ((mod.output_md5.empty() && mod.output_sha256.empty()) ||
      (!mod.output_md5.empty() && md5_file(staged) != lower(mod.output_md5)) ||
      (!mod.output_sha256.empty() && cat::sha256_file(staged) != lower(mod.output_sha256))) {
    set_status(key, "The built disc did not match the official result. Your installed disc was kept.");
    return;
  }
  if (cancelled(cancel)) { set_status(key, kCancelled); return; }
  const fs::path target = mods / "Discs" / (mod.id + ".iso");
  if (!place(staged, target, &error)) { set_status(key, error); return; }
  if (!previous.empty() && fs::weakly_canonical(fs::u8path(previous), ec) != fs::weakly_canonical(target, ec))
    cat::remove_pack(fs::u8path(g_dir), fs::u8path(previous), &error);
  scan_installed();
  enable_installed(mod.id);
  const auto detected = installed();
  const auto current = detected.find(mod.id);
  const bool play_only = current != detected.end() && !current->second.enabled && cat::playable(current->second);
  set_status(key, current != detected.end() && current->second.enabled ? "Installed and turned on. Saves were kept."
                  : play_only ? "Installed. Start it from Mods > Play. Saves were kept."
                              : "Installed. This version is not supported yet. Saves were kept.");
}
void install_file(const fs::path& file, const std::string& id, const std::string& iso) {
  static std::atomic<unsigned> serial{0};
  const std::string job = id.empty() ? "drop-" + std::to_string(serial.fetch_add(1)) : id;
  auto flag = begin_job(job);
  if (!flag) { set_status(id.empty() ? "drop" : id, "Already working on this mod."); return; }
  install_file_job(file, id, iso, flag.get());
  end_job(job);
}

#ifdef __APPLE__
#include "mac_looks.inl"
#endif
void download_and_install(CatalogMod mod, std::string iso) {
  auto flag = begin_job(mod.id);
  if (!flag) return;
  struct Done { std::string id; ~Done() { end_job(id); } } done{mod.id};
  const std::atomic<bool>* cancel = flag.get();
  if (!mod.one_click) { set_status(mod.id, "Use the official download page for this mod."); return; }
  if (mod.kind == "plugin") { set_status(mod.id, "Game plugins run in the Windows game only for now."); return; }
  if (!mod.patch_sha256.empty() && xdelta_tool().empty()) {
    set_status(mod.id, "The xdelta3 tool is missing (tools/xdelta3 in the game folder, or xdelta3 from your system's packages).");
    return;
  }
  if (mod.kind == "xdelta_7z" && sevenzip_tool().empty()) {
    set_status(mod.id, "The 7-Zip tool is missing (tools/7za in the game folder, or 7zip from your system's packages).");
    return;
  }
  std::string error;
  if (!mod.patch_sha256.empty() && !vanilla_iso_ok(iso, &error)) { set_status(mod.id, error); return; }
  set_status(mod.id, "Checking the official release...");
  std::string url, name, digest, body;
  uint64_t size = 0;
  const std::string api = "https://api.github.com/repos/" + mod.repo +
                          (mod.tag.empty() ? std::string("/releases/latest") : "/releases/tags/" + mod.tag);
  const bool no_api = std::getenv("MELEE_LAUNCHER_TEST_NO_API") != nullptr;   // tests: as if the API did not answer
  const bool reached = !no_api && !mod.repo.empty() && https_get(api, &body, {}, {}, 0, cancel);
  if (cancelled(cancel)) { set_status(mod.id, kCancelled); return; }
  const Json release = reached ? Json::parse(body, nullptr, false) : Json();
  Json asset;
  if (release.is_object() && release.count("assets") && release["assets"].is_array())
    for (const auto& a : release["assets"])
      if (a.is_object() && a.value("name", std::string()) == mod.asset_pattern) { asset = a; break; }
  if (!asset.is_null()) {
    url = asset.value("browser_download_url", std::string());
    name = asset.value("name", std::string());
    size = asset.value("size", uint64_t(0));
    const std::string official = asset.count("digest") && asset["digest"].is_string() ? asset["digest"].get<std::string>() : "";
    if (!cat::download_digest(official, mod.sha256, &digest, &error)) { set_status(mod.id, error); return; }
    if (name.empty() || name.find_first_of("/\\:\"\r\n") != std::string::npos || name == "." || name == ".." || !size ||
        size > 2 * kGiB || (!mod.url.empty() && url != mod.url)) {
      set_status(mod.id, "The release metadata changed. A catalog update is needed.");
      return;
    }
  } else if (!mod.url.empty() && cat::valid_sha256(mod.sha256) && !mod.asset_pattern.empty() &&
             mod.asset_pattern.find_first_of("/\\:\"\r\n*?") == std::string::npos) {
    url = mod.url;
    name = mod.asset_pattern;
    digest = mod.sha256;
    size = kSizeFromServer;
  } else {
    set_status(mod.id, !reached ? "Could not reach the official release."
                       : asset.is_null() && release.is_object() ? "The verified release file was not found."
                                                                : "The release could not be read.");
    return;
  }
  const uint64_t room = size == kSizeFromServer ? 0 : size;
  const uint64_t need = mod.kind == "gci" ? room + room + 64 * kMiB : room + room + room / 8 + kDiscBytes + 256 * kMiB;
  if (!enough_space(need, &error)) { set_status(mod.id, error); return; }
  std::error_code ec;
  const fs::path folder = fs::u8path(mods_path()) / ".downloads" / (mod.id + "-" + unique_suffix());
  fs::create_directories(folder, ec);
  if (ec) { set_status(mod.id, "Could not create the download folder."); return; }
  struct Cleanup { fs::path dir; ~Cleanup() { std::error_code e; fs::remove_all(dir, e); } } cleanup{folder};
  const fs::path file = folder / name;
  set_percent(mod.id, 0);
  if (!https_get(url, nullptr, file, mod.id, size, cancel)) {
    set_percent(mod.id, -1);
    set_status(mod.id, cancelled(cancel) ? kCancelled : "The download failed. Nothing was installed.");
    return;
  }
  set_percent(mod.id, -1);
  set_status(mod.id, "Checking the download...");
  if (cat::sha256_file(file) != lower(digest)) {
    set_status(mod.id, "The download did not match the verified release. Nothing was installed.");
    return;
  }
  if (mod.sha256.empty()) {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (auto& m : g_catalog)
      if (m.id == mod.id) m.sha256 = digest;
  }
  if (cancelled(cancel)) { set_status(mod.id, kCancelled); return; }
  install_file_job(file, mod.id, iso, cancel);
}

void refresh_catalog() {
  std::string body, error;
  if (std::getenv("MELEE_LAUNCHER_TEST_NO_API") || !https_get(kCatalogUrl, &body)) return;
  std::vector<CatalogMod> newer;
  if (!cat::parse(body, &newer, &error)) return;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (auto& m : newer)
      for (const auto& old : g_catalog)
        if (m.id == old.id) {
          if (m.credits.empty()) m.credits = old.credits;
          if (m.note.empty()) m.note = old.note;
        }
    for (auto& m : parse_list(kBuiltinPlugins)) {
      bool listed = false;
      for (const auto& n : newer) listed |= n.id == m.id;
      if (!listed) newer.push_back(std::move(m));
    }
    g_catalog = std::move(newer);
  }
  core::wake();
}

// The built-in 20XX Melee 1.03 switch (the game's "melee103" setting, shared with Settings, Controls).
bool builtin_20xx_on() {
  std::ifstream in(fs::u8path(settings_path()));
  bool on = false;
  for (std::string line; std::getline(in, line);) {
    std::istringstream row(line);
    std::string key;
    int value = 0;
    if ((row >> key >> value) && key == "melee103") on = value != 0;
  }
  return on;
}
bool set_setting_line(const std::string& want, int value, std::string* error) {
  const fs::path path = fs::u8path(settings_path());
  std::ifstream in(path, std::ios::binary);
  std::string contents, line;
  std::error_code ec;
  if (!in && (fs::exists(path, ec) || ec)) { *error = "Could not read your existing settings."; return false; }
  while (std::getline(in, line)) {
    std::istringstream row(line);
    std::string key;
    row >> key;
    if (key != want) contents += line + '\n';
  }
  in.close();
  contents += want + " " + std::to_string(value) + "\n";
  const fs::path staged = path.string() + ".mods-tmp";
  {
    std::ofstream out(staged, std::ios::binary | std::ios::trunc);
    out << contents;
    if (!out.flush()) { *error = "Could not save your settings."; return false; }
  }
  fs::rename(staged, path, ec);
  if (ec) { fs::remove(staged, ec); *error = "Could not save your settings."; return false; }
  return true;
}
bool same_version(const std::string& a, const std::string& b) {
  auto norm = [](const std::string& s) {
    std::string o;
    for (char c : s)
      if (c != ' ' && c != 'v' && c != 'V') o += char(std::tolower((unsigned char)c));
    return o;
  };
  return norm(a) == norm(b);
}

struct Row {
  CatalogMod catalog;
  Installed installed;
  bool found = false;
};
std::vector<Row> rows() {
  const auto found = installed();
  std::vector<CatalogMod> catalog;
  { std::lock_guard<std::mutex> lock(g_mutex); catalog = g_catalog; }
  std::vector<Row> out;
  std::set<std::string> listed;
  {
    Row row;
    row.catalog.id = kBuiltin20xx;
    row.catalog.kind = "builtin";
    row.catalog.name = "20XX Melee 1.03";
    row.catalog.credits = "by Hax$ and Altimor. In memory of Hax$.";
    out.push_back(std::move(row));
  }
  for (const auto& m : catalog) {
    Row row;
    row.catalog = m;
    if (m.kind == "plugin") { out.push_back(std::move(row)); continue; }
    const auto f = found.find(m.id);
    if (f != found.end()) { row.installed = f->second; row.found = true; listed.insert(f->first); }
    out.push_back(std::move(row));
  }
  for (const auto& f : found)
    if (!listed.count(f.first)) {
      Row row;
      row.found = true;
      row.installed = f.second;
      row.catalog.id = f.first;
      row.catalog.name = f.second.name;
      out.push_back(std::move(row));
    }
  return out;
}

// Start an installed mod as its Mods row's Play does (Windows start_game with g_mod_launch_*): the Source Port with
// the player's disc, the mod as --mod-iso unless it is a saved layer, each switched-on TE pack, and the mod's own card.
void play_installed(const Installed& m) {
  std::string error;
  if (!cat::enable_pack(fs::u8path(settings_path()), m.key, true, &error)) { set_status(m.id, error); return; }
  const bool saved_layers = m.kind == "asset_mod" || m.kind == "tmce" || m.kind == "te";
  std::vector<std::string> extra;
  if (!saved_layers) {
    extra = {"--mod-iso", m.path};
    for (const auto& entry : installed())
      if (entry.second.kind == "te" && entry.second.enabled && cat::playable(entry.second))
        extra.insert(extra.end(), {"--mod-gci", entry.second.path});
  }
  extra.insert(extra.end(), {"--card-dir", g_dir + "/User/GC/Mods/" + m.key});
  if (m.kind == "tmce") extra.insert(extra.end(), {"--open-mode", "tmce"});   // its own menu, not the main menu (ZETETIK 12-18)
  play(extra);
}

}  // namespace

// A party room's mod disc (Windows launcher.cpp room_disc): Akaneia for variant 1, ACE for 2, else none.
std::string room_disc(int variant) {
  if (variant != 1 && variant != 2) return {};
  const std::string id = variant == 1 ? "akaneia" : "ace";
  for (const auto& item : installed()) {
    const auto& mod = item.second;
    std::error_code ec;
    if ((item.first.find(id) != std::string::npos || mod.id.find(id) != std::string::npos) &&
        cat::playable(mod) && fs::exists(fs::u8path(mod.path), ec)) return mod.path;
  }
  return {};
}

#ifdef __APPLE__
// The Mac host changes directory to User/Slippi and vanilla-only suspends
// disc overlays. Give it an absolute cosmetic source, leaving gameplay alone.
// Diet editions already load via exact_look_of and the profile's Looks folder.
void append_mac_look(std::vector<std::string>& args) {
  for (const auto& arg : args)
    if (arg == "--look-iso" || arg.rfind("--mod-", 0) == 0 || arg == "--scan-mods") return;
  const auto profile = readProfile();
  for (int i = 0; i < 2; ++i) {
    if (!activeLook(i, profile) || !lookReady(i)) continue;
    args.insert(args.end(), {"--look-iso", fs::absolute(lookPath(i)).string()});
    return;
  }
}
#endif

void mods_init() {
  std::thread([] { rescan_now(); }).detach();
  std::thread(refresh_catalog).detach();
}
void mods_tick() {
  std::string disc;
  { std::lock_guard<std::mutex> lock(g_mutex); disc.swap(g_pending_disc); }
  if (!disc.empty()) set_game_disc(disc);
}
std::string mods_summary() {
  std::string packs;
  int on = 0;
  for (const auto& entry : installed()) {
    const auto& m = entry.second;
    if (m.enabled && runs_here(m)) { packs += (on ? ", " : " ") + m.name; ++on; }
  }
#ifdef __APPLE__
  auto profile=readProfile();
  for(int i=2;i<5;i++) if(lookReady(i) && activeLook(i,profile)) {
    packs+=(on?", ":" ")+std::string(looks[i].name);
    ++on;
  }
#endif
  if (!on) return "Mods: none active";
  return (on == 1 ? std::string("Mod (1) active:") : "Mods (" + std::to_string(on) + ") active:") + packs;
}
}  // namespace core::internal

// ---------------------------------------------------------------------------- the public face
namespace core::mods {
namespace in = core::internal;
using in::Row;

std::string mods_dir() { return in::mods_path(); }
std::string summary() { return in::mods_summary(); }
bool busy() {
  std::lock_guard<std::mutex> lock(in::g_mutex);
  return !in::g_jobs.empty() || in::g_scans > 0;
}

std::vector<Card> cards() {
  const auto all = in::rows();
  std::map<std::string, std::string> status;
  std::map<std::string, int> percent;
  {
    std::lock_guard<std::mutex> lock(in::g_mutex);
    status = in::g_status;
    percent = in::g_percent;
  }
  const bool playing = in::playing();
  const bool scanning = in::g_scans > 0;
  std::vector<Card> out;
#ifdef __APPLE__
  auto profile=in::readProfile();
  for(int i=0;i<5;i++) {
    const auto& l=in::looks[i];
    Card c;
    c.id=l.id; c.name=l.name;
    const bool ready=in::lookReady(i), busy=in::is_busy(c.id), idle=!playing && !in::lookBusy;
    c.check=ready; c.on=ready && in::activeLook(i,profile);
    c.credits=i<2?"Animelee team":"Diet Melee team";
    c.state=ready?(c.on?"Active":"Installed"):in::size_text(in::archives[std::min(i,2)].bytes)+" download";
    c.state+="  |  "+in::size_text(l.bytes)+" on disk";
    c.state_tone=c.on?Tone::Ok:Tone::Text;
    c.line=status.count(c.id)?status[c.id]:playing?"Quit the game to change looks.":i<2?"Cel-shaded character models":"Low-detail artwork";
    if(percent.count(c.id)) c.percent=percent[c.id];
    c.primary={busy?"Cancel":!ready?"Get":c.on?"Turn off":"Use",true,idle||busy,true};
    c.second={"Import",!ready,idle,false};
    c.remove={"Remove",ready,idle,false};
    out.push_back(std::move(c));
  }
#endif
  for (const Row& row : all) {
    const auto& m = row.catalog;
    const auto& f = row.installed;
#ifdef __APPLE__
    if((m.id=="animelee" || m.id=="animelee-dbz") && (!row.found || f.path==in::lookPath(m.id=="animelee"?0:1).string())) continue;
#endif
    Card c;
    c.id = m.id;
    c.name = m.name;
    c.credits = m.credits.empty() && row.found ? std::string("Custom mod") : m.credits;
    if (!m.version.empty()) c.latest = "Latest " + m.version;
    const bool busy = in::is_busy(m.id);
    if (percent.count(m.id)) c.percent = percent[m.id];
    const bool builtin = m.kind == "builtin", plugin = m.kind == "plugin";
    const bool playable = row.found && in::runs_here(f);
    const bool up_to_date = row.found && !m.version.empty() && in::same_version(m.version, f.version);
    const auto status_line = [&](std::string* line, Tone* tone) {
      if (!status.count(m.id)) return false;
      *line = status[m.id];
      *tone = Tone::Text;
      return true;
    };

    // The check, the state line.
    if (builtin) {
      const bool on = in::builtin_20xx_on();
      c.check = c.on = on;
      c.state = std::string("Built in, nothing to download | ") + (on ? "On" : "Off");
      c.state_tone = on ? Tone::Ok : Tone::Dim;
      c.line = "The same switch as Settings, Controls. Online every player must agree; never Ranked or Slippi.";
      status_line(&c.line, &c.line_tone);
      c.primary = {on ? "Turn off" : "Turn on", true, !playing, true};
      c.toggle = {on ? "On" : "Off", true, !playing, false};
      out.push_back(std::move(c));
      continue;
    }
    if (plugin) {
      c.state = "Not installed";
      c.line = "Game plugins run in the Windows game only for now.";
      c.line_tone = Tone::Warn;
      status_line(&c.line, &c.line_tone);
      c.primary = {"Not supported yet", true, false, true};
      c.second = {"Project page", true, !m.page.empty(), false};
      out.push_back(std::move(c));
      continue;
    }
    c.check = row.found;
    c.on = row.found && f.enabled;
    if (row.found) {
      c.state = "\xE2\x9C\x93 " + (f.version.empty() ? std::string("Installed") : "Installed " + f.version);
      c.state += std::string(" | ") + (f.needs_engine == "source" ? "Source Port" : f.needs_engine == "recomp" ? "Static Recomp" : "Both engines");
      if (playable) c.state += std::string(" | ") + (f.enabled ? "On" : "Off");
      if (f.status == "untested") c.state += " | Untested";
      c.state_tone = f.status == "supported" ? Tone::Ok : Tone::Warn;
    } else {
      c.state = m.one_click ? "Not installed" : "Not installed. Download it from its page, then press Add file.";
    }
    // The last line: what is happening now, else what runs this mod.
    if (status.count(m.id) && (busy || status[m.id].rfind("Installed", 0) != 0)) { c.line = status[m.id]; c.line_tone = Tone::Text; }
    else if (row.found && !playable && scanning) { c.line = "Checking this disc..."; }
    else if (row.found && !playable) {
      c.line = m.note.empty() || m.note.find("Static Recomp") == std::string::npos ? std::string("This version is not supported yet.")
                                                                                   : "This version is not supported yet. It needs the Static Recomp, which the Linux launcher does not have.";
      c.line_tone = Tone::Warn;
    } else if (row.found && f.kind != "te" && f.kind != "tmce") {
      std::string sets;
      const int skins = in::disc_skins(f.path, &sets);
      if (skins > 0) {
        const std::string named = in::sets_text(sets);
        c.line = "Skins: " + std::to_string(skins) + " in your skin list" + (named.empty() ? "" : " (" + named + ")") +
                 ". Pick them in Settings, Mods.";
      } else {
        c.line = "Unranked and Party: the standard game with this mod's looks. Direct: the same mod on both sides.";
        c.line_tone = Tone::Warn;
      }
    } else if (!row.found && !in::offered_here(m)) {
      c.line = "Not supported yet: it plays on the Static Recomp, which the Linux launcher does not have.";
      c.line_tone = Tone::Warn;
    } else if (!m.note.empty()) {
      c.line = in::linux_note(m);
      c.line_tone = m.note.find("nsupported") != std::string::npos || m.note.find("ntested") != std::string::npos ||
                            m.note.find("not supported") != std::string::npos
                        ? Tone::Warn
                        : Tone::Dim;
    }
    // The buttons (Windows' ButtonPlan).
    const std::string skin_path = f.path;
    const bool has_skins = row.found && in::disc_skins(skin_path, nullptr) > 0;
    if (busy) c.primary = {"Cancel", true, true, false};
    else if (row.found) c.primary = {playable ? "Play" : scanning ? "Checking..." : "Not supported yet", true, playable && !playing, true};
    else if (!in::offered_here(m)) c.primary = {"Not supported yet", true, false, true};
    else if (m.one_click) c.primary = {"Get", true, !m.url.empty() || !m.repo.empty(), true};
    else c.primary = {"Open download page", true, !m.page.empty(), false};
    const bool add_file = !row.found && !m.one_click;
    c.second.shown = true;
    c.second.label = add_file ? "Add file..." : up_to_date ? "Up to date" : "Update";
    c.second.accent = add_file;
    c.second.enabled = add_file ? !busy && !playing && in::offered_here(m)
                                : row.found && !busy && m.one_click && !m.version.empty() && !up_to_date && !playing;
    c.remove = {"Remove", true, row.found && !busy && !playing, false};
    c.toggle = {f.enabled && row.found ? "On" : "Off", true, playable && !busy && !playing, false};
    c.fifth = {"Choose skins", has_skins, has_skins && !playing, false};
    out.push_back(std::move(c));
  }
  // The Stage Builder card, kept from the Linux page (an external tool: links only).
  {
    Card c;
    c.id = "melee-stage-builder";
    c.name = launcher::stage_builder::kName;
    c.credits = launcher::stage_builder::kCredit;
    c.external = true;
    c.state = launcher::stage_builder::kSummary;
    c.line = launcher::stage_builder::kNote;
    c.primary = {"Get", true, true, true};
    c.second = {"Project page", true, true, false};
    std::lock_guard<std::mutex> lock(in::g_mutex);
    if (in::g_status.count(c.id)) { c.line = in::g_status[c.id]; c.line_tone = Tone::Text; }
    out.push_back(std::move(c));
  }
  return out;
}

#ifdef __APPLE__
void import_look(const std::string& id,const std::string& path) {
  for(int i=0;i<5;i++) if(id==in::looks[i].id) in::lookAction(i,Slot::Second,path);
}
#endif
void press(const std::string& id, Slot slot) {
#ifdef __APPLE__
  for(int i=0;i<5;i++) if(id==in::looks[i].id) {in::lookAction(i,slot);return;}
#endif
  if (id == "melee-stage-builder") {
    core::open_path(slot == Slot::Primary ? launcher::stage_builder::kLatestRelease : launcher::stage_builder::kProject);
    return;
  }
  const auto all = in::rows();
  const auto it = std::find_if(all.begin(), all.end(), [&](const Row& r) { return r.catalog.id == id; });
  if (it == all.end()) return;
  const Row row = *it;
  const bool playing = in::playing();
  std::string error;
  if (row.catalog.kind == "builtin") {
    if ((slot == Slot::Primary || slot == Slot::Toggle) && !playing && !in::set_setting_line("melee103", in::builtin_20xx_on() ? 0 : 1, &error))
      in::set_status(id, error);
    core::wake();
    return;
  }
  if (row.catalog.kind == "plugin") {
    if (slot == Slot::Second && !row.catalog.page.empty()) core::open_path(row.catalog.page);
    return;
  }
  if (slot == Slot::Fifth) { if (!playing) in::open_settings("mods"); return; }
  if (slot == Slot::Primary && in::is_busy(id)) {
    {
      std::lock_guard<std::mutex> lock(in::g_mutex);
      if (in::g_jobs.count(id)) in::g_jobs[id]->store(true);
    }
    in::set_status(id, "Cancelling...");
    return;
  }
  if (slot == Slot::Primary && row.found) {
    if (!playing && in::runs_here(row.installed)) in::play_installed(row.installed);
    return;
  }
  if (slot == Slot::Second && !row.found && !row.catalog.one_click) return;   // Add file...: the page opens the file dialog
  if (slot == Slot::Primary || slot == Slot::Second) {
    if (slot == Slot::Second && row.found && in::same_version(row.catalog.version, row.installed.version)) return;
    if (!in::offered_here(row.catalog)) return;
    if (row.catalog.one_click) {
      in::set_status(id, "Starting...");
      std::thread(in::download_and_install, row.catalog, in::g_iso).detach();
    } else if (!row.catalog.page.empty()) core::open_path(row.catalog.page);
    return;
  }
  if (slot == Slot::Remove && row.found && !playing) {
    std::thread([row] {
      std::lock_guard<std::mutex> lock(in::g_install_mutex);
      std::string error;
      if (in::cat::remove_pack(std::filesystem::u8path(in::g_dir), std::filesystem::u8path(row.installed.path), &error)) {
        in::scan_installed();
        in::set_status(row.catalog.id, "Removed. Saves and original linked files were kept.");
      } else in::set_status(row.catalog.id, error);
    }).detach();
    return;
  }
  if (slot == Slot::Toggle && row.found && !playing) {
    if (in::cat::enable_pack(std::filesystem::u8path(in::settings_path()), row.installed.key, !row.installed.enabled, &error))
      std::thread(in::rescan_now).detach();
    else in::set_status(id, error);
  }
}

void install_file(const std::string& path) {
  std::thread([path, iso = in::g_iso] { in::install_file(std::filesystem::u8path(path), std::string(), iso); }).detach();
}
void link_file(const std::string& path) {
  std::thread([path] {
    std::lock_guard<std::mutex> lock(in::g_install_mutex);
    std::string error;
    if (!in::cat::link_pack(std::filesystem::u8path(in::g_dir), std::filesystem::u8path(path), &error)) {
      in::set_status("drop", error);
      return;
    }
    in::scan_installed();
    in::set_status("drop", "Linked. Your disc stays where it is.");
  }).detach();
}
void rescan() {
  std::thread(in::rescan_now).detach();
  std::thread(in::refresh_catalog).detach();
}
std::string footer(Tone* tone) {
  {
    std::lock_guard<std::mutex> lock(in::g_mutex);
    if (in::g_status.count("drop")) { *tone = Tone::Text; return in::g_status["drop"]; }
  }
#ifdef __APPLE__
  *tone=Tone::Faint;
  return "Get installs and activates one look at a time. Import accepts the original patch archive. Your Melee ISO stays unchanged.";
#else
  if (!in::tools_present()) {
    *tone = Tone::Warn;
    return "The mod tools are missing (tools/xdelta3 and tools/7za, or xdelta3 and 7zip from your system's packages). "
           "Get needs them.";
  }
  *tone = Tone::Faint;
  return "Drop a .zip, .7z, .xdelta, .iso or .gci anywhere on the launcher. Saves stay when you remove a pack.";
#endif
}
}  // namespace core::mods
