// Tests & contact-sheet generator for the host-side 3D HSD model and stage renderer.
// Usage: port_hsd_model_renderer_test [melee.iso [out_dir]]
// Without an ISO, runs fuzz/refusal and metadata table checks only.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "hsd_model_renderer.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#define STBI_ONLY_PNG
#define STB_IMAGE_IMPLEMENTATION
#include "stb/stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"

namespace {

int g_failures = 0;
#define CHECK(cond)                                                               \
  do {                                                                            \
    if (!(cond)) {                                                                \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);                 \
      ++g_failures;                                                               \
    }                                                                             \
  } while (0)

uint32_t be32(const uint8_t* p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

struct IsoReader {
  std::ifstream file;
  std::unordered_map<std::string, std::pair<uint32_t, uint32_t>> entries;

  bool open(const char* path) {
    file.open(std::filesystem::u8path(path), std::ios::binary);
    if (!file) return false;
    uint8_t head[0x440];
    if (!file.read((char*)head, sizeof head)) return false;
    const uint32_t fst_off = be32(head + 0x424);
    const uint32_t fst_sz = be32(head + 0x428);
    if (fst_sz < 12 || fst_sz > 16u * 1024 * 1024) return false;
    std::vector<uint8_t> fst(fst_sz);
    file.seekg(fst_off);
    if (!file.read((char*)fst.data(), fst_sz)) return false;
    const uint32_t count = be32(fst.data() + 8);
    for (uint32_t i = 1; i < count && (size_t)i * 12 + 12 <= fst.size(); ++i) {
      const uint32_t w = be32(fst.data() + (size_t)i * 12);
      if (w >> 24) continue;
      const size_t name_at = (size_t)count * 12 + (w & 0xFFFFFFu);
      if (name_at >= fst.size()) continue;
      std::string name((const char*)fst.data() + name_at);
      for (char& c : name) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
      entries[name] = {be32(fst.data() + (size_t)i * 12 + 4), be32(fst.data() + (size_t)i * 12 + 8)};
    }
    return !entries.empty();
  }

  std::vector<uint8_t> read(const std::string& filename) {
    std::string key = filename;
    for (char& c : key) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    const auto it = entries.find(key);
    if (it == entries.end()) return {};
    std::vector<uint8_t> out(it->second.second);
    file.clear();
    file.seekg(it->second.first);
    if (!file.read((char*)out.data(), out.size())) return {};
    return out;
  }
};

void blit_rgba(std::vector<uint8_t>& dst, int dst_w, int dst_h,
               const std::vector<uint8_t>& src, int src_w, int src_h,
               int ox, int oy, bool composite_over) {
  for (int y = 0; y < src_h; ++y) {
    const int dy = oy + y;
    if (dy < 0 || dy >= dst_h) continue;
    for (int x = 0; x < src_w; ++x) {
      const int dx = ox + x;
      if (dx < 0 || dx >= dst_w) continue;
      const uint8_t* sp = &src[((size_t)y * src_w + x) * 4u];
      uint8_t* dp = &dst[((size_t)dy * dst_w + dx) * 4u];
      if (!composite_over) {
        std::memcpy(dp, sp, 4);
      } else {
        const float sa = sp[3] / 255.0f;
        for (int c = 0; c < 3; ++c) {
          dp[c] = (uint8_t)std::clamp<int>((int)(sp[c] * sa + dp[c] * (1.0f - sa)), 0, 255);
        }
        dp[3] = 255;
      }
    }
  }
}

void fill_rect(std::vector<uint8_t>& dst, int dst_w, int dst_h,
               int x0, int y0, int w, int h, uint8_t r, uint8_t g, uint8_t b) {
  for (int y = std::max(0, y0); y < std::min(dst_h, y0 + h); ++y) {
    for (int x = std::max(0, x0); x < std::min(dst_w, x0 + w); ++x) {
      uint8_t* dp = &dst[((size_t)y * dst_w + x) * 4u];
      dp[0] = r; dp[1] = g; dp[2] = b; dp[3] = 255;
    }
  }
}

void measure_fg_stats(const std::vector<uint8_t>& rgba, int w, int h,
                      double* out_cov, double* out_mean_luma) {
  size_t opaque = 0;
  double luma_sum = 0.0;
  const size_t total = (size_t)w * h;
  for (size_t i = 0; i < total; ++i) {
    const uint8_t* p = &rgba[i * 4u];
    if (p[3] > 128) {
      ++opaque;
      luma_sum += 0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2];
    }
  }
  *out_cov = total ? (double)opaque / (double)total : 0.0;
  *out_mean_luma = opaque ? luma_sum / (double)opaque : 0.0;
}

// How evenly a looping frame sequence moves: the mean absolute change (premultiplied RGBA, 0..255)
// from each frame to the next, the last one being the seam back to frame 0, and the largest jump of
// the silhouette's bounding box between neighbours (px).
struct LoopMotion {
  std::vector<double> delta;  // delta[k] = frame k -> k+1 (k = n-1: the seam)
  double median = 0.0;
  double seam_over_median = 0.0;
  double max_over_median = 0.0;
  double spike_max = 0.0;   // largest delta[k] / mean(delta[k-1], delta[k+1]): a pop stands out of its neighbours
  double seam_spike = 0.0;  // the same for the seam
  int bbox_jump_max = 0;    // largest move of a box edge between neighbours (px)
  int bbox_jerk_max = 0;    // largest change of that move from one step to the next (px): a jump, not a sweep
};

struct Box { int x0, y0, x1, y1; };

Box frame_box(const uint8_t* f, int w, int h, int stride_px) {
  Box b{w, h, -1, -1};
  for (int y = 0; y < h; ++y) {
    const uint8_t* row = f + (size_t)y * stride_px * 4u;
    for (int x = 0; x < w; ++x) {
      if (row[x * 4 + 3] > 128) {
        b.x0 = std::min(b.x0, x); b.x1 = std::max(b.x1, x);
        b.y0 = std::min(b.y0, y); b.y1 = std::max(b.y1, y);
      }
    }
  }
  return b;
}

double frame_delta(const uint8_t* a, const uint8_t* b, int w, int h, int stride_px) {
  double sum = 0.0;
  for (int y = 0; y < h; ++y) {
    const uint8_t* ra = a + (size_t)y * stride_px * 4u;
    const uint8_t* rb = b + (size_t)y * stride_px * 4u;
    for (int x = 0; x < w; ++x) {
      const int aa = ra[x * 4 + 3], ab = rb[x * 4 + 3];
      for (int c = 0; c < 3; ++c) sum += std::abs(ra[x * 4 + c] * aa - rb[x * 4 + c] * ab) / 255.0;
      sum += std::abs(aa - ab);
    }
  }
  return sum / ((double)w * h * 4.0);
}

// From the per-step deltas and boxes (k -> k+1, the last one the seam)
LoopMotion finish_loop_motion(std::vector<double> delta, const std::vector<Box>& boxes) {
  LoopMotion m;
  const size_t n = delta.size();
  if (n < 2) return m;
  m.delta = std::move(delta);
  for (size_t k = 0; k < n; ++k) {
    const Box& p = boxes[(k + n - 1) % n];
    const Box& q = boxes[k];
    const Box& r = boxes[(k + 1) % n];
    m.bbox_jump_max = std::max({m.bbox_jump_max, std::abs(q.x0 - r.x0), std::abs(q.y0 - r.y0),
                                std::abs(q.x1 - r.x1), std::abs(q.y1 - r.y1)});
    m.bbox_jerk_max = std::max({m.bbox_jerk_max, std::abs(r.x0 - 2 * q.x0 + p.x0), std::abs(r.y0 - 2 * q.y0 + p.y0),
                                std::abs(r.x1 - 2 * q.x1 + p.x1), std::abs(r.y1 - 2 * q.y1 + p.y1)});
    const double around = 0.5 * (m.delta[(k + n - 1) % n] + m.delta[(k + 1) % n]);
    const double spike = m.delta[k] / std::max(around, 0.05);
    m.spike_max = std::max(m.spike_max, spike);
    if (k == n - 1) m.seam_spike = spike;
  }
  std::vector<double> inner(m.delta.begin(), m.delta.end() - 1);
  std::nth_element(inner.begin(), inner.begin() + (ptrdiff_t)(inner.size() / 2), inner.end());
  m.median = inner[inner.size() / 2];
  const double mx = *std::max_element(m.delta.begin(), m.delta.end());
  m.seam_over_median = m.median > 1e-9 ? m.delta.back() / m.median : 0.0;
  m.max_over_median = m.median > 1e-9 ? mx / m.median : 0.0;
  return m;
}

LoopMotion measure_loop_motion(const std::vector<const uint8_t*>& frames, int w, int h, int stride_px) {
  const size_t n = frames.size();
  std::vector<double> d(n);
  std::vector<Box> boxes(n);
  for (size_t k = 0; k < n; ++k) {
    d[k] = frame_delta(frames[k], frames[(k + 1) % n], w, h, stride_px);
    boxes[k] = frame_box(frames[k], w, h, stride_px);
  }
  return finish_loop_motion(std::move(d), boxes);
}

struct LoopDats {
  std::vector<uint8_t> cost, ftd, anim, nana_cost, nana_ftd;
};

LoopDats read_loop_dats(IsoReader& iso, int ckind, int costume) {
  using namespace host::hsd_render;
  LoopDats d;
  d.cost = iso.read(fighter_costume_filename(ckind, costume));
  d.ftd = iso.read(fighter_data_filename(ckind));
  d.anim = iso.read(fighter_result_anim_filename(ckind));
  if (d.anim.empty()) d.anim = iso.read(fighter_wait_anim_filename(ckind));
  if (ckind == 14) {
    d.nana_cost = iso.read(fighter_nana_costume_filename(costume));
    d.nana_ftd = iso.read("PlNn.dat");
  }
  return d;
}

host::hsd_render::FighterRenderOptions loop_opts(const LoopDats& d, int ckind, int costume) {
  using namespace host::hsd_render;
  FighterRenderOptions o{};
  o.preset = FighterPreset::HeroPortrait;
  o.backdrop = BackdropMode::Transparent;
  o.ckind = ckind;
  o.costume = costume;
  o.ssaa = 2;
  if (ckind == 14 && !d.nana_cost.empty()) {
    o.partner_costume_dat = d.nana_cost.data();
    o.partner_costume_size = d.nana_cost.size();
    o.partner_fighter_dat = d.nana_ftd.empty() ? nullptr : d.nana_ftd.data();
    o.partner_fighter_size = d.nana_ftd.size();
  }
  return o;
}

// The live GPU fighter's CPU side (LiveFighterAsset): the palette skins the captured mesh into exactly
// the triangles the sheet path poses at whole ticks; between ticks it stays close to the sheet's own
// in-between; the loop closes (the pose just before the wrap leads into tick 0); every vertex names a
// palette entry and a material, every material's textures exist.
void check_live_assets(IsoReader& iso) {
  using namespace host::hsd_render;
  using Clock = std::chrono::steady_clock;
  std::vector<std::pair<int, int>> list;
  for (int k = 0; k < 26; ++k) list.push_back({k, 0});
  list.push_back({15, 1});   // Jigglypuff's bow (an accessory joint tree)
  list.push_back({14, 2});   // Ice Climbers in another costume (Nana's palette after Popo's)
  double build_ms_max = 0.0, eval_us_max = 0.0;
  for (const auto& fc : list) {
    const LoopDats d = read_loop_dats(iso, fc.first, fc.second);
    if (d.cost.empty()) continue;
    const FighterRenderOptions o = loop_opts(d, fc.first, fc.second);
    const auto t0 = Clock::now();
    const auto asset = LiveFighterAsset::build(d.cost.data(), d.cost.size(), d.ftd.data(), d.ftd.size(),
                                               d.anim.data(), d.anim.size(), o, 256, 320);
    const double build_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    CHECK(asset != nullptr);
    if (!asset) {
      std::printf("live asset %s c%d failed\n", fighter_slug(fc.first), fc.second);
      continue;
    }
    build_ms_max = std::max(build_ms_max, build_ms);
    const int pal = asset->palette_size();
    const auto& verts = asset->vertices();
    CHECK(pal > 0);
    CHECK(verts.size() % 3u == 0 && verts.size() >= 24u);
    CHECK(asset->opaque_vertex_count() <= verts.size() && asset->opaque_vertex_count() % 3u == 0);
    for (const auto& v : verts) {
      if ((int)v.skin >= pal || (v.material & 0x7FFFFFFFu) >= asset->materials().size()) {
        CHECK(false);
        break;
      }
    }
    for (const auto& m : asset->materials()) {
      CHECK(m.tex0 < (int)asset->textures().size() && m.tex1 < (int)asset->textures().size());
    }
    for (const auto& t : asset->textures()) {
      CHECK((size_t)t.texel_offset + (size_t)t.w * (size_t)t.h <= asset->texels().size());
    }
    std::vector<float> palette((size_t)pal * 24u), ref;
    auto skinned_err = [&](double tau, double* rel_max) {
      const auto e0 = Clock::now();
      asset->evaluate_skin_matrices(tau, palette.data());
      eval_us_max = std::max(eval_us_max, std::chrono::duration<double, std::micro>(Clock::now() - e0).count());
      if (!asset->reference_positions(tau, &ref) || ref.size() != verts.size() * 3u) return 1e9;
      double err = 0.0, span = 1e-6;
      for (size_t i = 0; i < verts.size(); ++i) {
        const float* m = &palette[(size_t)verts[i].skin * 24u];
        const float* p = verts[i].pos;
        for (int r = 0; r < 3; ++r) {
          const double s = m[r * 4] * p[0] + m[r * 4 + 1] * p[1] + m[r * 4 + 2] * p[2] + m[r * 4 + 3];
          err = std::max(err, std::fabs(s - (double)ref[i * 3 + (size_t)r]));
          span = std::max(span, std::fabs((double)ref[i * 3 + (size_t)r]));
        }
      }
      if (rel_max) *rel_max = err / span;
      return err;
    };
    double rel0 = 0.0, rel_t = 0.0, rel_f = 0.0;
    const int loop = asset->loop_ticks();
    skinned_err(0.0, &rel0);
    skinned_err((double)(loop / 3), &rel_t);
    skinned_err((double)(loop / 3) + 0.5, &rel_f);
    // Whole ticks: the sheet's own triangles (float rounding only)
    CHECK(rel0 < 1e-4);
    CHECK(rel_t < 1e-4);
    // Between ticks: decoded channels interpolated vs the sheet's spline at that time
    CHECK(rel_f < 0.01);
    // The seam: the pose a hair before the wrap is the pose at tick 0
    std::vector<float> pa((size_t)pal * 24u), pb((size_t)pal * 24u);
    asset->evaluate_skin_matrices((double)loop - 1e-4, pa.data());
    asset->evaluate_skin_matrices(0.0, pb.data());
    // (the skinning matrices only: G&W's flattened root makes his normal matrices 100x larger)
    double seam = 0.0;
    for (size_t i = 0; i < pa.size(); ++i)
      if (i % 24u < 12u) seam = std::max(seam, (double)std::fabs(pa[i] - pb[i]));
    // ... and wraps: tau and tau + loop pose the same
    asset->evaluate_skin_matrices(7.25 + loop, pa.data());
    asset->evaluate_skin_matrices(7.25, pb.data());
    double wrap = 0.0;
    for (size_t i = 0; i < pa.size(); ++i)
      if (i % 24u < 12u) wrap = std::max(wrap, (double)std::fabs(pa[i] - pb[i]));
    CHECK(wrap < 1e-3);
    std::printf("live asset %-16s c%d: %6zu verts (%zu opaque) %3zu mats %3zu tex %5.1f MiB, palette %3d, loop %4d, "
                "err rel %.1e/%.1e/%.1e, seam %.4f, build %.0f ms\n",
                fighter_slug(fc.first), fc.second, verts.size(), (size_t)asset->opaque_vertex_count(),
                asset->materials().size(), asset->textures().size(), asset->gpu_bytes() / 1048576.0, pal, loop, rel0,
                rel_t, rel_f, seam, build_ms);
    CHECK(seam < 0.05);
  }
  std::printf("live assets: slowest build %.0f ms, slowest palette %.1f us\n", build_ms_max, eval_us_max);
}

// Offline export of smooth idle loops (promo video): every 60 Hz frame of exactly one loop per
// fighter/costume and size, to <root>/<slug>_c<costume>_<w>x<h>/frame_####.png + manifest.json.
// MELEE_HSD_ANIM_EXPORT=<root>; MELEE_HSD_ANIM_EXPORT_LIST="ckind:costume,..." (default: the promo set);
// MELEE_HSD_ANIM_EXPORT_SIZES="512x640,768x960" (default both).
int run_anim_export(IsoReader& iso, const std::string& root) {
  using namespace host::hsd_render;
  std::vector<std::pair<int, int>> list;
  if (const char* l = std::getenv("MELEE_HSD_ANIM_EXPORT_LIST"); l && *l) {
    const char* p = l;
    int k = 0, c = 0, used = 0;
    while (std::sscanf(p, "%d:%d%n", &k, &c, &used) == 2) {
      list.push_back({k, c});
      p += used;
      if (*p == ',') ++p;
      else break;
    }
  } else {
    // Fox, Falco, Marth c0-c3, Sheik, Jigglypuff, Peach, C. Falcon, Ice Climbers, Samus, Pikachu,
    // Ganondorf, Yoshi
    list = {{2, 0}, {20, 0}, {9, 0}, {9, 1}, {9, 2}, {9, 3}, {19, 0}, {15, 0}, {12, 0},
            {0, 0}, {14, 0}, {16, 0}, {13, 0}, {25, 0}, {17, 0}};
  }
  std::vector<std::pair<int, int>> sizes;
  if (const char* sz = std::getenv("MELEE_HSD_ANIM_EXPORT_SIZES"); sz && *sz) {
    const char* p = sz;
    int w = 0, h = 0, used = 0;
    while (std::sscanf(p, "%dx%d%n", &w, &h, &used) == 2) {
      sizes.push_back({w, h});
      p += used;
      if (*p == ',') ++p;
      else break;
    }
  } else {
    sizes = {{512, 640}, {768, 960}};
  }
  struct Job {
    int ckind, costume, w, h;
    LoopDats dats;
  };
  std::vector<Job> jobs;
  for (const auto& fc : list) {
    LoopDats d = read_loop_dats(iso, fc.first, fc.second);
    if (d.cost.empty()) {
      std::printf("export: %s c%d not on the disc\n", fighter_slug(fc.first), fc.second);
      ++g_failures;
      continue;
    }
    for (const auto& s : sizes) jobs.push_back({fc.first, fc.second, s.first, s.second, d});
  }
  std::atomic<size_t> next{0};
  std::mutex out_mu;
  std::vector<std::string> index_lines(jobs.size());
  auto worker = [&]() {
    for (;;) {
      const size_t ji = next.fetch_add(1);
      if (ji >= jobs.size()) return;
      const Job& j = jobs[ji];
      const char* anim_env = std::getenv("MELEE_HSD_ANIM_EXPORT_ANIM");
      const std::string anim_tag = (anim_env && *anim_env) ? std::string("_") + anim_env : std::string();
      const std::string name = std::string(fighter_slug(j.ckind)) + "_c" + std::to_string(j.costume) + anim_tag + "_" +
                               std::to_string(j.w) + "x" + std::to_string(j.h);
      const std::filesystem::path dir = std::filesystem::u8path(root) / name;
      std::error_code ec;
      std::filesystem::create_directories(dir, ec);
      FighterRenderOptions o = loop_opts(j.dats, j.ckind, j.costume);
      // MELEE_HSD_ANIM_EXPORT_ANIM=<name>: another GmRstM motion than the fighter's default (e.g. Win1Wait)
      if (const char* an = std::getenv("MELEE_HSD_ANIM_EXPORT_ANIM"); an && *an) o.preferred_anim = an;
      std::vector<uint8_t> first_px, prev_px;
      std::vector<double> deltas;
      std::vector<Box> boxes;
      FighterAnimLoopInfo info{};
      const auto t0 = std::chrono::steady_clock::now();
      const bool ok = render_fighter_anim_frames(
          j.dats.cost.data(), j.dats.cost.size(), j.dats.ftd.empty() ? nullptr : j.dats.ftd.data(), j.dats.ftd.size(),
          j.dats.anim.empty() ? nullptr : j.dats.anim.data(), j.dats.anim.size(), o, j.w, j.h, 0,
          [&](int k, int, const std::vector<uint8_t>& px) {
            char fn[32];
            std::snprintf(fn, sizeof fn, "frame_%04d.png", k);
            stbi_write_png((dir / fn).u8string().c_str(), j.w, j.h, 4, px.data(), j.w * 4);
            if (k == 0) first_px = px;
            else deltas.push_back(frame_delta(prev_px.data(), px.data(), j.w, j.h, j.w));
            boxes.push_back(frame_box(px.data(), j.w, j.h, j.w));
            prev_px = px;
            return true;
          },
          &info);
      const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
      // MELEE_HSD_ANIM_EXPORT_SHEET=<max frames>: also the in-game sheet at this size (sheet.png +
      // sheet.txt "<fps> <frames> <cols> <rows> <loop>", the cache sidecar's line), for comparison
      if (const char* sh = std::getenv("MELEE_HSD_ANIM_EXPORT_SHEET"); sh && std::atoi(sh) > 0 && ok) {
        FighterAnimStripSpec spec{};
        spec.frame_w = j.w;
        spec.frame_h = j.h;
        spec.max_frames = std::atoi(sh);
        std::vector<uint8_t> atlas;
        FighterAnimLoopInfo si{};
        float sfps = 0.0f;
        if (render_fighter_anim_strip(j.dats.cost.data(), j.dats.cost.size(),
                                      j.dats.ftd.empty() ? nullptr : j.dats.ftd.data(), j.dats.ftd.size(),
                                      j.dats.anim.empty() ? nullptr : j.dats.anim.data(), j.dats.anim.size(), o, spec,
                                      &atlas, &sfps, &si)) {
          stbi_write_png((dir / "sheet.png").u8string().c_str(), si.cols * j.w, si.rows * j.h, 4, atlas.data(),
                         si.cols * j.w * 4);
          std::ofstream tf(dir / "sheet.txt", std::ios::binary | std::ios::trunc);
          tf << sfps << " " << si.frames << " " << si.cols << " " << si.rows << " " << si.loop_frames << "\n";
        }
      }
      std::lock_guard<std::mutex> lk(out_mu);
      if (!ok) {
        std::printf("export: %s FAILED\n", name.c_str());
        ++g_failures;
        continue;
      }
      deltas.push_back(frame_delta(prev_px.data(), first_px.data(), j.w, j.h, j.w));  // the seam
      const LoopMotion m = finish_loop_motion(std::move(deltas), boxes);
      {
        std::ofstream mf(dir / "manifest.json", std::ios::binary | std::ios::trunc);
        char buf[640];
        std::snprintf(buf, sizeof buf,
                      "{\n  \"fighter\": \"%s\",\n  \"ckind\": %d,\n  \"costume\": %d,\n  \"width\": %d,\n"
                      "  \"height\": %d,\n  \"fps\": 60,\n  \"frame_count\": %d,\n  \"loop_frames\": %.0f,\n"
                      "  \"loop_seconds\": %.6f,\n  \"pattern\": \"frame_%%04d.png\",\n  \"loops_seamlessly\": true,\n"
                      "  \"alpha\": \"straight\"\n}\n",
                      fighter_slug(j.ckind), j.ckind, j.costume, j.w, j.h, info.frames, (double)info.loop_frames,
                      (double)info.loop_frames / 60.0);
        mf << buf;
      }
      char line[256];
      std::snprintf(line, sizeof line, "    {\"dir\": \"%s\", \"frame_count\": %d, \"loop_seconds\": %.6f}", name.c_str(),
                    info.frames, (double)info.loop_frames / 60.0);
      index_lines[ji] = line;
      std::printf("export %-28s %3d frames (loop %.0f ticks = %.3f s) %.1f s | delta median %.3f seam/med %.2f "
                  "max/med %.2f spike %.2f seam spike %.2f | bbox jump %d jerk %d | dyn drift %.4f rad\n",
                  name.c_str(), info.frames, (double)info.loop_frames, (double)info.loop_frames / 60.0, secs, m.median,
                  m.seam_over_median, m.max_over_median, m.spike_max, m.seam_spike, m.bbox_jump_max, m.bbox_jerk_max,
                  (double)info.dyn_seam_rad);
    }
  };
  const unsigned nthreads = std::clamp(std::thread::hardware_concurrency() / 3u, 1u, 6u);
  std::vector<std::thread> pool;
  for (unsigned i = 0; i < nthreads; ++i) pool.emplace_back(worker);
  for (auto& t : pool) t.join();
  std::ofstream idx(std::filesystem::u8path(root) / "manifest.json", std::ios::binary | std::ios::trunc);
  idx << "{\n  \"fps\": 60,\n  \"note\": \"each folder is exactly one loop of the idle; frame_0000 follows the last "
         "frame seamlessly\",\n  \"sequences\": [\n";
  bool first = true;
  for (const auto& l : index_lines) {
    if (l.empty()) continue;
    idx << (first ? "" : ",\n") << l;
    first = false;
  }
  idx << "\n  ]\n}\n";
  return g_failures ? 1 : 0;
}


}  // namespace

int main(int argc, char** argv) {
  using namespace host::hsd_render;
  using Clock = std::chrono::steady_clock;

  // 1. Metadata table checks
  CHECK(renderer_cache_version() == 14u);
  for (int c = 0; c < 26; ++c) {
    CHECK(fighter_code(c) != nullptr);
    CHECK(fighter_slug(c) != nullptr);
    CHECK(!fighter_data_filename(c).empty());
    CHECK(!fighter_wait_anim_filename(c).empty());
    CHECK(!fighter_result_anim_filename(c).empty());
    CHECK(!fighter_costume_filename(c, 0).empty());
    CHECK(fighter_costume_count(c) >= 4 && fighter_costume_count(c) <= 6);
  }
  CHECK(fighter_costume_count(0) == 6);  // Captain Falcon
  CHECK(fighter_costume_count(2) == 4);  // Fox
  CHECK(fighter_costume_count(3) == 4);  // Mr. Game & Watch
  CHECK(fighter_costume_count(9) == 5);  // Marth
  CHECK(fighter_costume_filename(19, 0) == "PlSkNr.dat");  // Sheik
  CHECK(fighter_costume_filename(2, 1) == "PlFxOr.dat");   // Red/Orange Fox
  CHECK(fighter_result_anim_filename(14) == "GmRstMPn.dat");
  CHECK(fighter_nana_costume_filename(0) == "PlNnNr.dat");
  for (int s = 0; s < 29; ++s) {
    CHECK(stage_dat_filename(s) != nullptr);
    CHECK(stage_slug(s) != nullptr);
  }
  CHECK(std::strcmp(stage_dat_filename(24), "GrNBa.dat") == 0);
  CHECK(std::strcmp(stage_dat_filename(25), "GrNLa.dat") == 0);
  // mnStageSel icon 7 is Yoshi's Island (stkind 0x10, the Yoshi series row) and icon 9 Green Greens
  // (stkind 0x11, the Kirby row): mnStageSel_803F06D0 + stage_id_map in the decomp.
  CHECK(std::strcmp(stage_dat_filename(7), "GrYt.dat") == 0);
  CHECK(std::strcmp(stage_dat_filename(9), "GrGr.dat") == 0);
  CHECK(std::strcmp(stage_dat_filename(6), "GrSt.dat") == 0);
  CHECK(std::strcmp(stage_dat_filename(8), "GrIz.dat") == 0);
  CHECK(std::strcmp(stage_dat_filename(18), "GrPs.dat") == 0);
  CHECK(std::strcmp(stage_dat_filename(26), "GrOp.dat") == 0);

  // 1b. The HD render cache's prune: only files of the cache's own name pattern with another
  // renderer version (or interrupted writes over an hour old) are removed.
  {
    bool tmp = false;
    CHECK(render_cache_file_version("icon_mario_0_v12_0123456789abcdef.png") == 12);
    CHECK(render_cache_file_version("stage_battlefield_1280x720_v13_0123456789abcdef.png") == 13);
    CHECK(render_cache_file_version("anim_fox_2_v9_0123456789abcdef.png.fps") == 9);
    CHECK(render_cache_file_version("portrait_ice_climbers_1_v7_0123456789abcdef.png.tmp.42", &tmp) == 7 && tmp);
    CHECK(render_cache_file_version("icon_mario_0_v12_0123456789ABCDEF.png") == -1);   // not lower-case hex
    CHECK(render_cache_file_version("icon_mario_0_v12_0123456789abcde.png") == -1);    // 15 hex digits
    CHECK(render_cache_file_version("notes_v12_0123456789abcdef.png") == -1);          // another prefix
    CHECK(render_cache_file_version("icon_mario_0_v12_0123456789abcdef.png.bak") == -1);
    CHECK(render_cache_file_version("icon_mario_0_12_0123456789abcdef.png") == -1);    // no _v
    CHECK(render_cache_file_version("icon_v_0123456789abcdef.png") == -1);
    CHECK(render_cache_file_version("") == -1);
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "mu_hsd_cache_prune_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "sub", ec);
    const std::string cur = std::to_string(kRendererCacheVersion);
    const char* const keep[] = {"keep.txt", "user_v1_0123456789abcdef.png", "sub"};
    const std::string keep_cur[] = {"icon_mario_0_v" + cur + "_0123456789abcdef.png",
                                    "anim_fox_0_v" + cur + "_0123456789abcdef.png.fps",
                                    "anim_fox_0_v" + cur + "_0123456789abcdef.png.tmp.3"};   // young: in flight
    const char* const gone[] = {"icon_mario_0_v1_0123456789abcdef.png", "anim_fox_0_v12_0123456789abcdef.png.fps",
                                "stage_fd_640x360_v11_fedcba9876543210.png", "portrait_peach_3_v5_0000000000000000.png.tmp.0"};
    auto touch = [&](const fs::path& p) { std::ofstream(p, std::ios::binary) << "x"; };
    for (const char* n : keep) if (std::strcmp(n, "sub") != 0) touch(dir / n);
    for (const auto& n : keep_cur) touch(dir / n);
    for (const char* n : gone) touch(dir / n);
    touch(dir / "sub" / "icon_mario_0_v1_0123456789abcdef.png");   // never recursive
    CHECK(prune_render_cache(dir, kRendererCacheVersion) == 4);
    for (const char* n : keep) CHECK(fs::exists(dir / n));
    for (const auto& n : keep_cur) CHECK(fs::exists(dir / n));
    for (const char* n : gone) CHECK(!fs::exists(dir / n));
    CHECK(fs::exists(dir / "sub" / "icon_mario_0_v1_0123456789abcdef.png"));
    CHECK(prune_render_cache(dir / "missing", kRendererCacheVersion) == 0);
    CHECK(prune_render_cache(fs::path(), kRendererCacheVersion) == 0);
    fs::remove_all(dir, ec);
  }

  // 2. Fuzz / refusal safety checks
  std::vector<uint8_t> pixels;
  StageSchematic bad_sc{};
  FighterRenderOptions bad_opts{};
  FighterAnimStripSpec bad_strip{};
  uint8_t bad_rgb[3] = {0, 0, 0};
  const std::vector<uint8_t> zeros(4096, 0), noise(4096, 0xA5);
  CHECK(!render_fighter_bust_icon(nullptr, 0, nullptr, 0, nullptr, 0, 2, 0, 256, 256, &pixels));
  CHECK(!render_fighter_bust_icon(zeros.data(), zeros.size(), nullptr, 0, nullptr, 0, 2, 0, 256, 256, &pixels));
  CHECK(!render_fighter_portrait(noise.data(), noise.size(), nullptr, 0, nullptr, 0, 2, 0, 256, 320, &pixels));
  CHECK(!render_fighter_anim_strip(nullptr, 0, nullptr, 0, nullptr, 0, bad_opts, bad_strip, &pixels, nullptr));
  CHECK(!render_fighter_anim_strip(zeros.data(), zeros.size(), nullptr, 0, nullptr, 0, bad_opts, bad_strip, &pixels, nullptr));
  CHECK(!extract_costume_swatch_rgb(nullptr, 0, nullptr, 0, 2, 0, bad_rgb));
  CHECK(!extract_costume_swatch_rgb(zeros.data(), zeros.size(), nullptr, 0, 2, 0, bad_rgb));
  CHECK(!extract_costume_swatch_rgb(noise.data(), noise.size(), nullptr, 0, 2, 0, bad_rgb));
  CHECK(!render_stage_preview(zeros.data(), zeros.size(), 24, 640, 360, &pixels));
  CHECK(!render_stage_card(noise.data(), noise.size(), 24, 320, 180, &pixels));
  CHECK(!extract_stage_schematic(nullptr, 0, &bad_sc));
  CHECK(!extract_stage_schematic(zeros.data(), zeros.size(), &bad_sc));
  CHECK(!extract_stage_schematic(noise.data(), noise.size(), &bad_sc));

  // 3. Full ISO contact sheets & timing benchmarks
  if (argc > 1) {
    IsoReader iso;
    CHECK(iso.open(argv[1]));
    if (!iso.entries.empty()) {
      const std::string out_dir = (argc > 2) ? std::string(argv[2]) : std::string();
      if (!out_dir.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::u8path(out_dir), ec);
      }

      // Framing probe (development aid): MELEE_HSD_PROBE="ckind,costume,preset,w,h[,anim[,yaw[,pitch]]]"
      // renders one fighter to <out_dir>/probe.png and exits. Empty anim keeps the per-fighter default.
      if (const char* probe = std::getenv("MELEE_HSD_PROBE"); probe && *probe && !out_dir.empty()) {
        int pk = 0, pc = 0, pp = 0, pw = 384, ph = 384;
        char anim_name[64] = {0};
        float pyaw = 0.0f, ppitch = 0.0f;
        const int n = std::sscanf(probe, "%d,%d,%d,%d,%d,%63[^,],%f,%f", &pk, &pc, &pp, &pw, &ph, anim_name, &pyaw, &ppitch);
        const auto cost = iso.read(fighter_costume_filename(pk, pc));
        const auto ftd = iso.read(fighter_data_filename(pk));
        auto anim = iso.read(fighter_result_anim_filename(pk));
        if (anim.empty()) anim = iso.read(fighter_wait_anim_filename(pk));
        const auto ncost = iso.read(fighter_nana_costume_filename(pc));
        const auto nftd = iso.read("PlNn.dat");
        FighterRenderOptions opts{};
        opts.preset = (FighterPreset)pp;
        opts.backdrop = pp == 0 ? BackdropMode::StudioIndigo : BackdropMode::Transparent;
        opts.ckind = pk;
        opts.costume = pc;
        if (n >= 6 && anim_name[0] && std::strcmp(anim_name, "-") != 0) opts.preferred_anim = anim_name;
        if (n >= 7) { opts.use_custom_yaw = true; opts.yaw_deg = pyaw; }
        if (n >= 8) { opts.use_custom_pitch = true; opts.pitch_deg = ppitch; }
        if (pk == 14) {
          opts.partner_costume_dat = ncost.data();
          opts.partner_costume_size = ncost.size();
          opts.partner_fighter_dat = nftd.data();
          opts.partner_fighter_size = nftd.size();
        }
        std::vector<uint8_t> px;
        const bool ok = render_fighter(cost.data(), cost.size(), ftd.data(), ftd.size(), anim.data(), anim.size(),
                                       pw, ph, opts, &px);
        if (ok) stbi_write_png((out_dir + "/probe.png").c_str(), pw, ph, 4, px.data(), pw * 4);
        std::printf("probe %s\n", ok ? "ok" : "failed");
        return ok ? 0 : 1;
      }

      // Smooth idle export (promo video): MELEE_HSD_ANIM_EXPORT=<root>, see run_anim_export.
      if (const char* ex = std::getenv("MELEE_HSD_ANIM_EXPORT"); ex && *ex) {
        return run_anim_export(iso, ex);
      }

      // Idle loop table (development aid): MELEE_HSD_ANIM_INFO=1 prints every fighter's loop length
      // and the door and VS Splash sheets it gets (frames, fps, grid, MiB), and exits.
      if (const char* ai = std::getenv("MELEE_HSD_ANIM_INFO"); ai && *ai == '1') {
        for (int k = 0; k < 26; ++k) {
          const LoopDats d = read_loop_dats(iso, k, 0);
          if (d.cost.empty()) continue;
          const FighterRenderOptions o = loop_opts(d, k, 0);
          FighterAnimLoopInfo info{};
          int count = 0;
          render_fighter_anim_frames(d.cost.data(), d.cost.size(), d.ftd.data(), d.ftd.size(), d.anim.data(),
                                     d.anim.size(), o, 32, 40, 1, [&](int, int, const std::vector<uint8_t>&) {
                                       ++count;
                                       return true;
                                     },
                                     &info);
          const int loop = (int)info.loop_frames;
          const int nd = fighter_anim_frame_count(loop, kAnimSheetFramesDoor);
          const int nl = fighter_anim_frame_count(loop, kAnimSheetFramesLarge);
          int dc = 0, dr = 0, lc = 0, lr = 0;
          fighter_anim_sheet_grid(nd, 256, 320, &dc, &dr);
          fighter_anim_sheet_grid(nl, 384, 480, &lc, &lr);
          std::printf("%-16s loop %4d ticks (%.2f s) | door %2d frames %5.2f fps %dx%d %5.1f MiB | vs %2d frames %5.2f fps "
                      "%dx%d %5.1f MiB | dyn drift %.4f rad\n",
                      fighter_slug(k), loop, loop / 60.0, nd, nd * 60.0 / loop, dc, dr,
                      dc * dr * 256.0 * 320.0 * 4.0 / 1048576.0, nl, nl * 60.0 / loop, lc, lr,
                      lc * lr * 384.0 * 480.0 * 4.0 / 1048576.0, (double)info.dyn_seam_rad);
        }
        return 0;
      }

      // Stage model probe (development aid): MELEE_HSD_STAGE_PROBE="icon[,mask_hex]" renders that stage
      // with the given map_head models to <out_dir>/stage_probe.png; with no mask, every model on its own
      // into a numbered sheet (<out_dir>/stage_probe_models.png) and exits.
      if (const char* sp = std::getenv("MELEE_HSD_STAGE_PROBE"); sp && *sp && !out_dir.empty()) {
        int icon = 0;
        unsigned long long mask = 0;
        const int n = std::sscanf(sp, "%d,%llx", &icon, &mask);
        const auto sdat = iso.read(stage_dat_filename(icon));
        StageRenderOptions so{};
        so.stage_icon_idx = icon;
        so.ssaa = 1;
        if (n >= 2) {
          so.model_mask = mask;
          const bool ok = render_stage(sdat.data(), sdat.size(), 960, 540, so, &pixels);
          if (ok) stbi_write_png((out_dir + "/stage_probe.png").c_str(), 960, 540, 4, pixels.data(), 960 * 4);
          std::printf("stage probe %s\n", ok ? "ok" : "failed");
          return ok ? 0 : 1;
        }
        constexpr int cw = 384, ch = 216;
        const int sw = 6 * (cw + 8) + 8, sh = 6 * (ch + 8) + 8;
        std::vector<uint8_t> sheet((size_t)sw * sh * 4u, 0);
        fill_rect(sheet, sw, sh, 0, 0, sw, sh, 60, 20, 60);
        for (int m = 0; m < 36; ++m) {
          so.model_mask = 1ull << m;
          if (!render_stage(sdat.data(), sdat.size(), cw, ch, so, &pixels)) continue;
          std::printf("model %d drawn\n", m);
          blit_rgba(sheet, sw, sh, pixels, cw, ch, 8 + (m % 6) * (cw + 8), 8 + (m / 6) * (ch + 8), false);
        }
        stbi_write_png((out_dir + "/stage_probe_models.png").c_str(), sw, sh, 4, sheet.data(), sw * 4);
        return 0;
      }

      // ---- 3-. The live GPU fighter's assets (MELEE_HSD_LIVE_ONLY=1: these alone) ----
      check_live_assets(iso);
      if (const char* lo = std::getenv("MELEE_HSD_LIVE_ONLY"); lo && *lo == '1') {
        std::puts(g_failures ? "FAILED" : "OK");
        return g_failures ? 1 : 0;
      }

      const auto nana_cost = iso.read(fighter_nana_costume_filename(0));
      const auto nana_ftd = iso.read("PlNn.dat");
      CHECK(!nana_cost.empty());

      // ---- 3a. All 26 fighters: 256x256 bust icons (v4 GmRstM + ftDynamics + Ice Climbers duo) ----
      constexpr int kIconCols = 6, kIconRows = 5, kIconW = 256, kIconH = 256, kPad = 8;
      const int isheet_w = kIconCols * (kIconW + kPad) + kPad;
      const int isheet_h = kIconRows * (kIconH + kPad) + kPad;
      std::vector<uint8_t> icon_sheet((size_t)isheet_w * isheet_h * 4u, 0);
      fill_rect(icon_sheet, isheet_w, isheet_h, 0, 0, isheet_w, isheet_h, 6, 8, 18);

      double bust_total_ms = 0.0;
      for (int c = 0; c < 26; ++c) {
        const auto cost = iso.read(fighter_costume_filename(c, 0));
        const auto ftd = iso.read(fighter_data_filename(c));
        auto anim = iso.read(fighter_result_anim_filename(c));
        if (anim.empty()) anim = iso.read(fighter_wait_anim_filename(c));
        CHECK(!cost.empty());
        CHECK(!anim.empty());
        FighterRenderOptions opts{};
        opts.preset = FighterPreset::BustIcon;
        opts.backdrop = BackdropMode::StudioIndigo;
        opts.ckind = c;
        opts.costume = 0;
        opts.ssaa = 2;
        if (c == 14 && !nana_cost.empty()) {
          opts.partner_costume_dat = nana_cost.data();
          opts.partner_costume_size = nana_cost.size();
          opts.partner_fighter_dat = nana_ftd.empty() ? nullptr : nana_ftd.data();
          opts.partner_fighter_size = nana_ftd.size();
        }
        const auto t0 = Clock::now();
        const bool ok = render_fighter(
            cost.data(), cost.size(), ftd.data(), ftd.size(), anim.data(), anim.size(),
            kIconW, kIconH, opts, &pixels);
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        bust_total_ms += ms;
        CHECK(ok);
        if (ok) {
          const int col = c % kIconCols, row = c / kIconCols;
          blit_rgba(icon_sheet, isheet_w, isheet_h, pixels, kIconW, kIconH,
                    kPad + col * (kIconW + kPad), kPad + row * (kIconH + kPad), false);
        }
      }
      std::printf("26 fighter bust icons (256x256): total %.1f ms (avg %.1f ms/fighter)\n",
                  bust_total_ms, bust_total_ms / 26.0);
      if (!out_dir.empty()) {
        stbi_write_png((out_dir + "/fighters_bust_icons_26.png").c_str(),
                       isheet_w, isheet_h, 4, icon_sheet.data(), isheet_w * 4);
      }

      // ---- 3b. All 26 fighters: 512x640 posed transparent portraits ----
      constexpr int kPortW = 512, kPortH = 640;
      constexpr int kCellW = 256, kCellH = 320;
      const int psheet_w = kIconCols * (kCellW + kPad) + kPad;
      const int psheet_h = kIconRows * (kCellH + kPad) + kPad;
      std::vector<uint8_t> port_sheet((size_t)psheet_w * psheet_h * 4u, 0);
      fill_rect(port_sheet, psheet_w, psheet_h, 0, 0, psheet_w, psheet_h, 10, 12, 28);

      double port_total_ms = 0.0;
      double luma_sum = 0.0;
      int luma_cnt = 0;
      for (int c = 0; c < 26; ++c) {
        const auto cost = iso.read(fighter_costume_filename(c, 0));
        const auto ftd = iso.read(fighter_data_filename(c));
        auto anim = iso.read(fighter_result_anim_filename(c));
        if (anim.empty()) anim = iso.read(fighter_wait_anim_filename(c));
        FighterRenderOptions opts{};
        opts.preset = FighterPreset::HeroPortrait;
        opts.backdrop = BackdropMode::Transparent;
        opts.ckind = c;
        opts.costume = 0;
        opts.ssaa = 2;
        if (c == 14 && !nana_cost.empty()) {
          opts.partner_costume_dat = nana_cost.data();
          opts.partner_costume_size = nana_cost.size();
          opts.partner_fighter_dat = nana_ftd.empty() ? nullptr : nana_ftd.data();
          opts.partner_fighter_size = nana_ftd.size();
        }
        const auto t0 = Clock::now();
        const bool ok = render_fighter(
            cost.data(), cost.size(), ftd.data(), ftd.size(), anim.data(), anim.size(),
            kPortW, kPortH, opts, &pixels);
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        port_total_ms += ms;
        CHECK(ok);
        if (ok) {
          double cov = 0.0, luma = 0.0;
          measure_fg_stats(pixels, kPortW, kPortH, &cov, &luma);
          if (c != 3) {  // G&W is intentionally dark charcoal
            luma_sum += luma;
            ++luma_cnt;
          }
          CHECK(cov > 0.08 && cov < 0.90);
          // Door framing: the head is never cut (no pixel on the top row) and sits near the top, and
          // the figure fills the frame's height (tall fighters run off the bottom edge; a sword, tail
          // or hand tip may leave the sides). The still is framed on its whole idle loop, so a loop
          // that turns (Pichu's spin) leaves its first frame's head a little lower.
          {
            int top_row = 0, bx0 = kPortW, bx1 = -1, by0 = kPortH, by1 = -1;
            for (int y = 0; y < kPortH; ++y) {
              for (int x = 0; x < kPortW; ++x) {
                if (pixels[((size_t)y * kPortW + x) * 4u + 3] <= 128) continue;
                if (y == 0) ++top_row;
                bx0 = std::min(bx0, x); bx1 = std::max(bx1, x);
                by0 = std::min(by0, y); by1 = std::max(by1, y);
              }
            }
            const bool head_high = by0 <= kPortH * 0.14 || (bx1 - bx0) > kPortW * 0.9;  // width-limited: Pichu's ears
            const bool fills = (by1 - by0) > kPortH * 0.78 || (bx1 - bx0) > kPortW * 0.85;
            if (top_row > 2 || !head_high || !fills) {
              std::printf("  FAIL portrait %s: top px=%d bbox=%d,%d..%d,%d\n", fighter_slug(c), top_row, bx0, by0, bx1, by1);
            }
            CHECK(top_row <= 2);
            CHECK(head_high);
            CHECK(fills);
          }
          if (c == 1 || c == 2 || c == 3 || c == 9 || c == 10 || c == 16 || c == 19) {
            std::printf("  portrait %-15s: %.1f ms | cov=%.1f%% | mean_luma=%.1f\n",
                        fighter_slug(c), ms, cov * 100.0, luma);
            if (!out_dir.empty()) {
              stbi_write_png((out_dir + "/portrait_" + fighter_slug(c) + "_512x640.png").c_str(),
                             kPortW, kPortH, 4, pixels.data(), kPortW * 4);
            }
          }
          // Downsample 2x into contact sheet cell over Main Stage dark indigo card
          std::vector<uint8_t> half((size_t)kCellW * kCellH * 4u, 0);
          for (int y = 0; y < kCellH; ++y) {
            for (int x = 0; x < kCellW; ++x) {
              unsigned sr = 0, sg = 0, sb = 0, sa = 0;
              for (int k = 0; k < 4; ++k) {
                const uint8_t* p = &pixels[((size_t)(y * 2 + (k >> 1)) * kPortW + (x * 2 + (k & 1))) * 4u];
                sr += p[0] * p[3]; sg += p[1] * p[3]; sb += p[2] * p[3]; sa += p[3];
              }
              uint8_t* o = &half[((size_t)y * kCellW + x) * 4u];
              if (sa) { o[0] = (uint8_t)(sr / sa); o[1] = (uint8_t)(sg / sa); o[2] = (uint8_t)(sb / sa); }
              o[3] = (uint8_t)(sa / 4);
            }
          }
          const int col = c % kIconCols, row = c / kIconCols;
          const int ox = kPad + col * (kCellW + kPad), oy = kPad + row * (kCellH + kPad);
          // Port-tinted backing card per column to verify cutout separation
          static constexpr uint8_t kCardBg[4][3] = {
            {72, 22, 34}, {22, 42, 88}, {76, 56, 20}, {18, 62, 42}
          };
          const auto& bg = kCardBg[c % 4];
          fill_rect(port_sheet, psheet_w, psheet_h, ox, oy, kCellW, kCellH, bg[0], bg[1], bg[2]);
          blit_rgba(port_sheet, psheet_w, psheet_h, half, kCellW, kCellH, ox, oy, true);
        }
      }
      std::printf("26 fighter portraits (512x640): total %.1f ms (avg %.1f ms/fighter, avg luma %.1f)\n",
                  port_total_ms, port_total_ms / 26.0, luma_cnt ? luma_sum / luma_cnt : 0.0);
      if (!out_dir.empty()) {
        stbi_write_png((out_dir + "/fighters_portraits_26.png").c_str(),
                       psheet_w, psheet_h, 4, port_sheet.data(), psheet_w * 4);
      }

      // ---- 3c. All 6 legal stages at 1280x720 + 2x3 showcase sheet ----
      static constexpr int kLegal[6] = {24, 25, 6, 26, 8, 18};  // BF, FD, YS, DL, FoD, PS
      constexpr int kPrevW = 1280, kPrevH = 720;
      constexpr int kShowW = 640, kShowH = 360;
      const int lsheet_w = 3 * (kShowW + kPad) + kPad;
      const int lsheet_h = 2 * (kShowH + kPad) + kPad;
      std::vector<uint8_t> legal_sheet((size_t)lsheet_w * lsheet_h * 4u, 0);
      fill_rect(legal_sheet, lsheet_w, lsheet_h, 0, 0, lsheet_w, lsheet_h, 6, 8, 18);

      double legal_total_ms = 0.0;
      std::vector<uint8_t> sample_png_bytes;
      for (int i = 0; i < 6; ++i) {
        const int idx = kLegal[i];
        const auto sdat = iso.read(stage_dat_filename(idx));
        CHECK(!sdat.empty());
        const auto t0 = Clock::now();
        const bool ok = render_stage_preview(sdat.data(), sdat.size(), idx, kPrevW, kPrevH, &pixels);
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        legal_total_ms += ms;
        CHECK(ok);
        std::printf("  legal stage %-20s (1280x720): %.1f ms\n", stage_slug(idx), ms);
        if (ok) {
          if (!out_dir.empty()) {
            const std::string p = out_dir + "/stage_" + stage_slug(idx) + "_720p.png";
            stbi_write_png(p.c_str(), kPrevW, kPrevH, 4, pixels.data(), kPrevW * 4);
            if (i == 0) {
              std::ifstream in(p, std::ios::binary);
              sample_png_bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            }
          }
          // Downsample 2x into 2x3 legal showcase sheet
          std::vector<uint8_t> half((size_t)kShowW * kShowH * 4u, 255);
          for (int y = 0; y < kShowH; ++y) {
            for (int x = 0; x < kShowW; ++x) {
              unsigned sr = 0, sg = 0, sb = 0;
              for (int k = 0; k < 4; ++k) {
                const uint8_t* p = &pixels[((size_t)(y * 2 + (k >> 1)) * kPrevW + (x * 2 + (k & 1))) * 4u];
                sr += p[0]; sg += p[1]; sb += p[2];
              }
              uint8_t* o = &half[((size_t)y * kShowW + x) * 4u];
              o[0] = (uint8_t)(sr / 4); o[1] = (uint8_t)(sg / 4); o[2] = (uint8_t)(sb / 4); o[3] = 255;
            }
          }
          const int col = i % 3, row = i / 3;
          blit_rgba(legal_sheet, lsheet_w, lsheet_h, half, kShowW, kShowH,
                    kPad + col * (kShowW + kPad), kPad + row * (kShowH + kPad), false);
        }
      }
      std::printf("6 legal stages (1280x720): total %.1f ms (avg %.1f ms/stage)\n",
                  legal_total_ms, legal_total_ms / 6.0);
      if (!out_dir.empty()) {
        stbi_write_png((out_dir + "/stages_legal_6.png").c_str(),
                       lsheet_w, lsheet_h, 4, legal_sheet.data(), lsheet_w * 4);
      }

      // Measure warm PNG disk-cache decode speed for 1280x720 stage preview
      if (!sample_png_bytes.empty()) {
        const auto t0 = Clock::now();
        int dw = 0, dh = 0, dch = 0;
        unsigned char* dec = stbi_load_from_memory(sample_png_bytes.data(), (int)sample_png_bytes.size(), &dw, &dh, &dch, 4);
        const double dec_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        CHECK(dec != nullptr && dw == kPrevW && dh == kPrevH);
        if (dec) stbi_image_free(dec);
        std::printf("Warm disk-cache PNG decode (1280x720, %zu KB): %.2f ms\n",
                    sample_png_bytes.size() / 1024, dec_ms);
      }

      // ---- 3d. All 29 stages: collision schematic extraction + 480x270 stage cards ----
      int schematics_ok = 0, schematics_bz = 0;
      for (int s = 0; s < 29; ++s) {
        const auto sdat = iso.read(stage_dat_filename(s));
        StageSchematic sc{};
        const bool sc_ok = extract_stage_schematic(sdat.data(), sdat.size(), &sc);
        CHECK(sc_ok && sc.valid && !sc.segments.empty());
        {
          // Every schematic has ground to stand on, a ledge-to-ledge span, and stays inside its blast box.
          int floors = 0;
          for (const auto& sg : sc.segments) floors += (sg.kind == 0 || sg.kind == 1) ? 1 : 0;
          CHECK(floors >= 1);
          CHECK(sc.main_right_x > sc.main_left_x);
          CHECK(sc.blast_left < 0.0f && sc.blast_right > 0.0f && sc.blast_top > 0.0f && sc.blast_bottom < 0.0f);
          CHECK(sc.bounds_min_x >= sc.blast_left - 0.5f && sc.bounds_max_x <= sc.blast_right + 0.5f);
          CHECK(sc.bounds_min_y >= sc.blast_bottom - 0.5f && sc.bounds_max_y <= sc.blast_top + 0.5f);
        }
        if (sc_ok) ++schematics_ok;
        if (sc_ok && sc.has_blast_zones) ++schematics_bz;
        if (const char* dump = std::getenv("MELEE_TEST_STAGE_SCHEMATIC_DUMP"); dump && *dump == '1') {
          std::printf("schematic %02d %-20s scale %.3f main [%.2f, %.2f] y %.2f plats %d bounds x[%.1f,%.1f] y[%.1f,%.1f] "
                      "blast L %.1f R %.1f T %.1f B %.1f (%s) segs %zu\n",
                      s, stage_slug(s), sc.stage_scale, sc.main_left_x, sc.main_right_x, sc.main_floor_y,
                      sc.platform_count, sc.bounds_min_x, sc.bounds_max_x, sc.bounds_min_y, sc.bounds_max_y,
                      sc.blast_left, sc.blast_right, sc.blast_top, sc.blast_bottom,
                      sc.has_blast_zones ? "disc" : "default", sc.segments.size());
          for (const auto& sg : sc.segments) {
            std::printf("    k%d%s (%.2f, %.2f)-(%.2f, %.2f)\n", (int)sg.kind, sg.is_ledge ? "L" : " ",
                        sg.x0, sg.y0, sg.x1, sg.y1);
          }
        }
        if (s == 24) {  // Battlefield: scale 0.8, 3 platforms, blast zones ~(-224,+224,+200,-108.8)
          CHECK(sc.platform_count == 3);
          CHECK(sc.has_blast_zones);
          CHECK(sc.blast_right > 215.0f && sc.blast_right < 235.0f);
          CHECK(sc.blast_top > 190.0f && sc.blast_top < 210.0f);
        } else if (s == 25) {  // Final Destination: 0 platforms, blast zones (-246,+246,+188,-140)
          CHECK(sc.platform_count == 0);
          CHECK(sc.has_blast_zones);
          CHECK(sc.blast_right > 240.0f && sc.blast_right < 252.0f);
        } else if (s == 6) {   // Yoshi's Story: scale 0.7, blast top ~168, ledges +-56 on the slants
          CHECK(sc.has_blast_zones);
          CHECK(sc.blast_top > 160.0f && sc.blast_top < 176.0f);
          CHECK(std::fabs(sc.main_left_x + 56.0f) < 0.1f && std::fabs(sc.main_right_x - 56.0f) < 0.1f);
        }
        if (s == 24) {  // Battlefield ledges +-68.4
          CHECK(std::fabs(sc.main_left_x + 68.4f) < 0.1f && std::fabs(sc.main_right_x - 68.4f) < 0.1f);
        } else if (s == 26) {  // Dream Land ledges +-77.27, blast +-255 / 250
          CHECK(std::fabs(sc.main_right_x - 77.27f) < 0.1f);
          CHECK(std::fabs(sc.blast_right - 255.0f) < 0.5f && std::fabs(sc.blast_top - 250.0f) < 0.5f);
        } else if (s == 8) {  // Fountain of Dreams ledges +-63.35
          CHECK(std::fabs(sc.main_right_x - 63.35f) < 0.1f);
        } else if (s == 18) {  // Pokemon Stadium ledges +-87.75
          CHECK(std::fabs(sc.main_right_x - 87.75f) < 0.1f);
        }
      }
      std::printf("29 stage schematics extracted: %d/29 valid, %d/29 with exact blast zones\n",
                  schematics_ok, schematics_bz);

      constexpr int kCardW = 480, kCardH = 270;
      const int ssheet_w = 6 * (kCardW / 2 + kPad) + kPad;
      const int ssheet_h = 5 * (kCardH / 2 + kPad) + kPad;
      std::vector<uint8_t> stage_sheet((size_t)ssheet_w * ssheet_h * 4u, 0);
      fill_rect(stage_sheet, ssheet_w, ssheet_h, 0, 0, ssheet_w, ssheet_h, 6, 8, 18);

      double card_total_ms = 0.0;
      for (int s = 0; s < 29; ++s) {
        const auto sdat = iso.read(stage_dat_filename(s));
        CHECK(!sdat.empty());
        const auto t0 = Clock::now();
        const bool ok = render_stage_card(sdat.data(), sdat.size(), s, kCardW, kCardH, &pixels);
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        card_total_ms += ms;
        CHECK(ok);
        if (ok) {
          // Not black, not one flat colour: the render shows a lit stage.
          double sum = 0.0, sum2 = 0.0;
          const size_t npx = (size_t)kCardW * kCardH;
          for (size_t i = 0; i < npx; ++i) {
            const double l = 0.299 * pixels[i * 4] + 0.587 * pixels[i * 4 + 1] + 0.114 * pixels[i * 4 + 2];
            sum += l; sum2 += l * l;
          }
          const double mean = sum / (double)npx, var = sum2 / (double)npx - mean * mean;
          if (mean < 20.0 || var < 60.0) std::printf("  stage card %s looks blank: mean %.1f var %.1f\n", stage_slug(s), mean, var);
          CHECK(mean >= 20.0 && var >= 60.0);
          constexpr int cw = kCardW / 2, ch = kCardH / 2;
          std::vector<uint8_t> half((size_t)cw * ch * 4u, 255);
          for (int y = 0; y < ch; ++y) {
            for (int x = 0; x < cw; ++x) {
              unsigned sr = 0, sg = 0, sb = 0;
              for (int k = 0; k < 4; ++k) {
                const uint8_t* p = &pixels[((size_t)(y * 2 + (k >> 1)) * kCardW + (x * 2 + (k & 1))) * 4u];
                sr += p[0]; sg += p[1]; sb += p[2];
              }
              uint8_t* o = &half[((size_t)y * cw + x) * 4u];
              o[0] = (uint8_t)(sr / 4); o[1] = (uint8_t)(sg / 4); o[2] = (uint8_t)(sb / 4); o[3] = 255;
            }
          }
          const int col = s % 6, row = s / 6;
          blit_rgba(stage_sheet, ssheet_w, ssheet_h, half, cw, ch,
                    kPad + col * (cw + kPad), kPad + row * (ch + kPad), false);
        }
      }
      std::printf("29 stage cards (480x270): total %.1f ms (avg %.1f ms/stage)\n",
                  card_total_ms, card_total_ms / 29.0);
      if (!out_dir.empty()) {
        stbi_write_png((out_dir + "/stages_all_29.png").c_str(),
                       ssheet_w, ssheet_h, 4, stage_sheet.data(), ssheet_w * 4);
      }

      // ---- 3e. Animated 3D fighter idle sheets (Fox costume 1, Marth cape, Peach dress) + DK ----
      // One whole loop at the game's speed (fps = frames / loop seconds), evenly spaced frames, the
      // camera locked on the loop, and the motion even across it: no frame-to-frame change (the seam
      // included) far above the loop's median, and the silhouette's box never jumps.
      {
        static constexpr int kStripFighters[3] = {2, 9, 12};
        for (const int sc : kStripFighters) {
          const int st_costume = (sc == 2) ? 1 : 0;  // Fox in an alternate costume (costume DAT path)
          const auto st_cost = iso.read(fighter_costume_filename(sc, st_costume));
          const auto st_ftd = iso.read(fighter_data_filename(sc));
          auto st_anim = iso.read(fighter_result_anim_filename(sc));
          if (st_anim.empty()) st_anim = iso.read(fighter_wait_anim_filename(sc));
          FighterRenderOptions opts{};
          opts.preset = FighterPreset::HeroPortrait;
          opts.backdrop = BackdropMode::Transparent;
          opts.ckind = sc;
          opts.costume = st_costume;
          opts.ssaa = 2;
          FighterAnimStripSpec spec{};
          spec.frame_w = 256;
          spec.frame_h = 320;
          spec.max_frames = kAnimSheetFramesDoor;
          float fps = 0.0f;
          FighterAnimLoopInfo info{};
          std::vector<uint8_t> atlas;
          const auto t0 = Clock::now();
          const bool ok = render_fighter_anim_strip(
              st_cost.data(), st_cost.size(),
              st_ftd.data(), st_ftd.size(),
              st_anim.data(), st_anim.size(),
              opts, spec, &atlas, &fps, &info);
          const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
          const int aw = info.cols * spec.frame_w;
          const int ah = info.rows * spec.frame_h;
          CHECK(ok);
          CHECK(info.frames >= 16 && info.frames <= kAnimSheetFramesDoor && info.cols * info.rows >= info.frames);
          CHECK(aw <= kMaxAnimSheetSide && ah <= kMaxAnimSheetSide);
          CHECK(atlas.size() == (size_t)aw * ah * 4u);
          // True speed: the sheet's frames last exactly one loop of the 60 Hz animation
          CHECK(info.loop_frames >= 20.0f && std::fabs(fps - info.frames * 60.0f / info.loop_frames) < 1e-3f);
          // Every tick under the cap, else every other, every third ...: Fox's 5 s loop still gets 43
          CHECK(info.frames == fighter_anim_frame_count((int)info.loop_frames, kAnimSheetFramesDoor));
          CHECK(fps >= 8.0f && fps <= 60.0f);
          CHECK(info.dyn_seam_rad < 0.05f);  // the chains are on their periodic path after the warm-up
          if (ok) {
            // Verify real animation motion across frames (frame 0 vs the middle of the loop), and that no
            // frame touches the top edge of its cell (the locked camera must hold the whole loop; the
            // sides may lose a tip, the feet may meet the bottom edge, where the door's bar sits).
            double diff_0_mid = 0.0;
            double cov_min = 1.0, cov_max = 0.0;
            int edge_px_max = 0;
            const int mid = info.frames / 2;
            const size_t cell_px = (size_t)spec.frame_w * spec.frame_h;
            std::vector<const uint8_t*> cells;
            for (int fi = 0; fi < info.frames; ++fi) {
              const int fx0 = (fi % info.cols) * spec.frame_w;
              const int fy0 = (fi / info.cols) * spec.frame_h;
              cells.push_back(&atlas[((size_t)fy0 * aw + fx0) * 4u]);
              size_t opaque = 0;
              int edge_px = 0;
              for (int y = 0; y < spec.frame_h; ++y) {
                for (int x = 0; x < spec.frame_w; ++x) {
                  const uint8_t* p = &atlas[((size_t)(fy0 + y) * aw + (fx0 + x)) * 4u];
                  if (p[3] > 128) {
                    ++opaque;
                    if (y == 0) ++edge_px;  // the head is never cut; sides may lose a tip
                  }
                  if (fi == mid) {
                    const uint8_t* p0 = &atlas[((size_t)y * aw + x) * 4u];
                    diff_0_mid += std::abs((int)p[0] - (int)p0[0]) +
                                  std::abs((int)p[1] - (int)p0[1]) +
                                  std::abs((int)p[2] - (int)p0[2]) +
                                  std::abs((int)p[3] - (int)p0[3]);
                  }
                }
              }
              const double cov = (double)opaque / (double)cell_px;
              cov_min = std::min(cov_min, cov);
              cov_max = std::max(cov_max, cov);
              edge_px_max = std::max(edge_px_max, edge_px);
            }
            diff_0_mid /= (double)(cell_px * 4u);
            const LoopMotion lm = measure_loop_motion(cells, spec.frame_w, spec.frame_h, aw);
            CHECK(cov_min > 0.12 && cov_max < 0.85);
            CHECK(cov_max - cov_min < 0.12);  // Locked framing: the figure's size holds across the loop
            CHECK(diff_0_mid > 0.25);  // Frames visibly animate
            CHECK(edge_px_max <= 2);
            CHECK(lm.seam_spike < 2.0);    // no pop where the loop wraps
            CHECK(lm.spike_max < 3.0);     // no frame jumps out of the motion around it
            CHECK(lm.bbox_jerk_max <= 6);  // the silhouette sweeps, never jumps
            std::printf("%s idle sheet (%d frames, %dx%d grid, %dx%d, loop %.0f ticks, %.2f fps): %.1f ms | "
                        "cov=%.1f..%.1f%% | diff(f0,mid)=%.2f | edge px=%d | delta med %.3f seam/med %.2f max/med %.2f "
                        "spike %.2f seam spike %.2f | bbox jump %d jerk %d | dyn drift %.4f\n",
                        fighter_slug(sc), info.frames, info.cols, info.rows, aw, ah, (double)info.loop_frames, fps, ms,
                        cov_min * 100.0, cov_max * 100.0, diff_0_mid, edge_px_max, lm.median, lm.seam_over_median,
                        lm.max_over_median, lm.spike_max, lm.seam_spike, lm.bbox_jump_max, lm.bbox_jerk_max,
                        (double)info.dyn_seam_rad);
            if (!out_dir.empty()) {
              // Composite over Main Stage dark indigo grid with subtle cell dividers for inspection
              std::vector<uint8_t> preview((size_t)aw * ah * 4u, 255);
              for (int r = 0; r < info.rows; ++r) {
                for (int c = 0; c < info.cols; ++c) {
                  const bool alt = ((r + c) & 1) != 0;
                  fill_rect(preview, aw, ah,
                            c * spec.frame_w, r * spec.frame_h,
                            spec.frame_w, spec.frame_h,
                            alt ? 22 : 16, alt ? 26 : 20, alt ? 54 : 42);
                }
              }
              blit_rgba(preview, aw, ah, atlas, aw, ah, 0, 0, true);
              stbi_write_png((out_dir + "/" + fighter_slug(sc) + "_anim_sheet.png").c_str(),
                             aw, ah, 4, preview.data(), aw * 4);
            }
          }
        }

        // Fixed 2x2 Donkey Kong grid: exactly 4 evenly spaced frames, the tie on its continuous path
        const auto dk_cost = iso.read(fighter_costume_filename(1, 0));
        const auto dk_ftd = iso.read(fighter_data_filename(1));
        auto dk_anim = iso.read(fighter_result_anim_filename(1));
        if (dk_anim.empty()) dk_anim = iso.read(fighter_wait_anim_filename(1));
        FighterRenderOptions dk_opts{};
        dk_opts.preset = FighterPreset::HeroPortrait;
        dk_opts.backdrop = BackdropMode::Transparent;
        dk_opts.ckind = 1;
        dk_opts.costume = 0;
        dk_opts.ssaa = 2;
        FighterAnimStripSpec dk_spec{};
        dk_spec.cols = 2;
        dk_spec.rows = 2;
        dk_spec.frame_w = 128;
        dk_spec.frame_h = 160;
        float dk_fps = 0.0f;
        FighterAnimLoopInfo dk_info{};
        std::vector<uint8_t> dk_atlas;
        const bool dk_ok = render_fighter_anim_strip(
            dk_cost.data(), dk_cost.size(),
            dk_ftd.data(), dk_ftd.size(),
            dk_anim.data(), dk_anim.size(),
            dk_opts, dk_spec, &dk_atlas, &dk_fps, &dk_info);
        CHECK(dk_ok && dk_info.frames == 4 && dk_info.cols == 2 && dk_info.rows == 2);
        CHECK(dk_ok && dk_atlas.size() == (size_t)256 * 320 * 4u);
        CHECK(dk_ok && std::fabs(dk_fps - 4.0f * 60.0f / dk_info.loop_frames) < 1e-3f);

        // The frame-count policy: every tick under the cap, else every other tick, every third, ...
        CHECK(fighter_anim_frame_count(40, 48) == 40);
        CHECK(fighter_anim_frame_count(60, 48) == 30);
        CHECK(fighter_anim_frame_count(120, 48) == 40);
        CHECK(fighter_anim_frame_count(160, 48) == 40);
        int gc = 0, gr = 0;
        fighter_anim_sheet_grid(48, 256, 320, &gc, &gr);
        CHECK(gc == 8 && gr == 6);
        fighter_anim_sheet_grid(32, 384, 480, &gc, &gr);
        CHECK(gc * gr >= 32 && gc * 384 <= kMaxAnimSheetSide && gr * 480 <= kMaxAnimSheetSide);
      }

      // ---- 3f. Wave 2B: Model-Sampled Costume Swatches ----
      {
        static constexpr int kSwatchFighters[5] = {8, 2, 9, 0, 3};  // Mario, Fox, Marth, Falcon, G&W
        constexpr int kSwCell = 64, kSwPad = 6;
        const int sw_w = 6 * (kSwCell + kSwPad) + kSwPad;
        const int sw_h = 5 * (kSwCell + kSwPad) + kSwPad;
        std::vector<uint8_t> sw_img((size_t)sw_w * sw_h * 4u, 255);
        fill_rect(sw_img, sw_w, sw_h, 0, 0, sw_w, sw_h, 12, 14, 28);

        double sw_total_ms = 0.0;
        int sw_count = 0;
        for (int row = 0; row < 5; ++row) {
          const int c = kSwatchFighters[row];
          const int cnt = fighter_costume_count(c);
          const auto ftd = iso.read(fighter_data_filename(c));
          const auto base_cost = iso.read(fighter_costume_filename(c, 0));
          std::vector<std::array<uint8_t, 3>> rgbs;
          std::printf("  swatches %-14s:", fighter_slug(c));
          for (int k = 0; k < cnt; ++k) {
            const auto cost = iso.read(fighter_costume_filename(c, k));
            CHECK(!cost.empty());
            uint8_t rgb[3] = {0, 0, 0};
            const auto t0 = Clock::now();
            const bool ok = extract_costume_swatch_rgb(
                cost.data(), cost.size(), ftd.data(), ftd.size(), c, k, rgb,
                base_cost.data(), base_cost.size());
            sw_total_ms += std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            ++sw_count;
            CHECK(ok);
            rgbs.push_back({rgb[0], rgb[1], rgb[2]});
            std::printf(" [%d]=#%02X%02X%02X", k, rgb[0], rgb[1], rgb[2]);
            fill_rect(sw_img, sw_w, sw_h,
                      kSwPad + k * (kSwCell + kSwPad),
                      kSwPad + row * (kSwCell + kSwPad),
                      kSwCell, kSwCell, rgb[0], rgb[1], rgb[2]);
          }
          std::printf("\n");
          // Verify at least one alternate costume differs visibly from costume 0
          int max_dist = 0;
          for (size_t k = 1; k < rgbs.size(); ++k) {
            const int d = std::abs((int)rgbs[k][0] - (int)rgbs[0][0]) +
                          std::abs((int)rgbs[k][1] - (int)rgbs[0][1]) +
                          std::abs((int)rgbs[k][2] - (int)rgbs[0][2]);
            max_dist = std::max(max_dist, d);
          }
          // Fox's fur outweighs his jacket by surface area; the costume-0 comparison must still
          // separate his costumes (every alternate, not just one, for Fox).
          if (max_dist < 40) std::printf("  FAIL %s: costume swatches too close (max_dist=%d)\n", fighter_slug(c), max_dist);
          CHECK(max_dist >= 40);
          if (c == 2) {
            int min_dist = 1 << 20;
            for (size_t k = 1; k < rgbs.size(); ++k) {
              min_dist = std::min(min_dist, std::abs((int)rgbs[k][0] - (int)rgbs[0][0]) +
                                            std::abs((int)rgbs[k][1] - (int)rgbs[0][1]) +
                                            std::abs((int)rgbs[k][2] - (int)rgbs[0][2]));
            }
            if (min_dist < 40) std::printf("  FAIL fox: an alternate swatch matches costume 0 (min_dist=%d)\n", min_dist);
            CHECK(min_dist >= 40);
          }
        }
        std::printf("Model-sampled costume swatches (%d costumes): total %.1f ms (avg %.2f ms/costume)\n",
                    sw_count, sw_total_ms, sw_count ? sw_total_ms / sw_count : 0.0);
        if (!out_dir.empty()) {
          stbi_write_png((out_dir + "/costume_swatches_preview.png").c_str(),
                         sw_w, sw_h, 4, sw_img.data(), sw_w * 4);
        }
      }

      // ---- 3g. Fuzz truncated/scrambled real fighter & stage files ----
      const auto fox = iso.read("PlFxNr.dat");
      for (size_t cut : {fox.size() / 2, fox.size() / 3, (size_t)0x40, (size_t)0x1000}) {
        render_fighter_bust_icon(fox.data(), cut, nullptr, 0, nullptr, 0, 2, 0, 64, 64, &pixels);
      }
      std::vector<uint8_t> bad = fox;
      for (size_t i = 0x20; i + 4 < bad.size(); i += 97) bad[i] ^= 0x5A;
      render_fighter_bust_icon(bad.data(), bad.size(), nullptr, 0, nullptr, 0, 2, 0, 64, 64, &pixels);
    }
  }

  if (g_failures > 0) {
    std::printf("hsd_model_renderer_test: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("hsd_model_renderer_test: ok\n");
  return 0;
}
