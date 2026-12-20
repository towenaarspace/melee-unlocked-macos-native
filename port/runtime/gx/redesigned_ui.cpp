// Thin host adapter for the optional Redesigned UI refresh (ui_sources/redesigned/).
// SPDX-License-Identifier: GPL-2.0-or-later
#include "redesigned_ui.h"
#include "gx_core.h"
#include "live_view.h"
#include "live_fighter.h"
#include "render_options.h"
#include "user_texture.h"
#include "host_skin.h"
#include "test_env.h"   // MELEE_TEST_* reads go through the session policy

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "ui_sources/redesigned/theme.h"
#include "ui_sources/redesigned/assets.inl"
#include "ui_sources/redesigned/hud.inl"
#include "ui_sources/redesigned/banners.inl"
#include "ui_sources/redesigned/pause.inl"
#include "ui_sources/redesigned/match.inl"
#include "ui_sources/redesigned/prewarm.inl"
#include "ui_sources/redesigned/toasts.inl"
#include "ui_sources/redesigned/menus.inl"
#include "ui_sources/redesigned/results.inl"
#include "ui_sources/redesigned/ranked_splash.inl"
#include "ui_sources/redesigned/rules_names.inl"

namespace gx::redesigned_ui {
namespace {

std::atomic<uint32_t> g_flags{0};
std::atomic<float> g_replay_bar_h{0.0f};
std::atomic<float> g_widescreen_factor{1.0f};
std::atomic<uint64_t> g_frame_sequence{0};   // the simulation frame being presented (test log)
std::mutex g_mutex;
MuRedesignedUiSnapshot g_live_snap{};
bool g_has_source_snap = false;
uint64_t g_snap_generation = 0;
std::string g_iso_path;
uint64_t g_iso_gen = 0;
std::string g_online_names[4];
uint64_t g_names_gen = 0;
DiscFileReader g_disc_reader;
uint64_t g_disc_reader_gen = 0;
NetTelemetry g_net_telemetry{};
uint64_t g_net_gen = 0;
CoachStats g_coach_stats{};   // under g_mutex

// Draw-thread cached copies so draw() skips string/std::function copies unless dirty (Decision 18).
uint64_t g_draw_iso_gen = ~0ull;
uint64_t g_draw_reader_gen = ~0ull;
uint64_t g_draw_names_gen = ~0ull;
uint64_t g_draw_net_gen = ~0ull;
std::string g_draw_names[4];
NetTelemetry g_draw_net{};

gx::redesigned::theme::Fonts g_fonts{};
gx::redesigned::assets::DiscAssetBank g_assets;
gx::redesigned::match::MatchState g_match;
std::atomic<int> g_hud_layout{0};
std::atomic<int> g_hud_size{0};   // HUD size: 0 Standard, 1 Compact (compact-HUD spec 6)
std::atomic<bool> g_delta_chip{true};
std::atomic<bool> g_colorblind_ports{false};
std::atomic<bool> g_lens_fallback{false};
std::atomic<bool> g_lens_missing{false};     // set_lens_picture_missing
std::atomic<bool> g_pause_on_screen{false};   // the match pause is drawn (pause_on_screen)
gx::redesigned::menus::MenuAnimState g_menu_anim;
// The start screens' pick (title_pick.inl): draw thread only. The setting and the saved last screen
// come in through atomics (set_title_options); the screen shown goes out through one.
gx::redesigned::menus::title::Picker g_title_picker;
std::atomic<int> g_title_setting{0};
std::atomic<int> g_title_last_in{-2};    // -2: nothing to take in
std::atomic<int> g_title_last_out{-1};
int g_title_test_art = 0;                // tests: 0 the bank, 1 synthetic art all in, 2 none in
bool g_title_picker_init = false;
gx::redesigned::results::ResultsState g_results;
gx::redesigned::ranked::RankedAnimState g_ranked;
gx::redesigned::rules_names::State g_rules_names;   // Rules / Name Entry (ABI v8)
float g_clock = 0.0f;
uint8_t g_cur_screen = MU_RUI_SCREEN_NONE;
uint8_t g_prev_screen = MU_RUI_SCREEN_NONE;
float g_screen_trans_t = 1.0f;
float g_screen_sweep_age = 10.0f;
float g_screen_sweep_hold = 0.0f;   // the title's START exit holds the blade 80 ms, then clears in 180 ms
float g_screen_sweep_dur = gx::redesigned::motion::kSlow;
std::string g_start_key;             // under g_mutex: the key bound to START on a keyboard port 1
char g_draw_start_key[24] = {};      // the draw thread's copy
std::atomic<LogSink> g_log_sink{nullptr};
// The game published a snapshot of another schema (a stale game library): latched until a valid one
// arrives. Meanwhile the game is told only ENABLED, so it keeps publishing (and can clear the latch)
// but hides none of its own HUD or menus for an overlay that cannot draw them.
std::atomic<bool> g_snap_mismatch{false};

uint32_t game_mask(uint32_t mask) {
  return g_snap_mismatch.load(std::memory_order_relaxed) ? (mask & MU_RUI_FLAG_ENABLED) : mask;
}

// ---- The start screens' art and pick ----
// Synthetic art for tests (g_title_test_art 1): a figure-shaped alpha in a still, a bust and a stage of
// the bank's sizes, so every screen draws its full geometry without a disc.
ImTextureData* title_test_tex(int kind) {
  static std::unique_ptr<ImTextureData> t[3];
  if (!t[kind]) {
    static const int kW[3] = {512, 384, 1920}, kH[3] = {640, 384, 1080};
    auto tex = std::make_unique<ImTextureData>();
    tex->Create(ImTextureFormat_RGBA32, kW[kind], kH[kind]);
    unsigned char* px = (unsigned char*)tex->GetPixels();
    const int W = kW[kind], H = kH[kind];
    for (int y = 0; y < H; ++y) {
      for (int x = 0; x < W; ++x) {
        unsigned char* q = px + ((size_t)y * W + x) * 4;
        const float nx = (x - W * 0.5f) / (W * 0.36f), ny = (y - H * 0.55f) / (H * 0.44f);
        const bool in = kind == 2 || nx * nx + ny * ny < 1.0f;
        q[0] = (unsigned char)(80 + (x * 120) / W);
        q[1] = (unsigned char)(90 + (y * 100) / H);
        q[2] = 200;
        q[3] = in ? 255 : 0;
      }
    }
    t[kind] = std::move(tex);
  }
  return t[kind].get();
}

ImTextureData* title_still_src(int ck, bool draw) {
  if (g_title_test_art) return g_title_test_art == 1 ? title_test_tex(0) : nullptr;
  return g_assets.title_still(ck, draw);
}
ImTextureData* title_bust_src(int ck, bool draw) {
  if (g_title_test_art) return g_title_test_art == 1 ? title_test_tex(1) : nullptr;
  return g_assets.title_bust(ck, draw);
}
ImTextureData* title_stage_src(int icon, bool draw) {
  if (g_title_test_art) return g_title_test_art == 1 ? title_test_tex(2) : nullptr;
  return g_assets.title_stage(icon, draw);
}
bool title_available_src() { return g_title_test_art ? true : g_assets.title_art_available(); }

// The pick's first use: the art source, the test switch (MELEE_TEST_RUI_TITLE: that screen, a fixed
// seed; captures with MELEE_TEST_RUI_FIXED_DT and no switch show A), and a seed from the clock.
void title_picker_init() {
  if (g_title_picker_init) return;
  g_title_picker_init = true;
  namespace tl = gx::redesigned::menus::title;
  tl::ArtSource& a = tl::art();
  a.still = &title_still_src;
  a.bust = &title_bust_src;
  a.stage = &title_stage_src;
  a.available = &title_available_src;
  const int forced = tl::parse_screen(host::test_env::getenv("MELEE_TEST_RUI_TITLE"));
  const char* fixed = host::test_env::getenv("MELEE_TEST_RUI_FIXED_DT");
  const bool fixed_dt = fixed && *fixed == '1';
  if (forced >= 0) g_title_picker.forced = forced;
  else if (fixed_dt) g_title_picker.forced = (int)tl::Screen::A;
  if (const char* ff = host::test_env::getenv("MELEE_TEST_RUI_TITLE_FIGHTER"); ff && *ff)
    g_title_picker.forced_fighter = std::atoi(ff);
  g_title_picker.rng = (forced >= 0 || fixed_dt)
                           ? 0x5DEECE66Dull
                           : (uint64_t)std::chrono::steady_clock::now().time_since_epoch().count() * 0x9E3779B97F4A7C15ull + 1u;
}

// Each drawn frame, before the screens draw: the setting and the saved last screen in.
void title_options_in() {
  title_picker_init();
  g_title_picker.setting = std::clamp(g_title_setting.load(std::memory_order_relaxed), 0,
                                      (int)gx::redesigned::menus::title::kScreenCount);
  const int last_in = g_title_last_in.exchange(-2, std::memory_order_relaxed);
  if (last_in >= -1 && g_title_picker.last < 0) g_title_picker.last = last_in;
}

// After the screens drew: the pick ahead of the next visit (off the title), the screen shown out.
void title_frame(const MuRedesignedUiSnapshot& snap) {
  if (snap.screen != MU_RUI_SCREEN_MATCH && (snap.active_flags & MU_RUI_FLAG_TITLE))
    gx::redesigned::menus::title::tick(g_title_picker, snap.screen == MU_RUI_SCREEN_TITLE && g_menu_anim.title_active);
  g_title_last_out.store(g_title_picker.last, std::memory_order_relaxed);
}

// The fighter art prewarm, once per drawn frame after the screens drew (they poll their own art
// first and so get the frame's upload budget first). It starts on any screen but the select and a
// match, and never runs inside a match (the workers keep what they hold).
void art_prewarm_frame(const MuRedesignedUiSnapshot& snap) {
  static const bool killed = [] { const char* v = std::getenv("MELEE_RUI_NO_ART_PREWARM"); return v && *v == '1'; }();
  if (killed || gx::redesigned::assets::hd_assets_sync()) return;   // tests: art_prewarm_step_for_test
  if (snap.screen == MU_RUI_SCREEN_MATCH) return;
  if (!g_assets.art_prewarm_info().started) {
    if (snap.screen == MU_RUI_SCREEN_CSS) return;   // the select asks for its own art at once
    if (!g_assets.start_art_prewarm(gx::redesigned::motion::full())) return;
  }
  if (!g_assets.pump_art_prewarm()) return;
  if (LogSink sink = g_log_sink.load(std::memory_order_relaxed)) {
    const ArtPrewarmInfo i = g_assets.art_prewarm_info();
    char line[256];
    std::snprintf(line, sizeof line,
                  "redesigned ui: art prewarm done in %.2f s, select art ready in %.2f s (%d/%d busts, "
                  "%d/%d door stills, %d stocks, %d idle sheets; %d rendered, the rest from the disk cache)",
                  i.seconds, i.art_seconds, i.ready_busts, i.busts, i.ready_stills, i.stills, i.stocks, i.strips, i.rendered);
    sink(line);
  }
}

// Reads line-height/em (hhea ascent - descent / head.unitsPerEm) and cap-height/em (OS/2 sCapHeight
// / head.unitsPerEm) in one pass over a TrueType file so load_fonts() populates both without probing
// or baking a 100px glyph at draw time (Decision 18).
struct TtfMetrics {
  float em_scale = 1.0f;
  float cap_ratio = 0.0f;
};
TtfMetrics read_ttf_metrics(const std::string& path) {
  TtfMetrics m{};
  std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
  std::vector<unsigned char> d((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  auto u16 = [&](size_t o) { return o + 2 <= d.size() ? (int)((d[o] << 8) | d[o + 1]) : 0; };
  auto s16 = [&](size_t o) { const int v = u16(o); return v >= 0x8000 ? v - 0x10000 : v; };
  auto u32 = [&](size_t o) { return o + 4 <= d.size() ? ((size_t)d[o] << 24) | ((size_t)d[o + 1] << 16) | ((size_t)d[o + 2] << 8) | d[o + 3] : 0; };
  if (d.size() < 12) return m;
  const int tables = u16(4);
  size_t head = 0, hhea = 0, os2 = 0, os2_len = 0;
  for (int i = 0; i < tables; ++i) {
    const size_t rec = 12 + (size_t)i * 16;
    if (rec + 16 > d.size()) break;
    if (std::memcmp(&d[rec], "head", 4) == 0) head = u32(rec + 8);
    if (std::memcmp(&d[rec], "hhea", 4) == 0) hhea = u32(rec + 8);
    if (std::memcmp(&d[rec], "OS/2", 4) == 0) { os2 = u32(rec + 8); os2_len = u32(rec + 12); }
  }
  if (!head || !hhea) return m;
  const int upem = u16(head + 18);
  const int asc = s16(hhea + 4), desc = s16(hhea + 6);
  if (upem > 0 && asc - desc > 0) m.em_scale = (float)(asc - desc) / (float)upem;
  if (upem > 0 && os2 && os2_len >= 90 && u16(os2) >= 2) {
    const int cap = s16(os2 + 88);
    if (cap > 0) m.cap_ratio = (float)cap / (float)upem;
  }
  return m;
}

// ---- Test hooks (tools/rui_capture.py) ----
// MELEE_TEST_RUI_SNAP: forces display-only snapshot fields so the capture harness can show states a
// scripted match cannot reach on demand (the 0/60/120/180 legibility matrix, three-digit damage,
// stamina, a set score, every banner). Semicolon-separated `key=value`; lists are per port, comma
// separated, with "-" keeping the game's value. Only the overlay's copy of the snapshot changes.
//   dmg=0,60,120,180  stocks=4,4,1,0  cpu=0,0,1,1  teams=0,1,0,1  names=A,B,-,-  nana=37
//   stamina=150  timer=3725  hours=1  up=1  hide_pct=1  banner=game|time|sudden|complete|failure
//   winner=0  wteam=1  set=1,1,3  pauser=-1  pflags=7  zretry=1  nick=1  fade=1
//   banner_at=300   (the forced banner starts on the 300th match frame drawn; default the first)
//   hits=1:3@300,1:24@420   (port 1 takes +3 on the 300th match frame drawn, +24 on the 420th)
//   splash=3:0,9:1          (the stage select is shown as the online VS Splash of these two fighters,
//                            external kind:costume, left then right: its live fighters in a real run)
//   toast=warn|TITLE|body|0@200/p2|TITLE||1@200   (notifications pushed on that match frame, in order:
//                            tone signal|ok|warn|danger|frost|p1..p4, title, body, 1 = an A prompt)
struct TestHit { int port = 0, delta = 0; uint32_t at = 0; };
struct TestToast { std::string tone, title, body; bool prompt = false; uint32_t at = 0; bool done = false; };
struct TestSnapOverride {
  bool any = false;
  int dmg[4] = {-1, -1, -1, -1}, stocks[4] = {-1, -1, -1, -1}, cpu[4] = {-1, -1, -1, -1}, teams[4] = {-9, -9, -9, -9};
  std::string names[4];
  int nana = -1, stamina = 0, timer = -1, hours = -1, up = -1, hide_pct = -1, banner = -1, winner = -9, wteam = -9;
  int set_won[2] = {-1, -1}, set_best_of = -1, pauser = -9, pflags = -1, zretry = -1;
  int nick = -1, fade = -1;
  int splash[2][2] = {{-1, 0}, {-1, 0}};
  std::vector<TestHit> hits;
  std::vector<TestToast> toasts;
  uint32_t banner_start = 0, banner_at = 0;
  bool banner_seen = false;
  uint32_t match_frames = 0;   // match frames drawn since the override first applied
};

void split_list(const std::string& v, std::string (&out)[4]) {
  size_t i = 0, p = 0;
  while (i < 4) {
    const size_t c = v.find(',', p);
    out[i++] = v.substr(p, c == std::string::npos ? std::string::npos : c - p);
    if (c == std::string::npos) break;
    p = c + 1;
  }
}

void int_list(const std::string& v, int (&out)[4]) {
  std::string items[4];
  split_list(v, items);
  for (int i = 0; i < 4; ++i)
    if (!items[i].empty() && items[i] != "-") out[i] = std::atoi(items[i].c_str());
}

TestSnapOverride parse_test_override() {
  TestSnapOverride o;
  const char* env = host::test_env::getenv("MELEE_TEST_RUI_SNAP");
  if (!env || !*env) return o;
  o.any = true;
  const std::string all(env);
  size_t pos = 0;
  while (pos < all.size()) {
    const size_t end = all.find(';', pos);
    const std::string kv = all.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
    pos = end == std::string::npos ? all.size() : end + 1;
    const size_t eq = kv.find('=');
    if (eq == std::string::npos) continue;
    const std::string k = kv.substr(0, eq), v = kv.substr(eq + 1);
    const int iv = std::atoi(v.c_str());
    if (k == "dmg") int_list(v, o.dmg);
    else if (k == "stocks") int_list(v, o.stocks);
    else if (k == "cpu") int_list(v, o.cpu);
    else if (k == "teams") int_list(v, o.teams);
    else if (k == "names") {
      std::string items[4];
      split_list(v, items);
      for (int i = 0; i < 4; ++i) if (items[i] != "-") o.names[i] = items[i];
    } else if (k == "nana") o.nana = iv;
    else if (k == "stamina") o.stamina = iv;
    else if (k == "timer") o.timer = iv;
    else if (k == "hours") o.hours = iv;
    else if (k == "up") o.up = iv;
    else if (k == "hide_pct") o.hide_pct = iv;
    else if (k == "winner") o.winner = iv;
    else if (k == "wteam") o.wteam = iv;
    else if (k == "pauser") o.pauser = iv;
    else if (k == "pflags") o.pflags = iv;
    else if (k == "zretry") o.zretry = iv;
    else if (k == "nick") o.nick = iv;
    else if (k == "splash") {
      std::string items[4];
      split_list(v, items);
      for (int i = 0; i < 2; ++i) {
        if (items[i].empty()) continue;
        o.splash[i][0] = std::atoi(items[i].c_str());
        const size_t c = items[i].find(':');
        o.splash[i][1] = c == std::string::npos ? 0 : std::atoi(items[i].c_str() + c + 1);
      }
    }
    else if (k == "fade") o.fade = iv;
    else if (k == "banner_at") o.banner_at = (uint32_t)std::max(0, iv);
    else if (k == "hits") {
      size_t p = 0;
      while (p < v.size()) {
        const size_t c = v.find(',', p);
        const std::string item = v.substr(p, c == std::string::npos ? std::string::npos : c - p);
        TestHit h;
        if (std::sscanf(item.c_str(), "%d:%d@%u", &h.port, &h.delta, &h.at) == 3 && h.port >= 0 && h.port < 4) o.hits.push_back(h);
        if (c == std::string::npos) break;
        p = c + 1;
      }
    }
    else if (k == "toast") {
      size_t p = 0;
      while (p < v.size()) {
        const size_t c = v.find('/', p);
        const std::string item = v.substr(p, c == std::string::npos ? std::string::npos : c - p);
        const size_t at = item.rfind('@');
        TestToast t;
        t.at = at == std::string::npos ? 0u : (uint32_t)std::atoi(item.c_str() + at + 1);
        std::string fields[4];
        const std::string body = item.substr(0, at);
        size_t q = 0;
        for (int i = 0; i < 4; ++i) {
          const size_t bar = body.find('|', q);
          fields[i] = body.substr(q, bar == std::string::npos ? std::string::npos : bar - q);
          if (bar == std::string::npos) break;
          q = bar + 1;
        }
        t.tone = fields[0];
        t.title = fields[1];
        t.body = fields[2];
        t.prompt = fields[3] == "1";
        o.toasts.push_back(t);
        if (c == std::string::npos) break;
        p = c + 1;
      }
    }
    else if (k == "set") {
      int t[4] = {-1, -1, -1, -1};
      int_list(v, t);
      o.set_won[0] = t[0];
      o.set_won[1] = t[1];
      o.set_best_of = t[2];
    } else if (k == "banner") {
      o.banner = v == "time" ? MU_RUI_BANNER_TIME : v == "sudden" ? MU_RUI_BANNER_SUDDEN_DEATH : v == "ready" ? MU_RUI_BANNER_READY
               : v == "go" ? MU_RUI_BANNER_GO : v == "game" ? MU_RUI_BANNER_GAME : v == "complete" ? MU_RUI_BANNER_COMPLETE
               : v == "failure" ? MU_RUI_BANNER_FAILURE : -1;
    }
  }
  return o;
}

void apply_test_override(TestSnapOverride& o, MuRedesignedUiSnapshot& s) {
  if (o.any && o.splash[0][0] >= 0 && o.splash[1][0] >= 0 && s.screen == MU_RUI_SCREEN_SSS) {
    // The online VS Splash needs a matched online opponent; shown here over the stage select
    MuRuiRankedSet& rs = s.ranked_set;
    rs = MuRuiRankedSet{};
    rs.valid = 1;
    rs.player_count = 2;
    rs.picked_stage_kind = 0x1F;
    for (int i = 0; i < 2; ++i) {
      MuRuiRankedPlayer& p = rs.players[i];
      p.present = 1;
      p.port = (uint8_t)i;
      p.char_kind = (uint8_t)std::clamp(o.splash[i][0], 0, 25);
      p.costume = (uint8_t)std::clamp(o.splash[i][1], 0, 5);
      p.team = -1;
      p.rating = std::numeric_limits<float>::quiet_NaN();
      std::snprintf(p.name, sizeof p.name, "%s", i == 0 ? "PLAYER ONE" : "PLAYER TWO");
      std::snprintf(p.code, sizeof p.code, "%s", i == 0 ? "ONE#1" : "TWO#2");
    }
    s.screen = MU_RUI_SCREEN_VS_SPLASH;
    s.is_online = 1;
    s.stage_kind = 0x1F;
    s.active_flags |= MU_RUI_FLAG_VS_SPLASH;
    return;
  }
  if (!o.any || s.screen != MU_RUI_SCREEN_MATCH) return;
  ++o.match_frames;
  for (TestToast& t : o.toasts) {
    if (t.done || o.match_frames < t.at) continue;
    t.done = true;
    namespace ts = gx::redesigned::toasts;
    ts::ToastSpec spec;
    spec.title = t.title.c_str();
    spec.body = t.body.empty() ? nullptr : t.body.c_str();
    spec.has_prompt = t.prompt;
    spec.prompt_label = t.prompt ? "JOIN" : nullptr;
    char chip[8] = "";
    if (t.tone.size() == 2 && t.tone[0] == 'p' && t.tone[1] >= '1' && t.tone[1] <= '4') {
      spec.tone = ts::Tone::Port;
      spec.port = t.tone[1] - '1';
      std::snprintf(chip, sizeof chip, "P%c", t.tone[1]);
    } else {
      spec.tone = t.tone == "ok" ? ts::Tone::Ok : t.tone == "warn" ? ts::Tone::Warn : t.tone == "danger" ? ts::Tone::Danger
                : t.tone == "frost" ? ts::Tone::Frost : ts::Tone::Signal;
      std::snprintf(chip, sizeof chip, "%s", spec.tone == ts::Tone::Danger ? "ERROR" : "ONLINE");
      if (spec.tone == ts::Tone::Danger) spec.duration_sec = 0.0f;
    }
    spec.chip = chip;
    ts::push_global(spec);
  }
  for (int i = 0; i < 4; ++i) {
    auto& hp = s.hud_players[i];
    if (!hp.present) continue;
    if (o.dmg[i] >= 0) { hp.damage = (int16_t)o.dmg[i]; hp.damage_exact = (float)o.dmg[i]; hp.is_ko_respawning = 0; }
    for (const TestHit& h : o.hits)
      if (h.port == i && o.match_frames >= h.at) hp.damage = (int16_t)std::min(999, hp.damage + h.delta);
    if (o.stocks[i] >= 0) hp.stocks = (uint8_t)o.stocks[i];
    if (o.cpu[i] >= 0) { hp.is_cpu = (uint8_t)(o.cpu[i] ? 1 : 0); hp.cpu_level = o.cpu[i] ? 9 : 0; }
    if (o.teams[i] != -9) { hp.team = (int8_t)o.teams[i]; s.match_is_teams = 1; }
    if (!o.names[i].empty()) std::snprintf(hp.name, sizeof hp.name, "%s", o.names[i].c_str());
    if (o.stamina > 0) {
      s.hud_ext[i].hp_max = (int16_t)o.stamina;
      s.hud_ext[i].hp = (int16_t)std::max(0, o.stamina - (o.dmg[i] >= 0 ? o.dmg[i] : (int)hp.damage));
      hp.damage = s.hud_ext[i].hp;
    }
  }
  if (o.stamina > 0) { s.match_is_stamina = 1; s.match_is_stock = 0; }
  if (o.nana >= 0) { s.hud_players[0].nana_damage = (int16_t)o.nana; s.hud_pref_flags |= MU_RUI_HUD_PREF_NANA_PERCENT; }
  if (o.timer >= 0) { s.timer_seconds = o.timer; s.timer_enabled = 1; s.timer_hidden = 0; }
  if (o.hours >= 0) s.timer_shows_hours = (uint8_t)o.hours;
  if (o.up >= 0) s.timer_counts_up = (uint8_t)o.up;
  if (o.hide_pct > 0) s.hud_pref_flags |= MU_RUI_HUD_PREF_HIDE_PERCENTS;
  if (o.nick > 0) s.hud_pref_flags |= MU_RUI_HUD_PREF_PLAYER_NICKNAMES;
  if (o.fade > 0) s.hud_pref_flags |= MU_RUI_HUD_PREF_HUD_FADE;
  if (o.set_best_of >= 0) {
    s.set_best_of = (uint8_t)o.set_best_of;
    s.hud_ext[0].set_games_won = (uint8_t)std::max(0, o.set_won[0]);
    s.hud_ext[1].set_games_won = (uint8_t)std::max(0, o.set_won[1]);
  }
  if (s.match_paused) {
    if (o.pauser != -9) s.match_pauser = (int8_t)o.pauser;
    if (o.pflags >= 0) s.match_pause_flags = (uint8_t)o.pflags;
    if (o.zretry >= 0) s.match_pause_z_is_retry = (uint8_t)o.zretry;
  }
  if (o.banner >= 0 && o.match_frames >= o.banner_at) {
    // The forced banner counts its own frames from the first frame it is drawn.
    if (!o.banner_seen) { o.banner_seen = true; o.banner_start = s.frame_counter; }
    s.match_banner = (uint8_t)o.banner;
    s.match_banner_frame = (uint8_t)std::min<uint32_t>(255u, s.frame_counter - o.banner_start);
    if (o.winner != -9) s.match_winner_port = (int8_t)o.winner;
    if (o.wteam != -9) { s.match_winner_team = (int8_t)o.wteam; s.match_winner_port = -1; }
  }
}

void update_screen_transition(uint8_t screen, float dt) {
  if (screen != g_cur_screen) {
    const uint8_t prev = g_cur_screen;
    g_prev_screen = prev;
    g_cur_screen = screen;
    g_screen_trans_t = 0.0f;
    // Trigger Main Stage void-blade sweep on menu-class screen switches (DIRECTION 4.4).
    auto is_menu_class = [](uint8_t s) {
      return s == MU_RUI_SCREEN_TITLE || s == MU_RUI_SCREEN_MAIN_MENU ||
             s == MU_RUI_SCREEN_CSS || s == MU_RUI_SCREEN_SSS ||
             s == MU_RUI_SCREEN_RESULTS || s == MU_RUI_SCREEN_RANKED_SETUP ||
             s == MU_RUI_SCREEN_RANK_REVEAL || s == MU_RUI_SCREEN_VS_SPLASH ||
             s == MU_RUI_SCREEN_LOADING || s == MU_RUI_SCREEN_RULES || s == MU_RUI_SCREEN_NAME_ENTRY;
    };
    g_screen_sweep_age = (is_menu_class(prev) && is_menu_class(screen)) ? 0.0f : 10.0f;
    g_screen_sweep_hold = 0.0f;
    g_screen_sweep_dur = gx::redesigned::motion::kSlow;
    // START on the title (title audit 6.3): the title's last state rides over the main menu's first
    // 260 ms while its plate flies to the selected row; the blade holds for the press, then clears.
    g_menu_anim.title_exit_age = 10.0f;
    if (prev == MU_RUI_SCREEN_TITLE && screen == MU_RUI_SCREEN_MAIN_MENU && g_menu_anim.title_active) {
      g_menu_anim.title_exit_age = 0.0f;
      if (gx::redesigned::motion::full()) {
        g_screen_sweep_hold = gx::redesigned::menus::title::kExitPress;
        g_screen_sweep_dur = gx::redesigned::menus::title::kExitFly;
      }
    }
  } else {
    if (g_screen_trans_t < 1.0f) {
      g_screen_trans_t = std::min(1.0f, g_screen_trans_t + std::clamp(dt, 0.0f, 0.1f) * 5.5f);
    }
    if (g_screen_sweep_age < 10.0f) {
      g_screen_sweep_age += std::max(0.0f, dt);
    }
  }
}

void prewarm_frame(const MuRedesignedUiSnapshot& snap, ImVec2 pic_min, ImVec2 pic_max) {
  gx::redesigned::hud::Presentation pres;
  pres.layout = (gx::redesigned::hud::Layout)std::clamp(g_hud_layout.load(std::memory_order_relaxed), 0, 2);
  pres.size = (gx::redesigned::hud::Size)std::clamp(g_hud_size.load(std::memory_order_relaxed), 0, 1);
  pres.delta_chip = g_delta_chip.load(std::memory_order_relaxed);
  pres.colorblind_ports = g_colorblind_ports.load(std::memory_order_relaxed);
  pres.lens_fallback = g_lens_fallback.load(std::memory_order_relaxed);
  gx::redesigned::prewarm::frame(g_fonts, g_assets, snap, pic_min, pic_max, pres,
                                 g_replay_bar_h.load(std::memory_order_relaxed),
                                 g_widescreen_factor.load(std::memory_order_relaxed));
}

void render_snapshot_impl(const MuRedesignedUiSnapshot& snap, ImDrawList* dl,
                          ImVec2 pic_min, ImVec2 pic_max, float clock_t, float dt,
                          const std::string (&names)[4], const NetTelemetry& net,
                          ImVec2 win_min, ImVec2 win_max) {
  if (!dl || !snap.valid) return;
  const float w = pic_max.x - pic_min.x;
  const float h = pic_max.y - pic_min.y;
  if (w < 64.0f || h < 64.0f) return;

  update_screen_transition(snap.screen, dt);
  if (snap.screen != MU_RUI_SCREEN_MATCH) g_match.active = false;   // the next match starts fresh
  if (snap.screen != MU_RUI_SCREEN_TITLE) g_menu_anim.title_active = false;
  if (snap.screen != MU_RUI_SCREEN_MAIN_MENU) g_menu_anim.menu_active = false;
  if (snap.screen != MU_RUI_SCREEN_CSS) g_menu_anim.css_active = false;
  if (snap.screen != MU_RUI_SCREEN_SSS) g_menu_anim.sss_active = false;
  if (snap.screen != MU_RUI_SCREEN_LOADING) g_menu_anim.loading_active = false;
  if (snap.screen != MU_RUI_SCREEN_RESULTS) g_results.active = false;
  if (snap.screen != MU_RUI_SCREEN_RANKED_SETUP &&
      snap.screen != MU_RUI_SCREEN_RANK_REVEAL &&
      snap.screen != MU_RUI_SCREEN_VS_SPLASH) {
    g_ranked.active_screen = MU_RUI_SCREEN_NONE;
  }
  if (snap.screen != MU_RUI_SCREEN_RULES && snap.screen != MU_RUI_SCREEN_NAME_ENTRY) {
    gx::redesigned::rules_names::reset(g_rules_names);
  }

  const float u = std::clamp(std::min(h / 720.0f, w / 960.0f), 0.45f, 3.0f);
  const int layout_idx = std::clamp(g_hud_layout.load(std::memory_order_relaxed), 0, 2);
  const bool use_gutter_clip = (snap.screen == MU_RUI_SCREEN_MATCH &&
                                layout_idx == (int)gx::redesigned::hud::Layout::Gutter &&
                                (win_max.x - win_min.x) > w + 1.0f &&
                                (win_max.y - win_min.y) >= h - 1.0f);
  const ImVec2 clip_min = use_gutter_clip ? win_min : pic_min;
  const ImVec2 clip_max = use_gutter_clip ? win_max : pic_max;
  if (snap.screen != MU_RUI_SCREEN_MAIN_MENU) g_menu_anim.title_exit_age = 10.0f;
  g_menu_anim.title_exit_drawn = false;
  bool gutters = false;   // the title and the menus fill the window around the picture (title audit 6.1)

  dl->PushClipRect(clip_min, clip_max, true);
  switch (snap.screen) {
    case MU_RUI_SCREEN_TITLE:
      if (snap.active_flags & MU_RUI_FLAG_TITLE) {
        title_picker_init();
        gutters = gx::redesigned::menus::draw_title(dl, g_fonts, g_menu_anim, snap, pic_min, pic_max, u, clock_t, dt,
                                                    g_draw_start_key, g_title_picker);
      }
      break;
    case MU_RUI_SCREEN_MAIN_MENU:
      if (snap.active_flags & MU_RUI_FLAG_MENUS) {
        gutters = gx::redesigned::menus::draw_main_menu(dl, g_fonts, g_menu_anim, snap, pic_min, pic_max, u, clock_t, dt, net);
      }
      break;
    case MU_RUI_SCREEN_CSS:
      if (snap.active_flags & MU_RUI_FLAG_CSS) {
        gx::redesigned::menus::draw_css(dl, g_fonts, g_assets, g_menu_anim, snap, pic_min, pic_max, u, clock_t, dt, net);
      }
      break;
    case MU_RUI_SCREEN_SSS:
      if (snap.active_flags & MU_RUI_FLAG_SSS) {
        gx::redesigned::menus::draw_sss(dl, g_fonts, g_assets, g_menu_anim, snap, pic_min, pic_max, u, clock_t, dt);
      }
      break;
    case MU_RUI_SCREEN_LOADING:
      if (snap.active_flags & MU_RUI_FLAG_LOADING) {
        gx::redesigned::menus::draw_loading(dl, g_fonts, g_assets, g_menu_anim, snap, pic_min, pic_max, clock_t, dt);
      }
      break;
    case MU_RUI_SCREEN_RESULTS:
      if (snap.active_flags & MU_RUI_FLAG_RESULTS) {
        gx::redesigned::results::draw_results(dl, g_fonts, g_assets, g_results, snap, pic_min, pic_max, clock_t, dt);
      }
      break;
    case MU_RUI_SCREEN_RANKED_SETUP:
      if (snap.active_flags & MU_RUI_FLAG_RANKED_SETUP) {
        gx::redesigned::ranked::draw_ranked_setup(dl, g_fonts, g_assets, g_ranked, snap, pic_min, pic_max, clock_t, dt);
      }
      break;
    case MU_RUI_SCREEN_RANK_REVEAL:
      if (snap.active_flags & MU_RUI_FLAG_RANK_REVEAL) {
        gx::redesigned::ranked::draw_rank_reveal(dl, g_fonts, g_assets, g_ranked, snap, pic_min, pic_max, clock_t, dt);
      }
      break;
    case MU_RUI_SCREEN_VS_SPLASH:
      if (snap.active_flags & MU_RUI_FLAG_VS_SPLASH) {
        gx::redesigned::ranked::draw_vs_splash(dl, g_fonts, g_assets, g_ranked, snap, pic_min, pic_max, clock_t, dt);
      }
      break;
    case MU_RUI_SCREEN_RULES:
      if ((snap.active_flags & MU_RUI_FLAG_RULES) && snap.rules.valid) {
        gx::redesigned::rules_names::draw_rules(dl, g_fonts, g_rules_names, snap, pic_min, pic_max, clock_t, dt);
      }
      break;
    case MU_RUI_SCREEN_NAME_ENTRY:
      if ((snap.active_flags & MU_RUI_FLAG_NAME_ENTRY) && snap.name_entry.valid) {
        gx::redesigned::rules_names::draw_name_entry(dl, g_fonts, g_rules_names, snap, pic_min, pic_max, clock_t, dt);
      }
      break;
    case MU_RUI_SCREEN_MATCH:
      if (snap.active_flags & (MU_RUI_FLAG_HUD | MU_RUI_FLAG_PAUSE)) {
        gx::redesigned::hud::Presentation pres;
        pres.layout = (gx::redesigned::hud::Layout)layout_idx;
        pres.size = (gx::redesigned::hud::Size)std::clamp(g_hud_size.load(std::memory_order_relaxed), 0, 1);
        pres.delta_chip = g_delta_chip.load(std::memory_order_relaxed);
        pres.colorblind_ports = g_colorblind_ports.load(std::memory_order_relaxed);
        pres.lens_fallback = g_lens_fallback.load(std::memory_order_relaxed);
        pres.window_min = win_min;
        pres.window_max = win_max;
        pres.lens_stand_in = g_lens_missing.load(std::memory_order_relaxed);
        gx::redesigned::match::draw_match_screen(dl, g_fonts, g_assets, g_match, snap, names, pic_min, pic_max, dt, pres,
                                                 g_replay_bar_h.load(std::memory_order_relaxed),
                                                 g_widescreen_factor.load(std::memory_order_relaxed));
      }
      break;
    default:
      break;
  }
  if (snap.screen == MU_RUI_SCREEN_TITLE || snap.screen == MU_RUI_SCREEN_MAIN_MENU ||
      snap.screen == MU_RUI_SCREEN_CSS || snap.screen == MU_RUI_SCREEN_SSS) {
    gx::redesigned::menus::ms::draw_screen_sweep(dl, pic_min, pic_max, g_screen_sweep_age, g_screen_sweep_hold,
                                                 g_screen_sweep_dur);
  }
  // The title's START exit sits above the blade (it is the title's last state, not the menu's).
  if (snap.screen == MU_RUI_SCREEN_MAIN_MENU && (snap.active_flags & MU_RUI_FLAG_MENUS)) {
    gx::redesigned::menus::draw_title_exit(dl, g_fonts, g_menu_anim, snap, pic_min, pic_max, dt, g_draw_start_key);
  }
  if (gutters) gx::redesigned::menus::title::draw_gutters(dl, win_min, win_max, pic_min, pic_max);
  // Shared Main Stage toast stack (DIRECTION 6.14): top-right in menus/select, compact under timer in
  // match. HUD size Compact (spec 5): one-line blades in the top-right corner in a match, at most two,
  // and new ones wait while a match banner (READY, GO, GAME, ...) is on screen.
  {
    const gx::redesigned::theme::SwissGrid tg = gx::redesigned::theme::compute_swiss_grid(pic_min, pic_max);
    namespace ts = gx::redesigned::toasts;
    const bool in_match = snap.screen == MU_RUI_SCREEN_MATCH;
    const bool compact = in_match && g_hud_size.load(std::memory_order_relaxed) == 1;
    ts::Frame tf;
    tf.mode = !in_match ? ts::Mode::Menu : compact ? ts::Mode::MatchCompact : ts::Mode::Match;
    tf.hold_new = compact && snap.match_banner != MU_RUI_BANNER_NONE && !snap.match_paused;
    tf.expand_persistent = !compact || snap.match_paused != 0;
    ts::update_and_draw_global(dl, g_fonts, tg, dt, tf);
    gx::host_skin::note_toasts_drawn();   // host alerts may now go to the stack (host_skin.h)
    gx::host_skin::set_picture(pic_min, pic_max);
  }
  dl->PopClipRect();
}

}  // namespace

void set_flags(uint32_t mask) {
  g_flags.store(mask, std::memory_order_relaxed);
  gx::host_skin::set_active((mask & MU_RUI_FLAG_ENABLED) != 0u);   // the host overlays' Main Stage skin
  gx::live_view::set_host_flags(game_mask(mask));   // and the game's word (game_flags)
}

uint32_t flags() {
  return g_flags.load(std::memory_order_relaxed);
}

uint32_t screen_flags(const MuRedesignedUiSnapshot& snap, uint32_t host_flags) {
  // Whole screens (DIRECTION principle 8; live-3d L-A review X1): when the game runs the vanilla select
  // or stage select (MEX, the lobby, Squad Strike, the ranked animation, a console session, a join),
  // the overlay draws none of its own over it, whatever this seat's setting says.
  if ((snap.screen == MU_RUI_SCREEN_CSS || snap.screen == MU_RUI_SCREEN_SSS) && !snap.vanilla_suppressed)
    return host_flags & ~(MU_RUI_FLAG_CSS | MU_RUI_FLAG_SSS | MU_RUI_FLAG_LIVE3D | MU_RUI_FLAG_LIVE3D_STILL);
  // The native game owns the fallback for six-player matches and specialized menus.
  // Intersect their capabilities with the current host settings, preserving unrelated flags.
  uint32_t native_gated = 0u;
  switch (snap.screen) {
    case MU_RUI_SCREEN_MATCH: native_gated = MU_RUI_FLAG_HUD | MU_RUI_FLAG_PAUSE; break;
    case MU_RUI_SCREEN_MAIN_MENU: native_gated = MU_RUI_FLAG_MENUS; break;
    case MU_RUI_SCREEN_VS_SPLASH: native_gated = MU_RUI_FLAG_VS_SPLASH; break;
    default: break;
  }
  return host_flags & (~native_gated | snap.active_flags);
}

void live_door_rect_px(float ax, float ay, float bx, float by, float fb, int px[4]) {
  ImVec2 a, b;
  gx::redesigned::menus::live_rect(ImVec2(ax, ay), ImVec2(bx, by), fb, &a, &b, px);
}

bool live_door_current(bool locked, const MuRuiCssLive& live, int char_kind, int costume, int slot) {
  gx::live_view::View view;
  const bool have = gx::live_view::get(slot, &view);
  return gx::redesigned::menus::live_view_current(locked, live, char_kind, costume, view, have);
}

// The game's read, on the simulation thread at every mu_rui_*_active() call, in matches too: one atomic
// load (live-3d.md rule 5.13). The word is the seat's flags with the redraw bits and the give-up folded
// in by the live views wherever they change (live_view.h).
uint32_t game_flags() {
  const uint32_t w = gx::live_view::game_flags();
  return g_snap_mismatch.load(std::memory_order_relaxed) ? (w & MU_RUI_FLAG_ENABLED) : w;
}

bool snapshot_mismatch() { return g_snap_mismatch.load(std::memory_order_relaxed); }

static std::atomic<bool> g_live3d_wanted{false};
bool live3d_wanted() { return g_live3d_wanted.load(std::memory_order_relaxed); }

uint32_t effective_flags(const RenderOptions& options, bool clean_replay_active) {
  g_live3d_wanted.store(options.redesigned_ui && !clean_replay_active && options.redesigned_ui_select && options.redesigned_ui_live3d,
                        std::memory_order_relaxed);
  if (!options.redesigned_ui || clean_replay_active) return 0u;
  uint32_t mask = MU_RUI_FLAG_ENABLED;
  if (options.redesigned_ui_hud)    mask |= MU_RUI_FLAG_HUD;
  if (options.redesigned_ui_pause)  mask |= MU_RUI_FLAG_PAUSE;
  if (options.redesigned_ui_menus)  mask |= MU_RUI_FLAG_TITLE | MU_RUI_FLAG_MENUS |
                                            MU_RUI_FLAG_RESULTS | MU_RUI_FLAG_RANKED_SETUP |
                                            MU_RUI_FLAG_RANK_REVEAL | MU_RUI_FLAG_VS_SPLASH |
                                            MU_RUI_FLAG_RULES | MU_RUI_FLAG_NAME_ENTRY;
  if (options.redesigned_ui_select) mask |= MU_RUI_FLAG_CSS | MU_RUI_FLAG_SSS | MU_RUI_FLAG_LOADING;
  // The live 3D fighter (live-3d.md 7.1, 7.3): with the select, on a backend that resolves its copy,
  // unless switched off (ini, or MELEE_TEST_RUI_NO_LIVE3D=1 for the reference runs). The game adds the
  // session rules. Motion Reduced or Off holds the idle pose's first frame (DIRECTION 4.5).
  static const bool no_live3d = [] { const char* v = host::test_env::getenv("MELEE_TEST_RUI_NO_LIVE3D"); return v && *v == '1'; }();
  if (options.redesigned_ui_select && options.redesigned_ui_live3d && !no_live3d && gx::live_view::supported()) {
    mask |= MU_RUI_FLAG_LIVE3D;
    if (options.redesigned_ui_motion != 0) mask |= MU_RUI_FLAG_LIVE3D_STILL;
  }
  return mask;
}

void publish_snapshot(const MuRedesignedUiSnapshot* snapshot) {
  // The game and the host share mu_redesigned_ui.h; a snapshot of another schema (a stale game
  // library) has another size and layout, so it is dropped rather than read, and the game is told
  // to keep its own screens (g_snap_mismatch) instead of hiding them for a blank overlay.
  const bool mismatch = snapshot && snapshot->snapshot_version != MU_RUI_SNAPSHOT_VERSION;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!snapshot || mismatch) {
      g_live_snap.valid = 0;
      g_has_source_snap = false;
    } else {
      g_live_snap = *snapshot;
      g_has_source_snap = true;
      ++g_snap_generation;
    }
  }
  if (!snapshot) return;
  if (g_snap_mismatch.exchange(mismatch, std::memory_order_relaxed) == mismatch) return;
  gx::live_view::set_host_flags(game_mask(g_flags.load(std::memory_order_relaxed)));
  if (!mismatch) return;
  static std::atomic<bool> logged{false};
  if (logged.exchange(true)) return;
  if (LogSink sink = g_log_sink.load(std::memory_order_relaxed)) {
    char line[200];
    std::snprintf(line, sizeof line,
                  "redesigned ui: the game's snapshot is version %u, this host reads %u (a stale game "
                  "library?); the game keeps its own HUD and menus until they match",
                  (unsigned)snapshot->snapshot_version, (unsigned)MU_RUI_SNAPSHOT_VERSION);
    sink(line);
  }
}

void reset_source_snapshot() {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_live_snap = {};
  g_has_source_snap = false;
}

void publish_fallback_frame(const Frame& frame) {
  g_frame_sequence.store(frame.sequence, std::memory_order_relaxed);
  // Fallback path for Static Recomp (which does not push MuRedesignedUiSnapshot directly).
  const uint32_t f = g_flags.load(std::memory_order_relaxed);
  if (!(f & MU_RUI_FLAG_ENABLED)) return;
  // A game that publishes snapshots of another schema keeps its own HUD (g_snap_mismatch): no
  // fallback HUD over it.
  if (g_snap_mismatch.load(std::memory_order_relaxed)) return;
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_has_source_snap) return;

  MuRedesignedUiSnapshot snap{};
  snap.snapshot_version = MU_RUI_SNAPSHOT_VERSION;
  snap.active_flags = f;
  snap.frame_counter = (uint32_t)frame.sequence;
  snap.scene_major = frame.scene_major;
  snap.scene_minor = frame.scene_minor;
  snap.match_pauser = -1;
  snap.match_winner_port = -1;
  snap.match_winner_team = -1;
  snap.hud_stock_scale = 1.0f;
  snap.hud_damage_scale = 1.0f;

  bool any_player = false;
  for (int i = 0; i < 4; ++i) {
    const auto& hp = frame.hud_players[i];
    if (!hp.present) continue;
    any_player = true;
    auto& dst = snap.hud_players[i];
    dst.present = 1;
    dst.alive = 1;
    dst.char_kind = 0xFF;
    dst.team = (int8_t)hp.team;
    dst.stocks = (uint8_t)std::clamp(hp.stocks, 0, 99);
    dst.damage = (int16_t)std::max(0, hp.damage);
    dst.damage_exact = hp.percent > 0.0f ? hp.percent : (float)dst.damage;
    dst.hitstun = hp.stunned ? 1 : 0;
    dst.nana_damage = (int16_t)hp.nana_damage;
    dst.tag_x = hp.tag_x;
    dst.tag_y = hp.tag_y;
    dst.tag_visible = (hp.tag_visible && std::isfinite(hp.tag_x) && std::isfinite(hp.tag_y)) ? 1 : 0;
  }
  if (any_player) {
    snap.valid = 1;
    snap.screen = MU_RUI_SCREEN_MATCH;
    snap.match_active = 1;
    snap.match_is_stock = 1;
    snap.match_is_teams = (frame.hud_players[0].team >= 0) ? 1 : 0;
    snap.timer_hidden = 1;
  }
  g_live_snap = snap;
}

void set_online_names(const std::string names[4]) {
  std::lock_guard<std::mutex> lock(g_mutex);
  bool changed = false;
  for (int i = 0; i < 4; ++i) {
    const std::string& next = names ? names[i] : std::string();
    if (g_online_names[i] != next) {
      g_online_names[i] = next;
      changed = true;
    }
  }
  if (changed) ++g_names_gen;
}

void set_iso_path(const std::string& iso_path) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_iso_path != iso_path) {
    g_iso_path = iso_path;
    ++g_iso_gen;
  }
}

void set_disc_reader(DiscFileReader reader) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_disc_reader = std::move(reader);
  ++g_disc_reader_gen;
}

void set_replay_bar_height(float height_px) {
  g_replay_bar_h.store(std::max(0.0f, height_px), std::memory_order_relaxed);
}

float replay_bar_height() {
  return g_replay_bar_h.load(std::memory_order_relaxed);
}

void set_widescreen_factor(float factor) {
  g_widescreen_factor.store(std::clamp(factor, 0.5f, 4.0f), std::memory_order_relaxed);
}

float widescreen_factor() {
  return g_widescreen_factor.load(std::memory_order_relaxed);
}

void set_start_key_label(const char* label) {
  std::lock_guard<std::mutex> lock(g_mutex);
  std::string next;
  for (const char* p = label; p && *p && next.size() < 16; ++p) next.push_back((char)std::toupper((unsigned char)*p));
  g_start_key = next;
}

void set_net_telemetry(const NetTelemetry& telemetry) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_net_telemetry = telemetry;
  ++g_net_gen;
}

void set_coach_stats(const CoachStats& stats) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_coach_stats = stats;
}

CoachStats coach_stats() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_coach_stats;
}

NetTelemetry net_telemetry() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_net_telemetry;
}

bool pause_on_screen() { return g_pause_on_screen.load(std::memory_order_relaxed); }
uint8_t previous_screen() { return g_prev_screen; }
float screen_transition_t() { return gx::redesigned::motion::snap(g_screen_trans_t); }

void set_fonts(ImFont* display, ImFont* heading, ImFont* body, ImFont* mono) {
  gx::redesigned::prewarm::forget();
  gx::redesigned::theme::ink_reset(false);
  gx::redesigned::theme::Fonts f{};
  f.display = display;
  f.heading = heading;
  f.body = body;
  f.mono = mono;
  // Without the bundled faces every role falls back to these.
  f.bc600 = f.bc700 = heading ? heading : display;
  f.bc800 = f.bc900 = display;
  f.b500 = f.b600 = f.b700 = body;
  f.jb500 = f.jb700 = mono ? mono : body;
  g_fonts = f;
  gx::host_skin::set_fonts(g_fonts);
}

bool load_fonts(ImFontAtlas* atlas, const std::function<std::string(const char* file)>& resolve) {
  if (!atlas || !resolve) return false;
  auto add = [&](const char* file, bool display) -> ImFont* {
    const std::string path = resolve(file);
    if (path.empty() || !std::filesystem::exists(std::filesystem::u8path(path))) return nullptr;
    ImFontConfig cfg;
    // Display faces are drawn large and sheared: one sample per pixel keeps every glyph bitmap
    // 1:1 with its quad (the ink cache dilates those bitmaps).
    if (display) { cfg.OversampleH = 1; cfg.OversampleV = 1; }
    std::snprintf(cfg.Name, sizeof cfg.Name, "%s", file);
    ImFont* font = atlas->AddFontFromFileTTF(path.c_str(), 20.0f, &cfg);
    if (font) {
      const TtfMetrics m = read_ttf_metrics(path);
      gx::redesigned::theme::set_em_scale(font, m.em_scale);
      if (m.cap_ratio > 0.0f) gx::redesigned::theme::set_cap_ratio(font, m.cap_ratio);
    }
    return font;
  };
  gx::redesigned::theme::Fonts f{};
  f.bc600 = add("BarlowCondensed-SemiBold.ttf", true);
  f.bc700 = add("BarlowCondensed-Bold.ttf", true);
  f.bc800 = add("BarlowCondensed-ExtraBold.ttf", true);
  f.bc900 = add("BarlowCondensed-Black.ttf", true);
  f.b500 = add("Barlow-Medium.ttf", false);
  f.b600 = add("Barlow-SemiBold.ttf", false);
  f.b700 = add("Barlow-Bold.ttf", false);
  f.jb500 = add("JetBrainsMono-Medium.ttf", false);
  f.jb700 = add("JetBrainsMono-Bold.ttf", false);
  if (!f.bc700 || !f.bc800 || !f.b500 || !f.jb500) return false;
  if (!f.bc600) f.bc600 = f.bc700;
  if (!f.bc900) f.bc900 = f.bc800;
  if (!f.b600) f.b600 = f.b500;
  if (!f.b700) f.b700 = f.b600;
  if (!f.jb700) f.jb700 = f.jb500;
  // The pre-Main-Stage screens (menus.inl, until P2/P3) use the same faces.
  f.display = f.bc800;
  f.heading = f.bc700;
  f.body = f.b500;
  f.mono = f.jb500;
  gx::redesigned::theme::ink_reset(false);
  gx::redesigned::prewarm::forget();
  g_fonts = f;
  gx::host_skin::set_fonts(g_fonts);
  return true;
}

void set_presentation(int hud_layout, int motion_mode, bool delta_chip,
                      bool colorblind_ports, bool lens_fallback, int hud_size) {
  g_hud_layout.store(std::clamp(hud_layout, 0, 2), std::memory_order_relaxed);
  g_hud_size.store(std::clamp(hud_size, 0, 1), std::memory_order_relaxed);
  g_delta_chip.store(delta_chip, std::memory_order_relaxed);
  g_colorblind_ports.store(colorblind_ports, std::memory_order_relaxed);
  g_lens_fallback.store(lens_fallback, std::memory_order_relaxed);
  gx::redesigned::theme::set_colorblind_ports(colorblind_ports);
  gx::redesigned::theme::set_backend_lens_fallback(lens_fallback);
  gx::redesigned::motion::set_mode((gx::redesigned::motion::Mode)std::clamp(motion_mode, 0, 2));
}

void set_lens_picture_missing(bool missing) { g_lens_missing.store(missing, std::memory_order_relaxed); }

size_t mask_table_churn_for_test(int count, uint64_t* evicted) {
  for (int i = 0; i < count; ++i) gx::redesigned::theme::ring_warm(5.0f + 0.5f * (float)i, 9.0f + 0.5f * (float)i, 0);
  if (evicted) *evicted = gx::redesigned::theme::ink_detail::ring_tiles().evicted();
  return gx::redesigned::theme::ink_detail::ring_tiles().size();
}

void draw(ImVec2 picture_min, ImVec2 picture_max, float dt) {
  // Tests (MELEE_TEST_RUI_FIXED_DT=1, tools/rui_capture.py): every drawn frame advances the
  // animations by exactly 1/60 s, so hidden --fast captures land on the same animation frame.
  static const bool fixed_dt = [] { const char* v = host::test_env::getenv("MELEE_TEST_RUI_FIXED_DT"); return v && *v == '1'; }();
  if (fixed_dt) dt = 1.0f / 60.0f;
  g_assets.pump_retired();
  const uint32_t f = g_flags.load(std::memory_order_relaxed);
  if (!(f & MU_RUI_FLAG_ENABLED)) { g_pause_on_screen.store(false, std::memory_order_relaxed); return; }

  MuRedesignedUiSnapshot snap{};
  std::string iso;
  bool iso_dirty = false;
  DiscFileReader reader;
  uint64_t reader_gen = 0;
  bool reader_dirty = false;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    snap = g_live_snap;
    if (g_iso_gen != g_draw_iso_gen) {
      iso = g_iso_path;
      g_draw_iso_gen = g_iso_gen;
      iso_dirty = true;
    }
    if (g_disc_reader_gen != g_draw_reader_gen) {
      reader = g_disc_reader;
      reader_gen = g_disc_reader_gen;
      g_draw_reader_gen = g_disc_reader_gen;
      reader_dirty = true;
    }
    if (g_names_gen != g_draw_names_gen) {
      for (int i = 0; i < 4; ++i) g_draw_names[i] = g_online_names[i];
      g_draw_names_gen = g_names_gen;
    }
    if (g_net_gen != g_draw_net_gen) {
      g_draw_net = g_net_telemetry;
      g_draw_net_gen = g_net_gen;
    }
    std::snprintf(g_draw_start_key, sizeof g_draw_start_key, "%s", g_start_key.c_str());
  }
  // The disc sources go to the bank before any early return: their generations were taken above, so
  // a frame that drew nothing (the game posts its first snapshot a few frames after the reader is
  // set) would otherwise drop them for good and leave every picture on its stand-in.
  if (iso_dirty) g_assets.set_iso(iso);
  if (reader_dirty) g_assets.set_disc_reader(std::move(reader), reader_gen);
  if (!snap.valid) { g_pause_on_screen.store(false, std::memory_order_relaxed); return; }
  snap.active_flags = screen_flags(snap, f);
  static TestSnapOverride test_override = parse_test_override();
  apply_test_override(test_override, snap);
  g_pause_on_screen.store(snap.screen == MU_RUI_SCREEN_MATCH && (snap.active_flags & MU_RUI_FLAG_PAUSE) &&
                              (snap.match_paused || snap.match_is_training_pause),
                          std::memory_order_relaxed);

  g_clock += std::clamp(dt, 0.0f, 0.1f);

  ImDrawList* dl = ImGui::GetBackgroundDrawList();
  // The live fighter's views are wanted only while the select shows them (draw_css asks for their
  // sizes); anywhere else the backend lets all slot textures go.
  if (snap.screen != MU_RUI_SCREEN_CSS || !(snap.active_flags & MU_RUI_FLAG_LIVE3D)) {
    for (int slot = 0; slot < gx::live_view::kSlots; ++slot) gx::live_view::request(slot, 0, 0);
  }
  // MELEE_TEST_RUI_BUDGET=1: the overlay's CPU time (including the ink pass, F18) and vertex count
  // for every drawn frame (DIRECTION.md section 5), read back by tools/rui_capture.py.
  static const bool budget = [] { const char* v = host::test_env::getenv("MELEE_TEST_RUI_BUDGET"); return v && *v == '1'; }();
  const int vtx0 = dl->VtxBuffer.Size;
  const auto t0 = budget ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
  gx::redesigned::theme::ink_begin_frame(fixed_dt);
  const double ink_us = budget
      ? std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count()
      : 0.0;
  gx::redesigned::menus::live_door_debug() = {};   // draw_css fills it; a frame without the select shows nothing
  const ImVec2 disp = ImGui::GetIO().DisplaySize;
  const ImVec2 win_min(0.0f, 0.0f);
  const ImVec2 win_max = (disp.x > 64.0f && disp.y > 64.0f) ? disp : picture_max;
  title_options_in();
  render_snapshot_impl(snap, dl, picture_min, picture_max, g_clock, dt, g_draw_names, g_draw_net, win_min, win_max);
  // Match glyphs are rasterised while the overlay is on another screen (DIRECTION.md 3.2, round 3);
  // inside the measured time, so its cost shows on the frames that pay it.
  prewarm_frame(snap, picture_min, picture_max);
  // The title's wordmark glyphs, ahead of its first frame (and held while the menus are up).
  if (snap.screen != MU_RUI_SCREEN_MATCH && (snap.active_flags & MU_RUI_FLAG_TITLE))
    gx::redesigned::menus::title::prewarm(g_fonts, picture_min, picture_max, g_title_picker);
  title_frame(snap);
  art_prewarm_frame(snap);
  if (budget) {
    const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
    // One line per drawn frame: the simulation frame, what the overlay showed (the harness anchors
    // bursts on these events) and what it cost.
    const auto& h = snap.hud_players;
    int off_mask = 0;   // ports whose off-screen mark is up
    for (int i = 0; i < 4; ++i)
      if (h[i].present && (h[i].offscreen_edge != 0 || snap.hud_ext[i].lens_r > 0.0f)) off_mask |= 1 << i;
    int fade_mask = 0;   // plates lowered by HUD fade (review round 2, F13)
    for (int i = 0; i < 4; ++i)
      if (h[i].present && g_match.hud.plate[i].fade < 0.999f) fade_mask |= 1 << i;
    // The live fighter's lines (live-3d.md 6): its time on the simulation thread, the views resolved
    // this frame and their recording time, and what door 1 showed (tests read l3show and l3rect).
    // L-B step 0 adds the draw: l3draw (simulation thread, the camera callback with the decode of its
    // commands), l3rt (render thread, the commands between the slot's two tagged copies and the
    // resolve, last recorded frame), l3gpu (timestamps over the same spans, a few frames late; -1 none),
    // l3tok (tagged copies in this frame), l3seq (the view's sequence byte) and l3anim (playing).
    // The L-B0 review (M2) adds the frame's whole cost, so on minus off can be read from the line:
    // l3simf (the simulation thread's own work, without the hand-over), l3sub (the hand-over: the
    // frame queue's push, or the whole render when the renderer runs on the simulation thread), l3dec
    // (its GX decode outside the hand-over; inside l3simf) and l3rtf (the backend's
    // whole frame, overlay included), each the last completed frame's.
    int l3n = 0, l3tok = 0, l3rtd = 0;
    double l3res = 0.0, l3rt = 0.0, l3gpu = -1.0;
    gx::live_view::budget(&l3n, &l3res, &l3rt, &l3gpu, &l3tok, &l3rtd);
    const gx::live_view::FrameCost l3cost = gx::live_view::frame_cost();
    const auto& l3 = gx::redesigned::menus::live_door_debug();
    const bool l3css = snap.screen == MU_RUI_SCREEN_CSS;
    char line[704];
    std::snprintf(line, sizeof line,
                 "rui-budget seq=%llu screen=%u banner=%u bf=%u paused=%u tp=%u t=%d off=%d dmg=%d,%d,%d,%d stk=%d,%d,%d,%d us=%.1f ink=%.1f inkq=%zu vtx=%d fd=%d pw=%d pwg=%d lsi=%d"
                 " l3sim=%u l3n=%d l3res=%.1f l3show=%d l3kind=%d l3st=%d l3age=%d l3rect=%.0f,%.0f,%.0f,%.0f l3vk=%d"
                 " l3draw=%u l3rt=%.1f l3gpu=%.1f l3tok=%d l3seq=%d l3anim=%d l3rtd=%d"
                 " l3simf=%.1f l3sub=%.1f l3dec=%.1f l3rtf=%.1f\n",
                 (unsigned long long)g_frame_sequence.load(std::memory_order_relaxed), (unsigned)snap.screen,
                 (unsigned)snap.match_banner, (unsigned)snap.match_banner_frame, (unsigned)snap.match_paused,
                 (unsigned)snap.match_is_training_pause, (int)snap.timer_seconds, off_mask,
                 h[0].present ? (int)h[0].damage : -1, h[1].present ? (int)h[1].damage : -1,
                 h[2].present ? (int)h[2].damage : -1, h[3].present ? (int)h[3].damage : -1,
                 h[0].present ? (int)h[0].stocks : -1, h[1].present ? (int)h[1].stocks : -1,
                 h[2].present ? (int)h[2].stocks : -1, h[3].present ? (int)h[3].stocks : -1, us, ink_us,
                 gx::redesigned::theme::ink_pending(),
                 dl->VtxBuffer.Size - vtx0, fade_mask, gx::redesigned::prewarm::stats().done ? 1 : 0,
                 gx::redesigned::prewarm::stats().glyphs,
                 snap.screen == MU_RUI_SCREEN_MATCH && g_lens_missing.load(std::memory_order_relaxed) ? 1 : 0,
                 (unsigned)snap.live3d_sim_us, l3n, l3res,
                 l3css && l3.shown ? 1 : 0, l3css ? l3.kind : -1, l3css ? l3.state : 0,
                 l3css && l3.age != ~0u ? (int)std::min<uint32_t>(l3.age, 9999u) : -1, l3.x0, l3.y0, l3.x1, l3.y1,
                 l3css ? l3.view_kind : -1, (unsigned)snap.live3d_draw_us, l3rt, l3gpu, l3tok,
                 l3css ? l3.view_seq : -1, l3css ? l3.anim : -1, l3rtd, l3cost.sim_own_us, l3cost.sim_handover_us,
                 l3cost.sim_decode_us, l3cost.render_us);
    std::fputs(line, stderr);
    std::fflush(stderr);
  }
}

void shutdown() {
  gx::redesigned::assets::stop_hd_workers();   // joined (bounded) before the state they touch goes
  gx::redesigned::prewarm::forget();
  g_assets.clear(true);
  gx::redesigned::theme::ink_reset(true);
  gx::redesigned::theme::clear_font_metrics();
  gx::redesigned::match::reset(g_match);
  g_widescreen_factor.store(1.0f, std::memory_order_relaxed);
  std::lock_guard<std::mutex> lock(g_mutex);
  g_live_snap = {};
  g_has_source_snap = false;
  g_fonts = {};
  g_cur_screen = MU_RUI_SCREEN_NONE;
  g_prev_screen = MU_RUI_SCREEN_NONE;
  g_screen_trans_t = 1.0f;
  g_screen_sweep_age = 10.0f;
  g_screen_sweep_hold = 0.0f;
  g_screen_sweep_dur = gx::redesigned::motion::kSlow;
  g_start_key.clear();
  g_draw_start_key[0] = '\0';
  g_menu_anim = {};
  g_title_picker = {};
  g_title_picker_init = false;
  g_title_test_art = 0;
  g_title_last_out.store(-1, std::memory_order_relaxed);
  gx::redesigned::results::reset(g_results);
  gx::redesigned::ranked::reset(g_ranked);
  gx::redesigned::rules_names::reset(g_rules_names);
  gx::redesigned::toasts::clear_global();
  g_draw_iso_gen = ~0ull;
  g_draw_reader_gen = ~0ull;
  g_draw_names_gen = ~0ull;
  g_draw_net_gen = ~0ull;
  g_draw_net = {};
  for (int i = 0; i < 4; ++i) g_draw_names[i].clear();
}

int css_door_names_cut_for_test(ImVec2 picture_min, ImVec2 picture_max, char* first_cut, size_t first_cut_size) {
  namespace th = gx::redesigned::theme;
  if (first_cut && first_cut_size) first_cut[0] = 0;
  const th::SwissGrid g = th::compute_menu_grid(picture_min, picture_max);
  const float u = g.u;
  // draw_css's door row: four doors across the select's width
  const float cw = (g.safe_x1 - g.select_margin) - (g.safe_x0 + g.select_margin);
  const float dgap = (g.is_narrow ? 16.0f : 20.0f) * u;
  const float door_w = (cw - 3.0f * dgap) * 0.25f;
  int cut = 0;
  for (int k = 0; k < 26; ++k) {
    const char* name = th::fighter_info(k).upper_name;
    char out[40];
    const th::Type t = gx::redesigned::menus::ms::door_name_type(g_fonts, u, g.is_narrow, door_w, name, out, sizeof out);
    const float lean = t.slant ? th::cap_height(t.font, t.px) * th::kTanSlant : 0.0f;
    // drawn from 22u in, with its (5, 5)u shadow and the slant's lean: inside the door's far edge
    const float right = 22.0f * u + gx::redesigned::menus::ms::measure_type(t, out) + 5.0f * u + lean;
    if (std::strcmp(out, name) != 0 || right > door_w) {
      if (!cut && first_cut) std::snprintf(first_cut, first_cut_size, "%s -> %s", name, out);
      ++cut;
    }
  }
  return cut;
}

float css_roster_overflow_for_test(ImVec2 picture_min, ImVec2 picture_max) {
  const gx::redesigned::theme::SwissGrid g = gx::redesigned::theme::compute_menu_grid(picture_min, picture_max);
  const gx::redesigned::menus::ms::CssRoster r = gx::redesigned::menus::ms::css_roster(g);
  // Nine tiles on the top rows; the last row is seven fighters and Random from its inset.
  const float right = std::max(r.x1, r.x0 + r.row_inset + 8.0f * r.tw + 7.0f * r.tg);
  return right - (g.safe_x1 - g.select_margin);
}

void draw_snapshot_for_test(const MuRedesignedUiSnapshot& snapshot, ImDrawList* draw_list,
                            ImVec2 picture_min, ImVec2 picture_max, float time_sec, float dt) {
  g_assets.pump_retired();
  std::string iso;
  DiscFileReader reader;
  uint64_t reader_gen = 0;
  NetTelemetry net{};
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    iso = g_iso_path;
    reader = g_disc_reader;
    reader_gen = g_disc_reader_gen;
    net = g_net_telemetry;
  }
  g_assets.set_iso(iso);
  g_assets.set_disc_reader(std::move(reader), reader_gen);
  gx::redesigned::theme::ink_begin_frame(true);
  std::string empty_names[4];
  const ImVec2 disp = ImGui::GetIO().DisplaySize;
  const ImVec2 win_min(0.0f, 0.0f);
  const ImVec2 win_max = (disp.x > 64.0f && disp.y > 64.0f) ? disp : picture_max;
  render_snapshot_impl(snapshot, draw_list, picture_min, picture_max, time_sec, dt, empty_names, net, win_min, win_max);
}

void set_results_tab_for_test(int tab) { g_results.tab = tab == 1 ? 1 : 0; }

bool plate_bounds_for_test(int port, ImVec2* min, ImVec2* max) {
  if (port < 0 || port >= 4 || !g_match.active) return false;
  const auto& ps = g_match.hud.plate[port];
  if (!ps.seen) return false;
  if (min) *min = ps.bounds_min;
  if (max) *max = ps.bounds_max;
  return true;
}

bool plate_anim_for_test(int port, int* damage, int* chip_total, float* hit_age, float* slash_age) {
  if (port < 0 || port >= 4 || !g_match.active) return false;
  const auto& ps = g_match.hud.plate[port];
  if (!ps.seen) return false;
  if (damage) *damage = ps.damage;
  if (chip_total) *chip_total = ps.chip_total;
  if (hit_age) *hit_age = ps.hit_age;
  if (slash_age) *slash_age = ps.slash_age;
  return true;
}

bool title_exit_plate_for_test(ImVec2* min, ImVec2* max) {
  if (!g_menu_anim.title_exit_drawn) return false;
  if (min) *min = g_menu_anim.title_exit_plate_min;
  if (max) *max = g_menu_anim.title_exit_plate_max;
  return true;
}

bool menu_row_plate_for_test(ImVec2* min, ImVec2* max) {
  if (!g_menu_anim.ms_row.valid) return false;
  if (min) *min = g_menu_anim.ms_row.plate_min;
  if (max) *max = g_menu_anim.ms_row.plate_max;
  return true;
}

void reset_match_for_test() { gx::redesigned::match::reset(g_match); }

void set_title_options(int screen_setting, int last_shown) {
  g_title_setting.store(std::clamp(screen_setting, 0, (int)gx::redesigned::menus::title::kScreenCount),
                        std::memory_order_relaxed);
  static std::atomic<bool> last_taken{false};
  if (!last_taken.exchange(true, std::memory_order_relaxed)) {
    const int last = (last_shown >= 0 && last_shown < (int)gx::redesigned::menus::title::kScreenCount) ? last_shown : -1;
    g_title_last_in.store(last, std::memory_order_relaxed);
    g_title_last_out.store(last, std::memory_order_relaxed);
  }
}

int title_last_shown() { return g_title_last_out.load(std::memory_order_relaxed); }

const char* title_screen_name(int screen) { return gx::redesigned::menus::title::screen_name(screen); }

void set_title_test_art_for_test(int mode) {
  title_picker_init();
  g_title_test_art = std::clamp(mode, 0, 2);
  g_title_picker.have_next = false;
  g_title_picker.pool_age = 1000;
}

void force_title_screen_for_test(int screen) {
  title_picker_init();
  g_title_picker.forced = (screen >= 0 && screen < (int)gx::redesigned::menus::title::kScreenCount) ? screen : -1;
  g_title_picker.have_next = false;
  g_menu_anim.title_active = false;   // the next title frame starts a new visit
}

void set_title_setting_for_test(int setting) {
  title_picker_init();
  g_title_setting.store(setting, std::memory_order_relaxed);
  g_title_picker.setting = std::clamp(setting, 0, (int)gx::redesigned::menus::title::kScreenCount);
  g_title_picker.have_next = false;
}

int title_screen_shown_for_test() { return g_menu_anim.title_active ? (int)g_menu_anim.title_visit.screen : -1; }

int title_picks_for_test(int n, uint64_t seed, int last, int* out) {
  title_picker_init();
  namespace tl = gx::redesigned::menus::title;
  tl::Picker p;
  p.rng = seed ? seed : 1u;
  p.last = last;
  p.setting = g_title_picker.setting;
  int i = 0;
  for (; i < n; ++i) {
    p.pool_age = 1000;
    tl::tick(p, false);   // off the title: plan the next visit
    out[i] = tl::begin_visit(p).screen;
  }
  return i;
}
int results_tab_for_test() { return g_results.tab; }

void set_log_sink(LogSink sink) { g_log_sink.store(sink, std::memory_order_relaxed); }

ArtPrewarmInfo art_prewarm_info() { return g_assets.art_prewarm_info(); }

bool art_prewarm_step_for_test(bool strips) {
  std::string iso;
  DiscFileReader reader;
  uint64_t reader_gen = 0;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    iso = g_iso_path;
    reader = g_disc_reader;
    reader_gen = g_disc_reader_gen;
  }
  g_assets.set_iso(iso);
  g_assets.set_disc_reader(std::move(reader), reader_gen);
  g_assets.pump_retired();
  if (!g_assets.art_prewarm_info().started) g_assets.start_art_prewarm(strips);
  g_assets.pump_art_prewarm();
  return g_assets.art_prewarm_info().done;
}

float art_fade_alpha_for_test(double started, double now) {
  return gx::redesigned::assets::art_fade_alpha(started, now, !gx::redesigned::motion::full());
}

bool prewarm_step_for_test(const MuRedesignedUiSnapshot& snapshot, ImVec2 picture_min, ImVec2 picture_max) {
  gx::redesigned::theme::ink_begin_frame(true);
  prewarm_frame(snapshot, picture_min, picture_max);
  return gx::redesigned::prewarm::stats().done;
}

}  // namespace gx::redesigned_ui
