// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "gx_core.h"

namespace mac_gl {
struct Scissor {
  int l, t, r, b;
  bool cleared_by(const gx::EfbCopy& c) const {
    if (l >= r || t >= b) return true;
    return unsigned(l) >= c.src_x && unsigned(t) >= c.src_y &&
           unsigned(r) - c.src_x <= c.src_w && unsigned(b) - c.src_y <= c.src_h;
  }
};

// Use the same pixel bounds for drawing and for checking partial screen clears.
inline Scissor scissor(const gx::DrawCall& dc) {
  const auto tl = dc.bp.reg[gx::BP_SCISSORTL], br = dc.bp.reg[gx::BP_SCISSORBR], so = dc.bp.reg[gx::BP_SCISSOROFFSET];
  const int ox = gx::bits(so, 0, 10) * 2, oy = gx::bits(so, 10, 10) * 2;
  return {std::clamp(int(gx::bits(tl, 12, 12)) - ox, 0, gx::EFB_WIDTH),
          std::clamp(int(gx::bits(tl, 0, 12)) - oy, 0, gx::EFB_HEIGHT),
          std::clamp(int(gx::bits(br, 12, 12)) - ox + 1, 0, gx::EFB_WIDTH),
          std::clamp(int(gx::bits(br, 0, 12)) - oy + 1, 0, gx::EFB_HEIGHT)};
}

struct BacklogPlan {
  size_t commands, draws;
};

// The renderer already chose to omit a swap. Draws that only paint that
// unseen picture can be omitted if the final copy clears their whole area.
// All copies and clears still execute. Never remove draws feeding a texture.
inline BacklogPlan backlog_plan(const gx::Frame& frame, bool skipped) {
  const BacklogPlan full{frame.commands.size(), frame.draws.size()};
  if (!skipped || frame.commands.empty()) return full;
  const auto& last = frame.commands.back();
  if (last.kind != gx::FrameCommand::Copy) return full;
  const auto& screen = frame.copies.at(last.index);
  if (!screen.to_xfb || !screen.clear) return full;
  size_t end = frame.commands.size() - 1;
  while (end) {
    const auto& cmd = frame.commands[end - 1];
    if (cmd.kind == gx::FrameCommand::Copy) {
      if (!frame.copies.at(cmd.index).to_xfb) break;
    } else if (!scissor(frame.draws.at(cmd.index)).cleared_by(screen)) break;
    --end;
  }
  size_t draws = 0;
  for (size_t i = 0; i < end; ++i)
    if (frame.commands[i].kind == gx::FrameCommand::Draw)
      draws = std::max(draws, size_t(frame.commands[i].index) + 1);
  return {end, draws};
}

// A repeat can still be shown until a newer source is ready. Cancellation
// may only begin after the last texture dependency, and before the one swap.
inline size_t cancel_from(const gx::Frame& frame) {
  const auto end = frame.commands.size();
  const auto plan = backlog_plan(frame, true);
  if (plan.commands == end) return end;
  for (size_t i = 0; i+1 < end; ++i) {
    const auto& cmd = frame.commands[i];
    if (cmd.kind == gx::FrameCommand::Copy && frame.copies.at(cmd.index).to_xfb)
      return end;
  }
  return plan.commands;
}

// Backlog submissions often use just the menu's first few draws. Segments
// have their own offsets and need not be ordered by vertex address.
inline size_t vertex_prefix(const gx::Frame& frame, size_t draws) {
  size_t end = 0;
  for (size_t i = 0; i < draws; ++i) {
    const auto& dc = frame.draws.at(i);
    if (!dc.segment_count) end = std::max(end, size_t(dc.first_vertex) + dc.vertex_count);
    for (size_t j = 0; j < dc.segment_count; ++j) {
      const auto& seg = frame.segments.at(dc.first_segment + j);
      end = std::max(end, size_t(seg.first_vertex) + seg.vertex_count);
    }
  }
  return std::min(end, frame.vertices.size());
}
} // namespace mac_gl
