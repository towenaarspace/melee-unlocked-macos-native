// The name tags' animated looks (launcher_yglobby.cpp draw_tag, the owner's 11-29 shortlist), as data the Qt and Mac
// launchers draw from: which shape, the colour band that flows through it and how fast, the letters' colour, and the
// extras (the turning gear, the beating heart, the shine). Windows draws them with GDI+ from the same numbers.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace launcher::tag_look {

enum Style { RAINBOW_TEXT = 5, RAINBOW_OUTLINE = 6, SHINE = 7, RAINBOW_SOFT = 14, PURPLE_PINK = 15, RAINBOW_CAPSULE = 68,
             SPIN_BORDER = 86, RED = 100, HEART_PURPLE = 123, PURPLE_RAINBOW_GEAR = 207, RED_SHINE = 300, WII = 400 };
inline const uint32_t kRainbow[8] = {0xFF5F6D, 0xFFC371, 0xF9F871, 0x5EE7A0, 0x5BC0FF, 0xA17BFF, 0xFF5FD2, 0xFF5F6D};
inline const uint32_t kGearBase[8] = {0x7B4FD0, 0xA855FF, 0xFF5FD2, 0x5BC0FF, 0xA855FF, 0x7B4FD0, 0xA855FF, 0x7B4FD0};
inline const uint32_t kGearGold[8] = {0x7B4FD0, 0xA17BFF, 0xFF5FD2, 0xFFC371, 0xFFE08A, 0xA17BFF, 0x7B4FD0, 0x7B4FD0};
inline const uint32_t kGearSoft[8] = {0xF07C86, 0xFFCE8C, 0xF5F38E, 0x83E8B4, 0x7FCBFF, 0xB497FF, 0xFF7FDB, 0xF07C86};
inline const uint32_t kHers[8] = {0x8B5CF6, 0xA855FF, 0xD27BFF, 0xFF8FD0, 0xD27BFF, 0xA855FF, 0x8B5CF6, 0x8B5CF6};
inline const uint32_t kPurplePink[3] = {0x7B4FD0, 0xD46BC3, 0x7B4FD0};

inline uint32_t mix(uint32_t a, uint32_t b, double t) {
  auto ch = [&](int s) { return (uint32_t)std::lround(((a >> s) & 255) + ((((b >> s) & 255) - (double)((a >> s) & 255)) * t)) << s; };
  return ch(16) | ch(8) | ch(0);
}
// A band of n colours repeating every two tag widths and sliding left over `period` seconds: the colour at u (0 the
// tag's left edge, 1 its right) at time t (seconds).
inline uint32_t band(const uint32_t* cols, int n, double u, double t, double period) {
  double p = u / 2 + std::fmod(t / period, 1.0);
  p -= std::floor(p);
  const double at = p * (n - 1);
  const int i = std::min(n - 2, (int)at);
  return mix(cols[i], cols[i + 1], at - i);
}
// His gear look's colours now: every 45 s window may, for its last 8 s, blend into a gold flash or the soft rainbow.
inline void gear_colours(double t, uint32_t out[8], bool* shine, double* shine_at) {
  const uint64_t win = (uint64_t)(t / 45.0);
  uint64_t h = win * 0x9E3779B97F4A7C15ull; h ^= h >> 29; h *= 0xBF58476D1CE4E5B9ull; h ^= h >> 32;
  const double in = std::fmod(t, 45.0);
  const uint32_t* alt = h % 3 == 0 ? kGearGold : h % 3 == 1 ? kGearSoft : kGearBase;
  double k = 0;
  if (h % 4 != 3 && in >= 37.0) k = in < 38.5 ? (in - 37.0) / 1.5 : in > 43.5 ? (45.0 - in) / 1.5 : 1.0;
  for (int i = 0; i < 8; ++i) out[i] = mix(kGearBase[i], alt[i], k);
  *shine = in >= 20.0 && in < 21.2 && (h >> 8) % 6 == 0;   // about one window in six: a rare shine
  *shine_at = *shine ? (in - 20.0) / 1.2 : 0;
}
inline double heart_scale(double t) {   // the heart beats every 1.4 s
  const double ph = std::fmod(t / 1.4, 1.0);
  return ph < 0.15 ? 1 + 0.25 * ph / 0.15 : ph < 0.30 ? 1.25 - 0.25 * (ph - 0.15) / 0.15
       : ph < 0.45 ? 1 + 0.15 * (ph - 0.30) / 0.15 : ph < 0.60 ? 1.15 - 0.15 * (ph - 0.45) / 0.15 : 1.0;
}
inline double lead(int style, double h) { return style == HEART_PURPLE || style == PURPLE_RAINBOW_GEAR ? h * 0.72 : 0; }
inline uint32_t ink(int style) {   // the letters
  switch (style) {
    case PURPLE_RAINBOW_GEAR: case RAINBOW_SOFT: return 0x1B1424;
    case SHINE: return 0xD6BFFF;
    case PURPLE_PINK: return 0xFFF2FB;
    case HEART_PURPLE: return 0xFFE3F6;
    case RED_SHINE: return 0xFFFFFF;
    case RED: return 0x1F0607;
    case WII: return 0x8A8F94;
    default: return 0xE8DCFF;
  }
}
}  // namespace launcher::tag_look
