// Thin host adapter for the optional Redesigned UI refresh (ui_sources/redesigned/).
// Pure presentation: never modifies game memory or simulation state. Safe online & in replays.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "../abi/mu_redesigned_ui.h"
#include "imgui.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace gx {
struct Frame;
struct RenderOptions;

namespace redesigned_ui {

// Optional disc/VFS file reader callback (returns full file bytes for e.g. "IfAll.usd",
// "MnSlChr.usd", "MnSlMap.usd" from active ISO/RVZ/WIA/ModOverlay/CosmeticMods).
using DiscFileReader = std::function<std::vector<uint8_t>(const char* filename)>;

// Live flag bitmask (MU_RUI_FLAG_*), queried by the Source Port game DLL via MuHostApi.
void set_flags(uint32_t mask);
uint32_t flags();
// flags() plus what the game asks of the live fighter's views this frame (MU_RUI_FLAG_LIVE3D_REDRAW0
// << slot for a still model the host holds no current picture of). This is what the game reads.
uint32_t game_flags();
// True while the game's last snapshot was of another schema (MU_RUI_SNAPSHOT_VERSION): game_flags()
// then carries only MU_RUI_FLAG_ENABLED, so the game keeps its own HUD and menus.
bool snapshot_mismatch();

// The flags the overlay draws a snapshot with: the host's, less the select screens' own when the game
// says it runs the vanilla screen there (snapshot vanilla_suppressed 0: MEX, lobby, console session).
uint32_t screen_flags(const MuRedesignedUiSnapshot& snap, uint32_t host_flags);

// Tests (menus.inl): the live fighter's rectangle in whole screen pixels for a portrait rectangle in
// overlay units drawn at scale fb, and whether the door shows the live view (live-3d.md 3.1 C).
void live_door_rect_px(float ax, float ay, float bx, float by, float fb, int px[4]);
bool live_door_current(bool locked, const MuRuiCssLive& live, int char_kind, int costume, int slot);

// Computes the effective MU_RUI_FLAG_* mask from RenderOptions + Clean Replays suppression.
uint32_t effective_flags(const RenderOptions& options, bool clean_replay_active);
// "Live 3D fighters" is on with the redesigned select (set by effective_flags): the doors animate the host's own GPU
// fighter whenever the game's view of it is not there (another graphics backend, DLSS, frame generation, ...).
bool live3d_wanted();

// Called from the game thread (Source Port MuHostApi.redesigned_ui_snapshot). Thread-safe.
void publish_snapshot(const MuRedesignedUiSnapshot* snapshot);

// Resets Source Port snapshot dominance (allows Static Recomp fallback if switching modes).
void reset_source_snapshot();

// Fallback HUD publisher for Static Recomp frames when no Source Port snapshot is active.
void publish_fallback_frame(const Frame& frame);

// Supplies optional player names (e.g. online tags) for the 4 match HUD ports.
void set_online_names(const std::string names[4]);

// Host-side live netplay telemetry for Online Menu Player Card, Matchmaking Console, Online CSS,
// and in-match status strip (DIRECTION.md 6.4, 6.6, 6.15, 7). Pure display; never affects sync.
enum class NetStability : uint8_t {
  Good = 0,
  Warn = 1,
  Unstable = 2,
};

struct NetTelemetry {
  bool valid = false;
  int ping_ms = -1;
  int input_delay_frames = -1;
  int rollback_frames = 0;
  NetStability stability = NetStability::Good;
  int sets_won_today = -1;
  int sets_lost_today = -1;
  float rank_progress = -1.0f;       // [0..1] progress to next tier (< 0 when unknown)
  float last_rating_delta = 0.0f;    // last set RP/rating delta
  bool has_last_rating_delta = false;
  int queue_elapsed_sec = -1;        // >= 0 formats "IN M:SS"
  int opp_ping_ms = -1;
  float opp_rating = 0.0f;
  bool has_opp_rating = false;
  std::string region;                // e.g. "NA EAST"
  std::string rank_floor_label;      // e.g. "GOLD II · 1598"
  std::string rank_ceil_label;       // e.g. "GOLD III · 1668"
  std::string opp_rank_label;        // e.g. "PLATINUM I"
  std::string opp_code;              // e.g. "NOVA#404"
};

void set_net_telemetry(const NetTelemetry& telemetry);
NetTelemetry net_telemetry();

// Replay Coach counts per port (host/replay_coach.h: the frame data the game measured) for the Results
// screen's ADVANCED tab (DIRECTION.md 6.12). Host-fed, pure display; `valid` false shows placeholders.
struct CoachStats {
  bool valid = false;
  int lcancel_hit[4] = {}, lcancel_total[4] = {};   // aerial landings L-cancelled in time / all
  int tech_hit[4] = {}, tech_total[4] = {};         // techs made / tech chances
  int unsafe[4] = {}, punished[4] = {};             // unsafe hits on shield / of those, punished
};
void set_coach_stats(const CoachStats& stats);
CoachStats coach_stats();

// Configures the Melee NTSC 1.02 ISO path so fighter portraits, stock icons, and stage
// previews can be decoded directly from the player's own disc at runtime (standalone fallback).
void set_iso_path(const std::string& iso_path);

// Registers a host VFS/RVZ/mod disc-file reader callback (preferred over direct ISO fopen).
void set_disc_reader(DiscFileReader reader);

// Optional log line sink (one line, no trailing newline) the host registers: the overlay reports
// rare events through it (the fighter art prewarm completing). nullptr: nothing is logged.
using LogSink = void (*)(const char* line);
void set_log_sink(LogSink sink);

// The fighter art prewarm (assets.inl DiscAssetBank): once per disc source, while the overlay is on
// a screen other than the select or a match, every roster bust, door still (costume 0) and stock
// icon is requested in the background so the select opens with its art ready.
// MELEE_RUI_NO_ART_PREWARM=1 turns it off; synchronous test runs (MELEE_TEST_RUI_HD_SYNC=1) leave
// it to art_prewarm_step_for_test.
struct ArtPrewarmInfo {
  bool started = false;
  bool done = false;
  int busts = 0, stills = 0, stocks = 0, strips = 0;   // planned, by kind (strips: idle sheets)
  int total = 0;          // planned requests
  int issued = 0;         // requests made so far
  int pending = 0;        // requests whose art is still on a worker or waiting for an upload
  int rendered = 0;       // 3D renders made (the rest came from the disk cache or overrides)
  int ready_busts = 0;    // at completion: busts and stills holding their HD art
  int ready_stills = 0;
  double art_seconds = 0.0;   // start to every bust and still ready (the stocks and sheets may go on)
  double seconds = 0.0;       // start to completion
};
ArtPrewarmInfo art_prewarm_info();

// Reports current replay scrubber bar height in pixels so bottom HUD lifts cleanly above it.
void set_replay_bar_height(float height_px);
float replay_bar_height();

// Reports True Widescreen horizontal stretch ratio (1.0f for 4:3, ~1.333f for 16:9) so
// over-fighter & off-screen tags map Melee's 4:3 screen coordinates accurately.
void set_widescreen_factor(float factor);
float widescreen_factor();

// True while the Redesigned UI is drawing a match pause (the VS pause or the Training menu): host
// overlays that would sit on it (the practice hint) stand aside (review round 2, ruling 3).
bool pause_on_screen();

// Returns current screen transition state (0..1 eased progress since last screen switch).
uint8_t previous_screen();
float screen_transition_t();

// Loads the bundled Main Stage faces (Barlow Condensed, Barlow, JetBrains Mono; SIL OFL 1.1) into
// `atlas`. `resolve` maps a file name such as "Barlow-Medium.ttf" to its path. Returns false when
// a required face is missing (call set_fonts() with fallbacks then).
bool load_fonts(ImFontAtlas* atlas, const std::function<std::string(const char* file)>& resolve);

// Fallback faces when the bundled fonts are missing: every role maps onto these four.
void set_fonts(ImFont* display, ImFont* heading, ImFont* body, ImFont* mono);

// Presentation settings from F1 Settings > Customize > Redesigned UI: HUD layout (0 centre console,
// 1 classic columns, 2 4:3 pillarbox gutter), Motion (0 full, 1 reduced, 2 off), damage delta chip,
// colour-blind safe port palette, off-screen lens stock-disc fallback, and HUD size (0 Standard,
// 1 Compact: two-row plates, a smaller timer and one-line notifications in the top-right corner).
void set_presentation(int hud_layout, int motion_mode, bool delta_chip,
                      bool colorblind_ports = false, bool lens_fallback = false, int hud_size = 0);

// The renderer will not draw the game's off-screen lens picture this frame (its pipeline is still
// being built): the overlay fills the ring with its stand-in (DIRECTION.md 6.10). Set before the
// overlay is built for the frame (review round 5, H29).
void set_lens_picture_missing(bool missing);

// Tests: asks the mask table (ink.inl RingTiles) for `count` masks of distinct radii; returns how many
// it holds after, and through `evicted` how many it has let go so far (review round 5, H30).
size_t mask_table_churn_for_test(int count, uint64_t* evicted);

// Draws the active Redesigned UI layer into the background ImGui draw list inside
// [picture_min, picture_max]. Safe to call every frame (no-op when disabled or inactive).
void draw(ImVec2 picture_min, ImVec2 picture_max, float dt);

// The key bound to START when a keyboard feeds port 1 ("Enter"), so the title's prompt names it
// ("PRESS ENTER"); empty or nullptr: the prompt says PRESS START (title audit 6.2).
void set_start_key_label(const char* label);

// The start screen (F1 Settings > Customize > Redesigned UI > Title screen): 0 Random (a different screen
// on each visit of the title, never the same twice in a row), else the screen + 1 (1 Round 2, 2 Classic,
// 3 Blade cut, 4 Challenger, 5 Roster wall, 6 Now on stage). `last_shown` (the saved
// redesigned_ui_title_last, -1 none) is taken in once, on the first call. Safe to call every frame.
void set_title_options(int screen_setting, int last_shown);
// The last start screen shown (0..5, -1 none), for the settings file.
int title_last_shown();
// A start screen's name for the settings ("Round 2", "Classic", ...).
const char* title_screen_name(int screen);

// Releases cached GPU textures and resets state (called when ImGui context shuts down).
void shutdown();

// Direct test helpers (used by port/tests/redesigned_ui_test.cpp).
void draw_snapshot_for_test(const MuRedesignedUiSnapshot& snapshot, ImDrawList* draw_list,
                            ImVec2 picture_min, ImVec2 picture_max, float time_sec, float dt);
// One step of the match glyph prewarm, as draw() runs it on a frame outside a match; true once the
// prewarm has nothing left to do (DIRECTION.md 3.2, round 3).
bool prewarm_step_for_test(const MuRedesignedUiSnapshot& snapshot, ImVec2 picture_min, ImVec2 picture_max);
// Starts the art prewarm when it has not started (in any mode; `strips`: also the idle sheets, never
// in a synchronous run) and runs one frame's step of it. True once it has completed.
bool art_prewarm_step_for_test(bool strips);
// The cross-fade alpha art that became ready at `started` has at `now` under the current Motion
// setting (0 -> 1 over 150 ms with Motion Full; 1 at once with Reduced or Off).
float art_fade_alpha_for_test(double started, double now);
// Selects the Results screen's SUMMARY (0) or ADVANCED (1) tab while it is active, for previews.
void set_results_tab_for_test(int tab);
// The screen bounds the last match frame gave a port's plate (HUD fade, pause brackets); false when
// that port has no plate in the current match.
bool plate_bounds_for_test(int port, ImVec2* min, ImVec2* max);
// A port's plate animation state after the last match frame: the damage it holds, the delta chip's
// total, and the time since the last hit and the last stock slash (10 s when none). False when that
// port has no plate.
bool plate_anim_for_test(int port, int* damage, int* chip_total, float* hit_age, float* slash_age);
// Starts the next match frame from a fresh match state (plates, banners, pause).
void reset_match_for_test();
int results_tab_for_test();   // the tab the last results frame drew (0 SUMMARY, 1 ADVANCED)
// The title's START exit as last drawn: true while it runs (Full: 260 ms, Reduced: 80 ms) with the
// flying plate's rect; false once the main menu's own plate has taken over.
bool title_exit_plate_for_test(ImVec2* min, ImVec2* max);
// The main menu's selection plate where it rests on the selected row (the exit's landing rect).
bool menu_row_plate_for_test(ImVec2* min, ImVec2* max);
// The character select's four doors on this picture: how many fighters' door names would not show
// whole (cut with an ellipsis, or wider than the door); the first such name to `first_cut`.
int css_door_names_cut_for_test(ImVec2 picture_min, ImVec2 picture_max, char* first_cut, size_t first_cut_size);
// The character select's roster on this picture: how far (pixels) its widest row reaches past the
// select's right margin (zero or less: every tile shows whole).
float css_roster_overflow_for_test(ImVec2 picture_min, ImVec2 picture_max);
// The start screens' art for tests: 0 the disc asset bank, 1 synthetic art all in, 2 art available but
// none in (the art screens are out of the pool; a forced art screen falls back).
void set_title_test_art_for_test(int mode);
// The next title visit shows `screen` (0 A .. 5 E; -1: the pick); the next title frame starts a visit.
void force_title_screen_for_test(int screen);
// The F1 setting as set_title_options gives it (0 Random, else the screen + 1), taken now.
void set_title_setting_for_test(int setting);
// The screen the title visit on screen shows (0..5), -1 when the title is not up.
int title_screen_shown_for_test();
// `n` title visits in a row as the pick makes them (seeded, starting after `last`), with the current
// test art and setting; the screens to `out`. Returns n.
int title_picks_for_test(int n, uint64_t seed, int last, int* out);

}  // namespace redesigned_ui
}  // namespace gx
