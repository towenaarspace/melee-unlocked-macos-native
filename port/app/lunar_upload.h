// Lunar Melee (lunarmelee.com) replay uploads, shared by the Windows launcher and the Linux launcher's core.
//
// The launcher finds the replays this game recorded, keeps a record of which ones Lunar already has
// (User/lunar-uploads.json, by the SHA-256 of the .slp bytes, so a renamed, moved or compressed replay is still
// known) and sends the rest to Lunar's upload API (https://lunarmelee.com/developers#guide-uploads):
//
//   POST https://lunarmelee.com/api/uploads/known   {"files":[{"h":"<sha256>"},...]} -> {"known":[0,...]}
//   POST https://lunarmelee.com/api/uploads
//   body: the raw .slp, or a .zip of them (stored, not compressed); never multipart
//   headers: Authorization: Bearer lunar_up_... (the player's own upload key, made on their lunarmelee.com
//            Account page), X-Filename, Content-Type: application/octet-stream
//   202: { batch, files: <how many were taken>, skipped: ["<name> (<reason>)", ...], skippedCount, status }
//   422: none taken, with the same skipped list. 401 key_required / bad_key: the key is missing or not valid.
//
// Limits (Lunar's, 2026-12): one upload at a time and 120 an hour per account, 600 uploads and 10,000 replays a
// day, 50 MB a request. This asks first which replays Lunar already has, then sends zips of up to 40 MB (Lunar's
// advice), one every 30 s. 429: wait Retry-After. 401: nothing more is sent until the player gives a new key.
// .slpz files are unpacked first (Lunar does not take them).
//
// Header-only. Plain C++17 and nlohmann::json; the HTTPS request is given in by the caller (lunar_upload_http.h
// sends it with WinHTTP), and so is the replay reader (slpz::read_replay), so the tests need neither.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <iterator>
#include <set>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>
#include <nlohmann/json.hpp>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincrypt.h>
#ifdef _MSC_VER
#pragma comment(lib, "crypt32.lib")
#endif
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace lunar {

constexpr const char* kHost = "lunarmelee.com";
constexpr const char* kUploadPath = "/api/uploads";
constexpr const char* kKnownPath = "/api/uploads/known";
constexpr const char* kKeyPage = "https://lunarmelee.com/account";   // where a player makes an upload key
constexpr size_t kMaxReplayBytes = 50000000;       // Lunar's request limit (50 MB): a bigger .slp cannot go
constexpr size_t kZipMaxFiles = 100;               // replays in one zip
constexpr size_t kZipMaxBytes = 40u << 20;         // Lunar: "zips of about 40 MB"
constexpr size_t kKnownMax = 1000;                 // hashes in one known check
constexpr int64_t kRequestGapMs = 30000;           // 120 uploads an hour per account
constexpr int64_t kKnownGapMs = 2000;              // after a check that left nothing to send (2,000 an hour)
constexpr int64_t kClosedRetryMs = 15 * 60 * 1000; // uploads_closed: try again in 15 minutes
constexpr int64_t kIncompleteGraceMs = 2 * 60 * 1000;   // a recording with no length yet, younger than this, waits
constexpr int64_t kPausedRetryMs = 6 * 3600 * 1000;   // a lasting refusal (403, 404, ...): ask again in 6 hours
constexpr int64_t kSaveGapMs = 5000;               // the record is written at most this often (and when stopping)

// ---------------------------------------------------------------------------- SHA-256
inline std::string sha256_hex(const uint8_t* data, size_t size) {
  static const uint32_t k[64] = {
      0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
      0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
      0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
      0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
      0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
      0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
      0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
  uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  auto rotr = [](uint32_t x, int n) { return (x >> n) | (x << (32 - n)); };
  auto block = [&](const uint8_t* p) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; ++i) {
      const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
      const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; ++i) {
      const uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
      const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
      hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
  };
  size_t i = 0;
  for (; i + 64 <= size; i += 64) block(data + i);
  uint8_t tail[128] = {};
  const size_t rest = size - i;
  if (rest) std::memcpy(tail, data + i, rest);
  tail[rest] = 0x80;
  const size_t len = rest < 56 ? 64 : 128;
  const uint64_t bits = (uint64_t)size * 8;
  for (int b = 0; b < 8; ++b) tail[len - 1 - b] = (uint8_t)(bits >> (8 * b));
  block(tail);
  if (len == 128) block(tail + 64);
  static const char* hex = "0123456789abcdef";
  std::string out;
  for (uint32_t v : h)
    for (int s = 28; s >= 0; s -= 4) out += hex[(v >> s) & 15];
  return out;
}
inline std::string sha256_hex(const std::vector<uint8_t>& v) { return sha256_hex(v.data(), v.size()); }

// ---------------------------------------------------------------------------- zip (stored)
inline uint32_t crc32(const uint8_t* p, size_t n) {
  static uint32_t table[256];
  static bool ready = [] {
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t c = i;
      for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      table[i] = c;
    }
    return true;
  }();
  (void)ready;
  uint32_t c = 0xFFFFFFFFu;
  for (size_t i = 0; i < n; ++i) c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
  return c ^ 0xFFFFFFFFu;
}
struct ZipEntry {
  std::string name;                 // ASCII, '/' separated
  const std::vector<uint8_t>* data = nullptr;
};
// One stored (method 0) zip of the entries, no compression: a .slp barely shrinks with deflate's window anyway,
// and a stored zip's size is the sum of its files, so it stays under Lunar's request limit by the same count.
inline std::vector<uint8_t> store_zip(const std::vector<ZipEntry>& entries) {
  std::vector<uint8_t> out, central;
  auto u16 = [](std::vector<uint8_t>& v, uint32_t x) { v.push_back((uint8_t)x); v.push_back((uint8_t)(x >> 8)); };
  auto u32 = [&](std::vector<uint8_t>& v, uint32_t x) { u16(v, x & 0xFFFF); u16(v, x >> 16); };
  for (const ZipEntry& e : entries) {
    const uint32_t offset = (uint32_t)out.size(), size = (uint32_t)e.data->size(), crc = crc32(e.data->data(), e.data->size());
    u32(out, 0x04034b50); u16(out, 20); u16(out, 0); u16(out, 0); u16(out, 0); u16(out, 0x21);
    u32(out, crc); u32(out, size); u32(out, size); u16(out, (uint32_t)e.name.size()); u16(out, 0);
    out.insert(out.end(), e.name.begin(), e.name.end());
    out.insert(out.end(), e.data->begin(), e.data->end());
    u32(central, 0x02014b50); u16(central, 20); u16(central, 20); u16(central, 0); u16(central, 0); u16(central, 0); u16(central, 0x21);
    u32(central, crc); u32(central, size); u32(central, size); u16(central, (uint32_t)e.name.size());
    u16(central, 0); u16(central, 0); u16(central, 0); u16(central, 0); u32(central, 0); u32(central, offset);
    central.insert(central.end(), e.name.begin(), e.name.end());
  }
  const uint32_t central_at = (uint32_t)out.size();
  out.insert(out.end(), central.begin(), central.end());
  u32(out, 0x06054b50); u16(out, 0); u16(out, 0); u16(out, (uint32_t)entries.size()); u16(out, (uint32_t)entries.size());
  u32(out, (uint32_t)central.size()); u32(out, central_at); u16(out, 0);
  return out;
}

// A path as UTF-8, the same in C++17 and C++20 (where u8string() is std::u8string).
inline std::string utf8(const std::filesystem::path& p) {
  const auto s = p.u8string();
  return std::string(s.begin(), s.end());
}
// One spelling per file, whichever way a caller wrote it (C:/a/b.slp and C:\a\b.slp on Windows): the key for every
// record of a replay's path.
inline std::string path_key(const std::string& path) {
  auto p = std::filesystem::u8path(path);
  p.make_preferred();
  return utf8(p.lexically_normal());
}

// ---------------------------------------------------------------------------- replay checks
// A .slp's first 15 bytes are {U\x03raw[$U#l and the raw length; a recording still being written has length 0.
inline bool slp_header(const uint8_t* p, size_t n) {
  static const uint8_t magic[11] = {'{', 'U', 3, 'r', 'a', 'w', '[', '$', 'U', '#', 'l'};
  return n >= 15 && std::memcmp(p, magic, 11) == 0;
}
inline bool slp_finished(const std::vector<uint8_t>& slp) {
  return slp_header(slp.data(), slp.size()) && (slp[11] | slp[12] | slp[13] | slp[14]) != 0;
}
// A file name for X-Filename or a zip entry: printable ASCII without path separators, ending in .slp.
inline std::string safe_name(const std::string& file_name) {
  std::string stem = file_name;
  for (const char* ext : {".slpz", ".slp"}) {
    const size_t n = std::strlen(ext);
    if (stem.size() >= n && stem.compare(stem.size() - n, n, ext) == 0) { stem.resize(stem.size() - n); break; }
  }
  std::string out;
  for (unsigned char c : stem) out += (std::isalnum(c) || c == '-' || c == '_' || c == '.') ? (char)c : '_';
  if (out.empty()) out = "replay";
  if (out.size() > 80) out.resize(80);
  return out + ".slp";
}

// ---------------------------------------------------------------------------- Lunar's answer
struct Answer {
  int http = 0;                 // 0: no answer (network)
  std::string code, error;      // the error JSON's code and text
  std::string batch;            // the upload's batch id
  std::string status;           // the batch's state, e.g. "waiting for review"
  int taken = 0;                // replays Lunar took
  std::vector<std::string> skipped;   // "<file name> (<reason>)", at most 500 listed
  int skipped_count = 0;
  int retry_after = 0;          // seconds, from Retry-After
};
inline Answer parse_answer(int http, const std::string& body, const std::string& retry_after) {
  Answer a;
  a.http = http;
  a.retry_after = std::max(0, std::atoi(retry_after.c_str()));
  const auto j = nlohmann::json::parse(body, nullptr, false);
  if (!j.is_object()) return a;
  auto str = [&](const char* key) {
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
  };
  auto num = [&](const char* key) {
    const auto it = j.find(key);
    return it != j.end() && it->is_number_integer() ? (int)it->get<int64_t>() : 0;
  };
  a.code = str("code");
  a.error = str("error");
  a.batch = str("batch");
  a.status = str("status");
  a.taken = num("files");
  a.skipped_count = num("skippedCount");
  if (const auto it = j.find("skipped"); it != j.end() && it->is_array())
    for (const auto& x : *it)
      if (x.is_string()) a.skipped.push_back(x.get<std::string>());
  if (!a.skipped_count) a.skipped_count = (int)a.skipped.size();
  return a;
}
// Lunar's reason for skipping the file sent as `name`, from its skipped list ("Game_1.slp (Gecko check: ...)",
// maybe under a folder of the zip). Found: true, and *reason is the text in the brackets.
inline bool skipped_reason(const std::vector<std::string>& skipped, const std::string& name, std::string* reason) {
  for (const std::string& line : skipped) {
    for (size_t at = line.find(name); at != std::string::npos; at = line.find(name, at + 1)) {
      if (at && line[at - 1] != '/' && line[at - 1] != '\\') continue;
      const size_t after = at + name.size();
      if (after != line.size() && line[after] != ' ') continue;
      const size_t open = line.find('(', after), close = line.rfind(')');
      *reason = open != std::string::npos && close != std::string::npos && close > open ? line.substr(open + 1, close - open - 1)
                                                                                       : std::string("refused");
      return true;
    }
  }
  return false;
}
// The known check's answer: the positions (from 0) of the hashes Lunar already has.
inline std::vector<size_t> parse_known(const std::string& body) {
  std::vector<size_t> out;
  const auto j = nlohmann::json::parse(body, nullptr, false);
  if (!j.is_object()) return out;
  const auto it = j.find("known");
  if (it == j.end() || !it->is_array()) return out;
  for (const auto& x : *it)
    if (x.is_number_unsigned() || (x.is_number_integer() && x.get<int64_t>() >= 0)) out.push_back((size_t)x.get<int64_t>());
  return out;
}

// ---------------------------------------------------------------------------- the upload key
// The player's own key (lunar_up_...), made on their lunarmelee.com Account page and pasted into the launcher. Lunar
// asks apps not to ship one of their own. Kept in User/lunar-upload-key.txt, never logged: on Linux the file is made
// owner-only before the key is written; on Windows the key is sealed with DPAPI for this Windows user, so another
// account that can read the game folder cannot use it. A plain-text key file (an earlier build) is still read.
inline std::string clean_key(const std::string& text) {
  std::string k;
  for (unsigned char c : text)
    if (c > ' ' && c < 127) k += (char)c;
  if (k.rfind("Bearer", 0) == 0 && k.size() > 6 && k.compare(6, 9, "lunar_up_") == 0) k.erase(0, 6);
  return k.size() <= 256 ? k : std::string();
}
inline bool key_looks_right(const std::string& key) { return key.size() > 9 && key.rfind("lunar_up_", 0) == 0; }
#ifdef _WIN32
constexpr const char kSealedKeyMagic[] = "LUNARKEY-DPAPI1\n";
inline std::string seal_key(const std::string& key) {
  DATA_BLOB in{(DWORD)key.size(), (BYTE*)key.data()}, out{};
  if (!CryptProtectData(&in, L"Lunar Melee upload key", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
  std::string sealed = kSealedKeyMagic;
  sealed.append((const char*)out.pbData, out.cbData);
  LocalFree(out.pbData);
  return sealed;
}
inline std::string unseal_key(const std::string& text) {
  const size_t magic = sizeof kSealedKeyMagic - 1;
  if (text.compare(0, magic, kSealedKeyMagic) != 0) return text;   // a plain-text key from an earlier build
  DATA_BLOB in{(DWORD)(text.size() - magic), (BYTE*)text.data() + magic}, out{};
  if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
  std::string key((const char*)out.pbData, out.cbData);
  SecureZeroMemory(out.pbData, out.cbData);
  LocalFree(out.pbData);
  return key;
}
#endif
inline std::string load_key(const std::string& utf8_path) {
  std::ifstream f(std::filesystem::u8path(utf8_path), std::ios::binary);
  std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
#ifdef _WIN32
  text = unseal_key(text);
#endif
  return clean_key(text);
}
// An empty key removes the file. The key is written to a new file beside it (owner-only from the start on Linux, sealed
// on Windows), which then replaces the old one.
inline bool save_key(const std::string& utf8_path, const std::string& key) {
  const std::filesystem::path p = std::filesystem::u8path(utf8_path);
  std::error_code ec;
  if (key.empty()) { std::filesystem::remove(p, ec); return !ec; }
  std::filesystem::create_directories(p.parent_path(), ec);
  const std::filesystem::path tmp = p.string() + ".tmp";
  std::filesystem::remove(tmp, ec);
#ifdef _WIN32
  const std::string data = seal_key(key);
  if (data.empty()) return false;
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(data.data(), (std::streamsize)data.size());
    if (!out) { out.close(); std::filesystem::remove(tmp, ec); return false; }
  }
#else
  const std::string data = key + "\n";
  const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
  if (fd < 0) return false;
  bool ok = ::fchmod(fd, 0600) == 0;   // whatever the umask
  for (size_t done = 0; ok && done < data.size();) {
    const ssize_t n = ::write(fd, data.data() + done, data.size() - done);
    if (n <= 0) ok = false;
    else done += (size_t)n;
  }
  if (::close(fd) != 0) ok = false;
  if (!ok) { std::filesystem::remove(tmp, ec); return false; }
#endif
  std::filesystem::rename(tmp, p, ec);
  if (ec) { std::filesystem::remove(p, ec); std::filesystem::rename(tmp, p, ec); }
  if (ec) { std::error_code ec2; std::filesystem::remove(tmp, ec2); return false; }
  return true;
}

// ---------------------------------------------------------------------------- the request, given in by the caller
struct Request {
  std::string path = kUploadPath;       // kUploadPath or kKnownPath, on kHost
  std::string content_type = "application/octet-stream";
  std::string filename;                 // X-Filename (uploads)
  const std::vector<uint8_t>* body = nullptr;
  std::string key, user_agent;          // Authorization: Bearer <key>
};
struct Reply {
  int status = 0;                       // 0: no answer
  std::string body, retry_after;
};
using Transport = std::function<Reply(const Request&)>;
using Reader = std::function<bool(const std::string& utf8_path, std::vector<uint8_t>& slp)>;

// ---------------------------------------------------------------------------- states
enum class State {
  None,        // not seen yet
  Queued,      // waiting to be sent
  Uploading,   // in the request being sent now
  Sent,        // Lunar accepted it (queued for Lunar's review)
  InLunar,     // Lunar already had these exact bytes
  Rejected,    // Lunar refused this file (reason kept); not sent again
  Failed,      // could not be read here; tried again next scan
};
inline const char* state_name(State s) {
  switch (s) {
    case State::Queued: return "queued";
    case State::Uploading: return "uploading";
    case State::Sent: return "sent";
    case State::InLunar: return "in_lunar";
    case State::Rejected: return "rejected";
    case State::Failed: return "failed";
    default: return "none";
  }
}
inline State state_from(const std::string& s) {
  for (State v : {State::Sent, State::InLunar, State::Rejected})
    if (s == state_name(v)) return v;
  return State::None;
}
// Settled: the scan does not queue it again.
inline bool settled(State s) { return s == State::Sent || s == State::InLunar || s == State::Rejected; }

enum class Priority { Manual = 0, NewMatch = 1, Backfill = 2 };


// ---------------------------------------------------------------------------- the uploader
class Uploader {
 public:
  struct Config {
    std::string ledger_path;     // <dir>/User/lunar-uploads.json
    std::string user_agent;      // MeleeUnlocked/<version> (+https://github.com/Hero88go/melee-unlocked)
    Transport transport;
    Reader reader;
    std::function<void()> wake;  // something a front end shows changed (any thread)
    std::function<int64_t()> now_ms;   // tests; default: steady clock
    // Replays already there when uploading is turned on: queued too (tests), or left for the player to send one by
    // one (the launchers: only matches played from then on go up by themselves, owner 12-20).
    bool backfill = true;
  };
  struct Status {
    bool enabled = false;
    size_t queued = 0, sending = 0, sent_session = 0, in_lunar_session = 0, rejected_session = 0;
    bool closed = false;         // Lunar answered uploads_closed; waiting
    bool needs_key = false;      // no upload key yet: nothing is sent
    bool key_bad = false;        // Lunar refused the key (401): nothing is sent until a new one
    bool paused = false;         // Lunar refused the uploads in a way a retry soon will not fix (403, 404, ...): last_error
    int64_t retry_in_ms = 0;     // when the next try is, while waiting
    std::string last_error;
    std::string text;            // one line for the status bar
  };

  explicit Uploader(Config c) : cfg_(std::move(c)) {
    if (!cfg_.now_ms)
      cfg_.now_ms = [] { return (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    load_ledger();
  }
  ~Uploader() { stop(); save_ledger(true); }
  Uploader(const Uploader&) = delete;
  Uploader& operator=(const Uploader&) = delete;

  // ------------------------------------------------------------ the launcher's calls (any thread)
  void start() {
    std::lock_guard<std::mutex> lock(m_);
    if (worker_.joinable()) return;
    stop_ = false;
    worker_ = std::thread([this] { run(); });
  }
  void stop() {
    { std::lock_guard<std::mutex> lock(m_); stop_ = true; }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
    save_ledger(true);
  }
  // The launcher is closing: the worker ends at its next turn, without waiting for a request that is on its way
  // (a zip of 100 replays can take minutes). The caller then leaves this object alive until the process exits.
  void request_stop() {
    { std::lock_guard<std::mutex> lock(m_); stop_ = true; }
    cv_.notify_all();
    save_ledger(true);   // what is settled so far; a request still on its way writes its own result when it ends
  }
  // Auto-upload on: the scans queue new and earlier replays. Off: what the scans queued is dropped, uploads the
  // player asked for (Upload to Lunar Melee) stay.
  void set_enabled(bool on) {
    {
      std::lock_guard<std::mutex> lock(m_);
      if (enabled_ == on) return;
      enabled_ = on;
      if (!on) queue_erase_if_locked([](const Item& i) { return i.priority != Priority::Manual; });
      else if (paused_) { paused_ = false; last_error_.clear(); next_at_ = 0; }   // turned off and on again: try again
      scan_due_ = on;
    }
    cv_.notify_all();
    notify();
  }
  bool enabled() const { std::lock_guard<std::mutex> lock(m_); return enabled_; }
  // The player's upload key (clean_key'd). A new key is tried at once.
  void set_key(const std::string& key) {
    {
      std::lock_guard<std::mutex> lock(m_);
      if (key == key_ && !key_bad_) return;
      key_ = key;
      key_bad_ = false;
      if (last_error_kind_key_ || paused_) { last_error_.clear(); last_error_kind_key_ = false; }
      paused_ = false;
      next_at_ = 0;
    }
    cv_.notify_all();
    notify();
  }
  bool has_key() const { std::lock_guard<std::mutex> lock(m_); return !key_.empty() && !key_bad_; }
  // The folders this game's replays are saved in (never the Slippi Launcher's or the unsaved-replays scratch folder).
  void set_roots(std::vector<std::filesystem::path> roots) {
    std::lock_guard<std::mutex> lock(m_);
    roots_ = std::move(roots);
    scan_due_ = true;
  }
  // The game is running: look for finished matches every few seconds instead of every minute.
  void set_game_running(bool running) {
    {
      std::lock_guard<std::mutex> lock(m_);
      game_running_ = running;
      scan_due_ = true;   // also once more when it closes, for the last match
    }
    cv_.notify_all();
  }
  void request_scan() {
    { std::lock_guard<std::mutex> lock(m_); scan_due_ = true; }
    cv_.notify_all();
  }
  // Upload to Lunar Melee on one replay: goes first. False when it is already in Lunar (or queued, unless the uploads
  // are paused: then they are tried again now).
  bool upload_now(const std::string& given) {
    const std::string path = path_key(given);
    {
      std::lock_guard<std::mutex> lock(m_);
      const State s = state_locked(path);
      // Waiting because Lunar refused the uploads (paused): the player asking for one asks Lunar again now.
      if (s == State::Queued && paused_) {
        queue_erase_if_locked([&](const Item& i) { return i.path == path; });
        queue_push_front_locked(Item{path, Priority::Manual, 0});
        paused_ = false; last_error_.clear(); next_at_ = 0;
      } else if (s == State::Sent || s == State::InLunar || s == State::Queued || s == State::Uploading) {
        return false;
      } else {
        queue_erase_if_locked([&](const Item& i) { return i.path == path; });
        queue_push_front_locked(Item{path, Priority::Manual, 0});
        // The player asked: a wait for a busy server stays, but a closed or paused service is asked again now.
        if (closed_ || paused_) { closed_ = false; paused_ = false; last_error_.clear(); next_at_ = 0; }
      }
    }
    cv_.notify_all();
    notify();
    return true;
  }
  State state(const std::string& path) const { std::lock_guard<std::mutex> lock(m_); return state_locked(path_key(path)); }
  std::string reason(const std::string& path) const {
    std::lock_guard<std::mutex> lock(m_);
    const auto p = paths_.find(path_key(path));
    if (p == paths_.end()) return {};
    const auto r = replays_.find(p->second.sha);
    return r == replays_.end() ? std::string() : r->second.reason;
  }
  Status status() const {
    std::lock_guard<std::mutex> lock(m_);
    Status s;
    s.enabled = enabled_;
    s.queued = queue_.size();
    s.sending = sending_.size();
    s.sent_session = sent_session_; s.in_lunar_session = in_lunar_session_; s.rejected_session = rejected_session_;
    s.closed = closed_;
    s.needs_key = key_.empty();
    s.key_bad = key_bad_;
    s.paused = paused_;
    const int64_t now = cfg_.now_ms();
    s.retry_in_ms = next_at_ > now && (closed_ || !last_error_.empty()) ? next_at_ - now : 0;
    s.last_error = last_error_;
    s.text = status_text_locked(s);
    return s;
  }
  bool busy() const { std::lock_guard<std::mutex> lock(m_); return !queue_.empty() || !sending_.empty(); }

  // ------------------------------------------------------------ the worker's steps (public for the tests)
  // One scan of the roots: replays not in the record are queued (when auto-upload is on). `now_file` is the file
  // clock's now, for the young-file check.
  void scan() {
    std::vector<std::filesystem::path> roots;
    {
      std::lock_guard<std::mutex> lock(m_);
      scan_due_ = false;
      if (!enabled_) return;
      roots = roots_;
    }
    struct Found { std::string path; int64_t mtime; uint64_t size; };
    std::vector<Found> found;
    std::set<std::string> seen;
    for (const auto& root : roots) {
      std::error_code ec;
      if (!std::filesystem::is_directory(root, ec)) continue;
      for (std::filesystem::recursive_directory_iterator it(root, std::filesystem::directory_options::skip_permission_denied, ec), end;
           !ec && it != end; it.increment(ec)) {
        if (it.depth() > 3) { it.disable_recursion_pending(); continue; }
        std::error_code fe;
        if (!it->is_regular_file(fe)) continue;
        const auto ext = it->path().extension();
        if (ext != ".slp" && ext != ".slpz") continue;
        const std::string p = path_key(utf8(it->path()));
        if (!seen.insert(p).second) continue;
        const auto t = it->last_write_time(fe);
        const uint64_t size = it->file_size(fe);
        if (fe) continue;
        // Still being written (the game saves a finished match in one go, on a thread): next scan.
        if (std::filesystem::file_time_type::clock::now() - t < std::chrono::seconds(3)) continue;
        found.push_back({p, (int64_t)t.time_since_epoch().count(), size});
      }
    }
    // Oldest first: the earlier replays go up in the order they were played.
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.mtime < b.mtime; });
    bool added = false;
    {
      std::lock_guard<std::mutex> lock(m_);
      if (!enabled_) return;
      for (const Found& f : found) {
        const auto p = paths_.find(f.path);
        if (p != paths_.end() && p->second.size == f.size && p->second.mtime == f.mtime) {
          const auto r = replays_.find(p->second.sha);
          if (r != replays_.end() && settled(r->second.state)) continue;
        }
        if (in_queue_locked(f.path) || sending_.count(f.path)) continue;
        if (const auto bad = failed_paths_.find(f.path); bad != failed_paths_.end() && bad->second == f.mtime) continue;
        // Replays made since the launcher started are this session's matches: they go before the backlog.
        const bool fresh = first_scan_done_ && !known_at_start_.count(f.path);
        if (!fresh && !cfg_.backfill) continue;   // an earlier replay: only by the player's own pick
        queue_push_back_locked(Item{f.path, fresh ? Priority::NewMatch : Priority::Backfill, f.mtime});
        added = true;
      }
      if (!first_scan_done_) {
        for (const Found& f : found) known_at_start_.insert(f.path);
        first_scan_done_ = true;
      }
      std::stable_sort(queue_.begin(), queue_.end(), [](const Item& a, const Item& b) { return (int)a.priority < (int)b.priority; });
    }
    if (added) notify();
  }

  // One request: the next replay alone, or a zip of the next ones. False when there was nothing to send or it is
  // not time yet.
  bool step() {
    std::vector<Item> take;
    std::string key;
    {
      std::lock_guard<std::mutex> lock(m_);
      if (queue_.empty() || cfg_.now_ms() < next_at_ || !can_send_locked()) return false;
      // A replay the player asked for, or a new match, goes alone when it is the only one waiting at its level;
      // the backlog goes in zips.
      size_t cap = std::min(batch_cap_, kZipMaxFiles);
      while (!queue_.empty() && take.size() < cap) take.push_back(queue_pop_front_locked());
      for (const Item& i : take) sending_.insert(i.path);
      key = key_;
    }
    notify();

    // Read each one; the ones the record already settles (a copy under another name, or compressed since) are
    // marked without sending.
    struct Ready { Item item; std::string sha, name; std::vector<uint8_t> slp; int64_t mtime = 0; uint64_t size = 0; };
    std::vector<Ready> ready;
    std::vector<Item> later;     // did not fit this request: first in the queue again
    std::vector<Item> waiting;   // a recording still being written: behind the rest
    size_t bytes = 0;
    for (size_t idx = 0; idx < take.size(); ++idx) {
      Item& item = take[idx];
      Ready r;
      r.item = item;
      std::error_code ec;
      const std::filesystem::path fp = std::filesystem::u8path(item.path);
      r.size = std::filesystem::file_size(fp, ec);
      r.mtime = ec ? 0 : (int64_t)std::filesystem::last_write_time(fp, ec).time_since_epoch().count();
      if (ec || !cfg_.reader || !cfg_.reader(item.path, r.slp) || !slp_header(r.slp.data(), r.slp.size())) {
        std::lock_guard<std::mutex> lock(m_);
        sending_.erase(item.path);
        failed_paths_[item.path] = r.mtime;   // read again once the file changes
        continue;
      }
      if (!slp_finished(r.slp)) {
        const auto age = std::filesystem::file_time_type::clock::now() - std::filesystem::last_write_time(fp, ec);
        if (ec || age < std::chrono::milliseconds(kIncompleteGraceMs)) { waiting.push_back(item); continue; }
      }
      r.sha = sha256_hex(r.slp);
      {
        std::lock_guard<std::mutex> lock(m_);
        PathEntry& pe = paths_[item.path];
        if (pe.sha != r.sha || pe.size != r.size || pe.mtime != r.mtime) { pe = PathEntry{r.sha, r.size, r.mtime}; dirty_ = true; }
        failed_paths_.erase(item.path);
        const auto known = replays_.find(r.sha);
        if (known != replays_.end() && settled(known->second.state) && item.priority != Priority::Manual) {
          sending_.erase(item.path);
          dirty_ = true;
          continue;
        }
        if (known != replays_.end() && (known->second.state == State::Sent || known->second.state == State::InLunar)) {
          sending_.erase(item.path);
          dirty_ = true;
          continue;
        }
      }
      if (r.slp.size() > kMaxReplayBytes) {
        settle(item.path, r.sha, State::Rejected, "too_large", {});
        continue;
      }
      // The zip's byte limit: what does not fit waits for the next request.
      if (!ready.empty() && bytes + r.slp.size() > kZipMaxBytes) {
        later.push_back(item);
        for (size_t rest = idx + 1; rest < take.size(); ++rest) later.push_back(take[rest]);
        break;
      }
      // The same bytes twice in one request: Lunar would call the second a duplicate of the first.
      if (std::any_of(ready.begin(), ready.end(), [&](const Ready& o) { return o.sha == r.sha; })) {
        std::lock_guard<std::mutex> lock(m_);
        sending_.erase(item.path);
        later.push_back(item);
        continue;
      }
      bytes += r.slp.size();
      ready.push_back(std::move(r));
    }
    {
      std::lock_guard<std::mutex> lock(m_);
      for (auto it = later.rbegin(); it != later.rend(); ++it) { sending_.erase(it->path); queue_push_front_locked(*it); }
      for (const Item& i : waiting) { sending_.erase(i.path); queue_push_back_locked(i); }
      // Only recordings still being written were left: look again in a few seconds, not in a tight loop.
      if (ready.empty() && !waiting.empty()) next_at_ = cfg_.now_ms() + 3000;
    }
    if (ready.empty()) { save_ledger(false); notify(); return !take.empty(); }

    // First ask which of them Lunar already has: those are marked without sending them.
    {
      nlohmann::json files = nlohmann::json::array();
      for (const Ready& r : ready) files.push_back({{"h", r.sha}});
      const std::string text = nlohmann::json{{"files", files}}.dump();
      const std::vector<uint8_t> body(text.begin(), text.end());
      Request check;
      check.path = kKnownPath;
      check.content_type = "application/json";
      check.body = &body;
      check.key = key;
      check.user_agent = cfg_.user_agent;
      const Reply reply = cfg_.transport ? cfg_.transport(check) : Reply{};
      if (reply.status == 401) {
        const Answer a = parse_answer(reply.status, reply.body, reply.retry_after);
        {
          std::lock_guard<std::mutex> lock(m_);
          for (auto it = ready.rbegin(); it != ready.rend(); ++it) { sending_.erase(it->item.path); queue_push_front_locked(it->item); }
          key_refused_locked(a);
        }
        save_ledger(false);
        notify();
        return true;
      }
      if (reply.status == 200) {
        std::vector<bool> have(ready.size(), false);
        for (size_t i : parse_known(reply.body))
          if (i < have.size()) have[i] = true;
        bool none_left = false;
        {
          std::lock_guard<std::mutex> lock(m_);
          std::vector<Ready> rest;
          for (size_t i = 0; i < ready.size(); ++i) {
            if (!have[i]) { rest.push_back(std::move(ready[i])); continue; }
            sending_.erase(ready[i].item.path);
            settle_locked(ready[i].item.path, ready[i].sha, State::InLunar, {}, {});
          }
          ready = std::move(rest);
          if (ready.empty()) {
            next_at_ = std::max(next_at_, cfg_.now_ms() + kKnownGapMs);
            none_left = true;
          }
        }
        if (none_left) {
          save_ledger(false);
          notify();
          return true;
        }
      }
      // Any other answer: send them; Lunar sorts out what it already has.
    }

    // The request.
    std::vector<uint8_t> zip;
    Request req;
    req.key = key;
    req.user_agent = cfg_.user_agent;
    if (ready.size() == 1) {
      ready[0].name = safe_name(utf8(std::filesystem::u8path(ready[0].item.path).filename()));
      req.filename = ready[0].name;
      req.body = &ready[0].slp;
    } else {
      std::vector<ZipEntry> entries;
      for (Ready& r : ready) {
        r.name = r.sha.substr(0, 16) + "_" + safe_name(utf8(std::filesystem::u8path(r.item.path).filename()));
        entries.push_back(ZipEntry{r.name, &r.slp});
      }
      zip = store_zip(entries);
      req.filename = "melee-unlocked-replays.zip";
      req.body = &zip;
    }
    const Reply reply = cfg_.transport ? cfg_.transport(req) : Reply{};
    const Answer a = parse_answer(reply.status, reply.body, reply.retry_after);

    {
    std::lock_guard<std::mutex> lock(m_);
    const int64_t now = cfg_.now_ms();
    for (const Ready& r : ready) sending_.erase(r.item.path);
    auto requeue_all = [&] {
      for (auto it = ready.rbegin(); it != ready.rend(); ++it) queue_push_front_locked(it->item);
    };
    if (a.http == 202 || (a.http == 422 && !a.skipped.empty())) {
      // Taken, apart from the ones Lunar lists as skipped, with their reasons (422: none were taken).
      closed_ = false;
      paused_ = false;
      last_error_.clear();
      backoff_ms_ = 0;
      batch_cap_ = kZipMaxFiles;
      for (const Ready& r : ready) {
        std::string why;
        // Lunar skips a replay it already has as a duplicate: that one is in Lunar, not refused.
        if (skipped_reason(a.skipped, r.name, &why)) settle_locked(r.item.path, r.sha, is_duplicate(why) ? State::InLunar : State::Rejected, why, {});
        else if (a.http == 202) settle_locked(r.item.path, r.sha, State::Sent, {}, a.batch);
        else settle_locked(r.item.path, r.sha, State::Rejected, a.error.empty() ? "refused" : a.error, {});
      }
      next_at_ = now + kRequestGapMs;
    } else if (a.http == 401) {
      requeue_all();
      key_refused_locked(a);
    } else if ((a.http == 413 || (a.http == 400 && a.code == "invalid_replay") || a.http == 415 || a.http == 422) && ready.size() > 1) {
      // The whole zip was refused: halve the batches until the one that cannot go is found alone.
      batch_cap_ = std::max<size_t>(1, ready.size() / 2);
      requeue_all();
      next_at_ = now + kRequestGapMs;
    } else if (a.http == 413 || a.http == 415 || a.http == 422 || (a.http == 400 && a.code == "invalid_replay")) {
      settle_locked(ready[0].item.path, ready[0].sha, State::Rejected,
                    !a.error.empty() ? a.error : !a.code.empty() ? a.code : std::string("refused"), {});
      next_at_ = now + kRequestGapMs;
    } else if (a.http == 503 && a.code == "uploads_closed") {
      closed_ = true;
      last_error_ = a.error.empty() ? "Lunar Melee uploads are closed for now." : a.error;
      requeue_all();
      next_at_ = now + kClosedRetryMs;
    } else if (a.http >= 400 && a.http < 500 && a.http != 408 && a.http != 429) {
      // An answer a retry will not soon change (403 not allowed, 404, another 400, ...): not sent again for 6 hours,
      // or until the player uploads a replay by hand, changes the key or turns auto-upload off and on.
      paused_ = true;
      last_error_ = !a.error.empty() ? a.error : "Lunar Melee answered " + std::to_string(a.http) + (a.code.empty() ? std::string() : " (" + a.code + ")") + ".";
      requeue_all();
      next_at_ = now + kPausedRetryMs;
    } else {
      // 429, 502/503, 5xx, no answer: wait (Retry-After when given), longer each time.
      // Lunar's Retry-After is followed as given; without one, each wait is twice the last (30 s up to 10 min).
      if (a.retry_after <= 0) backoff_ms_ = backoff_ms_ ? std::min<int64_t>(backoff_ms_ * 2, 10 * 60 * 1000) : 30 * 1000;
      const int64_t wait = a.retry_after > 0 ? (int64_t)a.retry_after * 1000 : backoff_ms_;
      last_error_ = a.http == 0 ? "Lunar Melee could not be reached." : a.error.empty() ? "Lunar Melee answered " + std::to_string(a.http) + "." : a.error;
      requeue_all();
      next_at_ = now + std::max<int64_t>(wait, kRequestGapMs);
    }
    std::stable_sort(queue_.begin(), queue_.end(), [](const Item& x, const Item& y) { return (int)x.priority < (int)y.priority; });
    }
    save_ledger(false);
    notify();
    return true;
  }

  // Tests.
  std::vector<std::pair<std::string, Priority>> queue_snapshot() const {
    std::lock_guard<std::mutex> lock(m_);
    std::vector<std::pair<std::string, Priority>> out;
    for (const Item& i : queue_) out.emplace_back(i.path, i.priority);
    return out;
  }
  int64_t next_at() const { std::lock_guard<std::mutex> lock(m_); return next_at_; }
  // Writes the record now if anything changed (tests, and before the launcher closes).
  void flush() { save_ledger(true); }

 private:
  struct Item { std::string path; Priority priority; int64_t mtime; };
  struct ReplayEntry { State state = State::None; std::string reason, id; int64_t time = 0; };
  struct PathEntry { std::string sha; uint64_t size = 0; int64_t mtime = 0; };

  void notify() { if (cfg_.wake) cfg_.wake(); }
  bool can_send_locked() const { return !key_.empty() && !key_bad_; }
  static bool is_duplicate(const std::string& reason) {
    std::string r;
    for (unsigned char c : reason) r += (char)std::tolower(c);
    return r.find("duplicate") != std::string::npos;
  }
  // The queue and the set of the paths in it change together: the scans and the page ask "is it queued?" for every
  // replay, which must not walk a queue of thousands each time.
  void queue_push_front_locked(Item i) { queued_.insert(i.path); queue_.push_front(std::move(i)); }
  void queue_push_back_locked(Item i) { queued_.insert(i.path); queue_.push_back(std::move(i)); }
  Item queue_pop_front_locked() {
    Item i = std::move(queue_.front());
    queue_.pop_front();
    queued_.erase(i.path);
    return i;
  }
  template <class Pred>
  void queue_erase_if_locked(Pred pred) {
    for (auto it = queue_.begin(); it != queue_.end();) {
      if (pred(*it)) { queued_.erase(it->path); it = queue_.erase(it); }
      else ++it;
    }
  }
  // 401: the key is missing or Lunar does not know it. Nothing more goes until the player gives a new one.
  void key_refused_locked(const Answer& a) {
    key_bad_ = true;
    last_error_kind_key_ = true;
    last_error_ = !a.error.empty() ? a.error : "Lunar Melee did not take the upload key.";
  }
  bool in_queue_locked(const std::string& path) const { return queued_.count(path) != 0; }
  State state_locked(const std::string& path) const {
    if (sending_.count(path)) return State::Uploading;
    if (in_queue_locked(path)) return State::Queued;
    const auto p = paths_.find(path);
    if (p != paths_.end()) {
      const auto r = replays_.find(p->second.sha);
      if (r != replays_.end()) return r->second.state;
    }
    if (failed_paths_.count(path)) return State::Failed;
    return State::None;
  }
  void settle(const std::string& path, const std::string& sha, State s, const std::string& reason, const std::string& id) {
    std::lock_guard<std::mutex> lock(m_);
    sending_.erase(path);
    settle_locked(path, sha, s, reason, id);
  }
  void settle_locked(const std::string& path, const std::string& sha, State s, const std::string& reason, const std::string& id) {
    ReplayEntry& e = replays_[sha];
    e.state = s;
    e.reason = reason;
    if (!id.empty()) e.id = id;
    e.time = (int64_t)std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    if (s == State::Sent) ++sent_session_;
    else if (s == State::InLunar) ++in_lunar_session_;
    else if (s == State::Rejected) ++rejected_session_;
    (void)path;
    dirty_ = true;
  }
  std::string status_text_locked(const Status& s) const {
    auto plural = [](size_t n, const char* one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); };
    const size_t waiting = s.queued + s.sending;
    if (s.key_bad) return "Lunar Melee did not take your upload key. Add a new one to upload replays.";
    if (s.paused) return "Lunar Melee stopped taking uploads: " + s.last_error;
    if (s.needs_key && (s.enabled || waiting)) return "Add your Lunar Melee upload key to upload replays.";
    if (s.closed)
      return "Lunar Melee uploads are closed for now" + (waiting ? ": " + plural(waiting, "replay") + " waiting" : std::string()) +
             ". Trying again in " + std::to_string((s.retry_in_ms + 59999) / 60000) + " min.";
    if (!s.last_error.empty() && s.retry_in_ms > 0)
      return s.last_error + " Trying again in " + std::to_string((s.retry_in_ms + 999) / 1000) + " s.";
    if (s.sending) return "Uploading " + plural(s.sending, "replay") + " to Lunar Melee" + (s.queued ? " (" + std::to_string(s.queued) + " more waiting)." : std::string("."));
    if (s.queued) return "Lunar Melee: " + plural(s.queued, "replay") + " waiting to upload.";
    if (s.sent_session || s.in_lunar_session)
      return "Lunar Melee: " + plural(s.sent_session, "replay") + " uploaded" +
             (s.in_lunar_session ? ", " + std::to_string(s.in_lunar_session) + " already there" : std::string()) + ".";
    return s.enabled ? "Lunar Melee: every replay is uploaded." : std::string();
  }

  void run() {
    std::unique_lock<std::mutex> lock(m_);
    int64_t last_scan = -1;
    while (!stop_) {
      const int64_t now = cfg_.now_ms();
      const int64_t scan_every = game_running_ ? 4000 : 60000;
      if (enabled_ && (scan_due_ || last_scan < 0 || now - last_scan >= scan_every)) {
        lock.unlock();
        scan();
        lock.lock();
        last_scan = cfg_.now_ms();
        continue;
      }
      if (!queue_.empty() && now >= next_at_ && can_send_locked()) {
        lock.unlock();
        step();
        lock.lock();
        continue;
      }
      if (dirty_ && now - last_save_ >= kSaveGapMs) {
        lock.unlock();
        save_ledger(false);
        lock.lock();
        continue;
      }
      int64_t wait = enabled_ ? std::max<int64_t>(50, last_scan + scan_every - now) : 60000;
      if (!queue_.empty() && can_send_locked()) wait = std::min(wait, std::max<int64_t>(50, next_at_ - now));
      if (dirty_) wait = std::min(wait, std::max<int64_t>(50, last_save_ + kSaveGapMs - now));
      cv_.wait_for(lock, std::chrono::milliseconds(wait));
    }
  }

  // ------------------------------------------------------------ the record (User/lunar-uploads.json)
  // A field of the record, or `fallback` when it is missing or of another type (a hand-edited or damaged record
  // must not stop the launcher: what cannot be read is only checked with Lunar again).
  static std::string field_str(const nlohmann::json& o, const char* key) {
    const auto it = o.find(key);
    return it != o.end() && it->is_string() ? it->get<std::string>() : std::string();
  }
  static int64_t field_int(const nlohmann::json& o, const char* key) {
    const auto it = o.find(key);
    return it != o.end() && it->is_number_integer() ? it->get<int64_t>() : 0;
  }
  void load_ledger() {
    std::ifstream f(std::filesystem::u8path(cfg_.ledger_path), std::ios::binary);
    if (!f) return;
    const auto j = nlohmann::json::parse(f, nullptr, false);
    if (!j.is_object()) return;
    if (const auto it = j.find("replays"); it != j.end() && it->is_object())
      for (auto r = it->begin(); r != it->end(); ++r) {
        if (!r.value().is_object()) continue;
        ReplayEntry e;
        e.state = state_from(field_str(r.value(), "state"));
        if (e.state == State::None) continue;
        e.reason = field_str(r.value(), "reason");
        e.id = field_str(r.value(), "id");
        e.time = field_int(r.value(), "time");
        replays_[r.key()] = e;
      }
    if (const auto it = j.find("paths"); it != j.end() && it->is_object())
      for (auto p = it->begin(); p != it->end(); ++p) {
        if (!p.value().is_object()) continue;
        PathEntry e{field_str(p.value(), "sha256"), (uint64_t)field_int(p.value(), "size"), field_int(p.value(), "mtime")};
        if (!e.sha.empty()) paths_[p.key()] = e;
      }
  }
  // The record is copied under the lock, then turned into JSON and written without it, so the page never waits on the
  // disk; at most every kSaveGapMs unless `force`. io_m_ keeps two writes in order (taken before m_, never inside it).
  void save_ledger(bool force) {
    std::lock_guard<std::mutex> io(io_m_);
    std::map<std::string, ReplayEntry> replays;
    std::map<std::string, PathEntry> paths;
    {
      std::lock_guard<std::mutex> lock(m_);
      if (!dirty_ || cfg_.ledger_path.empty()) return;
      const int64_t now = cfg_.now_ms();
      if (!force && !stop_ && now - last_save_ < kSaveGapMs) return;
      last_save_ = now;
      dirty_ = false;
      replays = replays_;
      paths = paths_;
    }
    if (!write_ledger(replays, paths)) {
      std::lock_guard<std::mutex> lock(m_);
      dirty_ = true;   // tried again at the next save
    }
  }
  bool write_ledger(const std::map<std::string, ReplayEntry>& replays, const std::map<std::string, PathEntry>& paths) const {
    nlohmann::json j;
    j["version"] = 2;
    nlohmann::json& reps = j["replays"] = nlohmann::json::object();
    for (const auto& [sha, e] : replays) {
      nlohmann::json o{{"state", state_name(e.state)}, {"time", e.time}};
      if (!e.reason.empty()) o["reason"] = e.reason;
      if (!e.id.empty()) o["id"] = e.id;
      reps[sha] = o;
    }
    nlohmann::json& ps = j["paths"] = nlohmann::json::object();
    for (const auto& [path, e] : paths) ps[path] = {{"sha256", e.sha}, {"size", e.size}, {"mtime", e.mtime}};
    const std::filesystem::path target = std::filesystem::u8path(cfg_.ledger_path);
    std::error_code ec;
    std::filesystem::create_directories(target.parent_path(), ec);
    const std::filesystem::path tmp = target.string() + ".tmp";
    {
      std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
      if (!out) return false;
      out << j.dump(1, ' ', false, nlohmann::json::error_handler_t::replace);
      if (!out) return false;
    }
    std::filesystem::rename(tmp, target, ec);
    if (ec) { std::filesystem::remove(target, ec); std::filesystem::rename(tmp, target, ec); }
    return !ec;
  }

  Config cfg_;
  mutable std::mutex m_;
  std::mutex io_m_;                // the record's writes, one at a time (before m_)
  std::condition_variable cv_;
  std::thread worker_;
  bool stop_ = false;
  bool enabled_ = false;
  bool game_running_ = false;
  bool scan_due_ = true;
  bool first_scan_done_ = false;
  std::set<std::string> known_at_start_;
  std::vector<std::filesystem::path> roots_;
  std::deque<Item> queue_;
  std::set<std::string> queued_;   // the paths in queue_
  std::set<std::string> sending_;
  std::map<std::string, int64_t> failed_paths_;   // could not be read, at this file time
  std::map<std::string, ReplayEntry> replays_;   // by SHA-256 of the .slp bytes
  std::map<std::string, PathEntry> paths_;       // path -> its hash, size and time when it was read
  std::string key_;                // the player's upload key; empty: nothing is sent
  bool key_bad_ = false;           // Lunar answered 401 to it
  bool last_error_kind_key_ = false;
  bool dirty_ = false;
  int64_t last_save_ = INT64_MIN / 2;
  bool paused_ = false;            // a lasting refusal (403, 404, ...): asked again in 6 h, or when the player acts
  bool closed_ = false;
  std::string last_error_;
  int64_t next_at_ = 0;
  int64_t backoff_ms_ = 0;
  size_t batch_cap_ = kZipMaxFiles;
  size_t sent_session_ = 0, in_lunar_session_ = 0, rejected_session_ = 0;
};

// The launchers' status bar hears two things: Lunar is closed, and a run of uploads has ended. The lines are English
// templates ({count}, {already}) handed to `tx`, the launcher's translator, so lang/<code>.txt can carry them.
// Empty when there is nothing to say.
template <class Tx>
std::string bar_line(const Uploader::Status& s, Tx&& tx) {
  auto put = [](std::string text, const char* name, size_t n) {
    const std::string key = std::string("{") + name + "}";
    for (size_t at; (at = text.find(key)) != std::string::npos;) text.replace(at, key.size(), std::to_string(n));
    return text;
  };
  const size_t waiting = s.queued + s.sending;
  if (s.key_bad) return tx("Lunar Melee did not take your upload key. Add a new one to upload replays.");
  if (s.paused) {
    std::string line = tx("Lunar Melee stopped taking uploads: {reason}");
    const size_t at = line.find("{reason}");
    if (at != std::string::npos) line.replace(at, 8, s.last_error);
    return line;
  }
  if (s.needs_key && (s.enabled || waiting)) return tx("Add your Lunar Melee upload key to upload replays.");
  if (s.closed) {
    if (!waiting) return tx("Lunar Melee uploads are closed for now.");
    return put(tx(waiting == 1 ? "Lunar Melee uploads are closed for now: 1 replay waiting."
                               : "Lunar Melee uploads are closed for now: {count} replays waiting."), "count", waiting);
  }
  if (waiting || (!s.sent_session && !s.in_lunar_session)) return std::string();
  if (!s.in_lunar_session)
    return put(tx(s.sent_session == 1 ? "Lunar Melee: 1 replay uploaded." : "Lunar Melee: {count} replays uploaded."), "count",
               s.sent_session);
  return put(put(tx("Lunar Melee: {count} replays uploaded, {already} already there."), "count", s.sent_session), "already",
             s.in_lunar_session);
}

}  // namespace lunar
