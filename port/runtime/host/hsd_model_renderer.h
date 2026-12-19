// Host-side 3D HSD (.dat) model and stage renderer for crisp high-resolution UI art.
//
// Renders posed fighter bust icons (256x256), posed fighter hero portraits (512x640), and
// 3D stage establishing previews (1280x720 / 480x270) directly from the player's own disc
// (PlXxNr.dat + PlXx.dat + PlXxDViWaitAJ.dat and GrXx.dat) on host worker threads with
// zero game simulation thread cost, zero netplay/heap impact, and full backend compatibility.
// Every archive read is bounds-checked; malformed or hostile files fail cleanly.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace host::hsd_render {

// Monotonic cache version; bump whenever visual output (lighting, framing, shading) improves
// so persistent disk caches automatically regenerate.
constexpr uint32_t kRendererCacheVersion = 14u;  // 14: honour fighter mesh face culling
// 13: G&W bust is a head-and-shoulders profile like the cast, Mewtwo bust faces the camera; 12: G&W lit through form normals, no LCD panel; busts re-measured (eye line 0.36, same head size, du), new door idles; 11: idle loops run tick by tick (true speed, continuous dynamics, up to 48 frames); 10: stages draw the models the match opens on (no background transitions); 9: G&W bust is his whole figure; 8: G&W bust on an LCD panel; 7: bust poses + same-size heads; 6: portraits to the knees; 5: still = loop frame 0
uint32_t renderer_cache_version();

// Removes from the Redesigned UI's HD render cache dir the files an earlier renderer version wrote
// (never read again: their names carry _v<version>_), and leftover .tmp.<n> files of an interrupted
// write older than an hour. Only names of the cache's own pattern are touched:
//   (icon|portrait|stage|anim)_<name>_v<N>_<16 hex>.png[.fps|.tmp.<n>]
// Never recursive; any error leaves a file in place. Returns the number of files removed.
size_t prune_render_cache(const std::filesystem::path& dir, uint32_t current_version);
// The version a cache file name carries, or -1 when the name is not of the cache's pattern
// (`is_tmp` set for a .tmp.<n> leftover). Exposed for tests.
int64_t render_cache_file_version(const std::string& name, bool* is_tmp = nullptr);

enum class FighterPreset : uint8_t {
  BustIcon = 0,      // Tight head-and-shoulders crop for CSS roster tiles & Match HUD (e.g. 256x256)
  HeroPortrait = 1,  // Waist-up / 3/4 hero framing for CSS doors & VS splash (e.g. 512x640)
  FullBody = 2,      // Whole-body framing (used for mod skin previews / thumbnails)
};

enum class BackdropMode : uint8_t {
  Transparent = 0,   // Straight-alpha transparent cutout (portraits, doors, VS splash)
  StudioIndigo = 1,  // Rich Main Stage dark-indigo radial studio backdrop (CSS roster bust icons)
};

struct FighterRenderOptions {
  FighterPreset preset = FighterPreset::HeroPortrait;
  BackdropMode backdrop = BackdropMode::Transparent;
  int ckind = -1;               // External CharacterKind (0..25), or -1 if unknown
  int costume = 0;              // Costume index (0..5) for FtPartsDesc & G&W tint
  float yaw_deg = -24.0f;       // 3/4 yaw angle in degrees (used when use_custom_yaw is true)
  float pitch_deg = 0.0f;       // Camera elevation pitch in degrees (used when use_custom_pitch is true)
  bool use_custom_yaw = false;
  bool use_custom_pitch = false;
  float anim_frame = 0.0f;      // Frame in animation DAT (used when use_custom_anim_frame is true)
  bool use_custom_anim_frame = false;
  const char* preferred_anim = nullptr;  // Optional animation name inside GmRstM*.dat (e.g. "SelectedWait")
  // Optional partner DATs for Ice Climbers (Popo + Nana duo composition):
  const uint8_t* partner_costume_dat = nullptr;
  size_t partner_costume_size = 0;
  const uint8_t* partner_fighter_dat = nullptr;
  size_t partner_fighter_size = 0;
  int ssaa = 2;                 // Supersampling factor (1..4; default 2x)
  uint8_t rim_rgb[3] = {185, 215, 255};
  uint8_t backdrop_rgb[3] = {24, 30, 62};
};

struct StageRenderOptions {
  int stage_icon_idx = -1;      // mnStageSel icon index (0..28), or -1 if unknown
  float yaw_deg = -16.0f;       // 3/4 establishing yaw (used when use_custom_camera is true)
  float pitch_deg = 14.0f;      // Elevation pitch in degrees
  bool use_custom_camera = false;
  int ssaa = 2;                 // Supersampling factor (1..4; default 2x)
  bool use_custom_sky = false;
  uint8_t sky_top_rgb[3] = {18, 26, 56};
  uint8_t sky_bot_rgb[3] = {8, 11, 24};
  // Which map_head models to draw (bit i = model i). 0 draws the stage's own set: the models its
  // ground code builds when the match starts and shows (stage_start_models), not the ones it only
  // brings in for a background change, a transformation or an event.
  uint64_t model_mask = 0;
};

// Renders a fighter from its costume DAT (required) plus optional fighter data DAT (PlXx.dat for
// FtPartsDesc visibility masking) and optional intro idle animation DAT (PlXxDViWaitAJ.dat).
// Writes width * height * 4 straight-alpha RGBA8 bytes (top-down rows) into *rgba.
bool render_fighter(const uint8_t* costume_dat, size_t costume_size,
                    const uint8_t* fighter_dat, size_t fighter_size,
                    const uint8_t* wait_anim_dat, size_t wait_anim_size,
                    int width, int height,
                    const FighterRenderOptions& opts,
                    std::vector<uint8_t>* rgba);

// Convenience wrapper for a crisp 256x256 CSS roster bust icon (StudioIndigo backdrop).
bool render_fighter_bust_icon(const uint8_t* costume_dat, size_t costume_size,
                              const uint8_t* fighter_dat, size_t fighter_size,
                              const uint8_t* wait_anim_dat, size_t wait_anim_size,
                              int ckind, int costume,
                              int width, int height,
                              std::vector<uint8_t>* rgba);

// Convenience wrapper for a crisp 512x640 posed transparent hero portrait.
bool render_fighter_portrait(const uint8_t* costume_dat, size_t costume_size,
                             const uint8_t* fighter_dat, size_t fighter_size,
                             const uint8_t* wait_anim_dat, size_t wait_anim_size,
                             int ckind, int costume,
                             int width, int height,
                             std::vector<uint8_t>* rgba);

// The CSS doors' sheet (256x320 frames) and the VS Splash's (384x480): the most frames each holds.
// A 256x320 frame is 320 KiB of RGBA8, a 384x480 one 720 KiB.
constexpr int kAnimSheetFramesDoor = 48;
constexpr int kAnimSheetFramesLarge = 32;
constexpr int kMaxAnimSheetSide = 4096;  // atlas edge limit (well under the GPUs' 8192/16384)

// Configuration for a looping multi-frame animated 3D fighter sprite-sheet atlas.
// With cols and rows 0 (the default) the sheet holds one whole loop of the idle at a steady rate:
// every tick (60 fps) when the loop fits in max_frames, else every other tick (30 fps), every third
// (20 fps) and so on, laid out by fighter_anim_sheet_grid. With cols and rows set it holds exactly
// cols * rows frames, evenly spaced over one loop.
struct FighterAnimStripSpec {
  int cols = 0;          // 0 = automatic grid
  int rows = 0;
  int frame_w = 256;     // Single frame width in pixels
  int frame_h = 320;     // Single frame height in pixels
  int max_frames = kAnimSheetFramesDoor;  // automatic grid: most frames per loop
};

struct FighterAnimLoopInfo {
  float loop_frames = 0.0f;   // the idle's loop length in 60 Hz game frames
  int frames = 0;             // frames rendered over that one loop, evenly spaced in time
  float fps = 0.0f;           // playback rate that plays the loop at the game's speed (frames / loop seconds)
  int cols = 0, rows = 0;     // sheet grid (frame k at column k % cols, row k / cols)
  float dyn_seam_rad = 0.0f;  // largest drift of a dynamics bone over one loop, spread across it
};

// Frames per loop for a loop of `loop_ticks` 60 Hz frames under `max_frames` (fewest skipped ticks).
int fighter_anim_frame_count(int loop_ticks, int max_frames);
// Sheet grid for `frames` frames: at most 8 wide, as square an atlas as it allows.
void fighter_anim_sheet_grid(int frames, int frame_w, int frame_h, int* cols, int* rows);

// Renders a seamless looping animated 3D fighter sprite sheet from GmRstM*.dat (or
// PlXxDViWaitAJ.dat): the animation and ftDynamics cloth/hair/tails run tick by tick as the game
// runs them, the camera locked on the whole loop. Writes (cols*frame_w) * (rows*frame_h) * 4
// straight-alpha RGBA8 bytes into *rgba, and reports the playback FPS and grid.
bool render_fighter_anim_strip(const uint8_t* costume_dat, size_t costume_size,
                               const uint8_t* fighter_dat, size_t fighter_size,
                               const uint8_t* anim_dat, size_t anim_size,
                               const FighterRenderOptions& opts,
                               const FighterAnimStripSpec& strip,
                               std::vector<uint8_t>* rgba,
                               float* out_fps = nullptr,
                               FighterAnimLoopInfo* out_info = nullptr);

// The same loop as separate frames (offline export): `frames` evenly spaced frames of one loop, or
// one per 60 Hz tick with frames == 0. `sink` gets frame index of count as frame_w x frame_h
// straight-alpha RGBA8; returning false stops.
using AnimFrameSink = std::function<bool(int index, int count, const std::vector<uint8_t>& rgba)>;
bool render_fighter_anim_frames(const uint8_t* costume_dat, size_t costume_size,
                                const uint8_t* fighter_dat, size_t fighter_size,
                                const uint8_t* anim_dat, size_t anim_size,
                                const FighterRenderOptions& opts, int frame_w, int frame_h, int frames,
                                const AnimFrameSink& sink, FighterAnimLoopInfo* out_info = nullptr);

// ---- Live GPU fighter (the CSS doors' and VS Splash's idle, posed every display frame) ----
//
// The same idle loop as render_fighter_anim_strip (same animation, ftDynamics warm-up and closed
// seam, same camera locked on the whole loop, same cel_lite_broadcast lighting), kept as a mesh to be
// skinned on the GPU: its triangles before skinning, each vertex naming one skinning matrix, and
// evaluate_skin_matrices() posing the skeleton at any fractional time of the loop. Frame 0 is the
// still hero portrait's pose and framing. Built on a worker thread; read by one renderer at a time.

struct LiveFighterVertex {
  float pos[3];        // as stored, before the skinning matrix
  float nrm[3];
  float uv0[2];
  float uv1[2];
  float rgba[4];       // vertex colour (G&W: white)
  uint32_t skin;       // index into the skinning palette
  uint32_t material;   // index into materials(); bit 31: no vertex normals (shade with the face normal)
};
static_assert(sizeof(LiveFighterVertex) == 64, "LiveFighterVertex layout is shared with the GPU");

constexpr uint32_t kLiveMatUnlit = 1u, kLiveMatEmissive = 2u, kLiveMatTranslucent = 4u;
struct LiveFighterMaterial {
  float mat_rgba[4];
  float spec_rgb[3];
  float shininess;
  int32_t tex0, tex1;  // -1: none (tex1 is -1 when its blend is too weak to draw, as the rasterizer skips it)
  uint32_t tex0_flags, tex1_flags;
  float tex1_blend;
  uint32_t tex1_uv_slot;
  uint32_t flags;      // kLiveMat* and the POBJ face mask (0xC000)
  uint32_t pad;
};
static_assert(sizeof(LiveFighterMaterial) == 64, "LiveFighterMaterial layout is shared with the GPU");

struct LiveFighterTexture {
  int32_t w, h;
  uint32_t texel_offset;   // first texel in texels() (RGBA8, R in the low byte, rows top-down)
  uint32_t wrap;           // wrap_u | wrap_v << 8 (0 clamp, 1 repeat, 2 mirror)
  float repeat_u, repeat_v, offset_u, offset_v;
};
static_assert(sizeof(LiveFighterTexture) == 32, "LiveFighterTexture layout is shared with the GPU");

// The camera (world to view: x = dot(p - eye, right), y = dot(p - eye, up), z = dot(p - eye, forward),
// projected with a vertical field of view at the frame's aspect) and the lighting of the loop.
struct LiveFighterShading {
  float eye[3], right[3], up[3], forward[3];
  float fov_y_deg = 22.0f, near_z = 0.5f, far_z = 5000.0f, aspect = 0.8f;
  float key_dir[3], key_rgb[3], fill_dir[3], fill_rgb[3], rim_dir[3], rim_rgb[3];
  float rim_strength = 0.34f, spec_strength = 0.28f, exposure = 1.04f, ao_strength = 0.16f;
  float sky_amb[3], gnd_amb[3];
  bool outline = false;          // silhouette outline (G&W's paper-white sticker edge)
  uint8_t outline_rgb[3] = {240, 244, 250};
};

class LiveFighterAsset {
 public:
  // The loop rendered for a frame_w x frame_h picture (only the aspect matters to the framing: the
  // sheets' 256x320 and 384x480 frames frame the figure the same). Null when the model fails.
  static std::shared_ptr<LiveFighterAsset> build(const uint8_t* costume_dat, size_t costume_size,
                                                 const uint8_t* fighter_dat, size_t fighter_size,
                                                 const uint8_t* anim_dat, size_t anim_size,
                                                 const FighterRenderOptions& opts, int frame_w, int frame_h);
  ~LiveFighterAsset();
  LiveFighterAsset(const LiveFighterAsset&) = delete;
  LiveFighterAsset& operator=(const LiveFighterAsset&) = delete;

  // Opaque triangles first (vertices [0, opaque_vertex_count())), then the translucent ones sorted
  // back to front at frame 0; three vertices per triangle.
  const std::vector<LiveFighterVertex>& vertices() const;
  uint32_t opaque_vertex_count() const;
  const std::vector<LiveFighterMaterial>& materials() const;
  const std::vector<LiveFighterTexture>& textures() const;
  const std::vector<uint32_t>& texels() const;
  const LiveFighterShading& shading() const;
  int loop_ticks() const;       // the idle's length in 60 Hz ticks
  int palette_size() const;     // skinning matrices per pose
  size_t gpu_bytes() const;     // vertices + materials + textures + texels

  // The skinning palette at time `tau` in ticks (any real number; wraps at loop_ticks): 24 floats per
  // entry, rows 0..2 of the 3x4 skinning matrix, then rows 0..2 of its normal matrix (w unused). Whole
  // ticks are exactly the sheet's poses; a time between two ticks interpolates the decoded animation
  // channels and the chains' rotations between those ticks. Safe from any thread (one at a time).
  void evaluate_skin_matrices(double tau, float* out) const;

  // Tests and the visual check: the triangles the sheet path poses at `tau` (its own posing, not the
  // palette), as 9 floats per triangle in vertices() order; and the CPU rasterizer's picture at tau.
  bool reference_positions(double tau, std::vector<float>* xyz) const;
  bool render_cpu(double tau, int width, int height, int ssaa, std::vector<uint8_t>* rgba) const;

 private:
  LiveFighterAsset();
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// Samples a fighter costume's dominant clothing color (RGB8) directly from its visible
// decoded model textures (or runtime G&W tint for ckind == 3), ignoring transparency and
// down-weighting neutral skin tones so costume pips match the actual disc/mod skin.
// With costume 0's DAT as `base_costume_dat` (for costume > 0), a costume whose largest surface
// keeps costume 0's colour (Fox's fur) reports the colour that grew the most against costume 0.
bool extract_costume_swatch_rgb(const uint8_t* costume_dat, size_t costume_size,
                                const uint8_t* fighter_dat, size_t fighter_size,
                                int ckind, int costume,
                                uint8_t out_rgb[3],
                                const uint8_t* base_costume_dat = nullptr, size_t base_costume_size = 0);

// Number of retail costumes for external CharacterKind 0..25 (1..6, 0 if out of range).
int fighter_costume_count(int ckind);

// Renders a 3D establishing shot of a Melee stage from its GrXx.dat archive.
// Writes width * height * 4 opaque RGBA8 bytes (top-down rows) into *rgba.
bool render_stage(const uint8_t* stage_dat, size_t stage_size,
                  int width, int height,
                  const StageRenderOptions& opts,
                  std::vector<uint8_t>* rgba);

// Convenience wrappers for full-bleed stage preview (e.g. 1280x720) and stage card (e.g. 480x270).
bool render_stage_preview(const uint8_t* stage_dat, size_t stage_size,
                          int stage_icon_idx,
                          int width, int height,
                          std::vector<uint8_t>* rgba);

bool render_stage_card(const uint8_t* stage_dat, size_t stage_size,
                       int stage_icon_idx,
                       int width, int height,
                       std::vector<uint8_t>* rgba);

// ---- Auto-Parsed 29-Stage Collision Schematic (for Stage Select blueprint view) ----

struct StageSegment {
  float x0 = 0.0f, y0 = 0.0f;
  float x1 = 0.0f, y1 = 0.0f;
  uint8_t kind = 0;   // 0 = solid floor, 1 = drop-through platform, 2 = wall, 3 = ceiling
  bool is_ledge = false;
};

struct StageSchematic {
  bool valid = false;
  float stage_scale = 1.0f;
  std::vector<StageSegment> segments;
  float main_left_x = 0.0f, main_right_x = 0.0f, main_floor_y = 0.0f;
  float bounds_min_x = 0.0f, bounds_max_x = 0.0f;
  float bounds_min_y = 0.0f, bounds_max_y = 0.0f;
  float blast_left = -224.0f, blast_right = 224.0f;
  float blast_top = 200.0f, blast_bottom = -108.8f;
  bool has_blast_zones = false;
  int platform_count = 0;
};

// Extracts world-space stage collision segments (floors, drop-through platforms, walls, ceilings)
// and blast zones from a retail GrXx.dat archive (coll_data + map_head + grGroundParam).
bool extract_stage_schematic(const uint8_t* stage_dat, size_t stage_size,
                             StageSchematic* out);

// ---- Canonical Melee Disc Filename & Slug Metadata (shared by renderer, assets.inl, tests) ----

// 2-letter Melee file code for external CharacterKind 0..25 ("Ca", "Dk", "Fx", ..., "Sk", ..., "Gn").
const char* fighter_code(int ckind);
// Lowercase snake_case slug for override/cache filenames ("captain_falcon", "fox", "sheik", ...).
const char* fighter_slug(int ckind);
// Fighter base data filename ("PlFx.dat"), empty if out of range.
std::string fighter_data_filename(int ckind);
// Fighter intro idle animation filename ("PlFxDViWaitAJ.dat"), empty if out of range.
std::string fighter_wait_anim_filename(int ckind);
// Fighter camera-facing result/selection animation filename ("GmRstMFx.dat", "GmRstMPn.dat" for ICs).
std::string fighter_result_anim_filename(int ckind);
// Fighter costume filename ("PlFxNr.dat", "PlFxOr.dat", ...), falls back to costume 0 if out of range.
std::string fighter_costume_filename(int ckind, int costume);
// Nana partner costume filename for Ice Climbers (costume 0..3 -> "PlNnNr.dat", "PlNnYe.dat", ...).
std::string fighter_nana_costume_filename(int costume);

// Stage DAT filename for mnStageSel icon index 0..28 ("GrNBa.dat", "GrNLa.dat", ...), nullptr if invalid.
const char* stage_dat_filename(int stage_icon_idx);
// Lowercase snake_case slug for mnStageSel icon index 0..28 ("battlefield", "final_destination", ...).
const char* stage_slug(int stage_icon_idx);
// The map_head models (bit i = model i) a stage preview draws by default for icon index 0..28, ~0 for
// an unknown stage: what the match shows most of the time (see StageRenderOptions::model_mask).
uint64_t stage_start_models(int stage_icon_idx);

}  // namespace host::hsd_render
