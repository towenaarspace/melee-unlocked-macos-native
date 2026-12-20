// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../backlog.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

namespace {
constexpr int size = 16;
using Pixels = std::array<int, size*size>;
struct Output {
  Pixels pixels{};
  std::vector<Pixels> copies;
};

void fill(Pixels& pixels, int x, int y, int w, int h, int color) {
  for (int b = y; b < std::min(size, y+h); ++b)
    for (int a = x; a < std::min(size, x+w); ++a) pixels[b*size+a] = color;
}

// Compare every texture dependency and the full framebuffer after the last
// clear. The input colors distinguish the draw order and every clear.
Output render(const gx::Frame& frame, mac_gl::BacklogPlan plan) {
  Output out;
  out.pixels.fill(-1);
  for (size_t i = 0; i < frame.commands.size(); ++i) {
    auto cmd = frame.commands[i];
    if (cmd.kind == gx::FrameCommand::Draw) {
      if (i >= plan.commands) continue;
      if (cmd.index >= plan.draws) std::abort();
      auto s = mac_gl::scissor(frame.draws[cmd.index]);
      fill(out.pixels, s.l, s.t, s.r-s.l, s.b-s.t, int(i+1));
    } else {
      const auto& c = frame.copies[cmd.index];
      if (!c.to_xfb) out.copies.push_back(out.pixels);
      if (c.clear) fill(out.pixels, c.src_x, c.src_y, c.src_w, c.src_h, -int(i+2));
    }
  }
  return out;
}
} // namespace

int main() {
  constexpr unsigned seed = 0x98125;
  std::mt19937 gen(seed);
  gx::Frame f;
  f.draws.resize(8);
  f.copies.resize(4);
  size_t pruned = 0, cut_count = 0;
  f.vertices.resize(100);
  f.segments.resize(2);
  f.segments[0].first_vertex = 70; f.segments[0].vertex_count = 8;
  f.segments[1].first_vertex = 15; f.segments[1].vertex_count = 20;
  f.draws[0].segment_count = 2;
  f.draws[1].first_vertex = 84; f.draws[1].vertex_count = 3;
  if (mac_gl::vertex_prefix(f, 0) != 0 || mac_gl::vertex_prefix(f, 1) != 78 ||
      mac_gl::vertex_prefix(f, 2) != 87) return 6;
  for (unsigned trial = 0; trial < 65536; ++trial) {
    f.commands.clear();
    for (auto& c : f.copies) {
      c = {};
      c.to_xfb = (gen() & 1) != 0;
      c.clear = (gen() & 1) != 0;
      c.src_x = gen()%size;
      c.src_y = gen()%size;
      c.src_w = 1+gen()%(size-c.src_x);
      c.src_h = 1+gen()%(size-c.src_y);
      if (gen()%2) { c.src_x = c.src_y = 0; c.src_w = c.src_h = size; }
    }
    for (auto& d : f.draws) {
      int x = gen() % size, y = gen() % size;
      int w = 1 + gen() % (size-x), h = 1 + gen() % (size-y);
      unsigned ox = gen()%512, oy = gen()%512;
      d.bp.reg[gx::BP_SCISSOROFFSET] = ox | (oy<<10);
      d.bp.reg[gx::BP_SCISSORTL] = ((x+ox*2)<<12) | (y+oy*2);
      d.bp.reg[gx::BP_SCISSORBR] = ((x+ox*2+w-1)<<12) | (y+oy*2+h-1);
      auto r = mac_gl::scissor(d);
      if (r.l!=x || r.t!=y || r.r!=x+w || r.b!=y+h) return 2;
    }
    for (unsigned i=0; i<16; ++i) {
      const bool copy = (trial & (1u<<i)) != 0;
      f.commands.push_back({copy ? gx::FrameCommand::Copy : gx::FrameCommand::Draw,
                            uint32_t(gen()%(copy ? 4 : 8))});
    }
    auto full = mac_gl::backlog_plan(f, false);
    auto plan = mac_gl::backlog_plan(f, true);
    if (full.commands!=f.commands.size() || full.draws!=f.draws.size()) return 3;
    auto a = render(f, full), b = render(f, plan);
    if (a.pixels != b.pixels || a.copies != b.copies) {
      std::fprintf(stderr,"Output mismatch at pattern %04x\n", trial);
      return 4;
    }
    pruned += plan.draws < full.draws;
    for (size_t cut=mac_gl::cancel_from(f); cut < f.commands.size(); ++cut) {
      for (size_t i=0; i+1 < f.commands.size(); ++i) {
        const auto& cmd=f.commands[i];
        if (cmd.kind == gx::FrameCommand::Copy && (i >= cut || f.copies[cmd.index].to_xfb)) return 7;
      }
      auto c = render(f, {cut, full.draws});
      if (a.pixels != c.pixels || a.copies != c.copies) return 8;
      ++cut_count;
    }
  }
  std::printf("65536 distinct draw/copy patterns, seed %x, %zu reduced uploads, no differing textures or final pixels\n", seed, pruned);
  std::printf("%zu repeat cancellation points preserved every texture and clear\n", cut_count);
  return pruned && cut_count ? 0 : 5;
}
