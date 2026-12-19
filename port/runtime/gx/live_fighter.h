// The Redesigned UI's live GPU fighters: the CSS doors' and VS Splash's idle loops posed and drawn on
// the GPU every presented frame (host side; no game memory is read or written), in place of the
// pre-baked sprite sheets. Backend-neutral: the overlay asks for a slot per drawn fighter each frame;
// a background worker builds the fighter's LiveFighterAsset (host::hsd_render) on a miss; the
// backend draws each asked-for slot into its own texture before the overlay is drawn, and hands the
// overlay the texture's ImGui id.
//
// Per frame (all on the presentation thread except the worker):
//   backend, before the overlay is built:  begin_frame(); for each slot: wanted_size() ->
//                                           make/keep its texture -> set_texture()
//   overlay, while it is built:            acquire(owner, ...) -> the slot's texture, or false (draw
//                                           the still portrait meanwhile)
//   backend, before the overlay is drawn:  take_draws() -> pose (LiveFighterAsset::evaluate_skin_matrices)
//                                           and draw each into its texture -> note_drawn() for each
//                                           drawn (a skipped one shows the still portrait again)
// The pose's time advances with the overlay's real clock (ImGui::GetTime: presented time), not game
// ticks, so a 60, 120, 144 or 240 Hz display shows a new pose on every frame it presents. A slot's
// clock starts at frame 0 (the still portrait's pose) when its fighter first shows, so the still
// gives way to the live view without a jump.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

#include "../host/hsd_model_renderer.h"

namespace gx::live_fighter {

constexpr int kSlots = 4;
constexpr size_t kMaxAssets = 8;   // fighters kept built (and on the GPU), least recently drawn dropped
constexpr int kMaxSide = 2048;

using Asset = host::hsd_render::LiveFighterAsset;
using AssetLoader = std::function<std::shared_ptr<Asset>()>;
// The backend's own data for an asset (its GPU buffers), made on the worker right after the asset is
// built so the presentation thread only records a copy. Null: the backend makes nothing ahead.
using AssetPrepare = std::function<std::shared_ptr<void>(const Asset&)>;

struct AssetEntry {
  uint32_t key = 0;
  std::shared_ptr<Asset> asset;      // set once built
  std::shared_ptr<void> backend;     // AssetPrepare's result
  uint64_t backend_generation = 0;   // the backend it was prepared for
  bool failed = false;
  bool building = true;              // queued or on the worker
  bool needs_backend = false;        // a prepare was installed when it was built: drawable only with `backend`
  // A failed preparation (no room in video memory, a lost device, a full descriptor pool) is tried
  // again from the built asset after a growing wait, kMaxPrepareTries times in all; a failed build
  // (no such fighter on the disc, an exception) is final.
  int prepare_fails = 0;
  bool retry = false;
  std::chrono::steady_clock::time_point retry_at{};
  uint64_t last_use = 0;
};
constexpr int kMaxPrepareTries = 5;

struct SlotDraw {
  int slot = -1;
  std::shared_ptr<AssetEntry> entry;
  int w = 0, h = 0;      // the slot texture's size (pixels)
  double tau = 0.0;      // the loop's time, 60 Hz ticks
  int ckind = -1, costume = 0;
};

struct View {
  uint64_t texture = 0;   // ImTextureID
  int w = 0, h = 0;
};

namespace detail {

struct Slot {
  int owner = -1;
  uint32_t key = 0;
  int ckind = -1, costume = 0;
  int want_w = 0, want_h = 0;
  uint64_t last_frame = 0;
  bool drawn_this_frame = false;
  double clock_start = -1.0;   // overlay time of the first frame shown with this fighter
  double tau = 0.0;
  std::shared_ptr<AssetEntry> entry;
  uint64_t texture = 0;
  int tex_w = 0, tex_h = 0;
  // The texture holds a picture of this entry, drawn by the backend (note_drawn): only then does the
  // overlay show it. A draw taken (take_draws) but not reported done by the next frame (the backend
  // skipped it) clears this, and the still portrait shows again.
  bool valid = false;
  bool draw_pending = false;
};

struct State {
  std::mutex mutex;
  std::atomic<bool> supported{false};
  uint64_t frame = 0;
  Slot slots[kSlots];
  std::map<uint32_t, std::shared_ptr<AssetEntry>> assets;
  uint64_t use_clock = 0;
  AssetPrepare prepare;
  uint64_t backend_generation = 0;
  // worker
  std::deque<std::pair<std::shared_ptr<AssetEntry>, AssetLoader>> queue;
  std::condition_variable cv;
  bool worker_started = false;
  uint64_t builds = 0, build_fails = 0;
  double build_ms_last = 0.0;
  // diagnostics
  FILE* tau_log = nullptr;
  bool tau_log_checked = false;
};

inline State& state() {
  static State* s = new State();   // never destroyed: the detached worker may outlive static teardown
  return *s;
}

inline bool env_on(const char* name, bool fallback) {
  const char* v = std::getenv(name);
  if (!v || !*v) return fallback;
  return !(v[0] == '0' || v[0] == 'n' || v[0] == 'N' || v[0] == 'f' || v[0] == 'F');
}

inline void worker_main() {
  State& s = state();
  for (;;) {
    std::shared_ptr<AssetEntry> entry;
    AssetLoader load;
    AssetPrepare prepare;
    uint64_t gen = 0;
    std::shared_ptr<Asset> asset;   // already built (a preparation tried again)
    {
      std::unique_lock<std::mutex> lock(s.mutex);
      s.cv.wait(lock, [&] { return !s.queue.empty(); });
      entry = std::move(s.queue.front().first);
      load = std::move(s.queue.front().second);
      s.queue.pop_front();
      prepare = s.prepare;
      gen = s.backend_generation;
      asset = entry->asset;
    }
    const auto t0 = std::chrono::steady_clock::now();
    // The worker is detached: nothing thrown by a build or a backend may end the process (a throw
    // is a failed build, or a failed preparation)
    if (!asset) {
      try {
        asset = load ? load() : nullptr;
      } catch (...) {
        asset = nullptr;
      }
    }
    std::shared_ptr<void> backend;
    if (asset && prepare) {
      try {
        backend = prepare(*asset);
      } catch (...) {
        backend = nullptr;
      }
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.build_ms_last = ms;
    entry->building = false;
    if (!asset) {
      ++s.build_fails;
      entry->failed = true;
      entry->retry = false;
      continue;
    }
    entry->needs_backend = static_cast<bool>(prepare);
    entry->backend_generation = gen;
    if (prepare && !backend) {
      // Nothing the backend can draw: the still portrait shows; tried again later from this asset
      ++s.build_fails;
      entry->asset = std::move(asset);
      entry->backend.reset();
      entry->failed = true;
      ++entry->prepare_fails;
      entry->retry = entry->prepare_fails < kMaxPrepareTries;
      entry->retry_at = std::chrono::steady_clock::now() + std::chrono::seconds(1 << std::min(entry->prepare_fails, 5));
      continue;
    }
    ++s.builds;
    entry->failed = false;
    entry->backend = std::move(backend);
    entry->asset = std::move(asset);   // published last: the presentation thread checks this
  }
}

// Mutex held: the entry is drawable (built, and prepared when the backend prepares).
inline bool entry_ready(const AssetEntry& e) { return e.asset && !e.failed && !e.building && (!e.needs_backend || e.backend); }

// Mutex held.
inline void evict_locked(State& s) {
  while (s.assets.size() > kMaxAssets) {
    uint32_t lru = 0;
    uint64_t lru_t = ~0ull;
    bool found = false;
    for (const auto& kv : s.assets) {
      bool in_use = false;
      for (const Slot& sl : s.slots) in_use = in_use || (sl.entry == kv.second);
      if (in_use || kv.second->building) continue;
      if (kv.second->last_use < lru_t) {
        lru_t = kv.second->last_use;
        lru = kv.first;
        found = true;
      }
    }
    if (!found) return;
    s.assets.erase(lru);
  }
}

inline uint32_t asset_key(int ckind, int costume) { return (uint32_t)ckind << 8 | (uint32_t)(costume & 0xFF); }

}  // namespace detail

// ---- configuration ----

// MELEE_RUI_LIVE_GPU=0 turns the live fighters off (the sheets play as before).
inline bool enabled() {
  static const bool on = detail::env_on("MELEE_RUI_LIVE_GPU", true);
  return on;
}
// MELEE_RUI_LIVE_GPU_FREEZE=1 holds every live fighter at frame 0 (the visual check against the still).
inline bool frozen() {
  static const bool on = detail::env_on("MELEE_RUI_LIVE_GPU_FREEZE", false);
  return on;
}

// ---- backend ----

// The running backend draws live fighters (D3D12, D3D11 and Vulkan; the sheets play elsewhere).
inline void set_supported(bool on) { detail::state().supported.store(on && enabled(), std::memory_order_relaxed); }
inline bool supported() { return detail::state().supported.load(std::memory_order_relaxed); }

// The backend's per-asset preparation (worker thread). A new backend (generation) drops every asset
// prepared for another, so nothing made on one device is used on the next.
inline void set_backend(AssetPrepare prepare, uint64_t generation) {
  auto& s = detail::state();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.prepare = std::move(prepare);
  if (generation != s.backend_generation) {
    s.backend_generation = generation;
    for (auto& sl : s.slots) {
      sl.entry.reset();
      sl.texture = 0;
      sl.tex_w = sl.tex_h = 0;
    }
    for (auto it = s.assets.begin(); it != s.assets.end();) {
      if (it->second->building) { ++it; continue; }   // still building: made again on its next ask (acquire)
      it = s.assets.erase(it);
    }
  }
}

// One frame is about to be built: slots the overlay did not ask for in the frame before are let go.
inline void begin_frame() {
  auto& s = detail::state();
  std::lock_guard<std::mutex> lock(s.mutex);
  ++s.frame;
  for (auto& sl : s.slots) {
    sl.drawn_this_frame = false;
    if (sl.draw_pending) {
      // Taken last frame and never reported drawn (the backend skipped it): its texture may hold
      // anything; the still portrait shows until a draw is reported again
      sl.draw_pending = false;
      sl.valid = false;
    }
    if (sl.owner >= 0 && sl.last_frame + 1 < s.frame) {
      sl = detail::Slot{};
    }
  }
}

// The size the overlay asks of a slot (0 x 0: free; the backend may drop its texture).
inline void wanted_size(int slot, int* w, int* h) {
  auto& s = detail::state();
  std::lock_guard<std::mutex> lock(s.mutex);
  if (slot < 0 || slot >= kSlots || s.slots[slot].owner < 0) { *w = *h = 0; return; }
  *w = s.slots[slot].want_w;
  *h = s.slots[slot].want_h;
}

// The slot's texture as the backend now has it (0: none).
inline void set_texture(int slot, uint64_t texture, int w, int h) {
  auto& s = detail::state();
  std::lock_guard<std::mutex> lock(s.mutex);
  if (slot < 0 || slot >= kSlots) return;
  detail::Slot& sl = s.slots[slot];
  const int tw = texture ? w : 0, th = texture ? h : 0;
  if (sl.texture != texture || sl.tex_w != tw || sl.tex_h != th) sl.valid = false;   // a new texture holds nothing yet
  sl.texture = texture;
  sl.tex_w = tw;
  sl.tex_h = th;
}

// HDR overlays must leave the tint of already encoded fighter textures alone.
inline void texture_ids(uint64_t* ids) {
  auto& s = detail::state();
  std::lock_guard<std::mutex> lock(s.mutex);
  for (int i = 0; i < kSlots; ++i) ids[i] = s.slots[i].texture;
}

// The slots the overlay showed this frame, to be drawn now (each into its texture, at its tau).
inline int take_draws(SlotDraw out[kSlots]) {
  auto& s = detail::state();
  std::lock_guard<std::mutex> lock(s.mutex);
  int n = 0;
  for (int i = 0; i < kSlots; ++i) {
    detail::Slot& sl = s.slots[i];
    if (!sl.drawn_this_frame || !sl.entry || !detail::entry_ready(*sl.entry) || !sl.texture) continue;
    SlotDraw d;
    d.slot = i;
    d.entry = sl.entry;
    d.w = sl.tex_w;
    d.h = sl.tex_h;
    d.tau = sl.tau;
    d.ckind = sl.ckind;
    d.costume = sl.costume;
    out[n++] = d;
    sl.drawn_this_frame = false;
    sl.draw_pending = true;
  }
  return n;
}

// The backend drew `d` into its slot's texture (render thread, after recording the draw): the
// overlay may show that texture from the next frame on. A draw the backend skipped is never reported,
// and the slot falls back to the still portrait (begin_frame).
inline void note_drawn(const SlotDraw& d) {
  auto& s = detail::state();
  std::lock_guard<std::mutex> lock(s.mutex);
  if (d.slot < 0 || d.slot >= kSlots) return;
  detail::Slot& sl = s.slots[d.slot];
  if (!sl.draw_pending || sl.entry != d.entry || sl.tex_w != d.w || sl.tex_h != d.h) return;   // not this slot's draw
  sl.draw_pending = false;
  sl.valid = true;
}

// Diagnostics: MELEE_RUI_LIVE_GPU_LOG=<file> writes one line per drawn slot per presented frame
// ("<frame> <seconds> <slot> <ckind> <tau>"), for the smoothness check.
inline void log_draw(const SlotDraw& d, double seconds) {
  auto& s = detail::state();
  if (!s.tau_log_checked) {
    s.tau_log_checked = true;
    if (const char* p = std::getenv("MELEE_RUI_LIVE_GPU_LOG"); p && *p) s.tau_log = std::fopen(p, "w");
  }
  if (!s.tau_log) return;
  std::fprintf(s.tau_log, "%llu %.6f %d %d %.5f\n", (unsigned long long)s.frame, seconds, d.slot, d.ckind, d.tau);
  std::fflush(s.tau_log);
}

struct Stats {
  int slots_active = 0, assets = 0, building = 0;
  uint64_t builds = 0, build_fails = 0;
  double build_ms_last = 0.0;
};
inline Stats stats() {
  auto& s = detail::state();
  std::lock_guard<std::mutex> lock(s.mutex);
  Stats st;
  for (const auto& sl : s.slots) st.slots_active += sl.owner >= 0 ? 1 : 0;
  st.assets = (int)s.assets.size();
  for (const auto& kv : s.assets) st.building += kv.second->building ? 1 : 0;
  st.builds = s.builds;
  st.build_fails = s.build_fails;
  st.build_ms_last = s.build_ms_last;
  return st;
}

// ---- overlay ----

// A live fighter for `owner` (a stable id per drawn figure: the doors 0..3, the VS Splash's fighters
// 4..7) at px_w x px_h pixels, at overlay time `now` (seconds). True with the slot's texture when the
// fighter is built, its texture is the size asked and the backend has drawn into it (note_drawn); the
// backend draws it again before this frame's overlay. False otherwise (no slot free, still building,
// a failed build or preparation, a texture being made or not drawn yet, a draw the backend skipped):
// show the still portrait.
// Never blocks: a miss queues the build (`load`, on the worker).
inline bool acquire(int owner, int ckind, int costume, int px_w, int px_h, double now, const AssetLoader& load,
                    View* out) {
  if (out) *out = View{};
  if (!supported() || ckind < 0 || ckind >= 26 || px_w < 16 || px_h < 16) return false;
  auto& s = detail::state();
  std::lock_guard<std::mutex> lock(s.mutex);
  const uint32_t key = detail::asset_key(ckind, costume);
  // The owner's slot, or a free one
  int si = -1;
  for (int i = 0; i < kSlots && si < 0; ++i) if (s.slots[i].owner == owner) si = i;
  for (int i = 0; i < kSlots && si < 0; ++i) if (s.slots[i].owner < 0) si = i;
  if (si < 0) return false;
  detail::Slot& sl = s.slots[si];
  if (sl.owner != owner || sl.key != key) {
    const uint64_t tex = sl.texture;
    const int tw = sl.tex_w, th = sl.tex_h;
    sl = detail::Slot{};
    sl.texture = tex;   // the texture stays the slot's (the backend keeps or remakes it)
    sl.tex_w = tw;
    sl.tex_h = th;
    sl.owner = owner;
    sl.key = key;
    sl.ckind = ckind;
    sl.costume = costume;
  }
  sl.last_frame = s.frame;
  sl.want_w = std::clamp(px_w, 16, kMaxSide);
  sl.want_h = std::clamp(px_h, 16, kMaxSide);
  // The asset: built, building, or queued now
  auto it = s.assets.find(key);
  if (it == s.assets.end()) {
    auto e = std::make_shared<AssetEntry>();
    e->key = key;
    it = s.assets.emplace(key, e).first;
    s.queue.emplace_back(e, load);
    if (!s.worker_started) {
      s.worker_started = true;
      std::thread(detail::worker_main).detach();
    }
    s.cv.notify_one();
    detail::evict_locked(s);
    it = s.assets.find(key);
    if (it == s.assets.end()) return false;
  }
  AssetEntry& e = *it->second;
  e.last_use = ++s.use_clock;
  if (!e.building && e.asset && e.backend_generation != s.backend_generation) {
    s.assets.erase(it);   // made for another backend: built again on the next frame's ask
    if (sl.entry) sl.entry.reset();
    sl.valid = false;
    return false;
  }
  if (e.failed && e.retry && std::chrono::steady_clock::now() >= e.retry_at) {
    // A preparation that failed is tried again (from the built asset) after its wait
    e.failed = false;
    e.retry = false;
    e.building = true;
    s.queue.emplace_back(it->second, load);
    s.cv.notify_one();
  }
  if (!detail::entry_ready(e)) {
    // Building, failed, or nothing the backend can draw: the still portrait
    if (sl.entry == it->second) sl.entry.reset();
    sl.valid = false;
    return false;
  }
  if (sl.entry != it->second) sl.valid = false;
  sl.entry = it->second;
  if (!sl.texture || sl.tex_w != sl.want_w || sl.tex_h != sl.want_h) return false;
  if (sl.clock_start < 0.0) sl.clock_start = now;
  const double secs = frozen() ? 0.0 : std::max(0.0, now - sl.clock_start);
  const double loop = (double)std::max(1, e.asset->loop_ticks());
  sl.tau = std::fmod(secs * 60.0, loop);
  sl.drawn_this_frame = true;   // drawn by the backend this frame
  // Shown only once the backend has drawn this texture (a frame of the still portrait first)
  if (!sl.valid) return false;
  if (out) {
    out->texture = sl.texture;
    out->w = sl.tex_w;
    out->h = sl.tex_h;
  }
  return true;
}

}  // namespace gx::live_fighter
