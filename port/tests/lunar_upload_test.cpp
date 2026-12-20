// lunar_upload.h without a network: SHA-256, the stored zip, Lunar's answers, and the uploader's queue and record
// against a stand-in for Lunar's upload API.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "lunar_upload.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <set>

namespace fs = std::filesystem;

static int g_failed = 0;
#define CHECK(cond)                                                              \
  do {                                                                           \
    if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond); ++g_failed; } \
  } while (0)

static std::vector<uint8_t> bytes(const std::string& s) { return std::vector<uint8_t>(s.begin(), s.end()); }

// A finished .slp: the header with a raw length, then `fill` bytes.
static std::vector<uint8_t> fake_slp(uint8_t fill, size_t n = 64, bool finished = true) {
  std::vector<uint8_t> v = {'{', 'U', 3, 'r', 'a', 'w', '[', '$', 'U', '#', 'l', 0, 0, 0, 0};
  if (finished) v[14] = (uint8_t)n;
  v.insert(v.end(), n, fill);
  return v;
}
static void write_file(const fs::path& p, const std::vector<uint8_t>& data, bool old = true) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary).write((const char*)data.data(), (std::streamsize)data.size());
  if (old) fs::last_write_time(p, fs::file_time_type::clock::now() - std::chrono::hours(1));
}
static bool read_file(const std::string& path, std::vector<uint8_t>& out) {
  std::ifstream f(fs::u8path(path), std::ios::binary);
  if (!f) return false;
  out.assign(std::istreambuf_iterator<char>(f), {});
  return true;
}

// The stand-in for lunarmelee.com: the known check is answered from `have` (unless `known_status` says otherwise);
// uploads are answered by `respond`. Every request is kept.
struct FakeLunar {
  struct Sent { std::string path, filename, key, content_type; std::vector<uint8_t> body; };
  std::vector<Sent> sent;      // uploads
  std::vector<Sent> checks;    // known checks
  std::set<std::string> have;  // hashes Lunar already has
  int known_status = 200;
  std::function<lunar::Reply(const lunar::Request&)> respond;
  lunar::Reply operator()(const lunar::Request& r) {
    Sent one{r.path, r.filename, r.key, r.content_type, *r.body};
    if (r.path == lunar::kKnownPath) {
      checks.push_back(one);
      if (known_status != 200) return lunar::Reply{known_status, R"({"error":"An upload key is needed.","code":"key_required"})", {}};
      const auto j = nlohmann::json::parse(std::string(r.body->begin(), r.body->end()));
      nlohmann::json known = nlohmann::json::array();
      for (size_t i = 0; i < j["files"].size(); ++i)
        if (have.count(j["files"][i]["h"].get<std::string>())) known.push_back(i);
      return lunar::Reply{200, nlohmann::json{{"known", known}}.dump(), {}};
    }
    sent.push_back(one);
    return respond(r);
  }
};
// The names stored in a zip, read from its central directory.
static std::vector<std::string> zip_names(const std::vector<uint8_t>& zip) {
  std::vector<std::string> names;
  for (size_t i = 0; i + 46 <= zip.size(); ++i) {
    if (zip[i] != 0x50 || zip[i + 1] != 0x4b || zip[i + 2] != 1 || zip[i + 3] != 2) continue;
    const size_t n = zip[i + 28] | zip[i + 29] << 8;
    names.emplace_back((const char*)&zip[i + 46], n);
    i += 45 + n;
  }
  return names;
}
static std::vector<std::string> names_in(const lunar::Request& r) {
  const bool zip = r.filename.size() > 4 && r.filename.compare(r.filename.size() - 4, 4, ".zip") == 0;
  return zip ? zip_names(*r.body) : std::vector<std::string>{r.filename};
}
// Lunar's answer: everything taken, apart from the names `skip` gives a reason for (202, or 422 when none was taken).
static lunar::Reply take(const lunar::Request& r, std::function<std::string(const std::string&)> skip = {}) {
  nlohmann::json skipped = nlohmann::json::array();
  int taken = 0;
  for (const std::string& name : names_in(r)) {
    const std::string why = skip ? skip(name) : std::string();
    if (why.empty()) ++taken;
    else skipped.push_back(name + " (" + why + ")");
  }
  if (!taken)
    return lunar::Reply{422, nlohmann::json{{"error", "None of these replays were taken."}, {"skipped", skipped}, {"skippedCount", skipped.size()}}.dump(), {}};
  nlohmann::json j{{"batch", "u-20261220T120000-test"}, {"files", taken}, {"skipped", skipped}, {"skippedCount", skipped.size()},
                   {"status", "waiting for review"}, {"folder", nullptr}};
  return lunar::Reply{202, j.dump(), {}};
}

struct Rig {
  fs::path dir;
  int64_t now = 1000000;
  FakeLunar lunar;
  std::unique_ptr<lunar::Uploader> up;
  bool backfill = true;
  explicit Rig(const std::string& name, bool with_key = true) {
    dir = fs::temp_directory_path() / ("lunar_upload_test_" + name + "_" + std::to_string(std::rand()));
    fs::remove_all(dir);
    fs::create_directories(dir / "Replays");
    lunar.respond = [](const lunar::Request& r) { return take(r); };
    make(with_key);
  }
  ~Rig() { up.reset(); std::error_code ec; fs::remove_all(dir, ec); }
  void make(bool with_key = true) {
    up.reset();
    lunar::Uploader::Config c;
    c.ledger_path = lunar::utf8(dir / "User" / "lunar-uploads.json");
    c.user_agent = "MeleeUnlocked/test";
    c.transport = [this](const lunar::Request& r) { return lunar(r); };
    c.reader = read_file;
    c.now_ms = [this] { return now; };
    c.backfill = backfill;
    up = std::make_unique<lunar::Uploader>(c);
    up->set_roots({dir / "Replays"});
    if (with_key) up->set_key("lunar_up_testkey");
  }
  std::string path(const std::string& name) { return lunar::utf8(dir / "Replays" / name); }
};

static void test_sha256() {
  CHECK(lunar::sha256_hex(bytes("")) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(lunar::sha256_hex(bytes("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(lunar::sha256_hex(bytes("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")) ==
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  CHECK(lunar::sha256_hex(std::vector<uint8_t>(1000000, 'a')) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

static void test_zip_and_names() {
  const auto a = bytes("hello"), b = bytes("world!");
  const auto zip = lunar::store_zip({{"a.slp", &a}, {"dir/b.slp", &b}});
  CHECK(zip.size() > 0 && zip[0] == 0x50 && zip[1] == 0x4b);
  CHECK((zip_names(zip) == std::vector<std::string>{"a.slp", "dir/b.slp"}));
  CHECK(lunar::crc32(a.data(), a.size()) == 0x3610a686u);
  CHECK(lunar::safe_name("Game_20241201T101010.slpz") == "Game_20241201T101010.slp");
  CHECK(lunar::safe_name("Spiel ü 1.slp") == "Spiel____1.slp");
  CHECK(lunar::safe_name(".slp") == "replay.slp");
  CHECK(lunar::slp_finished(fake_slp(1)));
  CHECK(!lunar::slp_finished(fake_slp(1, 64, false)));
  CHECK(!lunar::slp_finished(bytes("notareplay-notareplay")));
}

// The answers as the uploads guide gives them.
static void test_parse() {
  const auto a = lunar::parse_answer(202, R"J({ "batch": "u-20261219T232328-4c1e9a07", "files": 9,
      "skipped": ["Game_20261124T195531.slp (Gecko check: unknown Gecko code c2:80263258:1912)"],
      "skippedCount": 1, "status": "waiting for review", "folder": null })J", "");
  CHECK(a.http == 202 && a.batch == "u-20261219T232328-4c1e9a07" && a.taken == 9 && a.skipped_count == 1);
  CHECK(a.status == "waiting for review" && a.skipped.size() == 1);
  std::string why;
  CHECK(lunar::skipped_reason(a.skipped, "Game_20261124T195531.slp", &why));
  CHECK(why == "Gecko check: unknown Gecko code c2:80263258:1912");
  CHECK(!lunar::skipped_reason(a.skipped, "Game_20261124T19553.slp", &why));   // a shorter name is another file
  CHECK(!lunar::skipped_reason(a.skipped, "0261124T195531.slp", &why));
  CHECK(lunar::skipped_reason({"folder/x_Game_1.slp (damaged)"}, "x_Game_1.slp", &why) && why == "damaged");
  const auto bad = lunar::parse_answer(401, R"({"error":"This upload key is not valid, or it was deleted.","code":"bad_key"})", "");
  CHECK(bad.code == "bad_key" && bad.error.find("not valid") != std::string::npos);
  CHECK(lunar::parse_answer(429, R"({"code":"rate_limited"})", "12").retry_after == 12);
  CHECK(lunar::parse_answer(0, "", "").skipped.empty());
  CHECK(lunar::parse_answer(502, "<html>bad gateway</html>", "").code.empty());
  CHECK((lunar::parse_known(R"({"known":[0,2]})") == std::vector<size_t>{0, 2}));
  CHECK(lunar::parse_known(R"({"known":[-1,"x"]})").empty());
  CHECK(lunar::parse_known("nope").empty());
}

// The key: cleaned when pasted, kept in its own file, removed when cleared.
static void test_key_file() {
  CHECK(lunar::clean_key("  lunar_up_abc123\r\n") == "lunar_up_abc123");
  CHECK(lunar::clean_key("Bearer lunar_up_abc123") == "lunar_up_abc123");
  CHECK(lunar::key_looks_right("lunar_up_abc123") && !lunar::key_looks_right("abc") && !lunar::key_looks_right("lunar_up_"));
  const fs::path dir = fs::temp_directory_path() / ("lunar_key_test_" + std::to_string(std::rand()));
  const std::string file = lunar::utf8(dir / "User" / "lunar-upload-key.txt");
  CHECK(lunar::load_key(file).empty());
  CHECK(lunar::save_key(file, "lunar_up_abc123"));
  CHECK(lunar::load_key(file) == "lunar_up_abc123");
#ifndef _WIN32
  CHECK((fs::status(fs::u8path(file)).permissions() & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
  // A new key over an old file that others could read: the new file is owner-only from the start.
  fs::permissions(fs::u8path(file), fs::perms::owner_read | fs::perms::owner_write | fs::perms::group_read | fs::perms::others_read);
  CHECK(lunar::save_key(file, "lunar_up_def456"));
  CHECK((fs::status(fs::u8path(file)).permissions() & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
  CHECK(lunar::load_key(file) == "lunar_up_def456");
  CHECK(!fs::exists(fs::u8path(file + ".tmp")));
#else
  // Sealed for this Windows user: the key is not in the file as text; a plain-text file from an earlier build still loads.
  {
    std::ifstream f(fs::u8path(file), std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    CHECK(text.find("lunar_up_") == std::string::npos);
  }
  std::ofstream(fs::u8path(file), std::ios::binary | std::ios::trunc) << "lunar_up_plain\n";
  CHECK(lunar::load_key(file) == "lunar_up_plain");
#endif
  CHECK(lunar::save_key(file, ""));
  CHECK(!fs::exists(fs::u8path(file)));
  std::error_code ec;
  fs::remove_all(dir, ec);
}

// Earlier replays go in one zip, after the known check; the record keeps them, so a new launcher sends nothing again.
static void test_backfill_zip_and_record() {
  Rig rig("backfill");
  for (int i = 0; i < 3; ++i) write_file(rig.path("Game_" + std::to_string(i) + ".slp"), fake_slp((uint8_t)(10 + i)));
  rig.up->set_enabled(true);
  rig.up->scan();
  CHECK(rig.up->queue_snapshot().size() == 3);
  for (const auto& q : rig.up->queue_snapshot()) CHECK(q.second == lunar::Priority::Backfill);
  CHECK(rig.up->step());
  CHECK(rig.lunar.checks.size() == 1 && rig.lunar.checks[0].content_type == "application/json");
  CHECK(rig.lunar.checks[0].key == "lunar_up_testkey");
  CHECK(rig.lunar.sent.size() == 1);
  CHECK(rig.lunar.sent[0].filename == "melee-unlocked-replays.zip");
  CHECK(rig.lunar.sent[0].path == lunar::kUploadPath && rig.lunar.sent[0].key == "lunar_up_testkey");
  CHECK(zip_names(rig.lunar.sent[0].body).size() == 3);
  CHECK(rig.up->state(rig.path("Game_1.slp")) == lunar::State::Sent);
  CHECK(rig.up->next_at() == rig.now + lunar::kRequestGapMs);
  CHECK(!rig.up->busy());
  CHECK(fs::exists(rig.dir / "User" / "lunar-uploads.json"));
  rig.make();   // the next launch
  rig.up->set_enabled(true);
  rig.up->scan();
  CHECK(rig.up->queue_snapshot().empty());
  CHECK(rig.up->state(rig.path("Game_2.slp")) == lunar::State::Sent);
}

// Replays Lunar already has are marked from the known check without uploading; a copy under another name too.
static void test_known_and_copy() {
  Rig rig("known");
  write_file(rig.path("Game_a.slp"), fake_slp(7));
  write_file(rig.path("Game_b.slp"), fake_slp(8));
  rig.lunar.have.insert(lunar::sha256_hex(fake_slp(7)));
  rig.up->set_enabled(true);
  rig.up->scan();
  CHECK(rig.up->step());
  CHECK(rig.up->state(rig.path("Game_a.slp")) == lunar::State::InLunar);
  CHECK(rig.lunar.sent.size() == 1 && rig.lunar.sent[0].filename == "Game_b.slp");   // only the one Lunar lacks
  CHECK(rig.up->state(rig.path("Game_b.slp")) == lunar::State::Sent);
  // All of them known: nothing is uploaded, and the next check is soon.
  write_file(rig.path("Game_c.slp"), fake_slp(9));
  rig.lunar.have.insert(lunar::sha256_hex(fake_slp(9)));
  rig.up->scan();
  rig.now = rig.up->next_at();
  CHECK(rig.up->step());
  CHECK(rig.lunar.sent.size() == 1 && rig.up->state(rig.path("Game_c.slp")) == lunar::State::InLunar);
  CHECK(rig.up->next_at() == rig.now + lunar::kKnownGapMs);
  // A copy of a replay already done: read, known by its hash, not even checked.
  const size_t checks = rig.lunar.checks.size();
  write_file(rig.path("sub/Copy of a.slp"), fake_slp(7));
  rig.up->scan();
  CHECK(rig.up->queue_snapshot().size() == 1);
  rig.now += 60000;
  rig.up->step();
  CHECK(rig.lunar.sent.size() == 1 && rig.lunar.checks.size() == checks);
  CHECK(rig.up->state(rig.path("sub/Copy of a.slp")) == lunar::State::InLunar);
  // The check failing (rate limit, network) does not stop the upload.
  write_file(rig.path("Game_d.slp"), fake_slp(10));
  rig.lunar.known_status = 429;
  rig.up->scan();
  rig.now += 60000;
  CHECK(rig.up->step());
  CHECK(rig.lunar.sent.size() == 2 && rig.up->state(rig.path("Game_d.slp")) == lunar::State::Sent);
}

// No key: nothing is sent and the page asks for one; a key that Lunar refuses stops sending until a new one.
static void test_key_needed_and_refused() {
  Rig rig("key", false);
  write_file(rig.path("Game_1.slp"), fake_slp(1));
  rig.up->set_enabled(true);
  rig.up->scan();
  CHECK(!rig.up->step());
  CHECK(rig.lunar.checks.empty() && rig.lunar.sent.empty());
  CHECK(rig.up->status().needs_key && !rig.up->has_key());
  CHECK(rig.up->status().text.find("upload key") != std::string::npos);
  rig.up->set_key("lunar_up_wrong");
  rig.lunar.known_status = 401;
  CHECK(rig.up->step());
  CHECK(rig.up->status().key_bad && !rig.up->has_key() && rig.up->status().queued == 1);
  CHECK(rig.lunar.sent.empty());
  rig.now += 3600000;
  CHECK(!rig.up->step());   // waits for a new key, however long
  // The check passes but the upload itself is refused (the key was deleted meanwhile).
  rig.lunar.known_status = 200;
  rig.lunar.respond = [](const lunar::Request&) {
    return lunar::Reply{401, R"({"error":"This upload key is not valid, or it was deleted.","code":"bad_key"})", {}};
  };
  rig.up->set_key("lunar_up_other");
  CHECK(rig.up->has_key());
  CHECK(rig.up->step());
  CHECK(rig.up->status().key_bad && rig.up->status().last_error.find("not valid") != std::string::npos);
  rig.lunar.respond = [](const lunar::Request& r) { return take(r); };
  rig.up->set_key("lunar_up_right");
  CHECK(rig.up->status().last_error.empty());
  CHECK(rig.up->step());
  CHECK(rig.lunar.sent.back().key == "lunar_up_right");
  CHECK(rig.up->state(rig.path("Game_1.slp")) == lunar::State::Sent);
}

// A zip refused as too large is halved until it goes; busy and network errors wait and keep the queue.
static void test_split_and_backoff() {
  Rig rig("split");
  for (int i = 0; i < 4; ++i) write_file(rig.path("Game_" + std::to_string(i) + ".slp"), fake_slp((uint8_t)(20 + i)));
  int calls = 0;
  rig.lunar.respond = [&](const lunar::Request& r) {
    ++calls;
    if (calls == 1) return lunar::Reply{413, R"({"error":"too big","code":"too_large","maxBytes":1})", {}};
    if (calls == 2) return lunar::Reply{429, R"({"error":"Too many uploads.","code":"rate_limited"})", "20"};
    if (calls == 3) return lunar::Reply{0, {}, {}};
    return take(r);
  };
  rig.up->set_enabled(true);
  rig.up->scan();
  CHECK(rig.up->step());
  CHECK(zip_names(rig.lunar.sent[0].body).size() == 4);
  rig.now = rig.up->next_at();
  CHECK(rig.up->step());   // 429: two in this zip; Retry-After 20 s, but never sooner than the 30 s gap
  CHECK(zip_names(rig.lunar.sent[1].body).size() == 2);
  CHECK(rig.up->next_at() == rig.now + lunar::kRequestGapMs);
  CHECK(rig.up->status().queued == 4);
  rig.now = rig.up->next_at();
  CHECK(rig.up->step());   // no answer: 30 s
  CHECK(rig.up->next_at() == rig.now + 30000);
  rig.now = rig.up->next_at();
  CHECK(rig.up->step());
  CHECK(rig.up->status().queued == 2);
  rig.now = rig.up->next_at();
  CHECK(rig.up->step());
  CHECK(!rig.up->busy());
  for (int i = 0; i < 4; ++i) CHECK(rig.up->state(rig.path("Game_" + std::to_string(i) + ".slp")) == lunar::State::Sent);
}

// Zips stop at 40 MB; a replay over Lunar's 50 MB request limit is not sent at all.
static void test_zip_size_cap() {
  Rig rig("cap");
  const auto t = fs::file_time_type::clock::now() - std::chrono::hours(3);
  write_file(rig.path("Game_1.slp"), fake_slp(1, 25u << 20));
  write_file(rig.path("Game_2.slp"), fake_slp(2, 25u << 20));
  write_file(rig.path("Game_huge.slp"), fake_slp(3, lunar::kMaxReplayBytes));
  fs::last_write_time(rig.path("Game_1.slp"), t);
  fs::last_write_time(rig.path("Game_2.slp"), t + std::chrono::minutes(1));
  fs::last_write_time(rig.path("Game_huge.slp"), t + std::chrono::minutes(2));
  rig.up->set_enabled(true);
  rig.up->scan();
  CHECK(rig.up->step());
  CHECK(rig.lunar.sent.size() == 1 && rig.lunar.sent[0].filename == "Game_1.slp");   // Game_2 would pass 40 MB
  rig.now = rig.up->next_at();
  CHECK(rig.up->step());
  CHECK(rig.lunar.sent.size() == 2 && rig.lunar.sent[1].filename == "Game_2.slp");
  rig.now = rig.up->next_at();
  rig.up->step();
  CHECK(rig.lunar.sent.size() == 2);
  CHECK(rig.up->state(rig.path("Game_huge.slp")) == lunar::State::Rejected);
  CHECK(rig.up->reason(rig.path("Game_huge.slp")) == "too_large");
  CHECK(!rig.up->busy());
}

// uploads_closed (the old test endpoint's answer): everything stays queued for 15 minutes; Upload to Lunar Melee asks
// again now.
static void test_closed() {
  Rig rig("closed");
  write_file(rig.path("Game_1.slp"), fake_slp(1));
  write_file(rig.path("Game_2.slp"), fake_slp(2));
  rig.lunar.respond = [](const lunar::Request&) {
    return lunar::Reply{503, R"({"error":"This test endpoint is switched off.","code":"uploads_closed"})", {}};
  };
  rig.up->set_enabled(true);
  rig.up->scan();
  CHECK(rig.up->step());
  const auto s = rig.up->status();
  CHECK(s.closed && s.queued == 2);
  CHECK(rig.up->next_at() == rig.now + lunar::kClosedRetryMs);
  CHECK(s.text.find("closed") != std::string::npos);
  CHECK(!rig.up->step());   // not yet
  rig.lunar.respond = [](const lunar::Request& r) { return take(r); };
  CHECK(rig.up->upload_now(rig.path("Game_2.slp")) == false);   // already queued: waits with the rest
  rig.now += lunar::kClosedRetryMs;
  CHECK(rig.up->step());
  CHECK(rig.up->state(rig.path("Game_2.slp")) == lunar::State::Sent && !rig.up->status().closed);
}

// Off: nothing is queued by the scans, and turning it off drops what they queued; Upload to Lunar Melee still works.
static void test_off_and_manual() {
  Rig rig("off");
  write_file(rig.path("Game_1.slp"), fake_slp(1));
  write_file(rig.path("Game_2.slp"), fake_slp(2));
  rig.up->scan();
  CHECK(rig.up->queue_snapshot().empty());
  rig.up->set_enabled(true);
  rig.up->scan();
  CHECK(rig.up->queue_snapshot().size() == 2);
  rig.up->set_enabled(false);
  CHECK(rig.up->queue_snapshot().empty());
  CHECK(rig.up->upload_now(rig.path("Game_2.slp")));
  CHECK(!rig.up->upload_now(rig.path("Game_2.slp")));   // already queued
  CHECK(rig.up->state(rig.path("Game_2.slp")) == lunar::State::Queued);
  CHECK(rig.up->step());
  CHECK(rig.lunar.sent.size() == 1 && rig.lunar.sent[0].filename == "Game_2.slp");
  CHECK(rig.up->state(rig.path("Game_2.slp")) == lunar::State::Sent);
  CHECK(rig.up->state(rig.path("Game_1.slp")) == lunar::State::None);
  CHECK(!rig.up->upload_now(rig.path("Game_2.slp")));   // already in Lunar
}

// A match played while the launcher is open goes before the backlog; a recording still being written waits.
static void test_new_match_first_and_unfinished() {
  Rig rig("fresh");
  write_file(rig.path("Game_old.slp"), fake_slp(1));
  rig.up->set_enabled(true);
  rig.up->scan();
  write_file(rig.path("Game_new.slp"), fake_slp(2));
  write_file(rig.path("Game_live.slp"), fake_slp(3, 64, false), false);
  fs::last_write_time(rig.path("Game_live.slp"), fs::file_time_type::clock::now() - std::chrono::seconds(10));
  rig.up->scan();
  const auto q = rig.up->queue_snapshot();
  CHECK(q.size() == 3);
  CHECK(q[0].second == lunar::Priority::NewMatch && q[1].second == lunar::Priority::NewMatch && q[2].second == lunar::Priority::Backfill);
  CHECK(rig.up->step());
  CHECK(rig.lunar.sent.size() == 1);
  CHECK((zip_names(rig.lunar.sent[0].body).size() == 2));   // Game_new and Game_old; Game_live waits
  CHECK(rig.up->state(rig.path("Game_live.slp")) == lunar::State::Queued);
}

// The launchers' way (owner 12-20): replays already there when uploading is turned on stay put; a match finished
// afterwards goes up by itself, and an earlier one only when the player picks it.
static void test_no_backfill() {
  Rig rig("nobackfill");
  rig.backfill = false;
  rig.make();
  write_file(rig.path("Game_old1.slp"), fake_slp(1));
  write_file(rig.path("Game_old2.slp"), fake_slp(2));
  rig.up->set_enabled(true);
  rig.up->scan();
  CHECK(rig.up->queue_snapshot().empty());
  CHECK(!rig.up->step());
  CHECK(rig.lunar.sent.empty());
  write_file(rig.path("Game_new.slp"), fake_slp(3));
  rig.up->scan();
  const auto q = rig.up->queue_snapshot();
  CHECK(q.size() == 1 && q[0].second == lunar::Priority::NewMatch);
  CHECK(rig.up->step());
  CHECK(rig.lunar.sent.size() == 1 && zip_names(rig.lunar.sent[0].body).size() <= 1);
  CHECK(rig.up->state(rig.path("Game_old1.slp")) == lunar::State::None);
  rig.up->scan();
  CHECK(rig.up->queue_snapshot().empty());   // a later scan leaves the earlier ones alone too
  CHECK(rig.up->upload_now(rig.path("Game_old1.slp")));
  rig.now += 60000;   // uploads are spaced out
  CHECK(rig.up->step());
  CHECK(rig.up->state(rig.path("Game_old1.slp")) == lunar::State::Sent);
  CHECK(rig.up->state(rig.path("Game_old2.slp")) == lunar::State::None);
}

// Skipped replays keep Lunar's reason and are not sent again; the rest of the zip counts as sent. A file that cannot
// be read is not sent.
static void test_skipped_and_unreadable() {
  Rig rig("skipped");
  write_file(rig.path("Game_bad.slp"), fake_slp(9));
  write_file(rig.path("Game_good.slp"), fake_slp(5));
  write_file(rig.path("Game_junk.slp"), bytes("this is not a replay at all"));
  rig.lunar.respond = [](const lunar::Request& r) {
    return take(r, [](const std::string& name) {
      return name.find("Game_bad") != std::string::npos ? std::string("Gecko check: unknown Gecko code c2:80263258:1912") : std::string();
    });
  };
  rig.up->set_enabled(true);
  rig.up->scan();
  CHECK(rig.up->step());
  CHECK(rig.lunar.sent.size() == 1 && zip_names(rig.lunar.sent[0].body).size() == 2);
  CHECK(rig.up->state(rig.path("Game_bad.slp")) == lunar::State::Rejected);
  CHECK(rig.up->reason(rig.path("Game_bad.slp")) == "Gecko check: unknown Gecko code c2:80263258:1912");
  CHECK(rig.up->state(rig.path("Game_good.slp")) == lunar::State::Sent);
  CHECK(rig.up->state(rig.path("Game_junk.slp")) == lunar::State::Failed);
  rig.up->scan();
  CHECK(rig.up->queue_snapshot().empty());
  // 422, one replay alone: none taken.
  write_file(rig.path("Game_bad2.slp"), fake_slp(11));
  rig.lunar.respond = [](const lunar::Request& r) { return take(r, [](const std::string&) { return std::string("damaged"); }); };
  rig.up->scan();
  rig.now = rig.up->next_at();
  CHECK(rig.up->step());
  CHECK(rig.up->state(rig.path("Game_bad2.slp")) == lunar::State::Rejected && rig.up->reason(rig.path("Game_bad2.slp")) == "damaged");
}

// Lunar's "duplicate" skip means Lunar has the replay: in Lunar, not refused.
static void test_duplicate_is_in_lunar() {
  Rig rig("duplicate");
  write_file(rig.path("Game_dup.slp"), fake_slp(31));
  write_file(rig.path("Game_new.slp"), fake_slp(32));
  rig.lunar.respond = [](const lunar::Request& r) {
    return take(r, [](const std::string& name) { return name.find("Game_dup") != std::string::npos ? std::string("duplicate") : std::string(); });
  };
  rig.up->set_enabled(true);
  rig.up->scan();
  CHECK(rig.up->step());
  CHECK(rig.up->state(rig.path("Game_dup.slp")) == lunar::State::InLunar);
  CHECK(rig.up->state(rig.path("Game_new.slp")) == lunar::State::Sent);
  CHECK(!rig.up->upload_now(rig.path("Game_dup.slp")));   // not offered again
}

// An answer a retry will not soon change (403, 404, another 400) pauses the uploads for 6 hours instead of sending the
// zip again every few minutes; uploading a replay by hand, a new key, or auto-upload off and on tries again at once.
static void test_lasting_refusal_pauses() {
  Rig rig("paused");
  for (int i = 0; i < 3; ++i) write_file(rig.path("Game_" + std::to_string(i) + ".slp"), fake_slp((uint8_t)(40 + i)));
  rig.lunar.respond = [](const lunar::Request&) {
    return lunar::Reply{403, R"({"error":"Uploads are not allowed for this account.","code":"forbidden"})", {}};
  };
  rig.up->set_enabled(true);
  rig.up->scan();
  CHECK(rig.up->step());
  CHECK(rig.lunar.sent.size() == 1);
  CHECK(rig.up->status().paused && rig.up->status().queued == 3);
  CHECK(rig.up->status().text.find("not allowed") != std::string::npos);
  CHECK(lunar::bar_line(rig.up->status(), [](const char* t) { return std::string(t); }) ==
        "Lunar Melee stopped taking uploads: Uploads are not allowed for this account.");
  rig.now += 3600000;
  CHECK(!rig.up->step());   // an hour later: nothing sent again
  CHECK(rig.lunar.sent.size() == 1);
  CHECK(rig.up->next_at() == rig.now - 3600000 + lunar::kPausedRetryMs);
  // The player turns auto-upload off and on: tried again.
  rig.lunar.respond = [](const lunar::Request& r) { return take(r); };
  rig.up->set_enabled(false);
  rig.up->set_enabled(true);
  CHECK(!rig.up->status().paused);
  rig.up->scan();
  CHECK(rig.up->step());
  CHECK(rig.up->state(rig.path("Game_1.slp")) == lunar::State::Sent);
  // A 404 with one replay; a manual upload asks again.
  write_file(rig.path("Game_x.slp"), fake_slp(50));
  rig.lunar.respond = [](const lunar::Request&) { return lunar::Reply{404, R"({"error":"Not found."})", {}}; };
  rig.up->scan();
  rig.now = rig.up->next_at();
  CHECK(rig.up->step());
  CHECK(rig.up->status().paused);
  rig.lunar.respond = [](const lunar::Request& r) { return take(r); };
  CHECK(rig.up->upload_now(rig.path("Game_x.slp")));   // queued while paused: asks again now
  CHECK(!rig.up->status().paused && rig.up->next_at() == 0);
  rig.now = rig.up->next_at();
  CHECK(rig.up->step());
  CHECK(rig.up->state(rig.path("Game_x.slp")) == lunar::State::Sent);
}

// A damaged or hand-edited record does not stop the launcher: what cannot be read is checked with Lunar again.
static void test_damaged_record() {
  Rig rig("damaged");
  write_file(rig.path("Game_1.slp"), fake_slp(60));
  const std::string sha = lunar::sha256_hex(fake_slp(60));
  const fs::path ledger = rig.dir / "User" / "lunar-uploads.json";
  fs::create_directories(ledger.parent_path());
  nlohmann::json bad;
  bad["version"] = 2;
  bad["replays"][sha] = {{"state", "sent"}, {"time", "yesterday"}, {"reason", 7}};
  bad["replays"]["x"] = {{"state", 5}};
  bad["replays"]["y"] = nlohmann::json::array({1});
  bad["paths"][rig.path("Game_1.slp")] = {{"sha256", 5}, {"size", "big"}, {"mtime", nullptr}};
  bad["paths"]["z"] = {{"sha256", sha}, {"size", -1}};
  std::ofstream(ledger) << bad.dump();
  rig.make();
  CHECK(rig.up->state(rig.path("Game_1.slp")) == lunar::State::None);   // its path entry was unreadable
  rig.up->set_enabled(true);
  rig.up->scan();
  CHECK(rig.up->step());
  CHECK(rig.lunar.sent.empty());   // its hash is in the record as sent
  CHECK(rig.up->state(rig.path("Game_1.slp")) == lunar::State::Sent);
  std::ofstream(ledger, std::ios::trunc) << "{\"replays\": 5, \"paths\": \"no\"}";
  rig.make();
  CHECK(rig.up->state(rig.path("Game_1.slp")) == lunar::State::None);
}

// Many replays: the queue answers "is it queued?" without walking itself, and the record is written at most every
// few seconds (and when the uploader stops), not after every known check.
static void test_big_backlog_and_record_writes() {
  Rig rig("backlog");
  const int n = 3000;
  for (int i = 0; i < n; ++i) {
    std::vector<uint8_t> slp = fake_slp((uint8_t)i, 32);
    slp.push_back((uint8_t)(i >> 8));
    slp.push_back((uint8_t)(i & 255));
    write_file(rig.path("sub" + std::to_string(i % 10) + "/Game_" + std::to_string(i) + ".slp"), slp);
    rig.lunar.have.insert(lunar::sha256_hex(slp));
  }
  rig.up->set_enabled(true);
  const auto t0 = std::chrono::steady_clock::now();
  rig.up->scan();
  rig.up->scan();   // a second scan with all of them queued
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
  CHECK(rig.up->queue_snapshot().size() == (size_t)n);
  CHECK(ms < 30000);   // generous for slow machines; the old queue walk was quadratic
  const fs::path ledger = rig.dir / "User" / "lunar-uploads.json";
  CHECK(rig.up->step());   // the first known check: written at once
  CHECK(fs::exists(ledger));
  const auto first = fs::last_write_time(ledger);
  fs::last_write_time(ledger, first - std::chrono::hours(1));
  rig.now += lunar::kKnownGapMs;
  CHECK(rig.up->step());   // 2 s later: not written yet
  CHECK(fs::last_write_time(ledger) == first - std::chrono::hours(1));
  rig.now += lunar::kSaveGapMs;
  CHECK(rig.up->step());
  CHECK(fs::last_write_time(ledger) != first - std::chrono::hours(1));
  rig.now += lunar::kKnownGapMs;
  CHECK(rig.up->step());
  rig.up->flush();
  rig.make();   // the next launch reads all that was settled
  // Four known checks of 100 settled 400 replays. Which 400 depends on the files' times, and a burst of writes gives
  // many the same time on Windows: count them rather than name them.
  int settled = 0;
  for (int i = 0; i < n; ++i)
    settled += rig.up->state(rig.path("sub" + std::to_string(i % 10) + "/Game_" + std::to_string(i) + ".slp")) == lunar::State::InLunar;
  CHECK(settled == 400);
}

// The status bar's lines go through the launcher's translator as templates.
static void test_bar_line() {
  using S = lunar::Uploader::Status;
  auto en = [](const char* t) { return std::string(t); };
  auto de = [](const char* t) {
    return std::string(t) == "Lunar Melee: {count} replays uploaded, {already} already there."
               ? std::string("Lunar Melee: {count} hochgeladen, {already} schon da.") : std::string(t);
  };
  S s;
  CHECK(lunar::bar_line(s, en).empty());
  s.closed = true;
  CHECK(lunar::bar_line(s, en) == "Lunar Melee uploads are closed for now.");
  s.queued = 1;
  CHECK(lunar::bar_line(s, en) == "Lunar Melee uploads are closed for now: 1 replay waiting.");
  s.sending = 2;
  CHECK(lunar::bar_line(s, en) == "Lunar Melee uploads are closed for now: 3 replays waiting.");
  s = S{};
  s.sent_session = 4; s.queued = 1;
  CHECK(lunar::bar_line(s, en).empty());   // still going: nothing until the run ends
  s.queued = 0;
  CHECK(lunar::bar_line(s, en) == "Lunar Melee: 4 replays uploaded.");
  s.sent_session = 1;
  CHECK(lunar::bar_line(s, en) == "Lunar Melee: 1 replay uploaded.");
  s.in_lunar_session = 2;
  CHECK(lunar::bar_line(s, en) == "Lunar Melee: 1 replays uploaded, 2 already there.");
  CHECK(lunar::bar_line(s, de) == "Lunar Melee: 1 hochgeladen, 2 schon da.");
  s = S{};
  s.needs_key = true;
  CHECK(lunar::bar_line(s, en).empty());   // auto-upload off and nothing asked for: no need to nag
  s.enabled = true;
  CHECK(lunar::bar_line(s, en) == "Add your Lunar Melee upload key to upload replays.");
  s.needs_key = false; s.key_bad = true;
  CHECK(lunar::bar_line(s, en) == "Lunar Melee did not take your upload key. Add a new one to upload replays.");
}

int main() {
  std::srand((unsigned)std::time(nullptr));
  test_sha256();
  test_zip_and_names();
  test_parse();
  test_key_file();
  test_backfill_zip_and_record();
  test_known_and_copy();
  test_key_needed_and_refused();
  test_split_and_backoff();
  test_zip_size_cap();
  test_closed();
  test_off_and_manual();
  test_new_match_first_and_unfinished();
  test_no_backfill();
  test_skipped_and_unreadable();
  test_duplicate_is_in_lunar();
  test_lasting_refusal_pauses();
  test_damaged_record();
  test_big_backlog_and_record_writes();
  test_bar_line();
  if (g_failed) { std::fprintf(stderr, "%d check(s) failed\n", g_failed); return 1; }
  std::puts("lunar_upload_test: all passed");
  return 0;
}
