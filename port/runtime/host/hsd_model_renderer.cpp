// Host-side 3D HSD (.dat) model and stage renderer for crisp high-resolution UI art.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "hsd_model_renderer.h"

#include <algorithm>
#include <chrono>
#include <cfloat>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "../gx/gx_texture.h"

namespace host::hsd_render {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

// ---- Safe big-endian HSD archive view (every read strictly bounds-checked) ----
struct DatArchive {
  const uint8_t* raw = nullptr;
  size_t raw_size = 0;
  const uint8_t* d = nullptr;  // data block (+0x20)
  uint32_t size = 0;           // data_size
  std::unordered_set<uint32_t> pointers;
  std::map<std::string, uint32_t> roots;

  bool ok(uint32_t at, uint32_t n) const { return d && at <= size && n <= size - at; }
  bool has_ptr(uint32_t at) const { return pointers.count(at) != 0; }
  uint32_t u32(uint32_t at) const {
    return ok(at, 4) ? ((uint32_t)d[at] << 24 | (uint32_t)d[at + 1] << 16 |
                        (uint32_t)d[at + 2] << 8 | d[at + 3]) : 0u;
  }
  uint16_t u16(uint32_t at) const {
    return ok(at, 2) ? (uint16_t)((uint16_t)d[at] << 8 | d[at + 1]) : 0u;
  }
  uint8_t u8(uint32_t at) const { return ok(at, 1) ? d[at] : 0u; }
  float f32(uint32_t at) const {
    const uint32_t bits = u32(at);
    float v = 0.0f;
    std::memcpy(&v, &bits, 4);
    return std::isfinite(v) ? v : 0.0f;
  }

  bool parse(const uint8_t* bytes, size_t len) {
    if (!bytes || len < 0x20 || len > 64u * 1024 * 1024) return false;
    auto be = [&](size_t at) -> uint32_t {
      return ((uint32_t)bytes[at] << 24) | ((uint32_t)bytes[at + 1] << 16) |
             ((uint32_t)bytes[at + 2] << 8) | bytes[at + 3];
    };
    const uint32_t file_size = be(0);
    const uint32_t data_size = be(4);
    const uint32_t nb_reloc = be(8);
    const uint32_t nb_public = be(12);
    const uint32_t nb_extern = be(16);
    if (file_size < 0x20 || file_size > len) return false;
    if (data_size > file_size - 0x20) return false;
    if (nb_reloc > data_size / 4 || nb_public > 4096 || nb_extern > 4096) return false;
    const uint64_t reloc_off = 0x20ull + data_size;
    const uint64_t root_off = reloc_off + (uint64_t)nb_reloc * 4ull;
    const uint64_t str_off = root_off + (uint64_t)(nb_public + nb_extern) * 8ull;
    if (str_off > file_size) return false;

    raw = bytes;
    raw_size = file_size;
    d = bytes + 0x20;
    size = data_size;

    pointers.reserve(nb_reloc);
    for (uint32_t i = 0; i < nb_reloc; ++i) {
      const uint32_t at = be((size_t)reloc_off + (size_t)i * 4u);
      if ((at & 3u) == 0 && ok(at, 4) && u32(at) < data_size) {
        pointers.insert(at);
      }
    }
    for (uint32_t i = 0; i < nb_public; ++i) {
      const uint32_t target = be((size_t)root_off + (size_t)i * 8u);
      const uint32_t name_rel = be((size_t)root_off + (size_t)i * 8u + 4u);
      const uint64_t name_at = str_off + name_rel;
      if (target >= data_size || name_at >= file_size) continue;
      const char* s = (const char*)bytes + name_at;
      const size_t slen = strnlen(s, (size_t)(file_size - name_at));
      if (slen > 0 && slen < 256) {
        roots.emplace(std::string(s, slen), target);
      }
    }
    return !roots.empty();
  }
};

// ---- 3D math ----
struct Vec3 {
  float x = 0, y = 0, z = 0;
  Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
  Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
  Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
};

inline float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float vec_len(const Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
inline Vec3 normalize(const Vec3& v) {
  const float len = vec_len(v);
  return len > 1e-7f ? Vec3{v.x / len, v.y / len, v.z / len} : Vec3{0.0f, 0.0f, 1.0f};
}
inline float vec_angle(const Vec3& a, const Vec3& b) {
  const float la = vec_len(a), lb = vec_len(b);
  if (la < 1e-7f || lb < 1e-7f) return 0.0f;
  return std::acos(std::clamp(dot(a, b) / (la * lb), -1.0f, 1.0f));
}
inline Vec3 rotate_about_unit_axis(const Vec3& v, const Vec3& axis, float ang) {
  const float c = std::cos(ang), s = std::sin(ang);
  const Vec3 cr = cross(axis, v);
  const float d = dot(axis, v);
  return {v.x * c + cr.x * s + axis.x * d * (1.0f - c),
          v.y * c + cr.y * s + axis.y * d * (1.0f - c),
          v.z * c + cr.z * s + axis.z * d * (1.0f - c)};
}
inline std::array<float, 9> euler_to_mat33(float rx, float ry, float rz) {
  const float cx = std::cos(rx), nx = std::sin(rx);
  const float cy = std::cos(ry), ny = std::sin(ry);
  const float cz = std::cos(rz), nz = std::sin(rz);
  return {cy * cz, nx * ny * cz - cx * nz, cx * ny * cz + nx * nz,
          cy * nz, nx * ny * nz + cx * cz, cx * ny * nz - nx * cz,
          -ny,     nx * cy,                cx * cy};
}
inline std::array<float, 9> axis_angle_to_mat33(const Vec3& u, float ang) {
  const float c = std::cos(ang), s = std::sin(ang), t = 1.0f - c;
  return {t * u.x * u.x + c,         t * u.x * u.y - s * u.z, t * u.x * u.z + s * u.y,
          t * u.x * u.y + s * u.z,   t * u.y * u.y + c,       t * u.y * u.z - s * u.x,
          t * u.x * u.z - s * u.y,   t * u.y * u.z + s * u.x, t * u.z * u.z + c};
}
inline std::array<float, 9> mat33_mul(const std::array<float, 9>& a, const std::array<float, 9>& b) {
  std::array<float, 9> r{};
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j)
      r[i * 3 + j] = a[i * 3 + 0] * b[0 * 3 + j] + a[i * 3 + 1] * b[1 * 3 + j] + a[i * 3 + 2] * b[2 * 3 + j];
  return r;
}
inline Vec3 mat33_to_euler(const std::array<float, 9>& r) {
  const float sy = std::clamp(-r[6], -1.0f, 1.0f);
  const float ry = std::asin(sy);
  if (std::cos(ry) > 1e-5f) {
    return {std::atan2(r[7], r[8]), ry, std::atan2(r[3], r[0])};
  }
  return {std::atan2(-r[5], r[4]), ry, 0.0f};
}
// Matches lbColl_80005C44: true if segment [p0, p1] passes within (r0 + r1) of sphere center c.
inline bool segment_sphere_hit(const Vec3& p0, const Vec3& p1, const Vec3& c, float r0, float r1) {
  const float rad = r0 + r1;
  const Vec3 d = p1 - p0;
  const float len_sq = dot(d, d);
  float t = 0.0f;
  if (len_sq > 1e-8f) {
    t = std::clamp(dot(c - p0, d) / len_sq, 0.0f, 1.0f);
  }
  const Vec3 closest = p0 + d * t;
  const Vec3 diff = closest - c;
  return dot(diff, diff) <= rad * rad;
}

struct Mat34 {
  float m[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
};

inline Mat34 mat_identity() { return Mat34{}; }
inline Mat34 mat_zero() {
  Mat34 r{};
  std::memset(&r, 0, sizeof r);
  return r;
}

inline Mat34 mat_mul(const Mat34& a, const Mat34& b) {
  Mat34 r{};
  for (int i = 0; i < 3; ++i) {
    for (int j = 0; j < 4; ++j) {
      r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j];
    }
    r.m[i][3] += a.m[i][3];
  }
  return r;
}

inline Vec3 mat_point(const Mat34& m, const Vec3& p) {
  return {m.m[0][0] * p.x + m.m[0][1] * p.y + m.m[0][2] * p.z + m.m[0][3],
          m.m[1][0] * p.x + m.m[1][1] * p.y + m.m[1][2] * p.z + m.m[1][3],
          m.m[2][0] * p.x + m.m[2][1] * p.y + m.m[2][2] * p.z + m.m[2][3]};
}

// Inverse-transpose of upper 3x3 for accurate normal transformation under non-uniform scales.
inline std::array<float, 9> mat_normal33(const Mat34& m) {
  const float a00 = m.m[0][0], a01 = m.m[0][1], a02 = m.m[0][2];
  const float a10 = m.m[1][0], a11 = m.m[1][1], a12 = m.m[1][2];
  const float a20 = m.m[2][0], a21 = m.m[2][1], a22 = m.m[2][2];
  const float c00 = a11 * a22 - a12 * a21;
  const float c01 = -(a10 * a22 - a12 * a20);
  const float c02 = a10 * a21 - a11 * a20;
  const float c10 = -(a01 * a22 - a02 * a21);
  const float c11 = a00 * a22 - a02 * a20;
  const float c12 = -(a00 * a21 - a01 * a20);
  const float c20 = a01 * a12 - a02 * a11;
  const float c21 = -(a00 * a12 - a02 * a10);
  const float c22 = a00 * a11 - a01 * a10;
  const float det = a00 * c00 + a01 * c01 + a02 * c02;
  if (std::fabs(det) < 1e-8f) {
    return {a00, a01, a02, a10, a11, a12, a20, a21, a22};
  }
  const float inv = 1.0f / det;
  // Cofactor matrix IS det * (M^-1)^T, so scaling by 1/det gives inverse-transpose directly!
  return {c00 * inv, c01 * inv, c02 * inv,
          c10 * inv, c11 * inv, c12 * inv,
          c20 * inv, c21 * inv, c22 * inv};
}

inline Vec3 mat_normal(const std::array<float, 9>& n33, const Vec3& n) {
  return normalize({n33[0] * n.x + n33[1] * n.y + n33[2] * n.z,
                    n33[3] * n.x + n33[4] * n.y + n33[5] * n.z,
                    n33[6] * n.x + n33[7] * n.y + n33[8] * n.z});
}

inline Mat34 mat_srt(float rx, float ry, float rz, float sx, float sy, float sz,
                     float tx, float ty, float tz) {
  const float cx = std::cos(rx), nx = std::sin(rx);
  const float cy = std::cos(ry), ny = std::sin(ry);
  const float cz = std::cos(rz), nz = std::sin(rz);
  Mat34 r{};
  r.m[0][0] = cy * cz * sx;
  r.m[0][1] = (nx * ny * cz - cx * nz) * sy;
  r.m[0][2] = (cx * ny * cz + nx * nz) * sz;
  r.m[1][0] = cy * nz * sx;
  r.m[1][1] = (nx * ny * nz + cx * cz) * sy;
  r.m[1][2] = (cx * ny * nz - nx * cz) * sz;
  r.m[2][0] = -ny * sx;
  r.m[2][1] = nx * cy * sy;
  r.m[2][2] = cx * cy * sz;
  r.m[0][3] = tx;
  r.m[1][3] = ty;
  r.m[2][3] = tz;
  return r;
}

// ---- HSD FObj / FigaTrack animation evaluator (fobj.c:123-162: FObj payloads are LITTLE-ENDIAN!) ----
inline float read_fobj_num(const uint8_t* raw, size_t len, size_t& pos, uint8_t frac_byte) {
  const int fmt = (frac_byte >> 5) & 7;
  const float scale = (float)(1u << (frac_byte & 0x1Fu));
  if (fmt == 0 && pos + 4 <= len) {
    const uint32_t bits = (uint32_t)raw[pos] | ((uint32_t)raw[pos + 1] << 8) |
                          ((uint32_t)raw[pos + 2] << 16) | ((uint32_t)raw[pos + 3] << 24);
    pos += 4;
    float v = 0.0f;
    std::memcpy(&v, &bits, 4);
    return std::isfinite(v) ? v : 0.0f;
  }
  if (fmt == 1 && pos + 2 <= len) {
    const int16_t s = (int16_t)((uint16_t)raw[pos] | ((uint16_t)raw[pos + 1] << 8));
    pos += 2;
    return (float)s / scale;
  }
  if (fmt == 2 && pos + 2 <= len) {
    const uint16_t u = (uint16_t)((uint16_t)raw[pos] | ((uint16_t)raw[pos + 1] << 8));
    pos += 2;
    return (float)u / scale;
  }
  if (fmt == 3 && pos + 1 <= len) {
    const int8_t s = (int8_t)raw[pos++];
    return (float)s / scale;
  }
  if (pos + 1 <= len) {
    return (float)raw[pos++] / scale;
  }
  return 0.0f;
}

inline int read_fobj_varint(const uint8_t* raw, size_t len, size_t& pos) {
  int val = 0, shift = 0;
  while (pos < len && shift < 28) {
    const uint8_t b = raw[pos++];
    val |= (int)(b & 0x7Fu) << shift;
    if (!(b & 0x80u)) break;
    shift += 7;
  }
  return val;
}

inline float eval_hermite(float t, float dt, float p0, float p1, float d0, float d1) {
  if (dt <= 1e-6f) return p1;
  const float u = std::clamp(t / dt, 0.0f, 1.0f);
  const float u2 = u * u, u3 = u2 * u;
  const float h00 = 2.0f * u3 - 3.0f * u2 + 1.0f;
  const float h10 = u3 - 2.0f * u2 + u;
  const float h01 = -2.0f * u3 + 3.0f * u2;
  const float h11 = u3 - u2;
  return h00 * p0 + h10 * (d0 * dt) + h01 * p1 + h11 * (d1 * dt);
}

// Evaluates one HSD FObj track at `target_frame`. Returns false if the track has no key data.
bool eval_fobj_track(const uint8_t* raw, size_t len, float start_frame,
                     uint8_t frac_val, uint8_t frac_slp, float target_frame, float* out_val) {
  if (!raw || len == 0 || !out_val) return false;
  struct Key {
    float frame = 0.0f;
    float val = 0.0f;
    float slope_out = 0.0f;
    float slope_in = 0.0f;
    uint8_t op = 0;
  };
  std::vector<Key> keys;
  keys.reserve(16);

  size_t pos = 0;
  float t = start_frame;
  float pending_slope = 0.0f;
  bool has_pending_slope = false;

  while (pos < len && keys.size() < 2048) {
    const uint8_t hdr = raw[pos++];
    const int op = hdr & 0x0F;
    int cnt = ((hdr >> 4) & 7) + 1;
    if (hdr & 0x80u) {
      int shift = 3;
      while (pos < len && shift < 28) {
        const uint8_t b = raw[pos++];
        cnt += (int)(b & 0x7Fu) << shift;
        if (!(b & 0x80u)) break;
        shift += 7;
      }
    }
    if (op == 0) break;
    for (int i = 0; i < cnt && pos < len; ++i) {
      if (op == 5) {  // HSD_A_OP_SLP: sets outgoing slope of previous key
        const float slp = read_fobj_num(raw, len, pos, frac_slp);
        if (!keys.empty()) keys.back().slope_out = slp;
        else { pending_slope = slp; has_pending_slope = true; }
      } else if (op == 6) {  // HSD_A_OP_KEY: single constant value
        const float v = read_fobj_num(raw, len, pos, frac_val);
        keys.push_back({t, v, 0.0f, 0.0f, (uint8_t)op});
      } else if (op == 1 || op == 2 || op == 3) {  // CON, LIN, SPL0
        const float v = read_fobj_num(raw, len, pos, frac_val);
        const int dt = (pos < len) ? read_fobj_varint(raw, len, pos) : 0;
        Key k{t, v, 0.0f, 0.0f, (uint8_t)op};
        if (has_pending_slope) { k.slope_out = pending_slope; has_pending_slope = false; }
        keys.push_back(k);
        t += (float)dt;
      } else if (op == 4) {  // SPL (value + slope)
        const float v = read_fobj_num(raw, len, pos, frac_val);
        const float slp = read_fobj_num(raw, len, pos, frac_slp);
        const int dt = (pos < len) ? read_fobj_varint(raw, len, pos) : 0;
        Key k{t, v, slp, slp, (uint8_t)op};
        if (has_pending_slope) { k.slope_out = pending_slope; has_pending_slope = false; }
        keys.push_back(k);
        t += (float)dt;
      } else {
        pos = len;
        break;
      }
    }
  }
  if (keys.empty()) return false;
  if (target_frame <= keys.front().frame || keys.size() == 1) {
    *out_val = keys.front().val;
    return true;
  }
  if (target_frame >= keys.back().frame) {
    *out_val = keys.back().val;
    return true;
  }
  for (size_t i = 0; i + 1 < keys.size(); ++i) {
    const Key& a = keys[i];
    const Key& b = keys[i + 1];
    if (target_frame >= a.frame && target_frame <= b.frame) {
      const float dt = b.frame - a.frame;
      const float local_t = target_frame - a.frame;
      if (a.op == 1 || a.op == 6) {
        *out_val = a.val;
      } else if (a.op == 2) {
        const float u = dt > 1e-6f ? local_t / dt : 0.0f;
        *out_val = a.val + (b.val - a.val) * u;
      } else {
        *out_val = eval_hermite(local_t, dt, a.val, b.val, a.slope_out, b.slope_in);
      }
      return true;
    }
  }
  *out_val = keys.back().val;
  return true;
}

struct JointPoseOverride {
  bool has_rx = false, has_ry = false, has_rz = false;
  bool has_tx = false, has_ty = false, has_tz = false;
  bool has_sx = false, has_sy = false, has_sz = false;
  float rx = 0, ry = 0, rz = 0;
  float tx = 0, ty = 0, tz = 0;
  float sx = 1, sy = 1, sz = 1;
};

bool decode_figatree_poses(const DatArchive& anim, uint32_t ft, float frame,
                           std::vector<JointPoseOverride>& out_poses,
                           float* out_end_frame = nullptr) {
  out_poses.clear();
  if (!anim.ok(ft, 0x14)) return false;
  if (out_end_frame) {
    const float ef = anim.f32(ft + 0x08);
    *out_end_frame = (std::isfinite(ef) && ef > 1.0f && ef < 10000.0f) ? ef : 60.0f;
  }
  const uint32_t nodes_off = anim.u32(ft + 0x0C);
  const uint32_t tracks_off = anim.u32(ft + 0x10);
  if (!nodes_off || !tracks_off || !anim.ok(nodes_off, 1)) return false;

  uint32_t npos = nodes_off;
  uint32_t tr_idx = 0;
  while (anim.ok(npos, 1) && out_poses.size() < 256) {
    const int8_t track_count = (int8_t)anim.u8(npos++);
    if (track_count < 0) break;  // -1 terminator
    JointPoseOverride pose{};
    for (int k = 0; k < track_count; ++k, ++tr_idx) {
      const uint32_t tr = tracks_off + tr_idx * 12u;
      if (!anim.ok(tr, 12)) break;
      const uint16_t length = anim.u16(tr + 0);
      const uint16_t start_f = anim.u16(tr + 2);
      const uint8_t obj_type = anim.u8(tr + 4);
      const uint8_t frac_val = anim.u8(tr + 5);
      const uint8_t frac_slp = anim.u8(tr + 6);
      const uint32_t ad = anim.u32(tr + 8);
      if (length == 0 || !anim.ok(ad, length)) continue;
      float v = 0.0f;
      if (!eval_fobj_track(anim.d + ad, length, (float)start_f, frac_val, frac_slp, frame, &v)) continue;
      switch (obj_type) {
        case 1: pose.has_rx = true; pose.rx = v; break;
        case 2: pose.has_ry = true; pose.ry = v; break;
        case 3: pose.has_rz = true; pose.rz = v; break;
        case 5: pose.has_tx = true; pose.tx = v; break;
        case 6: pose.has_ty = true; pose.ty = v; break;
        case 7: pose.has_tz = true; pose.tz = v; break;
        case 8: pose.has_sx = true; pose.sx = v; break;
        case 9: pose.has_sy = true; pose.sy = v; break;
        case 10: pose.has_sz = true; pose.sz = v; break;
        default: break;
      }
    }
    out_poses.push_back(pose);
  }
  return !out_poses.empty();
}

// Loads pose overrides per DFS joint index from either:
//  - GmRstM{Ca..Zd}.dat (multi-embedded DAT containing SelectedWait, Win1Wait, Win2Wait, Win3Wait), OR
//  - PlXxDViWaitAJ.dat (single embedded Wait1_figatree).
// Sets *out_is_result_pose = true when a GmRstM camera-facing pose was loaded.
bool load_fighter_anim_poses(const uint8_t* anim_dat, size_t anim_size,
                             const char* preferred_anim, const char* root_substr,
                             float frame, std::vector<JointPoseOverride>& out_poses,
                             bool* out_is_result_pose = nullptr,
                             float* out_end_frame = nullptr) {
  out_poses.clear();
  if (out_is_result_pose) *out_is_result_pose = false;
  if (out_end_frame) *out_end_frame = 60.0f;
  if (!anim_dat || anim_size < 0x40) return false;
  DatArchive outer;
  if (!outer.parse(anim_dat, anim_size)) return false;

  // Detect whether this archive is a GmRstM*.dat result motion archive
  bool is_result_archive = false;
  uint32_t scan_start = 0;
  bool have_root = false;
  for (const auto& kv : outer.roots) {
    if (kv.first.find("ResultMotion") != std::string::npos) {
      is_result_archive = true;
      if (!root_substr || !*root_substr || kv.first.find(root_substr) != std::string::npos) {
        scan_start = kv.second;
        have_root = true;
        break;
      }
    }
  }

  if (is_result_archive) {
    if (!have_root) {
      scan_start = outer.roots.begin()->second;
    }
    // Collect all sequential 0x20-aligned embedded DATs starting at scan_start
    struct EmbEntry {
      std::string name;
      uint32_t off;
      uint32_t len;
    };
    std::vector<EmbEntry> entries;
    uint32_t pos = scan_start;
    int guard = 0;
    while (pos + 0x20u <= outer.size && guard++ < 32) {
      const uint32_t emb_len = outer.u32(pos);
      if (emb_len < 0x40u || !outer.ok(pos, emb_len)) break;
      DatArchive sub;
      if (!sub.parse(outer.d + pos, emb_len)) break;
      for (const auto& akv : sub.roots) {
        if (akv.first.find("figatree") != std::string::npos ||
            akv.first.find("FigaTree") != std::string::npos) {
          // Stop if we ran into Nana's section when scanning Popo's section
          if (root_substr && *root_substr && akv.first.find(root_substr) == std::string::npos) {
            pos = outer.size;
            break;
          }
          entries.push_back({akv.first, pos, emb_len});
          break;
        }
      }
      if (pos >= outer.size) break;
      const uint32_t step = (emb_len + 0x1Fu) & ~0x1Fu;
      if (step == 0 || step > outer.size - pos) break;
      pos += step;
    }

    auto try_pick = [&](const char* needle) -> bool {
      if (!needle || !*needle) return false;
      const std::string tag = std::string("_") + needle + "_";
      const std::string tag_end = std::string("_") + needle;
      for (const auto& e : entries) {
        if (e.name.find(tag) != std::string::npos ||
            (e.name.size() >= tag_end.size() &&
             e.name.find(tag_end) != std::string::npos &&
             e.name.find(std::string("_") + needle + "Wait") == std::string::npos)) {
          DatArchive sub;
          if (!sub.parse(outer.d + e.off, e.len)) continue;
          for (const auto& akv : sub.roots) {
            if (akv.first.find("figatree") != std::string::npos ||
                akv.first.find("FigaTree") != std::string::npos) {
              if (decode_figatree_poses(sub, akv.second, frame, out_poses, out_end_frame)) {
                if (out_is_result_pose) *out_is_result_pose = true;
                return true;
              }
            }
          }
        }
      }
      return false;
    };

    if (preferred_anim && *preferred_anim && try_pick(preferred_anim)) return true;
    for (const char* fb : {"SelectedWait", "Win1Wait", "Win2Wait", "Win2Wait1", "Win3Wait"}) {
      if (try_pick(fb)) return true;
    }
    return false;
  }

  // Standard PlXxDViWaitAJ.dat: single embedded DAT with Wait1_figatree
  for (const auto& kv : outer.roots) {
    const uint32_t emb_off = kv.second;
    if (!outer.ok(emb_off, 0x20)) continue;
    const uint32_t emb_len = outer.u32(emb_off);
    if (emb_len < 0x40 || !outer.ok(emb_off, emb_len)) continue;
    DatArchive anim;
    if (!anim.parse(outer.d + emb_off, emb_len)) continue;
    for (const auto& akv : anim.roots) {
      if (akv.first.find("figatree") == std::string::npos &&
          akv.first.find("FigaTree") == std::string::npos) {
        continue;
      }
      if (decode_figatree_poses(anim, akv.second, frame, out_poses, out_end_frame)) return true;
    }
  }
  return false;
}

// ---- FtPartsDesc visibility masking from PlXx.dat ----
// Returns a vector of bools (size dobj_count): true = show DObj, false = hidden switchable mesh.
std::vector<bool> compute_fighter_dobj_visibility(const uint8_t* fighter_dat, size_t fighter_size,
                                                  int ckind, int costume, size_t dobj_count) {
  std::vector<bool> vis(dobj_count, true);
  if (!fighter_dat || fighter_size < 0x40 || dobj_count == 0) return vis;

  DatArchive ft;
  if (!ft.parse(fighter_dat, fighter_size)) return vis;

  uint32_t ftdata_off = 0;
  bool found = false;
  for (const auto& kv : ft.roots) {
    if (kv.first.rfind("ftData", 0) == 0) {
      ftdata_off = kv.second;
      found = true;
      break;
    }
  }
  if (!found || !ft.ok(ftdata_off, 0x10)) return vis;
  // NOTE: In retail Melee PlXx.dat files, ft_data->x8 (FtPartsDesc) routinely sits at data offset 0x0!
  // Always check relocation presence (has_ptr) rather than non-zero offset.
  if (!ft.has_ptr(ftdata_off + 8)) return vis;
  const uint32_t x8 = ft.u32(ftdata_off + 8);
  if (!ft.ok(x8, 8) || !ft.has_ptr(x8 + 4)) return vis;
  const uint32_t model_num = ft.u32(x8 + 0);
  const uint32_t vis_table = ft.u32(x8 + 4);
  if (model_num == 0 || model_num > 16 || !ft.ok(vis_table, 16)) return vis;

  const uint32_t c = (uint32_t)std::clamp(costume, 0, 5);
  auto get_slot_ptr = [&](uint32_t slot, uint32_t* out_ptr) -> bool {
    const uint32_t c_at = vis_table + c * 16u + slot * 4u;
    if (ft.ok(c_at, 4) && ft.has_ptr(c_at)) {
      *out_ptr = ft.u32(c_at);
      return true;
    }
    const uint32_t z_at = vis_table + slot * 4u;
    if (ft.ok(z_at, 4) && ft.has_ptr(z_at)) {
      *out_ptr = ft.u32(z_at);
      return true;
    }
    return false;
  };

  // Step 1: Hide every switchable DObj referenced in slots 0, 1, 3 (as ftParts_8007487C does).
  // For Mr. Game & Watch (ckind == 3), PlGwNr.dat contains dozens of un-grouped attack props
  // (Chef pan, Diver helmet, Bell, Octopus, Flag, Key) alongside his 11 body DObjs, so start
  // hidden and strictly enable slot[0] group[0].
  if (ckind == 3) {
    std::fill(vis.begin(), vis.end(), false);
  } else {
    for (uint32_t slot : {0u, 1u, 3u}) {
      uint32_t lookup = 0;
      if (!get_slot_ptr(slot, &lookup) || !ft.ok(lookup, model_num * 8u)) continue;
      for (uint32_t i = 0; i < model_num; ++i) {
        const uint32_t g_cnt = ft.u32(lookup + i * 8u);
        if (g_cnt == 0 || g_cnt > 64 || !ft.has_ptr(lookup + i * 8u + 4u)) continue;
        const uint32_t g_ptr = ft.u32(lookup + i * 8u + 4u);
        if (!ft.ok(g_ptr, g_cnt * 8u)) continue;
        for (uint32_t k = 0; k < g_cnt; ++k) {
          const uint32_t t_cnt = ft.u32(g_ptr + k * 8u);
          if (t_cnt == 0 || t_cnt > 256 || !ft.has_ptr(g_ptr + k * 8u + 4u)) continue;
          const uint32_t t_ptr = ft.u32(g_ptr + k * 8u + 4u);
          if (!ft.ok(t_ptr, t_cnt)) continue;
          for (uint32_t m = 0; m < t_cnt; ++m) {
            const uint8_t idx = ft.u8(t_ptr + m);
            if (idx < dobj_count) vis[idx] = false;
          }
        }
      }
    }
  }

  // Step 2: Enable default high-detail meshes from slot 0.
  // Group 0 choice 0 is always the fighter's high-detail body.
  // Additional groups hold held weapons / shields / facial parts for specific fighters.
  uint32_t lookup0 = 0;
  if (get_slot_ptr(0u, &lookup0) && ft.ok(lookup0, model_num * 8u)) {
    for (uint32_t i = 0; i < model_num; ++i) {
      int want = -1;
      if (i == 0) {
        want = 0;
      } else {
        // Per-fighter default accessories visible in idle stance (verified against retail PlXx.dat):
        // Kirby (4): group 1 = limbs/eyes/feet (choice 0)
        // Link (6), Young Link (21): group 1 = shield, group 2 = sword (choice 0)
        // Marth (9), Roy (23): group 1 = sword (choice 0)
        // Peach (12): group 2 = dress trim/parts, group 4 = hair/crown (choice 0); group 3 = pan/club/racket (hidden!)
        // Ice Climbers Popo (14): group 1 = hammer (choice 0)
        // Zelda (18): group 1 = dress/accent parts (choice 0)
        // G&W (3): group 0 (body/limbs) + group 2 choice 0 (dobj 17 = iconic head with nose!)
        // Sheik (19), Ganondorf (25): group 0 ONLY (hides Sheik chain, Ganon unused sword)
        if (ckind == 3) {
          if (i == 2) want = 0;
        } else if (ckind == 4 || ckind == 9 || ckind == 14 || ckind == 18 || ckind == 23) {
          if (i == 1) want = 0;
        } else if (ckind == 6 || ckind == 21) {
          if (i == 1 || i == 2) want = 0;
        } else if (ckind == 12) {
          if (i == 2 || i == 4) want = 0;
        } else if ((ckind == 13 || ckind == 24) && costume > 0) {
          // Pikachu, Pichu: an alternate costume is the accessory it wears (Pikachu's caps, Pichu's
          // bandana/goggles/backpack), slot 0 group 1 and up
          want = 0;
        }
      }
      if (want < 0) continue;
      const uint32_t g_cnt = ft.u32(lookup0 + i * 8u);
      if ((uint32_t)want >= g_cnt || !ft.has_ptr(lookup0 + i * 8u + 4u)) continue;
      const uint32_t g_ptr = ft.u32(lookup0 + i * 8u + 4u);
      if (!ft.ok(g_ptr, g_cnt * 8u)) continue;
      const uint32_t t_cnt = ft.u32(g_ptr + (uint32_t)want * 8u);
      if (t_cnt == 0 || t_cnt > 256 || !ft.has_ptr(g_ptr + (uint32_t)want * 8u + 4u)) continue;
      const uint32_t t_ptr = ft.u32(g_ptr + (uint32_t)want * 8u + 4u);
      if (!ft.ok(t_ptr, t_cnt)) continue;
      for (uint32_t m = 0; m < t_cnt; ++m) {
        const uint8_t idx = ft.u8(t_ptr + m);
        if (idx < dobj_count) vis[idx] = true;
      }
    }
  }
  return vis;
}

// ---- Melee ftDynamics parser (PlXx.dat -> ftData->x2C) ----
struct DynNodeParams {
  float stiffness = 0.0f;      // unk_0 (unk_4C)
  float conv_limit = 0.0f;     // unk_4 (unk_50)
  float nat_rx = 0.0f, nat_ry = 0.0f, nat_rz = 0.0f;  // unk_8 (unk_58)
  float max_dev = 3.14159f;    // unk_18 (unk_68)
  float damping = 0.05f;       // unk_34 (unk_84)
  float max_step = 0.5f;       // unk_38 (unk_88)
};

struct DynChainSpec {
  int bone_id = -1;
  float stiff_mul = 1.0f;      // dyn_desc.pos.x
  float gravity = 0.0f;        // dyn_desc.pos.z
  std::vector<DynNodeParams> nodes;
};

struct DynColliderSpec {
  int bone_id = -1;
  Vec3 offset{};
  float radius = 0.0f;
};

struct FighterDynamicsSpec {
  std::vector<DynChainSpec> chains;
  std::vector<DynColliderSpec> colliders;
};

FighterDynamicsSpec parse_fighter_dynamics(const uint8_t* fighter_dat, size_t fighter_size) {
  FighterDynamicsSpec out;
  if (!fighter_dat || fighter_size < 0x40) return out;
  DatArchive ft;
  if (!ft.parse(fighter_dat, fighter_size)) return out;

  uint32_t ftdata_off = 0;
  bool found = false;
  for (const auto& kv : ft.roots) {
    if (kv.first.rfind("ftData", 0) == 0) {
      ftdata_off = kv.second;
      found = true;
      break;
    }
  }
  if (!found || !ft.ok(ftdata_off, 0x30) || !ft.has_ptr(ftdata_off + 0x2C)) return out;
  const uint32_t dyn_off = ft.u32(ftdata_off + 0x2C);
  if (!ft.ok(dyn_off, 0x10)) return out;

  const uint32_t dyn_num = ft.u32(dyn_off + 0);
  if (dyn_num > 0 && dyn_num <= 24 && ft.has_ptr(dyn_off + 4)) {
    const uint32_t arr = ft.u32(dyn_off + 4);
    for (uint32_t i = 0; i < dyn_num; ++i) {
      const uint32_t e = arr + i * 0x18u;
      if (!ft.ok(e, 0x18)) break;
      const int bone_id = (int)ft.u32(e + 0);
      const uint32_t count = ft.u32(e + 8);
      if (bone_id < 0 || bone_id >= 256 || count < 2 || count > 32) continue;
      if (!ft.has_ptr(e + 4)) continue;
      const uint32_t data_off = ft.u32(e + 4);
      if (!ft.ok(data_off, count * 0x3Cu)) continue;

      DynChainSpec chain{};
      chain.bone_id = bone_id;
      chain.stiff_mul = ft.f32(e + 0x0C);
      chain.gravity = ft.f32(e + 0x14);
      chain.nodes.resize(count);
      for (uint32_t k = 0; k < count; ++k) {
        const uint32_t n = data_off + k * 0x3Cu;
        auto& np = chain.nodes[k];
        np.stiffness = ft.f32(n + 0x00);
        np.conv_limit = ft.f32(n + 0x04);
        np.nat_rx = ft.f32(n + 0x08);
        np.nat_ry = ft.f32(n + 0x0C);
        np.nat_rz = ft.f32(n + 0x10);
        np.max_dev = ft.f32(n + 0x18);
        np.damping = ft.f32(n + 0x34);
        np.max_step = ft.f32(n + 0x38);
      }
      out.chains.push_back(std::move(chain));
    }
  }

  const uint32_t coll_num = ft.u32(dyn_off + 8);
  if (coll_num > 0 && coll_num <= 32 && ft.has_ptr(dyn_off + 0x0C)) {
    const uint32_t carr = ft.u32(dyn_off + 0x0C);
    for (uint32_t i = 0; i < coll_num; ++i) {
      const uint32_t c = carr + i * 0x14u;
      if (!ft.ok(c, 0x14)) break;
      const int bone_id = (int)ft.u32(c + 0);
      const float r = ft.f32(c + 0x10);
      if (bone_id < 0 || bone_id >= 256 || r <= 0.0f || r > 100.0f) continue;
      out.colliders.push_back({bone_id, {ft.f32(c + 4), ft.f32(c + 8), ft.f32(c + 0x0C)}, r});
    }
  }
  return out;
}

// ---- Fast 4x4 CMPR De-blocking + 2x Edge-Directed Pre-Upscale (once per <=128px texture) ----
inline float color_dist_l1(const uint8_t* a, const uint8_t* b) {
  return (float)(std::abs((int)a[0] - (int)b[0]) +
                 std::abs((int)a[1] - (int)b[1]) +
                 std::abs((int)a[2] - (int)b[2]) +
                 std::abs((int)a[3] - (int)b[3]));
}

void deblock_cmpr_rgba(std::vector<uint8_t>& rgba, int w, int h) {
  if (w < 8 || h < 8 || rgba.size() != (size_t)w * (size_t)h * 4u) return;
  std::vector<uint8_t> tmp = rgba;
  // Pass 1: Soften gentle 4x4 DXT1 block-boundary steps while preserving crisp high-contrast edges
  auto blend_pair = [&](int x0, int y0, int x1, int y1) {
    const uint8_t* a = &tmp[((size_t)y0 * w + x0) * 4u];
    const uint8_t* b = &tmp[((size_t)y1 * w + x1) * 4u];
    if (std::abs((int)a[3] - (int)b[3]) > 24) return;
    const int dr = std::abs((int)a[0] - (int)b[0]);
    const int dg = std::abs((int)a[1] - (int)b[1]);
    const int db = std::abs((int)a[2] - (int)b[2]);
    const int dmax = std::max({dr, dg, db});
    if (dmax < 2 || dmax > 34) return;
    const float t = 0.28f * (1.0f - (float)dmax / 38.0f);
    uint8_t* da = &rgba[((size_t)y0 * w + x0) * 4u];
    uint8_t* dbp = &rgba[((size_t)y1 * w + x1) * 4u];
    for (int c = 0; c < 3; ++c) {
      const float fa = (float)a[c], fb = (float)b[c];
      da[c] = (uint8_t)std::clamp((int)std::lround(fa + (fb - fa) * t), 0, 255);
      dbp[c] = (uint8_t)std::clamp((int)std::lround(fb + (fa - fb) * t), 0, 255);
    }
  };
  for (int y = 0; y < h; ++y) {
    for (int x = 4; x < w; x += 4) blend_pair(x - 1, y, x, y);
  }
  tmp = rgba;
  for (int y = 4; y < h; y += 4) {
    for (int x = 0; x < w; ++x) blend_pair(x, y - 1, x, y);
  }
  // Pass 2: Light edge-preserving bilateral smooth removes greenish/blotchy 4x4 CMPR chroma speckle
  // on flat fur/skin (Pikachu, Pichu, Kirby, Puff, Ness, Yoshi) without softening eyes or emblems.
  tmp = rgba;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const uint8_t* c0 = &tmp[((size_t)y * w + x) * 4u];
      if (c0[3] < 240) continue;
      float sr = c0[0] * 2.0f, sg = c0[1] * 2.0f, sb = c0[2] * 2.0f, sw = 2.0f;
      for (int dy = -1; dy <= 1; ++dy) {
        const int ny = std::clamp(y + dy, 0, h - 1);
        for (int dx = -1; dx <= 1; ++dx) {
          if (dx == 0 && dy == 0) continue;
          const int nx = std::clamp(x + dx, 0, w - 1);
          const uint8_t* cn = &tmp[((size_t)ny * w + nx) * 4u];
          if (cn[3] < 240) continue;
          const int d = std::abs((int)cn[0] - (int)c0[0]) +
                        std::abs((int)cn[1] - (int)c0[1]) +
                        std::abs((int)cn[2] - (int)c0[2]);
          if (d < 42) {
            const float wt = (1.0f - (float)d / 44.0f) * ((dx == 0 || dy == 0) ? 0.65f : 0.35f);
            sr += cn[0] * wt; sg += cn[1] * wt; sb += cn[2] * wt; sw += wt;
          }
        }
      }
      uint8_t* dst = &rgba[((size_t)y * w + x) * 4u];
      dst[0] = (uint8_t)std::clamp((int)std::lround(sr / sw), 0, 255);
      dst[1] = (uint8_t)std::clamp((int)std::lround(sg / sw), 0, 255);
      dst[2] = (uint8_t)std::clamp((int)std::lround(sb / sw), 0, 255);
    }
  }
}

// Fast 2x edge-directed pre-upscale (xBR-style diagonal corner reconstruction, zero ringing).
void upscale_texture_2x_edge(std::vector<uint8_t>& rgba, int& w, int& h, uint32_t wrap_u, uint32_t wrap_v) {
  if (w < 4 || h < 4 || w > 128 || h > 128) return;
  const int ow = w * 2, oh = h * 2;
  std::vector<uint8_t> out((size_t)ow * (size_t)oh * 4u, 0);

  auto wrap_i = [](int i, int n, uint32_t mode) -> int {
    if (mode == 1u) { int r = i % n; return r < 0 ? r + n : r; }
    if (mode == 2u) {
      int p = i % (2 * n); if (p < 0) p += 2 * n;
      return p >= n ? (2 * n - 1 - p) : p;
    }
    return std::clamp(i, 0, n - 1);
  };
  auto px = [&](int x, int y) -> const uint8_t* {
    return &rgba[((size_t)wrap_i(y, h, wrap_v) * (size_t)w + (size_t)wrap_i(x, w, wrap_u)) * 4u];
  };
  auto write_corner = [&](uint8_t* dst, const uint8_t* E, const uint8_t* Hn, const uint8_t* Vn,
                          const uint8_t* OppH, const uint8_t* OppV) {
    // Diagonal edge test: are Hn and Vn similar to each other AND distinct from E (and opposite sides)?
    const float d_hv = color_dist_l1(Hn, Vn);
    const float d_eh = color_dist_l1(E, Hn);
    const float d_ev = color_dist_l1(E, Vn);
    const float d_ho = color_dist_l1(Hn, OppH);
    const float d_vo = color_dist_l1(Vn, OppV);
    const float edge_score = std::min(d_eh, d_ev) - d_hv * 1.15f;
    if (edge_score > 22.0f && d_ho > 18.0f && d_vo > 18.0f) {
      // Strong diagonal silhouette (eyes, eyebrows, emblems): reconstruct smooth diagonal bevel
      const float blend = std::clamp((edge_score - 22.0f) / 70.0f, 0.25f, 0.62f);
      for (int c = 0; c < 4; ++c) {
        const float diag = 0.5f * ((float)Hn[c] + (float)Vn[c]);
        dst[c] = (uint8_t)std::clamp((int)std::lround((float)E[c] * (1.0f - blend) + diag * blend), 0, 255);
      }
    } else {
      // Smooth edge-preserving subpixel interpolation (crisp without stair-stepping)
      const float wh = (d_eh < 48.0f) ? 0.14f : 0.04f;
      const float wv = (d_ev < 48.0f) ? 0.14f : 0.04f;
      const float we = 1.0f - wh - wv;
      for (int c = 0; c < 4; ++c) {
        const float v = (float)E[c] * we + (float)Hn[c] * wh + (float)Vn[c] * wv;
        dst[c] = (uint8_t)std::clamp((int)std::lround(v), 0, 255);
      }
    }
  };

  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const uint8_t* E = px(x, y);
      const uint8_t* B = px(x, y - 1);
      const uint8_t* D = px(x - 1, y);
      const uint8_t* F = px(x + 1, y);
      const uint8_t* H = px(x, y + 1);
      write_corner(&out[((size_t)(y * 2 + 0) * ow + (x * 2 + 0)) * 4u], E, D, B, F, H);
      write_corner(&out[((size_t)(y * 2 + 0) * ow + (x * 2 + 1)) * 4u], E, F, B, D, H);
      write_corner(&out[((size_t)(y * 2 + 1) * ow + (x * 2 + 0)) * 4u], E, D, H, F, B);
      write_corner(&out[((size_t)(y * 2 + 1) * ow + (x * 2 + 1)) * 4u], E, F, H, D, B);
    }
  }
  rgba = std::move(out);
  w = ow;
  h = oh;
}

// ---- Scene geometry representation ----
struct Texture {
  int w = 0, h = 0;
  float repeat_u = 1.0f, repeat_v = 1.0f;
  float offset_u = 0.0f, offset_v = 0.0f;
  uint32_t wrap_u = 0, wrap_v = 0;
  uint32_t blend_flags = 0;
  float blending = 1.0f;
  uint32_t src = 4;  // GXTexGenSrc: 4 = TEX0, 5 = TEX1
  std::vector<uint8_t> rgba;
  bool has_translucent = false;
};

struct Vertex {
  Vec3 pos;
  Vec3 nrm;
  float u = 0.0f, v = 0.0f;
  float u1 = 0.0f, v1 = 0.0f;
  float cr = 1.0f, cg = 1.0f, cb = 1.0f, ca = 1.0f;
};

struct MaterialParams {
  float mat_rgba[4] = {1.0f, 1.0f, 1.0f, 1.0f};
  float spec_rgb[3] = {0.0f, 0.0f, 0.0f};
  float shininess = 32.0f;
  int texture = -1;
  int texture2 = -1;
  uint32_t tex0_flags = 0;
  uint32_t tex1_flags = 0;
  float tex1_blend = 0.0f;
  uint8_t tex1_uv_slot = 0;
  bool translucent = false;
  bool unlit = false;
  bool emissive_boost = false;
  bool fighter = false;
};

struct Triangle {
  uint16_t cull = 0;
  Vertex v[3];
  int texture = -1;
  int texture2 = -1;
  uint32_t tex0_flags = 0;
  uint32_t tex1_flags = 0;
  float tex1_blend = 0.0f;
  uint8_t tex1_uv_slot = 0;
  float mat_r = 1.0f, mat_g = 1.0f, mat_b = 1.0f, mat_a = 1.0f;
  float spec_r = 0.0f, spec_g = 0.0f, spec_b = 0.0f, shininess = 32.0f;
  bool has_vertex_normals = false;
  bool translucent = false;
  bool unlit = false;
  bool emissive_boost = false;
};

constexpr size_t kMaxJoints = 4096;
constexpr size_t kMaxTriangles = 350000;
constexpr size_t kMaxTextures = 512;
constexpr uint32_t kJointHidden = 0x10u;
constexpr uint32_t kJointParticleOrSpline = 0x4020u;
constexpr uint32_t kJointInstance = 0x1000u;

// The live GPU fighter's mesh capture (LiveFighterAsset): while set on a Scene, read_pobj also records,
// for every triangle it emits, its three vertices before skinning and which skinning matrix each one
// takes, so the same triangles can be posed on the GPU at any time of the loop.
struct SkinDefJoint {
  uint32_t joint = 0;   // joint offset in the archive
  float weight = 1.0f;
  bool has_inv = false;
  Mat34 inv{};          // the joint's inverse bind matrix (weighted envelopes)
};
struct SkinDef {
  // kind 0: identity; 1: the joint's world matrix (rigid, single-bone envelope, or the owner joint);
  // 2: sum of weight * world * invbind over the joints found (identity when none is found)
  int kind = 0;
  std::vector<SkinDefJoint> joints;
};
struct SkinVert {
  Vec3 pos;   // as stored (before the skinning matrix)
  Vec3 nrm;
  int def = 0;
};
struct SkinCapture {
  std::unordered_map<uint64_t, int> index;
  std::vector<SkinDef> defs;
  std::vector<SkinVert> verts;   // three per emitted triangle, in s.triangles order
  std::vector<bool> flat;        // per emitted triangle: no vertex normals (face normal)
  int def_for(uint64_t key, const SkinDef& def) {
    const auto it = index.find(key);
    if (it != index.end()) return it->second;
    const int i = (int)defs.size();
    defs.push_back(def);
    index.emplace(key, i);
    return i;
  }
};

struct Scene {
  SkinCapture* skin_capture = nullptr;
  DatArchive arc;
  std::unordered_map<uint32_t, Mat34> world;
  std::unordered_map<uint64_t, int> texture_of;
  std::vector<Texture> textures;
  std::vector<Triangle> triangles;
  bool gw_tint_active = false;
  float gw_rgb[3] = {0.095f, 0.11f, 0.14f};
  bool gw_lit = false;   // G&W shaded as his unflattened form (gw_unflatten_normals), not flat unlit
  bool enhance_lowres_textures = false;  // Enable 4x4 CMPR de-block + 2x edge upscale (fighters)
};

// Mr. Game & Watch (ftgamewatch.c:533-544): one colour per costume over his whole figure, lit like
// the rest of the cast through his form normals (gw_form_normals): near-black enamel with the cel key
// and the cool Fresnel rim on the round head, hand and belly, inside the paper-white sticker edge.
// He sits on the same tile and player-colour door as everyone else (no LCD panel).
inline void setup_gw_scene(Scene& s, int costume) {
  static constexpr float kGwColors[4][3] = {
    {0.085f, 0.100f, 0.135f},  // Black
    {0.660f, 0.145f, 0.165f},  // Red
    {0.140f, 0.300f, 0.660f},  // Blue
    {0.140f, 0.500f, 0.260f},  // Green
  };
  const int c = std::clamp(costume, 0, 3);
  s.gw_tint_active = true;
  s.gw_lit = true;
  for (int k = 0; k < 3; ++k) s.gw_rgb[k] = kGwColors[c][k];
}

int decode_tobj_texture(Scene& s, uint32_t tobj) {
  const DatArchive& f = s.arc;
  const uint32_t image = f.u32(tobj + 0x4C);
  if (!image || !f.ok(image, 0x18)) return -1;
  // Key by (image, tobj) only when transform/wrap differs; image + wrap + repeat is enough
  const uint64_t cache_key = ((uint64_t)image << 32) | (uint64_t)tobj;
  const auto it = s.texture_of.find(cache_key);
  if (it != s.texture_of.end()) return it->second;

  int index = -1;
  const uint32_t data = f.u32(image + 0);
  const uint32_t w = f.u16(image + 4);
  const uint32_t h = f.u16(image + 6);
  const uint32_t fmt = f.u32(image + 8);
  const bool fmt_ok = fmt <= 6 || fmt == 8 || fmt == 9 || fmt == 10 || fmt == 14;
  if (fmt_ok && w > 0 && h > 0 && w <= 1024 && h <= 1024 && s.textures.size() < kMaxTextures) {
    const uint32_t bytes = gx::texture_level_bytes(w, h, fmt);
    const uint32_t tlut = f.u32(tobj + 0x50);
    const bool paletted = (fmt == 8 || fmt == 9 || fmt == 10);
    uint32_t pal_data = 0, pal_fmt = 0;
    bool pal_ok = !paletted;
    if (paletted && tlut && f.ok(tlut, 0x10)) {
      pal_data = f.u32(tlut + 0);
      pal_fmt = f.u32(tlut + 4);
      const uint32_t entries = fmt == 8 ? 16u : fmt == 9 ? 256u : 16384u;
      pal_ok = pal_fmt <= 2 && f.ok(pal_data, entries * 2u);
    }
    if (bytes && f.ok(data, bytes) && pal_ok) {
      Texture t;
      t.w = (int)w;
      t.h = (int)h;
      const float sx = f.f32(tobj + 0x1C), sy = f.f32(tobj + 0x20);
      t.offset_u = f.f32(tobj + 0x28);
      t.offset_v = f.f32(tobj + 0x2C);
      const uint8_t rep_u = f.u8(tobj + 0x3C), rep_v = f.u8(tobj + 0x3D);
      t.repeat_u = std::max(1.0f, (float)rep_u) * (std::fabs(sx) > 1e-4f ? (1.0f / sx) : 1.0f);
      t.repeat_v = std::max(1.0f, (float)rep_v) * (std::fabs(sy) > 1e-4f ? (1.0f / sy) : 1.0f);
      // Clamp extreme scale artifacts from malformed/animated TObj transforms
      if (!std::isfinite(t.repeat_u) || std::fabs(t.repeat_u) > 64.0f) t.repeat_u = std::max(1.0f, (float)rep_u);
      if (!std::isfinite(t.repeat_v) || std::fabs(t.repeat_v) > 64.0f) t.repeat_v = std::max(1.0f, (float)rep_v);
      t.wrap_u = f.u32(tobj + 0x34);
      t.wrap_v = f.u32(tobj + 0x38);
      t.src = f.u32(tobj + 0x0C);
      t.blend_flags = f.u32(tobj + 0x40);
      t.blending = std::clamp(f.f32(tobj + 0x44), 0.0f, 1.0f);
      gx::decode_texture(f.d + data, w, h, fmt, paletted ? f.d + pal_data : nullptr, pal_fmt, t.rgba);
      if (t.rgba.size() == (size_t)w * h * 4u) {
        if (s.enhance_lowres_textures && t.w <= 128 && t.h <= 128 &&
            (fmt == 14u || fmt == 8u || fmt == 9u)) {
          if (fmt == 14u) {
            deblock_cmpr_rgba(t.rgba, t.w, t.h);
          }
          upscale_texture_2x_edge(t.rgba, t.w, t.h, t.wrap_u, t.wrap_v);
        }
        for (size_t i = 3; i < t.rgba.size(); i += 4) {
          if (t.rgba[i] > 12 && t.rgba[i] < 242) { t.has_translucent = true; break; }
        }
        index = (int)s.textures.size();
        s.textures.push_back(std::move(t));
      }
    }
  }
  s.texture_of[cache_key] = index;
  return index;
}

struct VtxAttr {
  uint32_t attr, type, count, comp;
  uint8_t frac;
  uint16_t stride;
  uint32_t data;
};

inline uint32_t comp_size(uint32_t comp) { return comp == 4 ? 4u : comp >= 2 ? 2u : 1u; }
inline uint32_t color_bytes(uint32_t comp) {
  static constexpr uint8_t kB[6] = {2, 3, 4, 2, 3, 4};
  return comp < 6 ? kB[comp] : 4u;
}

inline float read_comp(const DatArchive& f, uint32_t& at, uint32_t comp, uint8_t frac) {
  const float scale = (comp == 4) ? 1.0f : (1.0f / (float)(1u << (frac & 31u)));
  switch (comp) {
    case 4: { const float v = f.f32(at); at += 4; return v; }
    case 3: { const float v = (float)(int16_t)f.u16(at) * scale; at += 2; return v; }
    case 2: { const float v = (float)f.u16(at) * scale; at += 2; return v; }
    case 1: { const float v = (float)(int8_t)f.u8(at) * scale; at += 1; return v; }
    default: { const float v = (float)f.u8(at) * scale; at += 1; return v; }
  }
}

inline void read_color(const DatArchive& f, uint32_t& at, uint32_t comp, float out[4]) {
  out[0] = out[1] = out[2] = out[3] = 1.0f;
  switch (comp) {
    case 0: {  // RGB565
      const uint16_t c = f.u16(at); at += 2;
      out[0] = ((c >> 11) & 31) / 31.0f;
      out[1] = ((c >> 5) & 63) / 63.0f;
      out[2] = (c & 31) / 31.0f;
      break;
    }
    case 1: {  // RGB8
      out[0] = f.u8(at) / 255.0f; out[1] = f.u8(at + 1) / 255.0f; out[2] = f.u8(at + 2) / 255.0f;
      at += 3; break;
    }
    case 2: {  // RGBX8
      out[0] = f.u8(at) / 255.0f; out[1] = f.u8(at + 1) / 255.0f; out[2] = f.u8(at + 2) / 255.0f;
      at += 4; break;
    }
    case 3: {  // RGBA4
      const uint16_t c = f.u16(at); at += 2;
      out[0] = ((c >> 12) & 15) / 15.0f;
      out[1] = ((c >> 8) & 15) / 15.0f;
      out[2] = ((c >> 4) & 15) / 15.0f;
      out[3] = (c & 15) / 15.0f;
      break;
    }
    case 4: {  // RGBA6
      const uint32_t c = ((uint32_t)f.u8(at) << 16) | ((uint32_t)f.u8(at + 1) << 8) | f.u8(at + 2);
      at += 3;
      out[0] = ((c >> 18) & 63) / 63.0f;
      out[1] = ((c >> 12) & 63) / 63.0f;
      out[2] = ((c >> 6) & 63) / 63.0f;
      out[3] = (c & 63) / 63.0f;
      break;
    }
    default: {  // RGBA8
      out[0] = f.u8(at) / 255.0f; out[1] = f.u8(at + 1) / 255.0f;
      out[2] = f.u8(at + 2) / 255.0f; out[3] = f.u8(at + 3) / 255.0f;
      at += 4; break;
    }
  }
}

bool read_invbind(const DatArchive& f, uint32_t joint_off, Mat34* out) {
  if (!f.ok(joint_off, 0x3C)) return false;
  const uint32_t ib = f.u32(joint_off + 0x38);
  if (!ib || !f.ok(ib, 48)) return false;
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 4; ++c) {
      out->m[r][c] = f.f32(ib + (uint32_t)(r * 4 + c) * 4u);
    }
  }
  return true;
}

// `vm` (Mr. Game & Watch's form normals): each emitted vertex's skinning matrix, three per triangle
void read_pobj_geometry(Scene& s, uint32_t pobj, uint32_t owner_joint, const MaterialParams& mp,
                        std::vector<Mat34>* vm) {
  const DatArchive& f = s.arc;
  if (!f.ok(pobj, 0x18)) return;
  std::vector<VtxAttr> attrs;
  for (uint32_t at = f.u32(pobj + 8); at && f.ok(at, 0x18) && attrs.size() < 32; at += 0x18) {
    const uint32_t attr = f.u32(at);
    if (attr == 0xFF) break;
    attrs.push_back({attr, f.u32(at + 4), f.u32(at + 8), f.u32(at + 0x0C),
                     f.u8(at + 0x10), f.u16(at + 0x12), f.u32(at + 0x14)});
  }
  if (attrs.empty()) return;

  bool has_nrm_attr = false;
  bool has_uv1_attr = false;
  for (const auto& a : attrs) {
    if (a.attr == 10 && a.type != 0) has_nrm_attr = true;
    if (a.attr == 14 && a.type != 0) has_uv1_attr = true;
  }

  const uint16_t flags = f.u16(pobj + 0x0C);
  // Preserve HSD face selection for fighters, including inverted outline
  // meshes. Their near side otherwise covers the skin with a solid colour.
  const uint16_t cull = mp.fighter ? flags & 0xC000u : 0;
  if (cull == 0xC000u) return;
  const uint32_t blocks = f.u16(pobj + 0x0E);
  const uint32_t list = f.u32(pobj + 0x10);
  const uint32_t bind = f.u32(pobj + 0x14);
  if (!list || blocks == 0 || !f.ok(list, blocks * 32u)) return;

  // Build skinning matrices per envelope slot following HSD pobj.c:1593-1621:
  //   - Single-bone (weight >= 1 - eps): M = World[joint] (vertices are in joint local space)
  //   - Multi-bone weighted blend:       M = sum_q(weight_q * (World[joint_q] * InvBind[joint_q]))
  std::vector<Mat34> env_mtx;
  std::vector<std::array<float, 9>> env_nrm;
  SkinCapture* cap = s.skin_capture;
  std::vector<int> env_def;   // capture: the skinning matrix of each envelope slot
  if ((flags & 0x3000u) == 0x2000u && bind) {
    for (uint32_t e = bind; f.ok(e, 4) && f.u32(e) && env_mtx.size() < 256; e += 4) {
      const uint32_t entry = f.u32(e);
      if (!f.ok(entry, 8)) {
        env_mtx.push_back(mat_identity()); env_nrm.push_back(mat_normal33(mat_identity()));
        if (cap) env_def.push_back(cap->def_for(0, SkinDef{}));
        continue;
      }
      const uint32_t j0 = f.u32(entry);
      const float w0 = f.f32(entry + 4);
      Mat34 m = mat_identity();
      SkinDef def;
      if (j0 && w0 >= 1.0f - 1e-5f) {
        const auto wi = s.world.find(j0);
        if (wi != s.world.end()) {
          m = wi->second;
          def.kind = 1;
          def.joints.push_back({j0, 1.0f, false, mat_identity()});
        }
      } else {
        Mat34 sum = mat_zero();
        float wsum = 0.0f;
        for (uint32_t q = 0; q < 16 && f.ok(entry + q * 8u, 8); ++q) {
          const uint32_t jq = f.u32(entry + q * 8u);
          if (!jq) break;
          const float wq = f.f32(entry + q * 8u + 4u);
          const auto wi = s.world.find(jq);
          if (wi == s.world.end()) continue;
          Mat34 inv{};
          const bool has_inv = read_invbind(f, jq, &inv);
          Mat34 contrib = has_inv ? mat_mul(wi->second, inv) : wi->second;
          for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c)
              sum.m[r][c] += wq * contrib.m[r][c];
          wsum += wq;
          def.joints.push_back({jq, wq, has_inv, has_inv ? inv : mat_identity()});
        }
        if (wsum > 1e-4f) {
          m = sum;
          def.kind = 2;
        } else {
          def = SkinDef{};
        }
      }
      env_mtx.push_back(m);
      env_nrm.push_back(mat_normal33(m));
      if (cap) env_def.push_back(cap->def_for((1ull << 32) | entry, def));
    }
  }

  Mat34 base = mat_identity();
  uint32_t base_joint = 0;
  if (const auto ow = s.world.find(owner_joint); ow != s.world.end()) { base = ow->second; base_joint = owner_joint; }
  if ((flags & 0x3000u) == 0u && bind) {
    // Rigid PObj bound to a single joint lives directly in that joint's local space (no invbind!)
    if (const auto bw = s.world.find(bind); bw != s.world.end()) { base = bw->second; base_joint = bind; }
  }
  const std::array<float, 9> base_nrm = mat_normal33(base);
  int base_def = 0;
  if (cap) {
    SkinDef def;
    if (base_joint) {
      def.kind = 1;
      def.joints.push_back({base_joint, 1.0f, false, mat_identity()});
    }
    base_def = cap->def_for(base_joint ? ((2ull << 32) | base_joint) : 0, def);
  }

  const uint32_t end = list + blocks * 32u;
  std::vector<Vertex> verts;
  verts.reserve(64);
  std::vector<SkinVert> raw;   // capture: the same vertices before skinning
  std::vector<const Mat34*> vmat;   // vm: each vertex's skinning matrix

  for (uint32_t at = list; at + 3 <= end;) {
    const uint8_t op = f.u8(at);
    if (op == 0) { ++at; continue; }
    const uint8_t prim = op & 0xF8u;
    const uint32_t count = f.u16(at + 1);
    at += 3;
    if (prim != 0x80 && prim != 0x90 && prim != 0x98 && prim != 0xA0 &&
        prim != 0xA8 && prim != 0xB0 && prim != 0xB8) {
      return;
    }
    verts.clear();
    raw.clear();
    vmat.clear();
    for (uint32_t n = 0; n < count; ++n) {
      Vec3 pos{0, 0, 0}, nrm{0, 0, 1};
      float uv[2] = {0, 0};
      float uv1[2] = {0, 0};
      float col[4] = {1, 1, 1, 1};
      uint32_t mtx_idx = 0;
      bool used_env = false;

      for (const VtxAttr& a : attrs) {
        if (at >= end) return;
        if (a.attr <= 8) {
          if (a.attr == 0) { mtx_idx = f.u8(at) / 3u; used_env = true; }
          at += 1;
          continue;
        }
        if (a.type == 0) continue;

        uint32_t from = at;
        if (a.type == 2) {
          const uint32_t idx = f.u8(at); at += 1;
          from = a.data + idx * a.stride;
        } else if (a.type == 3) {
          if (at + 2 > end) return;
          const uint32_t idx = f.u16(at); at += 2;
          from = a.data + idx * a.stride;
        }

        if (a.attr == 9) {  // POS
          const int k = a.count ? 3 : 2;
          float p[3] = {0, 0, 0};
          for (int i = 0; i < k; ++i) p[i] = read_comp(f, from, a.comp, a.frac);
          pos = {p[0], p[1], p[2]};
        } else if (a.attr == 10) {  // NRM (count==0 -> 3 comps; count!=0 -> 9 comps N/B/T)
          float nv[3] = {0, 0, 1};
          for (int i = 0; i < 3; ++i) nv[i] = read_comp(f, from, a.comp, a.frac);
          if (a.count != 0) from += 6u * comp_size(a.comp);
          nrm = {nv[0], nv[1], nv[2]};
        } else if (a.attr == 11) {  // CLR0
          read_color(f, from, a.comp, col);
        } else if (a.attr == 12) {  // CLR1
          from += color_bytes(a.comp);
        } else if (a.attr >= 13 && a.attr <= 20) {  // TEX0..7
          const int k = a.count ? 2 : 1;
          float tv[2] = {0, 0};
          for (int i = 0; i < k; ++i) tv[i] = read_comp(f, from, a.comp, a.frac);
          if (a.attr == 13) { uv[0] = tv[0]; uv[1] = tv[1]; }
          else if (a.attr == 14) { uv1[0] = tv[0]; uv1[1] = tv[1]; }
        } else if (a.attr == 25) {  // NBT
          from += 9u * comp_size(a.comp);
        } else if (a.type == 1) {
          return;
        }
        if (a.type == 1) at = from;
      }

      const Mat34* pm = &base;
      const std::array<float, 9>* nm = &base_nrm;
      int def_idx = base_def;
      if (used_env && mtx_idx < env_mtx.size()) {
        pm = &env_mtx[mtx_idx];
        nm = &env_nrm[mtx_idx];
        if (cap && mtx_idx < env_def.size()) def_idx = env_def[mtx_idx];
      }

      Vertex v{};
      v.pos = mat_point(*pm, pos);
      v.nrm = has_nrm_attr ? mat_normal(*nm, nrm) : Vec3{0, 0, 1};
      v.u = uv[0];
      v.v = uv[1];
      v.u1 = has_uv1_attr ? uv1[0] : uv[0];
      v.v1 = has_uv1_attr ? uv1[1] : uv[1];
      v.cr = col[0]; v.cg = col[1]; v.cb = col[2]; v.ca = col[3];
      if (!std::isfinite(v.pos.x) || !std::isfinite(v.pos.y) || !std::isfinite(v.pos.z)) return;
      verts.push_back(v);
      if (cap) raw.push_back({pos, has_nrm_attr ? nrm : Vec3{0, 0, 1}, def_idx});
      if (vm) vmat.push_back(pm);
    }

    const bool tex_trans = (mp.texture >= 0 && mp.texture < (int)s.textures.size() && s.textures[(size_t)mp.texture].has_translucent);
    const bool tri_trans = mp.translucent || mp.mat_rgba[3] < 0.96f || tex_trans;

    auto emit = [&](size_t i0, size_t i1, size_t i2) {
      if (s.triangles.size() >= kMaxTriangles) return;
      Triangle t{};
      t.v[0] = verts[i0];
      t.v[1] = verts[i1];
      t.v[2] = verts[i2];
      t.cull = cull;
      t.texture = mp.texture;
      t.texture2 = mp.texture2;
      t.tex0_flags = mp.tex0_flags;
      t.tex1_flags = mp.tex1_flags;
      t.tex1_blend = mp.tex1_blend;
      t.tex1_uv_slot = mp.tex1_uv_slot;
      if (s.gw_tint_active) {
        t.mat_r = s.gw_rgb[0]; t.mat_g = s.gw_rgb[1]; t.mat_b = s.gw_rgb[2]; t.mat_a = 1.0f;
        t.texture = -1;
        t.texture2 = -1;
        t.translucent = false;
        // The flat costume fill is the colour itself: PlGwNr.dat's vertex colours are near black, and
        // multiplied in they turned every costume (red, blue, green) into the same black silhouette
        for (Vertex& tv : t.v) {
          tv.cr = tv.cg = tv.cb = 1.0f;
          tv.ca = 1.0f;
        }
      } else {
        t.mat_r = mp.mat_rgba[0]; t.mat_g = mp.mat_rgba[1]; t.mat_b = mp.mat_rgba[2]; t.mat_a = mp.mat_rgba[3];
        t.spec_r = mp.spec_rgb[0]; t.spec_g = mp.spec_rgb[1]; t.spec_b = mp.spec_rgb[2];
        t.shininess = mp.shininess;
        t.translucent = tri_trans || t.v[0].ca < 0.96f || t.v[1].ca < 0.96f || t.v[2].ca < 0.96f;
      }
      t.has_vertex_normals = has_nrm_attr;
      t.unlit = s.gw_tint_active ? !s.gw_lit : mp.unlit;
      if (s.gw_tint_active && s.gw_lit) {
        // A soft cool sheen on the lit side (his paint reads as enamel, not felt)
        t.spec_r = 0.30f; t.spec_g = 0.34f; t.spec_b = 0.42f;
        t.shininess = 60.0f;
      }
      t.emissive_boost = s.gw_tint_active ? false : mp.emissive_boost;
      if (!has_nrm_attr) {
        const Vec3 fn = normalize(cross(t.v[1].pos - t.v[0].pos, t.v[2].pos - t.v[0].pos));
        t.v[0].nrm = t.v[1].nrm = t.v[2].nrm = fn;
      }
      s.triangles.push_back(t);
      if (cap) {
        cap->verts.push_back(raw[i0]);
        cap->verts.push_back(raw[i1]);
        cap->verts.push_back(raw[i2]);
        cap->flat.push_back(!has_nrm_attr);
      }
      if (vm) {
        vm->push_back(*vmat[i0]);
        vm->push_back(*vmat[i1]);
        vm->push_back(*vmat[i2]);
      }
    };

    const size_t k = verts.size();
    if (prim == 0x90) {  // TRIANGLES
      for (size_t i = 0; i + 2 < k; i += 3) emit(i, i + 1, i + 2);
    } else if (prim == 0x98) {  // TRIANGLESTRIP (flip odd triangles to preserve consistent winding)
      for (size_t i = 0; i + 2 < k; ++i) {
        if (i & 1u) emit(i, i + 2, i + 1);
        else emit(i, i + 1, i + 2);
      }
    } else if (prim == 0xA0) {  // TRIANGLEFAN
      for (size_t i = 1; i + 1 < k; ++i) emit(0, i, i + 1);
    } else if (prim == 0x80) {  // QUADS
      for (size_t i = 0; i + 3 < k; i += 4) {
        emit(i, i + 1, i + 2);
        emit(i, i + 2, i + 3);
      }
    }
  }
}

// Mr. Game & Watch's form normals. He is a flat figure (his root's z scale is 0.01, ftgamewatch.c:542)
// with flat normals, so any lighting turns him into one even card: a black blob on a dark tile. Each
// part of him -- the vertices one skinning matrix carries: head, hand, arm, belly, leg -- is given the
// normals of a soft dome over its own outline instead (centre facing the camera, rim tilted out in
// the picture plane), so the cel key, fill and Fresnel rim model the round head, the arm in front of
// the body and the belly, while the figure itself stays flat. The normal goes in before skinning as
// M^T n, which the skinning's inverse-transpose turns back into n, so the live GPU fighter's
// palette carries it through the idle exactly as the rasterizer draws it.
constexpr float kGwDomeTilt = 1.35f;
void gw_form_normals(Scene& s, size_t tri0, size_t cap0, const std::vector<Mat34>& vm) {
  const size_t ntri = s.triangles.size() - tri0;
  if (vm.size() != ntri * 3u) return;
  SkinCapture* cap = s.skin_capture;
  if (cap && cap->verts.size() != cap0 + ntri * 3u) cap = nullptr;
  // One part per distinct skinning matrix
  std::vector<size_t> part(vm.size(), 0);
  std::vector<size_t> rep;   // a vertex index carrying each part's matrix
  for (size_t i = 0; i < vm.size(); ++i) {
    size_t p = 0;
    for (; p < rep.size(); ++p)
      if (std::memcmp(&vm[rep[p]], &vm[i], sizeof(Mat34)) == 0) break;
    if (p == rep.size()) rep.push_back(i);
    part[i] = p;
  }
  std::vector<double> cx(rep.size(), 0.0), cy(rep.size(), 0.0), cn(rep.size(), 0.0);
  auto vtx = [&](size_t i) -> Vertex& { return s.triangles[tri0 + i / 3u].v[i % 3u]; };
  for (size_t i = 0; i < vm.size(); ++i) {
    cx[part[i]] += vtx(i).pos.x;
    cy[part[i]] += vtx(i).pos.y;
    cn[part[i]] += 1.0;
  }
  std::vector<float> rad(rep.size(), 1e-4f);
  for (size_t p = 0; p < rep.size(); ++p) { cx[p] /= cn[p]; cy[p] /= cn[p]; }
  for (size_t i = 0; i < vm.size(); ++i) {
    const float dx = vtx(i).pos.x - (float)cx[part[i]], dy = vtx(i).pos.y - (float)cy[part[i]];
    rad[part[i]] = std::max(rad[part[i]], std::sqrt(dx * dx + dy * dy));
  }
  for (size_t i = 0; i < vm.size(); ++i) {
    Vertex& v = vtx(i);
    const size_t p = part[i];
    const Vec3 n = normalize({kGwDomeTilt * (v.pos.x - (float)cx[p]) / rad[p],
                              kGwDomeTilt * (v.pos.y - (float)cy[p]) / rad[p], 1.0f});
    v.nrm = n;
    s.triangles[tri0 + i / 3u].has_vertex_normals = true;
    if (cap) {
      const Mat34& m = vm[i];
      cap->verts[cap0 + i].nrm = {m.m[0][0] * n.x + m.m[1][0] * n.y + m.m[2][0] * n.z,
                                  m.m[0][1] * n.x + m.m[1][1] * n.y + m.m[2][1] * n.z,
                                  m.m[0][2] * n.x + m.m[1][2] * n.y + m.m[2][2] * n.z};
      cap->flat[cap0 / 3u + i / 3u] = false;
    }
  }
}

void read_pobj(Scene& s, uint32_t pobj, uint32_t owner_joint, const MaterialParams& mp) {
  if (!s.gw_lit) {
    read_pobj_geometry(s, pobj, owner_joint, mp, nullptr);
    return;
  }
  const size_t tri0 = s.triangles.size();
  const size_t cap0 = s.skin_capture ? s.skin_capture->verts.size() : 0;
  std::vector<Mat34> vm;
  read_pobj_geometry(s, pobj, owner_joint, mp, &vm);
  gw_form_normals(s, tri0, cap0, vm);
}

// ---- Texture sampling with smooth bilinear filtering ----
inline float wrap_coord(float t, uint32_t mode) {
  if (mode == 1u) {
    float r = t - std::floor(t);
    return r < 0.0f ? r + 1.0f : r;
  }
  if (mode == 2u) {
    float p = t - 2.0f * std::floor(t * 0.5f);
    if (p < 0.0f) p += 2.0f;
    return p > 1.0f ? 2.0f - p : p;
  }
  return std::clamp(t, 0.0f, 1.0f);
}

inline void sample_bilinear(const Texture& tex, float u, float v, float out[4]) {
  const float wu = wrap_coord(u * tex.repeat_u + tex.offset_u, tex.wrap_u);
  const float wv = wrap_coord(v * tex.repeat_v + tex.offset_v, tex.wrap_v);
  const float fx = wu * (float)tex.w - 0.5f;
  const float fy = wv * (float)tex.h - 0.5f;
  const int ix0 = (int)std::floor(fx);
  const int iy0 = (int)std::floor(fy);
  const float tx = fx - (float)ix0;
  const float ty = fy - (float)iy0;

  auto idx_coord = [](int i, int n, uint32_t mode) -> int {
    if (mode == 1u) { int r = i % n; return r < 0 ? r + n : r; }
    if (mode == 2u) {
      int p = i % (2 * n); if (p < 0) p += 2 * n;
      return p >= n ? (2 * n - 1 - p) : p;
    }
    return std::clamp(i, 0, n - 1);
  };

  const int x0 = idx_coord(ix0, tex.w, tex.wrap_u);
  const int x1 = idx_coord(ix0 + 1, tex.w, tex.wrap_u);
  const int y0 = idx_coord(iy0, tex.h, tex.wrap_v);
  const int y1 = idx_coord(iy0 + 1, tex.h, tex.wrap_v);

  const uint8_t* p00 = &tex.rgba[((size_t)y0 * tex.w + x0) * 4u];
  const uint8_t* p10 = &tex.rgba[((size_t)y0 * tex.w + x1) * 4u];
  const uint8_t* p01 = &tex.rgba[((size_t)y1 * tex.w + x0) * 4u];
  const uint8_t* p11 = &tex.rgba[((size_t)y1 * tex.w + x1) * 4u];

  const float w00 = (1.0f - tx) * (1.0f - ty);
  const float w10 = tx * (1.0f - ty);
  const float w01 = (1.0f - tx) * ty;
  const float w11 = tx * ty;

  // Premultiplied bilinear interpolation avoids dark fringes around cutout hair/eyelash edges
  const float a00 = p00[3] * (1.0f / 255.0f), a10 = p10[3] * (1.0f / 255.0f);
  const float a01 = p01[3] * (1.0f / 255.0f), a11 = p11[3] * (1.0f / 255.0f);
  const float a = w00 * a00 + w10 * a10 + w01 * a01 + w11 * a11;
  out[3] = a;
  if (a > 1e-4f) {
    const float inv_a = 1.0f / (a * 255.0f);
    for (int c = 0; c < 3; ++c) {
      const float pm = w00 * (p00[c] * a00) + w10 * (p10[c] * a10) +
                       w01 * (p01[c] * a01) + w11 * (p11[c] * a11);
      out[c] = std::clamp(pm * inv_a, 0.0f, 1.0f);
    }
  } else {
    out[0] = out[1] = out[2] = 0.0f;
  }
}

// ---- Perspective Camera + Near-Plane Clipping + 3-Point Studio Rasterizer ----
struct Camera {
  Vec3 eye;
  Vec3 right, up, forward;  // right-handed view basis: view_z = dot(p - eye, forward) > 0 in front
  float fov_y_rad = 20.0f * kDegToRad;
  float near_z = 0.5f;
  float far_z = 5000.0f;
  float fx = 1.0f, fy = 1.0f;
  float cx = 0.0f, cy = 0.0f;

  void look_at(const Vec3& from, const Vec3& target, float fov_deg, int W, int H, float n = 0.5f, float f = 5000.0f) {
    eye = from;
    forward = normalize(target - from);
    Vec3 world_up{0.0f, 1.0f, 0.0f};
    if (std::fabs(dot(forward, world_up)) > 0.995f) world_up = {0.0f, 0.0f, 1.0f};
    right = normalize(cross(forward, world_up));
    up = cross(right, forward);
    fov_y_rad = fov_deg * kDegToRad;
    near_z = n;
    far_z = f;
    fy = (float)H * 0.5f / std::tan(fov_y_rad * 0.5f);
    fx = fy;
    cx = (float)W * 0.5f;
    cy = (float)H * 0.5f;
  }

  Vec3 to_view(const Vec3& p) const {
    const Vec3 d = p - eye;
    return {dot(d, right), dot(d, up), dot(d, forward)};
  }
  Vec3 dir_to_view(const Vec3& d) const {
    return {dot(d, right), dot(d, up), dot(d, forward)};
  }
};

struct LightingRig {
  Vec3 key_dir;
  float key_rgb[3];
  Vec3 fill_dir;
  float fill_rgb[3];
  Vec3 rim_dir;
  float rim_rgb[3];
  float rim_strength = 0.34f;
  float sky_amb[3];
  float gnd_amb[3];
  float spec_strength = 0.14f;
  float exposure = 1.06f;
  bool filmic_studio = false;      // Linear-space PBR-style lighting + ACES filmic tone map
  bool cel_lite_broadcast = false; // Main Stage stylized soft-cel broadcast look (fighters)
  float ao_strength = 0.0f;        // Supersampled Z-buffer SSAO crevice darkening (0..1)
  float sharpen_amount = 0.0f;     // Post-downsample foreground sharpening (0 for v4!)
  bool studio_slash_bg = false;    // Main Stage 10-deg diagonal studio backdrop + drop shadow
  bool silhouette_outline = false; // Crisp graphic silhouette outline (dark ink or G&W LCD border)
  float outline_px = 1.5f;         // Outline thickness in output pixels
  uint8_t outline_rgb[3] = {10, 14, 28};
};

struct ClipVert {
  Vec3 vpos;  // view-space position (z > 0 in front)
  Vec3 vnrm;  // view-space normal
  float u, v;
  float u1, v1;
  float cr, cg, cb, ca;
};

inline ClipVert lerp_cv(const ClipVert& a, const ClipVert& b, float t) {
  return {
    a.vpos + (b.vpos - a.vpos) * t,
    normalize(a.vnrm + (b.vnrm - a.vnrm) * t),
    a.u + (b.u - a.u) * t,
    a.v + (b.v - a.v) * t,
    a.u1 + (b.u1 - a.u1) * t,
    a.v1 + (b.v1 - a.v1) * t,
    a.cr + (b.cr - a.cr) * t,
    a.cg + (b.cg - a.cg) * t,
    a.cb + (b.cb - a.cb) * t,
    a.ca + (b.ca - a.ca) * t,
  };
}

// Clips a triangle against z >= near_z. Returns 0, 1, or 2 output triangles (up to 4 verts as fan).
int clip_tri_near(const ClipVert in[3], float near_z, ClipVert out[4]) {
  int n_out = 0;
  for (int i = 0; i < 3; ++i) {
    const ClipVert& a = in[i];
    const ClipVert& b = in[(i + 1) % 3];
    const bool ia = a.vpos.z >= near_z;
    const bool ib = b.vpos.z >= near_z;
    if (ia) out[n_out++] = a;
    if (ia != ib) {
      const float t = (near_z - a.vpos.z) / (b.vpos.z - a.vpos.z);
      out[n_out++] = lerp_cv(a, b, t);
    }
  }
  return n_out;
}

inline uint8_t to_u8(float v) {
  return (uint8_t)std::clamp((int)std::lround(v * 255.0f), 0, 255);
}

void rasterize_scene(const Scene& s, const Camera& cam, const LightingRig& light,
                     int width, int height, int ssaa,
                     bool draw_backdrop, const uint8_t bg_top[3], const uint8_t bg_bot[3],
                     bool radial_backdrop, const uint8_t bg_accent[3],
                     std::vector<uint8_t>* out) {
  ssaa = std::clamp(ssaa, 1, 4);
  const int W = width * ssaa;
  const int H = height * ssaa;

  Camera cam_ss = cam;
  cam_ss.fx = cam.fx * (float)ssaa;
  cam_ss.fy = cam.fy * (float)ssaa;
  // The camera's principal point, centred unless the bust shifts its picture (off-centre lens)
  cam_ss.cx = (float)W * 0.5f + (cam.cx - (float)width * 0.5f) * (float)ssaa;
  cam_ss.cy = (float)H * 0.5f + (cam.cy - (float)height * 0.5f) * (float)ssaa;

  // Framebuffer stored as straight RGBA8 + linear depth (1/z, larger = closer)
  std::vector<float> inv_z((size_t)W * H, 0.0f);
  std::vector<uint8_t> fb((size_t)W * H * 4u, 0);

  if (draw_backdrop) {
    const float slant_k = 0.17632698f;  // tan(10 deg), Main Stage slant
    for (int y = 0; y < H; ++y) {
      const float ny = ((float)y + 0.5f) / (float)H;
      for (int x = 0; x < W; ++x) {
        const float nx = ((float)x + 0.5f) / (float)W;
        float r = (float)bg_top[0] * (1.0f - ny) + (float)bg_bot[0] * ny;
        float g = (float)bg_top[1] * (1.0f - ny) + (float)bg_bot[1] * ny;
        float b = (float)bg_top[2] * (1.0f - ny) + (float)bg_bot[2] * ny;
        if (light.studio_slash_bg) {
          // Bold Main Stage studio portrait backdrop: vibrant per-fighter spotlight + 10-deg graphic slash
          const float dx = (nx - 0.50f) * 1.12f;
          const float dy = (ny - 0.38f) * 1.12f;
          const float d = std::sqrt(dx * dx + dy * dy);
          const float spot = std::pow(std::clamp(1.0f - d * 1.05f, 0.0f, 1.0f), 1.55f);
          const float vig = std::clamp(1.0f - d * 0.45f, 0.52f, 1.0f);
          // 10-degree forward-leaning graphic light band
          const float su = nx - (1.0f - ny) * slant_k;
          const float slash1 = (su > 0.16f && su < 0.42f) ? 1.0f : 0.0f;
          const float slash2 = (su > 0.46f && su < 0.50f) ? 1.0f : 0.0f;
          const float graphic = slash1 * 0.14f + slash2 * 0.22f;
          // Subtle bottom legibility feather (for CSS tile character name)
          const float bot_dim = (ny > 0.76f) ? (1.0f - ((ny - 0.76f) / 0.24f) * 0.38f) : 1.0f;
          r = (r + (float)bg_accent[0] * (0.95f * spot + graphic + 0.24f)) * vig * bot_dim;
          g = (g + (float)bg_accent[1] * (0.95f * spot + graphic + 0.24f)) * vig * bot_dim;
          b = (b + (float)bg_accent[2] * (0.95f * spot + graphic + 0.24f)) * vig * bot_dim;
        } else if (radial_backdrop) {
          const float dx = (nx - 0.5f) * 1.15f;
          const float dy = (ny - 0.42f) * 1.15f;
          const float d = std::sqrt(dx * dx + dy * dy);
          const float glow = std::pow(std::clamp(1.0f - d * 1.15f, 0.0f, 1.0f), 1.8f);
          const float vig = std::clamp(1.0f - d * 0.42f, 0.55f, 1.0f);
          r = (r + (float)bg_accent[0] * 0.48f * glow) * vig;
          g = (g + (float)bg_accent[1] * 0.48f * glow) * vig;
          b = (b + (float)bg_accent[2] * 0.48f * glow) * vig;
        }
        uint8_t* dst = &fb[((size_t)y * W + x) * 4u];
        dst[0] = (uint8_t)std::clamp((int)r, 0, 255);
        dst[1] = (uint8_t)std::clamp((int)g, 0, 255);
        dst[2] = (uint8_t)std::clamp((int)b, 0, 255);
        dst[3] = 255;
      }
    }
  }

  // Separate opaque vs translucent triangle indices (translucent sorted back-to-front)
  std::vector<size_t> opaque_idx;
  std::vector<std::pair<float, size_t>> trans_idx;
  opaque_idx.reserve(s.triangles.size());
  for (size_t i = 0; i < s.triangles.size(); ++i) {
    const Triangle& t = s.triangles[i];
    if (t.translucent) {
      const Vec3 c = (t.v[0].pos + t.v[1].pos + t.v[2].pos) * (1.0f / 3.0f);
      const float z = cam_ss.to_view(c).z;
      if (z > cam_ss.near_z * 0.25f) trans_idx.push_back({z, i});
    } else {
      opaque_idx.push_back(i);
    }
  }
  std::sort(trans_idx.begin(), trans_idx.end(),
            [](const auto& a, const auto& b) { return a.first > b.first; });

  const Vec3 key_v = normalize(cam_ss.dir_to_view(light.key_dir));
  const Vec3 fill_v = normalize(cam_ss.dir_to_view(light.fill_dir));
  const Vec3 rim_v = normalize(cam_ss.dir_to_view(light.rim_dir));
  const Vec3 up_v = normalize(cam_ss.dir_to_view({0.0f, 1.0f, 0.0f}));

  auto draw_triangle = [&](const Triangle& t, bool is_trans_pass) {
    ClipVert cv[3];
    for (int i = 0; i < 3; ++i) {
      cv[i].vpos = cam_ss.to_view(t.v[i].pos);
      cv[i].vnrm = normalize(cam_ss.dir_to_view(t.v[i].nrm));
      cv[i].u = t.v[i].u;
      cv[i].v = t.v[i].v;
      cv[i].u1 = t.v[i].u1;
      cv[i].v1 = t.v[i].v1;
      cv[i].cr = t.v[i].cr; cv[i].cg = t.v[i].cg; cv[i].cb = t.v[i].cb; cv[i].ca = t.v[i].ca;
    }
    if (cv[0].vpos.z < cam_ss.near_z && cv[1].vpos.z < cam_ss.near_z && cv[2].vpos.z < cam_ss.near_z) return;
    if (cv[0].vpos.z > cam_ss.far_z && cv[1].vpos.z > cam_ss.far_z && cv[2].vpos.z > cam_ss.far_z) return;

    ClipVert clipped[4];
    const int n_cv = clip_tri_near(cv, cam_ss.near_z, clipped);
    if (n_cv < 3) return;

    const Texture* tex = (t.texture >= 0 && t.texture < (int)s.textures.size())
                             ? &s.textures[(size_t)t.texture]
                             : nullptr;
    const Texture* tex2 = (t.texture2 >= 0 && t.texture2 < (int)s.textures.size() && t.tex1_blend > 0.01f)
                              ? &s.textures[(size_t)t.texture2]
                              : nullptr;
    const bool tex0_refl = ((t.tex0_flags & 0x0Fu) == 1u);
    const bool tex1_refl = ((t.tex1_flags & 0x0Fu) == 1u);

    for (int sub = 0; sub < n_cv - 2; ++sub) {
      const ClipVert* v[3] = {&clipped[0], &clipped[sub + 1], &clipped[sub + 2]};
      float sx[3], sy[3], iz[3];
      for (int i = 0; i < 3; ++i) {
        iz[i] = 1.0f / std::max(v[i]->vpos.z, cam_ss.near_z);
        sx[i] = cam_ss.cx + v[i]->vpos.x * cam_ss.fx * iz[i];
        sy[i] = cam_ss.cy - v[i]->vpos.y * cam_ss.fy * iz[i];
      }
      const float den = (sy[1] - sy[2]) * (sx[0] - sx[2]) + (sx[2] - sx[1]) * (sy[0] - sy[2]);
      if (std::fabs(den) < 1e-4f) continue;
      // Screen Y increases downwards. Clockwise triangles face the viewer.
      if (t.cull & (den > 0 ? 0x4000u : 0x8000u)) continue;
      const float inv_den = 1.0f / den;

      const int x0 = std::max(0, (int)std::floor(std::min({sx[0], sx[1], sx[2]})));
      const int x1 = std::min(W - 1, (int)std::ceil(std::max({sx[0], sx[1], sx[2]})));
      const int y0 = std::max(0, (int)std::floor(std::min({sy[0], sy[1], sy[2]})));
      const int y1 = std::min(H - 1, (int)std::ceil(std::max({sy[0], sy[1], sy[2]})));
      if (x0 > x1 || y0 > y1) continue;

      const float dw0_dx = (sy[1] - sy[2]) * inv_den;
      const float dw1_dx = (sy[2] - sy[0]) * inv_den;
      const float dw0_dy = (sx[2] - sx[1]) * inv_den;
      const float dw1_dy = (sx[0] - sx[2]) * inv_den;

      const float start_fx = (float)x0 + 0.5f;
      const float start_fy = (float)y0 + 0.5f;
      float row_w0 = ((sy[1] - sy[2]) * (start_fx - sx[2]) + (sx[2] - sx[1]) * (start_fy - sy[2])) * inv_den;
      float row_w1 = ((sy[2] - sy[0]) * (start_fx - sx[2]) + (sx[0] - sx[2]) * (start_fy - sy[2])) * inv_den;

      for (int py = y0; py <= y1; ++py, row_w0 += dw0_dy, row_w1 += dw1_dy) {
        float w0 = row_w0, w1 = row_w1;
        const size_t row_off = (size_t)py * W;
        for (int px = x0; px <= x1; ++px, w0 += dw0_dx, w1 += dw1_dx) {
          const float w2 = 1.0f - w0 - w1;
          if (w0 < -1e-5f || w1 < -1e-5f || w2 < -1e-5f) continue;

          const float pz = w0 * iz[0] + w1 * iz[1] + w2 * iz[2];
          const size_t idx = row_off + (size_t)px;
          if (pz <= inv_z[idx]) continue;

          // Perspective-correct interpolation weights
          const float b0 = w0 * iz[0], b1 = w1 * iz[1], b2 = w2 * iz[2];
          const float inv_b = 1.0f / std::max(pz, 1e-9f);
          const float p0 = b0 * inv_b, p1 = b1 * inv_b, p2 = b2 * inv_b;

          // Precompute view-space normal & view vector when needed for lighting or reflection mapping
          Vec3 N{0.0f, 0.0f, 1.0f};
          Vec3 V{0.0f, 0.0f, 1.0f};
          if (!t.unlit || tex0_refl || tex1_refl || t.emissive_boost) {
            N = normalize(v[0]->vnrm * p0 + v[1]->vnrm * p1 + v[2]->vnrm * p2);
            V = normalize(Vec3{
                -(p0 * v[0]->vpos.x + p1 * v[1]->vpos.x + p2 * v[2]->vpos.x),
                -(p0 * v[0]->vpos.y + p1 * v[1]->vpos.y + p2 * v[2]->vpos.y),
                -(p0 * v[0]->vpos.z + p1 * v[1]->vpos.z + p2 * v[2]->vpos.z)});
            if (dot(N, V) < 0.0f) N = N * -1.0f;
          }

          float base_r = t.mat_r * (p0 * v[0]->cr + p1 * v[1]->cr + p2 * v[2]->cr);
          float base_g = t.mat_g * (p0 * v[0]->cg + p1 * v[1]->cg + p2 * v[2]->cg);
          float base_b = t.mat_b * (p0 * v[0]->cb + p1 * v[1]->cb + p2 * v[2]->cb);
          float alpha = t.mat_a * (p0 * v[0]->ca + p1 * v[1]->ca + p2 * v[2]->ca);

          if (tex) {
            const float u = tex0_refl ? (0.5f + 0.48f * N.x) : (p0 * v[0]->u + p1 * v[1]->u + p2 * v[2]->u);
            const float tv = tex0_refl ? (0.5f - 0.48f * N.y) : (p0 * v[0]->v + p1 * v[1]->v + p2 * v[2]->v);
            float ts[4];
            sample_bilinear(*tex, u, tv, ts);
            alpha *= ts[3];
            if (!is_trans_pass) {
              if (alpha < 0.45f) continue;  // clean alpha cutout
              alpha = 1.0f;
            } else {
              if (alpha < 0.02f) continue;
            }
            base_r *= ts[0];
            base_g *= ts[1];
            base_b *= ts[2];
          } else {
            if (!is_trans_pass) {
              if (alpha < 0.45f) continue;
              alpha = 1.0f;
            } else if (alpha < 0.02f) {
              continue;
            }
          }

          // Multi-TObj secondary layer (reflection/env map, specular gloss mask, or diffuse overlay)
          float multi_spec_boost = 0.0f;
          float multi_env_rgb[3] = {0.0f, 0.0f, 0.0f};
          if (tex2) {
            float u2, v2;
            if (tex1_refl) {
              u2 = 0.5f + 0.48f * N.x;
              v2 = 0.5f - 0.48f * N.y;
            } else if (t.tex1_uv_slot == 1) {
              u2 = p0 * v[0]->u1 + p1 * v[1]->u1 + p2 * v[2]->u1;
              v2 = p0 * v[0]->v1 + p1 * v[1]->v1 + p2 * v[2]->v1;
            } else {
              u2 = p0 * v[0]->u + p1 * v[1]->u + p2 * v[2]->u;
              v2 = p0 * v[0]->v + p1 * v[1]->v + p2 * v[2]->v;
            }
            float ts2[4];
            sample_bilinear(*tex2, u2, v2, ts2);
            const uint32_t lm = t.tex1_flags & 0xF0u;
            const uint32_t cm = (t.tex1_flags >> 16) & 0x0Fu;
            const float bl = t.tex1_blend;
            if ((lm & 0x20u) || (lm & 0x80u) || tex1_refl) {
              // Specular / reflection layer (Falcon helmet gloss, Samus armor sheen, Marth/Roy metal)
              const float luma2 = 0.299f * ts2[0] + 0.587f * ts2[1] + 0.114f * ts2[2];
              const float ndv2 = std::clamp(dot(N, V), 0.0f, 1.0f);
              const float fr2 = 0.30f + 0.70f * std::pow(1.0f - ndv2, 2.0f);
              if (tex1_refl || cm == 7u) {
                multi_env_rgb[0] = ts2[0] * bl * 0.45f * fr2;
                multi_env_rgb[1] = ts2[1] * bl * 0.45f * fr2;
                multi_env_rgb[2] = ts2[2] * bl * 0.45f * fr2;
              } else {
                // TEX_LIGHTMAP_SPECULAR with BLEND (3) or MODULATE (4): metallic gloss mask
                multi_spec_boost = luma2 * bl * 0.42f;
                multi_env_rgb[0] = ts2[0] * bl * 0.16f * fr2;
                multi_env_rgb[1] = ts2[1] * bl * 0.16f * fr2;
                multi_env_rgb[2] = ts2[2] * bl * 0.16f * fr2;
              }
            } else if (lm & 0x10u) {
              // Diffuse detail overlay
              if (cm == 3u) {  // BLEND
                const float k = bl * ts2[3];
                base_r = base_r * (1.0f - k) + ts2[0] * k;
                base_g = base_g * (1.0f - k) + ts2[1] * k;
                base_b = base_b * (1.0f - k) + ts2[2] * k;
              } else if (cm == 7u) {  // ADD
                base_r = std::min(1.0f, base_r + ts2[0] * bl);
                base_g = std::min(1.0f, base_g + ts2[1] * bl);
                base_b = std::min(1.0f, base_b + ts2[2] * bl);
              } else if (cm == 4u) {  // MODULATE
                base_r *= (1.0f - bl) + ts2[0] * bl;
                base_g *= (1.0f - bl) + ts2[1] * bl;
                base_b *= (1.0f - bl) + ts2[2] * bl;
              }
            }
          }

          float out_r = base_r, out_g = base_g, out_b = base_b;
          if (t.unlit) {
            if (t.emissive_boost) {
              // Self-illuminated glowing mesh (e.g. Samus emerald visor, Falcon glowing emblem)
              const float ndv_e = std::clamp(dot(N, V), 0.0f, 1.0f);
              const float visor_sheen = 0.96f + 0.34f * std::pow(1.0f - ndv_e, 1.4f);
              out_r = std::clamp(base_r * visor_sheen + multi_env_rgb[0], 0.0f, 1.0f);
              out_g = std::clamp(base_g * visor_sheen + multi_env_rgb[1], 0.0f, 1.0f);
              out_b = std::clamp(base_b * visor_sheen + multi_env_rgb[2], 0.0f, 1.0f);
            }
          } else {
            // Hemisphere ambient
            const float hemi = std::clamp(0.5f + 0.5f * dot(N, up_v), 0.0f, 1.0f);
            float lr = light.gnd_amb[0] + (light.sky_amb[0] - light.gnd_amb[0]) * hemi;
            float lg = light.gnd_amb[1] + (light.sky_amb[1] - light.gnd_amb[1]) * hemi;
            float lb = light.gnd_amb[2] + (light.sky_amb[2] - light.gnd_amb[2]) * hemi;

            if (light.cel_lite_broadcast) {
              // Main Stage Stylized Cel-Lite Broadcast Shader:
              // Smooth 2-zone sculptural key + royal-indigo shadow grading + per-material specular
              // + crisp Fresnel rim. Hides 2001 low-poly facets while matching DIRECTION.md!
              const float ndl_k = dot(N, key_v);
              // Soft-cel key band: clean sculptural step without harsh 1-bit aliasing
              const float u_cel = std::clamp((ndl_k + 0.14f) / 0.42f, 0.0f, 1.0f);
              const float cel_step = u_cel * u_cel * (3.0f - 2.0f * u_cel);
              const float hl = std::clamp(ndl_k * 0.50f + 0.50f, 0.0f, 1.0f);
              const float diff_k = 0.58f * cel_step + 0.42f * (hl * hl);
              lr += light.key_rgb[0] * diff_k;
              lg += light.key_rgb[1] * diff_k;
              lb += light.key_rgb[2] * diff_k;

              // Vibrant cool Main Stage bounce fill (keeps shadows rich indigo-tinted, never muddy)
              const float diff_f = std::clamp(dot(N, fill_v) * 0.55f + 0.45f, 0.0f, 1.0f);
              lr += light.fill_rgb[0] * diff_f;
              lg += light.fill_rgb[1] * diff_f;
              lb += light.fill_rgb[2] * diff_f;

              // Crisp broadcast Fresnel rim light
              const float ndv = std::clamp(dot(N, V), 0.0f, 1.0f);
              const float rim_raw = std::pow(1.0f - ndv, 2.3f);
              const float rim_gate = std::clamp(dot(N, rim_v) * 0.55f + 0.58f, 0.0f, 1.0f);
              const float rim = rim_raw * rim_gate * light.rim_strength;

              // Per-material specular (active ONLY when RENDER_SPECULAR is set or multi-TObj gloss exists)
              float spec_r = 0.0f, spec_g = 0.0f, spec_b = 0.0f;
              const float spec_luma = 0.299f * t.spec_r + 0.587f * t.spec_g + 0.114f * t.spec_b;
              if (spec_luma > 0.02f || multi_spec_boost > 0.01f) {
                const Vec3 H_vec = normalize(key_v + V);
                const float exp_s = std::clamp(t.shininess * 0.45f, 12.0f, 72.0f);
                const float ndh = std::max(0.0f, dot(N, H_vec));
                const float spec_raw = std::pow(ndh, exp_s);
                // Soft-cel gloss highlight for metallic/armored surfaces
                const float spec_cel = 0.55f * spec_raw + 0.45f * std::clamp((spec_raw - 0.18f) * 2.2f, 0.0f, 1.0f);
                const float smul = light.spec_strength + multi_spec_boost;
                const float sr_c = (spec_luma > 0.02f) ? t.spec_r : 0.85f;
                const float sg_c = (spec_luma > 0.02f) ? t.spec_g : 0.88f;
                const float sb_c = (spec_luma > 0.02f) ? t.spec_b : 0.95f;
                spec_r = spec_cel * sr_c * smul;
                spec_g = spec_cel * sg_c * smul;
                spec_b = spec_cel * sb_c * smul;
              }

              // Subtle vibrancy lift (+10% chroma) on base albedo for clean modern broadcast color
              const float bluma = 0.299f * base_r + 0.587f * base_g + 0.114f * base_b;
              const float vib_r = std::clamp(bluma + (base_r - bluma) * 1.12f, 0.0f, 1.0f);
              const float vib_g = std::clamp(bluma + (base_g - bluma) * 1.12f, 0.0f, 1.0f);
              const float vib_b = std::clamp(bluma + (base_b - bluma) * 1.12f, 0.0f, 1.0f);

              out_r = (vib_r * lr + light.rim_rgb[0] * rim * (0.45f + 0.55f * vib_r) + spec_r + multi_env_rgb[0]) * light.exposure;
              out_g = (vib_g * lg + light.rim_rgb[1] * rim * (0.45f + 0.55f * vib_g) + spec_g + multi_env_rgb[1]) * light.exposure;
              out_b = (vib_b * lb + light.rim_rgb[2] * rim * (0.45f + 0.55f * vib_b) + spec_b + multi_env_rgb[2]) * light.exposure;

              // Clean broadcast highlight roll-off (prevents blown-out white discs like Dr. Mario's mirror)
              auto soft_shoulder = [](float c) -> float {
                if (c <= 0.82f) return std::max(0.0f, c);
                return 0.82f + 0.18f * std::tanh((c - 0.82f) / 0.34f);
              };
              out_r = soft_shoulder(out_r);
              out_g = soft_shoulder(out_g);
              out_b = soft_shoulder(out_b);
            } else if (light.filmic_studio) {
              // Linear-space PBR-inspired studio lighting + ACES Filmic tone mapping
              auto to_lin = [](float c) -> float {
                c = std::clamp(c, 0.0f, 1.0f);
                return (c <= 0.04045f) ? (c * (1.0f / 12.92f)) : std::pow((c + 0.055f) * (1.0f / 1.055f), 2.2f);
              };
              auto aces_srgb = [](float x) -> float {
                x = std::max(0.0f, x);
                const float tm = std::clamp((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f), 0.0f, 1.0f);
                return std::pow(tm, 1.0f / 2.2f);
              };

              const float alb_r = to_lin(base_r);
              const float alb_g = to_lin(base_g);
              const float alb_b = to_lin(base_b);

              const float ndl_k = dot(N, key_v);
              const float hl = std::clamp(ndl_k * 0.54f + 0.46f, 0.0f, 1.0f);
              const float diff_k = hl * hl;
              lr += light.key_rgb[0] * diff_k;
              lg += light.key_rgb[1] * diff_k;
              lb += light.key_rgb[2] * diff_k;

              const float diff_f = std::max(0.0f, dot(N, fill_v) * 0.65f + 0.35f);
              lr += light.fill_rgb[0] * diff_f * diff_f;
              lg += light.fill_rgb[1] * diff_f * diff_f;
              lb += light.fill_rgb[2] * diff_f * diff_f;

              const float ndv = std::clamp(dot(N, V), 0.0f, 1.0f);
              const float fresnel = std::pow(1.0f - ndv, 2.6f);
              const float rim_gate = std::clamp(dot(N, rim_v) * 0.55f + 0.55f, 0.0f, 1.0f);
              const float rim = fresnel * rim_gate * light.rim_strength;

              const Vec3 H_vec = normalize(key_v + V);
              const float spec = std::pow(std::max(0.0f, dot(N, H_vec)), 34.0f) * light.spec_strength;

              const float lin_r = (alb_r * lr + light.rim_rgb[0] * rim * (0.28f + 0.72f * alb_r) + spec) * light.exposure;
              const float lin_g = (alb_g * lg + light.rim_rgb[1] * rim * (0.28f + 0.72f * alb_g) + spec) * light.exposure;
              const float lin_b = (alb_b * lb + light.rim_rgb[2] * rim * (0.28f + 0.72f * alb_b) + spec) * light.exposure;

              out_r = aces_srgb(lin_r);
              out_g = aces_srgb(lin_g);
              out_b = aces_srgb(lin_b);
            } else {
              // Soft-wrapped key light (stages)
              const float ndl_k = dot(N, key_v);
              const float diff_k = std::max(0.0f, (ndl_k + 0.25f) / 1.25f);
              lr += light.key_rgb[0] * diff_k;
              lg += light.key_rgb[1] * diff_k;
              lb += light.key_rgb[2] * diff_k;

              const float diff_f = std::max(0.0f, dot(N, fill_v));
              lr += light.fill_rgb[0] * diff_f;
              lg += light.fill_rgb[1] * diff_f;
              lb += light.fill_rgb[2] * diff_f;

              const float ndv = std::clamp(dot(N, V), 0.0f, 1.0f);
              const float fresnel = std::pow(1.0f - ndv, 2.5f);
              const float rim_gate = std::clamp(dot(N, rim_v) * 0.55f + 0.55f, 0.0f, 1.0f);
              const float rim = fresnel * rim_gate * light.rim_strength;

              const Vec3 H_vec = normalize(key_v + V);
              const float spec = std::pow(std::max(0.0f, dot(N, H_vec)), 22.0f) * light.spec_strength;

              out_r = (base_r * lr + light.rim_rgb[0] * rim + spec) * light.exposure;
              out_g = (base_g * lg + light.rim_rgb[1] * rim + spec) * light.exposure;
              out_b = (base_b * lb + light.rim_rgb[2] * rim + spec) * light.exposure;

              auto soft_clip = [](float c) -> float {
                if (c <= 0.85f) return std::max(0.0f, c);
                return 0.85f + 0.15f * std::tanh((c - 0.85f) / 0.28f);
              };
              out_r = soft_clip(out_r);
              out_g = soft_clip(out_g);
              out_b = soft_clip(out_b);
            }
          }

          uint8_t* dst = &fb[idx * 4u];
          if (!is_trans_pass) {
            inv_z[idx] = pz;
            dst[0] = to_u8(out_r);
            dst[1] = to_u8(out_g);
            dst[2] = to_u8(out_b);
            dst[3] = 255;
          } else {
            const float da = dst[3] * (1.0f / 255.0f);
            const float out_a = alpha + da * (1.0f - alpha);
            if (out_a > 1e-4f) {
              const float inv_oa = 1.0f / out_a;
              const float dr = dst[0] * (1.0f / 255.0f);
              const float dg = dst[1] * (1.0f / 255.0f);
              const float db = dst[2] * (1.0f / 255.0f);
              dst[0] = to_u8((out_r * alpha + dr * da * (1.0f - alpha)) * inv_oa);
              dst[1] = to_u8((out_g * alpha + dg * da * (1.0f - alpha)) * inv_oa);
              dst[2] = to_u8((out_b * alpha + db * da * (1.0f - alpha)) * inv_oa);
              dst[3] = to_u8(out_a);
            }
          }
        }
      }
    }
  };

  for (size_t idx : opaque_idx) draw_triangle(s.triangles[idx], false);
  for (const auto& kv : trans_idx) draw_triangle(s.triangles[kv.second], true);

  // Supersampled Z-buffer SSAO + studio drop shadow
  if (light.ao_strength > 0.001f || light.studio_slash_bg) {
    // 12-tap Vogel disk offsets (unit radius)
    static constexpr float kVogel[12][2] = {
      { 0.2041f,  0.0000f}, {-0.2602f,  0.2389f}, { 0.0394f, -0.4547f},
      { 0.3694f,  0.3917f}, {-0.5944f, -0.0684f}, { 0.4272f, -0.5179f},
      {-0.0029f,  0.7360f}, {-0.5439f, -0.5797f}, { 0.8180f,  0.1945f},
      {-0.6331f,  0.6085f}, { 0.0970f, -0.9222f}, { 0.6299f,  0.7286f},
    };
    const float ao_rad = std::max(4.0f, 0.022f * (float)std::min(W, H));
    const int sh_dx = std::max(4, (int)(0.030f * (float)W));
    const int sh_dy = std::max(4, (int)(0.034f * (float)H));

    for (int y = 0; y < H; ++y) {
      for (int x = 0; x < W; ++x) {
        const size_t idx = (size_t)y * W + (size_t)x;
        const float iz = inv_z[idx];
        uint8_t* p = &fb[idx * 4u];
        if (iz <= 0.0f) {
          // Background pixel: soft directional studio drop shadow cast by fighter
          if (draw_backdrop && light.studio_slash_bg) {
            int hits = 0;
            static constexpr int kShTap[5][2] = {{0, 0}, {-2, 0}, {2, 0}, {0, -2}, {0, 2}};
            for (const auto& t : kShTap) {
              const int sx = x - sh_dx + t[0] * ssaa;
              const int sy = y - sh_dy + t[1] * ssaa;
              if (sx >= 0 && sx < W && sy >= 0 && sy < H && inv_z[(size_t)sy * W + (size_t)sx] > 0.0f) {
                ++hits;
              }
            }
            if (hits > 0) {
              const float shade = 1.0f - 0.44f * ((float)hits / 5.0f);
              p[0] = (uint8_t)((float)p[0] * shade);
              p[1] = (uint8_t)((float)p[1] * shade);
              p[2] = (uint8_t)((float)p[2] * shade);
            }
          }
          continue;
        }

        // Foreground pixel: gentle depth-based contact ambient occlusion
        if (light.ao_strength > 0.001f) {
          const float z = 1.0f / iz;
          const float bias = z * 0.0045f;
          const float range = z * 0.085f;
          const float inv_range = 1.0f / std::max(range, 1e-4f);
          const uint32_t h = (uint32_t)(x * 73856093u) ^ (uint32_t)(y * 19349663u);
          const float ang = (float)(h & 255u) * (2.0f * kPi / 256.0f);
          const float ca = std::cos(ang);
          const float sa = std::sin(ang);

          float occ = 0.0f;
          for (int k = 0; k < 12; ++k) {
            const float ox = (kVogel[k][0] * ca - kVogel[k][1] * sa) * ao_rad;
            const float oy = (kVogel[k][0] * sa + kVogel[k][1] * ca) * ao_rad;
            const int nx = x + (int)std::lround(ox);
            const int ny = y + (int)std::lround(oy);
            if (nx < 0 || nx >= W || ny < 0 || ny >= H) continue;
            const float niz = inv_z[(size_t)ny * W + (size_t)nx];
            if (niz <= 0.0f) continue;
            const float nz = 1.0f / niz;
            const float dz = z - nz;
            if (dz > bias && dz < range) {
              const float w = 1.0f - dz * inv_range;
              occ += w * w;
            }
          }
          const float ao = std::clamp(1.0f - light.ao_strength * (occ * (1.0f / 7.5f)), 0.68f, 1.0f);
          p[0] = (uint8_t)((float)p[0] * ao);
          p[1] = (uint8_t)((float)p[1] * ao);
          p[2] = (uint8_t)((float)p[2] * ao);
        }
      }
    }
  }

  // Premultiplied box-filter downsample from WxH -> width x height
  out->assign((size_t)width * height * 4u, 0);
  std::vector<float> fg_cov((size_t)width * height, 0.0f);
  const unsigned ss2 = (unsigned)(ssaa * ssaa);
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      unsigned sr = 0, sg = 0, sb = 0, sa = 0, fg_cnt = 0;
      for (int sy = 0; sy < ssaa; ++sy) {
        const size_t roff = (size_t)(y * ssaa + sy) * W + (size_t)(x * ssaa);
        for (int sx = 0; sx < ssaa; ++sx) {
          const size_t pix = roff + (size_t)sx;
          const uint8_t* p = &fb[pix * 4u];
          const unsigned a = p[3];
          sr += p[0] * a;
          sg += p[1] * a;
          sb += p[2] * a;
          sa += a;
          if (inv_z[pix] > 0.0f) ++fg_cnt;
        }
      }
      uint8_t* dst = &(*out)[((size_t)y * width + x) * 4u];
      if (sa > 0) {
        dst[0] = (uint8_t)(sr / sa);
        dst[1] = (uint8_t)(sg / sa);
        dst[2] = (uint8_t)(sb / sa);
      }
      dst[3] = (uint8_t)(sa / ss2);
      fg_cov[(size_t)y * width + x] = (float)fg_cnt / (float)ss2;
    }
  }

  // Crisp graphic silhouette ink outline (outer dilation over background, zero muddy inner halo):
  // Used for Main Stage 1.5px dark graphic silhouette on bust icons and crisp 2px LCD border on G&W.
  if (light.silhouette_outline && light.outline_px > 0.25f) {
    const float rad = std::clamp(light.outline_px, 0.5f, 4.0f);
    const int ir = (int)std::ceil(rad + 0.5f);
    const std::vector<uint8_t> src = *out;
    for (int y = 0; y < height; ++y) {
      for (int x = 0; x < width; ++x) {
        const size_t i = (size_t)y * width + (size_t)x;
        const float self_c = fg_cov[i];
        if (self_c >= 0.99f) continue;  // purely interior foreground pixel
        float max_cov = 0.0f;
        for (int dy = -ir; dy <= ir; ++dy) {
          const int ny = y + dy;
          if (ny < 0 || ny >= height) continue;
          for (int dx = -ir; dx <= ir; ++dx) {
            const int nx = x + dx;
            if (nx < 0 || nx >= width) continue;
            const float d = std::sqrt((float)(dx * dx + dy * dy));
            if (d > rad + 0.65f) continue;
            const float nc = fg_cov[(size_t)ny * width + (size_t)nx];
            if (nc <= 0.01f) continue;
            const float falloff = std::clamp((rad + 0.65f - d) / 0.85f, 0.0f, 1.0f);
            max_cov = std::max(max_cov, nc * falloff);
          }
        }
        const float ring = std::clamp(max_cov * (1.0f - self_c), 0.0f, 1.0f);
        if (ring <= 0.01f) continue;
        uint8_t* dst = &(*out)[i * 4u];
        if (draw_backdrop) {
          // Composite outline color cleanly behind the partial foreground coverage, over backdrop
          const float out_w = ring * 0.92f;
          dst[0] = (uint8_t)std::clamp((int)std::lround(src[i * 4u + 0] * (1.0f - out_w) + light.outline_rgb[0] * out_w), 0, 255);
          dst[1] = (uint8_t)std::clamp((int)std::lround(src[i * 4u + 1] * (1.0f - out_w) + light.outline_rgb[1] * out_w), 0, 255);
          dst[2] = (uint8_t)std::clamp((int)std::lround(src[i * 4u + 2] * (1.0f - out_w) + light.outline_rgb[2] * out_w), 0, 255);
          dst[3] = 255;
        } else {
          // Transparent cutout (e.g. G&W portrait): composite foreground over solid outline
          const float fa = src[i * 4u + 3] * (1.0f / 255.0f);
          const float oa = ring;
          const float tot_a = fa + oa * (1.0f - fa);
          if (tot_a > 1e-4f) {
            const float inv = 1.0f / tot_a;
            for (int c = 0; c < 3; ++c) {
              const float v = (src[i * 4u + (size_t)c] * fa + light.outline_rgb[c] * oa * (1.0f - fa)) * inv;
              dst[c] = (uint8_t)std::clamp((int)std::lround(v), 0, 255);
            }
            dst[3] = (uint8_t)std::clamp((int)std::lround(tot_a * 255.0f), 0, 255);
          }
        }
      }
    }
  }

  // Optional foreground-only micro-contrast sharpen (disabled by default in v4!)
  if (light.sharpen_amount > 0.001f) {
    const std::vector<uint8_t> src = *out;
    const float amt = light.sharpen_amount;
    for (int y = 1; y + 1 < height; ++y) {
      for (int x = 1; x + 1 < width; ++x) {
        const size_t i = (size_t)y * width + (size_t)x;
        if (fg_cov[i] < 0.99f || fg_cov[i - 1] < 0.99f || fg_cov[i + 1] < 0.99f ||
            fg_cov[i - (size_t)width] < 0.99f || fg_cov[i + (size_t)width] < 0.99f) {
          continue;
        }
        uint8_t* dst = &(*out)[i * 4u];
        for (int c = 0; c < 3; ++c) {
          const float center = (float)src[i * 4u + (size_t)c];
          const float avg = 0.25f * ((float)src[(i - 1) * 4u + (size_t)c] +
                                     (float)src[(i + 1) * 4u + (size_t)c] +
                                     (float)src[(i - (size_t)width) * 4u + (size_t)c] +
                                     (float)src[(i + (size_t)width) * 4u + (size_t)c]);
          const float v = center + (center - avg) * amt;
          dst[c] = (uint8_t)std::clamp((int)std::lround(v), 0, 255);
        }
      }
    }
  }
}

// ---- Fighter Scene Loader + Melee ftDynamics Settling (lb_8001044C) ----
struct FighterJointNode {
  uint32_t offset = 0;
  int parent_idx = -1;
  int first_child_idx = -1;
  bool hidden = false;
  bool is_dynamic = false;
  float rest_rx = 0, rest_ry = 0, rest_rz = 0;
  float rest_sx = 1, rest_sy = 1, rest_sz = 1;
  float rest_tx = 0, rest_ty = 0, rest_tz = 0;
  float rx = 0, ry = 0, rz = 0;
  float sx = 1, sy = 1, sz = 1;
  float tx = 0, ty = 0, tz = 0;
  Mat34 rest_world{};
  Mat34 world{};
};

void collect_fighter_joints(const DatArchive& f, uint32_t j, int parent_idx, bool hidden,
                            std::vector<FighterJointNode>& out_nodes,
                            std::unordered_set<uint32_t>& seen, int depth) {
  if (!j || depth > 80 || out_nodes.size() >= kMaxJoints) return;
  if (!f.ok(j, 0x40) || !seen.insert(j).second) return;

  const int my_idx = (int)out_nodes.size();
  const uint32_t flags = f.u32(j + 4);
  FighterJointNode node{};
  node.offset = j;
  node.parent_idx = parent_idx;
  node.hidden = hidden || ((flags & kJointHidden) != 0);
  node.rest_rx = node.rx = f.f32(j + 0x14);
  node.rest_ry = node.ry = f.f32(j + 0x18);
  node.rest_rz = node.rz = f.f32(j + 0x1C);
  node.rest_sx = node.sx = f.f32(j + 0x20);
  node.rest_sy = node.sy = f.f32(j + 0x24);
  node.rest_sz = node.sz = f.f32(j + 0x28);
  node.rest_tx = node.tx = f.f32(j + 0x2C);
  node.rest_ty = node.ty = f.f32(j + 0x30);
  node.rest_tz = node.tz = f.f32(j + 0x34);
  if (my_idx == 0) {
    node.rest_tx = node.rest_ty = node.rest_tz = 0.0f;
    node.tx = node.ty = node.tz = 0.0f;
  }
  out_nodes.push_back(node);

  // Match l3_next_joint traversal order: child first (unless JOBJ_INSTANCE), then sibling
  if (!(flags & kJointInstance)) {
    const uint32_t child = f.u32(j + 0x08);
    if (child && f.ok(child, 0x40) && !seen.count(child)) {
      out_nodes[(size_t)my_idx].first_child_idx = (int)out_nodes.size();
      collect_fighter_joints(f, child, my_idx, out_nodes[(size_t)my_idx].hidden, out_nodes, seen, depth + 1);
    }
  }
  collect_fighter_joints(f, f.u32(j + 0x0C), parent_idx, hidden, out_nodes, seen, depth);
}

void compute_fighter_world_matrices(std::vector<FighterJointNode>& nodes, const Mat34& root_parent, bool use_rest) {
  for (size_t i = 0; i < nodes.size(); ++i) {
    auto& n = nodes[i];
    const Mat34& pm = (n.parent_idx >= 0 && (size_t)n.parent_idx < i)
                          ? (use_rest ? nodes[(size_t)n.parent_idx].rest_world : nodes[(size_t)n.parent_idx].world)
                          : root_parent;
    const Mat34 loc = use_rest ? mat_srt(n.rest_rx, n.rest_ry, n.rest_rz,
                                         n.rest_sx, n.rest_sy, n.rest_sz,
                                         n.rest_tx, n.rest_ty, n.rest_tz)
                               : mat_srt(n.rx, n.ry, n.rz, n.sx, n.sy, n.sz, n.tx, n.ty, n.tz);
    if (use_rest) n.rest_world = mat_mul(pm, loc);
    else n.world = mat_mul(pm, loc);
  }
}

// What lb_8001044C keeps on each chain node from one frame to the next (DynamicsData unk_2C, unk_38,
// unk_44): the node's world position, which the next frame's link direction trails from, and its
// angular velocity. An idle loop carries it across its ticks; a still settles from the bones' pose.
struct DynSimNodeState {
  Vec3 world_pos{};
  Vec3 ang_axis{1.0f, 0.0f, 0.0f};
  float ang_vel = 0.0f;
};
struct DynSimState {
  std::vector<std::vector<DynSimNodeState>> chains;  // per dyn.chains entry; empty until first run
};

// Ports Melee lb_8000FD48 + lb_8001044C (gravity + sphere collider settling) for static hero renders
// and multi-frame animation loops. With `state`, each call continues where the last one stopped (one
// step per 60 Hz tick is the game's own rate); without it the chain settles from the posed bones.
void simulate_fighter_dynamics(std::vector<FighterJointNode>& nodes,
                               const FighterDynamicsSpec& dyn,
                               const Mat34& root_parent,
                               int num_steps = 64,
                               DynSimState* state = nullptr) {
  if (dyn.chains.empty() || nodes.empty()) return;
  if (state && state->chains.size() != dyn.chains.size()) state->chains.assign(dyn.chains.size(), {});

  // Build world-space sphere colliders from the posed non-dynamic body
  struct WorldCollider {
    Vec3 pos;
    float radius;
  };
  std::vector<WorldCollider> colliders;
  colliders.reserve(dyn.colliders.size());
  for (const auto& cs : dyn.colliders) {
    if (cs.bone_id >= 0 && (size_t)cs.bone_id < nodes.size()) {
      colliders.push_back({mat_point(nodes[(size_t)cs.bone_id].world, cs.offset), cs.radius});
    }
  }

  // Approximate ground plane y for floor clamping of long capes/dresses
  float floor_y = 0.0f;
  for (const auto& n : nodes) {
    floor_y = std::min(floor_y, n.world.m[1][3]);
  }
  floor_y = std::max(floor_y - 0.5f, -2.0f);

  const Vec3 grav_dir{0.0f, -1.0f, 0.0f};  // lb_803B7280

  for (size_t chain_i = 0; chain_i < dyn.chains.size(); ++chain_i) {
    const DynChainSpec& chain = dyn.chains[chain_i];
    if (chain.bone_id < 0 || (size_t)chain.bone_id >= nodes.size() || chain.nodes.size() < 2) continue;

    // Walk chain via first_child_idx matching lb_8000FD48 (guarding missing children like MU_NATIVE)
    std::vector<int> chain_idx;
    chain_idx.reserve(chain.nodes.size());
    int cur_j = chain.bone_id;
    bool valid_chain = true;
    for (size_t k = 0; k < chain.nodes.size(); ++k) {
      if (cur_j < 0 || (size_t)cur_j >= nodes.size()) { valid_chain = false; break; }
      chain_idx.push_back(cur_j);
      if (k + 1 < chain.nodes.size()) {
        cur_j = nodes[(size_t)cur_j].first_child_idx;
      }
    }
    if (!valid_chain || chain_idx.size() < 2) continue;

    struct SimNode {
      int j_idx = -1;
      Vec3 world_pos{};
      Vec3 ang_axis{1.0f, 0.0f, 0.0f};
      float ang_vel = 0.0f;
      float seg_len = 1.0f;     // unk_48 (rest-pose distance to child)
      float grav_factor = 0.0f; // unk_8C = gravity / seg_len
      int dom_axis = 0;         // unk_54 (-1: Z, 0: X, 1: Y)
      DynNodeParams p;
    };
    std::vector<SimNode> sim(chain_idx.size());
    for (size_t k = 0; k < chain_idx.size(); ++k) {
      sim[k].j_idx = chain_idx[k];
      const auto& jn = nodes[(size_t)chain_idx[k]];
      sim[k].world_pos = {jn.world.m[0][3], jn.world.m[1][3], jn.world.m[2][3]};
      sim[k].p = chain.nodes[k];
    }
    std::vector<DynSimNodeState>* carried = state ? &state->chains[chain_i] : nullptr;
    if (carried && carried->size() == sim.size()) {
      for (size_t k = 0; k < sim.size(); ++k) {
        sim[k].world_pos = (*carried)[k].world_pos;
        sim[k].ang_axis = (*carried)[k].ang_axis;
        sim[k].ang_vel = (*carried)[k].ang_vel;
      }
    }
    for (size_t k = 0; k + 1 < sim.size(); ++k) {
      const auto& ja = nodes[(size_t)sim[k].j_idx];
      const auto& jb = nodes[(size_t)sim[k + 1].j_idx];
      const Vec3 pa{ja.rest_world.m[0][3], ja.rest_world.m[1][3], ja.rest_world.m[2][3]};
      const Vec3 pb{jb.rest_world.m[0][3], jb.rest_world.m[1][3], jb.rest_world.m[2][3]};
      const float d = vec_len(pb - pa);
      sim[k].seg_len = std::max(d, 1e-4f);
      sim[k].grav_factor = (d > 1e-4f) ? (chain.gravity / d) : 0.0f;

      const float ax = std::fabs(jb.rest_tx), ay = std::fabs(jb.rest_ty), az = std::fabs(jb.rest_tz);
      if (az > ay) sim[k].dom_axis = (az > ax) ? -1 : 0;
      else if (ay > ax) sim[k].dom_axis = 1;
      else sim[k].dom_axis = 0;
    }

    const int root_parent_idx = nodes[(size_t)sim[0].j_idx].parent_idx;
    const Mat34 chain_root_parent = (root_parent_idx >= 0) ? nodes[(size_t)root_parent_idx].world : root_parent;

    // Run settling steps (matching Melee 60Hz steady-state drape in <0.05ms)
    for (int step = 0; step < num_steps; ++step) {
      Mat34 parent_mtx = chain_root_parent;
      for (size_t k = 0; k + 1 < sim.size(); ++k) {
        auto& sn = sim[k];
        auto& jn = nodes[(size_t)sn.j_idx];
        const auto& child_n = nodes[(size_t)sim[k + 1].j_idx];
        const Vec3 child_t{child_n.tx, child_n.ty, child_n.tz};

        const Mat34 bone_mtx = mat_mul(parent_mtx, mat_srt(jn.rx, jn.ry, jn.rz, jn.sx, jn.sy, jn.sz, jn.tx, jn.ty, jn.tz));
        const Mat34 constrained_mtx = mat_mul(parent_mtx, mat_srt(sn.p.nat_rx, sn.p.nat_ry, sn.p.nat_rz, jn.sx, jn.sy, jn.sz, jn.tx, jn.ty, jn.tz));

        sn.world_pos = {bone_mtx.m[0][3], bone_mtx.m[1][3], bone_mtx.m[2][3]};

        Vec3 natural_dir = mat_point(constrained_mtx, child_t) - sn.world_pos;
        Vec3 current_dir = mat_point(bone_mtx, child_t) - sn.world_pos;
        Vec3 link_dir = sim[k + 1].world_pos - sn.world_pos;
        if (vec_len(natural_dir) < 1e-6f || vec_len(current_dir) < 1e-6f) {
          parent_mtx = bone_mtx;
          continue;
        }
        natural_dir = normalize(natural_dir);
        current_dir = normalize(current_dir);
        link_dir = (vec_len(link_dir) > 1e-6f) ? normalize(link_dir) : current_dir;
        const Vec3 saved_dir = link_dir;

        // 1. Stiffness blend toward current bone direction
        const float stiff_prod = sn.p.stiffness * chain.stiff_mul;
        if (stiff_prod < 1.0f) {
          const float stiff_angle = vec_angle(link_dir, current_dir);
          if (stiff_angle > 1e-5f) {
            const Vec3 ax = cross(link_dir, current_dir);
            if (vec_len(ax) > 1e-6f) {
              link_dir = normalize(rotate_about_unit_axis(link_dir, normalize(ax), stiff_angle * (1.0f - stiff_prod)));
            }
          }
        }

        // 2. Gravity influence (0, -1, 0)
        if (std::fabs(sn.grav_factor) > 1e-6f) {
          const float ga = vec_angle(link_dir, grav_dir);
          if (ga > 1e-5f) {
            const float grot = std::min(ga, std::fabs(sn.grav_factor * std::sin(ga)));
            const Vec3 gax = cross(link_dir, grav_dir);
            if (vec_len(gax) > 1e-6f) {
              link_dir = normalize(rotate_about_unit_axis(link_dir, normalize(gax), grot));
            }
          }
        }

        // 3. Angular velocity carryover
        if (std::fabs(sn.ang_vel) > 1e-6f) {
          link_dir = normalize(rotate_about_unit_axis(link_dir, sn.ang_axis, sn.ang_vel));
        }

        // 4. Max angle step clamp (unk_88)
        if (sn.p.max_step > 0.0f) {
          const float da = vec_angle(saved_dir, link_dir);
          if (da > sn.p.max_step) {
            const Vec3 cax = cross(saved_dir, link_dir);
            if (vec_len(cax) > 1e-6f) {
              link_dir = normalize(rotate_about_unit_axis(saved_dir, normalize(cax), sn.p.max_step));
            }
          }
        }

        // 5. Convergence toward natural direction (unk_50)
        if (sn.p.conv_limit > 0.0f) {
          const float na = vec_angle(natural_dir, link_dir);
          if (na < sn.p.conv_limit) {
            link_dir = natural_dir;
          } else {
            const Vec3 cax = cross(link_dir, natural_dir);
            if (vec_len(cax) > 1e-6f) {
              link_dir = normalize(rotate_about_unit_axis(link_dir, normalize(cax), sn.p.conv_limit));
            }
          }
        }

        // 6. Max angle deviation from natural direction (unk_68)
        if (sn.p.max_dev > 0.0f) {
          const float dev = vec_angle(natural_dir, link_dir);
          if (dev > sn.p.max_dev) {
            const Vec3 dax = cross(link_dir, natural_dir);
            if (vec_len(dax) > 1e-6f) {
              link_dir = normalize(rotate_about_unit_axis(link_dir, normalize(dax), dev - sn.p.max_dev));
            }
          }
        }

        // 7. Sphere collider avoidance (e.g. DK chest sphere collider pushing tie outward!)
        for (const auto& col : colliders) {
          const Vec3 next_pos = sn.world_pos + link_dir * sn.seg_len;
          const Vec3 coll_dir = col.pos - sn.world_pos;
          const float coll_dist = vec_len(coll_dir);
          const float adj_r = col.radius + 0.1f;
          if (coll_dist > adj_r && segment_sphere_hit(sn.world_pos, next_pos, col.pos, 0.1f, col.radius)) {
            const float coll_angle = vec_angle(coll_dir, link_dir);
            if (coll_angle > 1e-5f) {
              const float side = std::sqrt(std::max(0.0f, coll_dist * coll_dist - adj_r * adj_r));
              const float avoid_ang = std::fabs(std::atan2(adj_r, side)) - coll_angle;
              if (avoid_ang > 0.0f) {
                const Vec3 aax = cross(coll_dir, link_dir);
                if (vec_len(aax) > 1e-6f) {
                  link_dir = normalize(rotate_about_unit_axis(link_dir, normalize(aax), avoid_ang));
                }
              }
            }
          }
        }

        // 8. Soft floor clamp so long capes/dresses rest cleanly above ground
        const float end_y = sn.world_pos.y + link_dir.y * sn.seg_len;
        if (end_y < floor_y && sn.world_pos.y > floor_y) {
          const float clamped_dy = (floor_y - sn.world_pos.y) / sn.seg_len;
          link_dir.y = std::max(link_dir.y, clamped_dy);
          link_dir = normalize(link_dir);
        }

        // 9. Update angular velocity with damping for rapid steady-state convergence
        const float step_ang = vec_angle(saved_dir, link_dir);
        if (step_ang > 1e-5f) {
          const Vec3 vax = cross(saved_dir, link_dir);
          if (vec_len(vax) > 1e-6f) sn.ang_axis = normalize(vax);
        }
        const float damp = std::max(sn.p.damping, 0.02f);
        sn.ang_vel = std::max(0.0f, (step_ang - damp) * 0.78f);

        // 10. Rotate JObj Euler angles in parent local space (matching lb_8001044C lines 924-958)
        const float angle_diff = vec_angle(current_dir, link_dir);
        if (angle_diff > 1e-5f) {
          const Vec3 rot_axis_w = cross(current_dir, link_dir);
          if (vec_len(rot_axis_w) > 1e-6f) {
            const Vec3 rw = normalize(rot_axis_w);
            // Transform world rotation axis into parent local space via transpose of upper 3x3
            const Vec3 local_ax{
                parent_mtx.m[0][0] * rw.x + parent_mtx.m[1][0] * rw.y + parent_mtx.m[2][0] * rw.z,
                parent_mtx.m[0][1] * rw.x + parent_mtx.m[1][1] * rw.y + parent_mtx.m[2][1] * rw.z,
                parent_mtx.m[0][2] * rw.x + parent_mtx.m[1][2] * rw.y + parent_mtx.m[2][2] * rw.z,
            };
            if (vec_len(local_ax) > 1e-5f) {
              const auto r_delta = axis_angle_to_mat33(normalize(local_ax), angle_diff);
              const auto r_cur = euler_to_mat33(jn.rx, jn.ry, jn.rz);
              const Vec3 e = mat33_to_euler(mat33_mul(r_delta, r_cur));
              jn.rx = e.x;
              jn.ry = e.y;
              jn.rz = e.z;
            }
          }
        }
        // Dominant-axis twist damping (lb_00F9.c:942-958)
        if (sn.dom_axis == -1) jn.rz *= 0.9f;
        else if (sn.dom_axis == 0) jn.rx *= 0.9f;
        else jn.ry *= 0.9f;

        parent_mtx = mat_mul(parent_mtx, mat_srt(jn.rx, jn.ry, jn.rz, jn.sx, jn.sy, jn.sz, jn.tx, jn.ty, jn.tz));
      }

      // Tail node world position update
      auto& tail_n = nodes[(size_t)sim.back().j_idx];
      const Mat34 tail_m = mat_mul(parent_mtx, mat_srt(tail_n.rx, tail_n.ry, tail_n.rz,
                                                       tail_n.sx, tail_n.sy, tail_n.sz,
                                                       tail_n.tx, tail_n.ty, tail_n.tz));
      sim.back().world_pos = {tail_m.m[0][3], tail_m.m[1][3], tail_m.m[2][3]};
    }
    if (carried) {
      carried->resize(sim.size());
      for (size_t k = 0; k < sim.size(); ++k) (*carried)[k] = {sim[k].world_pos, sim[k].ang_axis, sim[k].ang_vel};
    }
  }

  // Final forward-kinematics pass so dynamic chains AND their children (e.g. DK tie knot) update!
  compute_fighter_world_matrices(nodes, root_parent, false);
}

struct FighterStyleHint {
  const char* result_anim; // Preferred GmRstM animation ("SelectedWait", "Win1Wait", "Win2Wait", "Win3Wait")
  float result_frame;      // Frame inside GmRstM animation
  float result_yaw_deg;    // Camera yaw for GmRstM camera-facing pose
  float wait_yaw_deg;      // Fallback camera yaw when only PlXxDViWaitAJ.dat is provided
  float pitch_deg;         // Per-fighter camera elevation pitch (negative looks slightly up into eyes!)
  float bust_head_slice;   // Top height fraction used to find head/face center
  float bust_span_frac;    // Vertical fraction of height visible in CSS bust icon
  float bust_width_guard;  // Horizontal width protection multiplier (0 = off, >0 protects wide ears/cheeks)
  float hero_span_frac;    // Vertical fraction of height visible in 512x640 hero portrait
  uint8_t bg_rgb[3];       // Signature Main Stage studio spotlight color for bust icons
};

FighterStyleHint fighter_hint(int ckind) {
  // Visually verified v4 hero poses & framing across all 26 retail Melee fighters.
  // result_yaw_deg: camera orbit around GmRstM pose (+ orbits camera left / - orbits camera right).
  // pitch_deg: negative looks slightly UP into eyes under brows/bangs.
  FighterStyleHint h{"SelectedWait", 0.0f, -14.0f, -20.0f, 0.0f, 0.26f, 0.30f, 0.0f, 0.76f, {48, 66, 138}};
  switch (ckind) {
    case 0:  return {"SelectedWait", 0.0f, -20.0f,  46.0f,  2.0f, 0.23f, 0.29f, 0.00f, 0.82f, {64, 52, 138}};   // Captain Falcon (stern jaw, chin, helmet & gold eagle clear!)
    case 1:  return {"SelectedWait", 0.0f, -14.0f,  16.0f, -3.0f, 0.36f, 0.50f, 0.45f, 0.94f, {124, 72, 34}};   // Donkey Kong (tie hanging naturally!)
    case 2:  return {"SelectedWait", 0.0f, -16.0f, -20.0f,  0.0f, 0.34f, 0.43f, 0.44f, 0.94f, {42, 84, 156}};   // Fox
    case 3:  return {"Win1Wait",     0.0f,   0.0f, -90.0f,  0.0f, 0.46f, 0.58f, 0.50f, 1.04f, {74, 108, 168}};  // Mr. Game & Watch (flat 2D profile + crisp 2px outline)
    case 4:  return {"Win1Wait",     0.0f,  -8.0f,  46.0f,  2.0f, 0.78f, 0.94f, 0.60f, 1.02f, {146, 66, 120}};  // Kirby (cheerful upright front-facing pose)
    case 5:  return {"SelectedWait", 0.0f, -18.0f,  28.0f, -2.0f, 0.44f, 0.62f, 0.54f, 0.98f, {138, 62, 32}};   // Bowser
    case 6:  return {"Win3Wait",     0.0f, -12.0f, -20.0f,  0.0f, 0.23f, 0.29f, 0.00f, 0.80f, {36, 114, 78}};   // Link (facing camera, sword & shield framed cleanly)
    case 7:  return {"Win3Wait",     0.0f, -10.0f,  18.0f, -2.0f, 0.36f, 0.48f, 0.00f, 0.90f, {36, 122, 72}};   // Luigi (full upright face & mustache)
    case 8:  return {"SelectedWait", 0.0f, -14.0f,  18.0f, -1.0f, 0.36f, 0.48f, 0.00f, 0.90f, {146, 44, 56}};   // Mario (full chin + collar room)
    case 9:  return {"SelectedWait", 0.0f, -14.0f, -22.0f, -3.0f, 0.22f, 0.29f, 0.00f, 0.78f, {42, 76, 164}};   // Marth
    case 10: return {"Win3Wait",     0.0f,  -8.0f,  44.0f, -12.0f, 0.28f, 0.36f, 0.00f, 0.84f, {104, 52, 156}}; // Mewtwo (upright head + upward camera angle -> fierce purple eyes centered!)
    case 11: return {"SelectedWait", 0.0f, -14.0f, -18.0f,  0.0f, 0.46f, 0.56f, 0.46f, 0.96f, {132, 56, 86}};   // Ness
    case 12: return {"SelectedWait", 0.0f, -14.0f, -18.0f,  0.0f, 0.24f, 0.30f, 0.00f, 0.78f, {154, 70, 132}};  // Peach
    case 13: return {"SelectedWait", 0.0f, -14.0f, -18.0f,  2.0f, 0.58f, 0.88f, 0.68f, 1.04f, {152, 112, 30}};  // Pikachu (generous ear-tip headroom, zero clipping!)
    case 14: return {"Win2Wait",     0.0f,  -8.0f, -16.0f,  0.0f, 0.50f, 0.62f, 0.62f, 1.00f, {52, 102, 166}};  // Ice Climbers (Popo + Nana standing side-by-side!)
    case 15: return {"SelectedWait", 0.0f, -12.0f,  36.0f,  2.0f, 0.80f, 0.98f, 0.64f, 1.04f, {150, 76, 134}};  // Jigglypuff
    case 16: return {"Win1Wait",     0.0f, -14.0f, -20.0f, -1.0f, 0.24f, 0.32f, 0.00f, 0.84f, {148, 70, 34}};   // Samus (helmet at top, glowing emerald visor + pauldrons dead-center!)
    case 17: return {"Win1Wait",     0.0f,  34.0f, -36.0f,  0.0f, 0.42f, 0.50f, 0.48f, 0.96f, {44, 128, 64}};   // Yoshi (3/4 profile reveals cheerful smile!)
    case 18: return {"Win3Wait",     0.0f, -10.0f, -18.0f, -2.0f, 0.23f, 0.29f, 0.00f, 0.78f, {122, 58, 148}};  // Zelda (front-facing regal expression)
    case 19: return {"Win2Wait",     0.0f, -16.0f,  34.0f, -10.0f, 0.23f, 0.29f, 0.00f, 0.78f, {54, 74, 156}};  // Sheik (clear red eyes under bangs!)
    case 20: return {"SelectedWait", 0.0f, -18.0f, -20.0f,  0.0f, 0.34f, 0.45f, 0.42f, 0.94f, {42, 78, 164}};   // Falco (clean crest headroom)
    case 21: return {"Win1Wait",     0.0f, -14.0f, -18.0f,  0.0f, 0.34f, 0.38f, 0.00f, 0.92f, {42, 120, 74}};   // Young Link (shield clear of chin!)
    case 22: return {"Win2Wait",     0.0f, -10.0f,  18.0f, -1.0f, 0.36f, 0.48f, 0.00f, 0.92f, {74, 88, 130}};   // Dr. Mario (clear face, mirror, stethoscope, no fist block)
    case 23: return {"Win1Wait",     0.0f, -28.0f, -22.0f, -4.0f, 0.23f, 0.29f, 0.00f, 0.78f, {150, 46, 52}};   // Roy (full front face clear of shoulder armor!)
    case 24: return {"SelectedWait", 0.0f, -12.0f, -18.0f,  2.0f, 0.64f, 0.92f, 0.66f, 1.04f, {154, 120, 40}};  // Pichu
    case 25: return {"Win3Wait",     0.0f,  32.0f,  48.0f, -4.0f, 0.22f, 0.28f, 0.00f, 0.78f, {112, 48, 90}};   // Ganondorf (towering front-3/4 face & glowing eyes!)
    default: return h;
  }
}

void read_mobj_material(Scene& s, uint32_t mobj, bool is_fighter, MaterialParams& mp) {
  if (!mobj || !s.arc.ok(mobj, 0x18)) return;
  const uint32_t rendermode = s.arc.u32(mobj + 4);
  mp.translucent = (rendermode & 0x40000000u) != 0;  // RENDER_XLU
  // Honor RENDER_DIFFUSE (0x04) == 0 as unlit/emissive on BOTH stages and fighters (Samus green visor!)
  mp.unlit = (rendermode & 0x04u) == 0;
  mp.fighter = is_fighter;
  mp.emissive_boost = is_fighter && mp.unlit;
  const bool has_spec = (rendermode & 0x08u) != 0;   // RENDER_SPECULAR

  const uint32_t tobj = s.arc.u32(mobj + 8);
  const uint32_t material = s.arc.u32(mobj + 0x0C);
  if (material && s.arc.ok(material, 0x14)) {
    // HSD_Material: +0 ambient(4), +4 diffuse(4), +8 specular(4), +0x0C alpha(f32), +0x10 shininess(f32)
    mp.mat_rgba[0] = s.arc.u8(material + 4) / 255.0f;
    mp.mat_rgba[1] = s.arc.u8(material + 5) / 255.0f;
    mp.mat_rgba[2] = s.arc.u8(material + 6) / 255.0f;
    const float ma = s.arc.f32(material + 0x0C);
    mp.mat_rgba[3] = (ma > 0.0f && ma <= 1.0f) ? ma : 1.0f;
    if (mp.mat_rgba[3] < 0.96f) mp.translucent = true;
    if (has_spec) {
      mp.spec_rgb[0] = s.arc.u8(material + 8) / 255.0f;
      mp.spec_rgb[1] = s.arc.u8(material + 9) / 255.0f;
      mp.spec_rgb[2] = s.arc.u8(material + 10) / 255.0f;
      const float sh = s.arc.f32(material + 0x10);
      mp.shininess = (std::isfinite(sh) && sh > 1.0f) ? std::clamp(sh, 4.0f, 300.0f) : 40.0f;
    }
  }
  if (tobj && s.arc.ok(tobj, 0x5C)) {
    mp.texture = decode_tobj_texture(s, tobj);
    mp.tex0_flags = s.arc.u32(tobj + 0x40);
    // Walk tobj->next for multi-TObj reflection / specular gloss / additive glow layers
    if (s.arc.has_ptr(tobj + 4)) {
      uint32_t next_t = s.arc.u32(tobj + 4);
      int tguard = 0;
      while (next_t && s.arc.ok(next_t, 0x5C) && tguard++ < 4) {
        const float bl = std::clamp(s.arc.f32(next_t + 0x44), 0.0f, 1.0f);
        if (bl > 0.01f) {
          const int t2 = decode_tobj_texture(s, next_t);
          if (t2 >= 0) {
            mp.texture2 = t2;
            mp.tex1_flags = s.arc.u32(next_t + 0x40);
            mp.tex1_blend = bl;
            const uint32_t src2 = s.arc.u32(next_t + 0x0C);
            mp.tex1_uv_slot = (src2 == 5u) ? 1u : 0u;
            break;
          }
        }
        if (!s.arc.has_ptr(next_t + 4)) break;
        next_t = s.arc.u32(next_t + 4);
      }
    }
  }
  if (mp.texture >= 0) {
    if (mp.mat_rgba[0] < 0.05f && mp.mat_rgba[1] < 0.05f && mp.mat_rgba[2] < 0.05f) {
      mp.mat_rgba[0] = mp.mat_rgba[1] = mp.mat_rgba[2] = 1.0f;
    } else if (is_fighter && !mp.unlit) {
      mp.mat_rgba[0] = 0.45f + 0.55f * mp.mat_rgba[0];
      mp.mat_rgba[1] = 0.45f + 0.55f * mp.mat_rgba[1];
      mp.mat_rgba[2] = 0.45f + 0.55f * mp.mat_rgba[2];
    }
  }
}

// Bone the accessory hangs on (her parts table's FtPart_LLegJA; checked against all four costumes: the
// bow, sun hat, headband and crown each sit on her head where the game draws them).
constexpr int kPurinAccessoryBone = 13;

// Jigglypuff's alternate costumes wear an accessory (bow, sun hat, headband, crown) that is not part
// of her body tree: it is its own joint tree in the costume file ("PlyPurin<Co>Hat_TopN_joint"),
// whose root the game sets to one of her bones' matrices every frame (ftPr_Init_UnkMtxFunc0). Its
// DObjs and materials are read once; place() hangs it on the posed body and emits its triangles.
struct AttachedAccessory {
  std::vector<FighterJointNode> nodes;
  std::vector<std::pair<uint32_t, uint32_t>> dobjs;  // (joint, dobj)
  std::vector<MaterialParams> mps;
  int bone = -1;

  bool init(Scene& sc, int ckind, int costume, size_t body_joints) {
    if (ckind != 15 || costume <= 0) return false;
    uint32_t root = 0;
    for (const auto& kv : sc.arc.roots) {
      if (kv.first.find("Hat_TopN_joint") != std::string::npos) {
        root = kv.second;
        break;
      }
    }
    if (!root || !sc.arc.ok(root, 0x40)) return false;
    std::unordered_set<uint32_t> seen;
    collect_fighter_joints(sc.arc, root, -1, false, nodes, seen, 0);
    if (nodes.empty()) return false;
    // The root's own SRT is replaced by the bone's matrix (JOBJ_USER_DEF_MTX)
    nodes[0].rx = nodes[0].ry = nodes[0].rz = 0.0f;
    nodes[0].sx = nodes[0].sy = nodes[0].sz = 1.0f;
    for (const auto& n : nodes) {
      if (n.hidden) continue;
      int guard = 0;
      for (uint32_t dobj = sc.arc.u32(n.offset + 0x10); dobj && sc.arc.ok(dobj, 0x10) && guard < 64;
           dobj = sc.arc.u32(dobj + 4), ++guard) {
        MaterialParams mp{};
        read_mobj_material(sc, sc.arc.u32(dobj + 8), true, mp);
        dobjs.push_back({n.offset, dobj});
        mps.push_back(mp);
      }
    }
    bone = kPurinAccessoryBone;
    return !dobjs.empty() && (size_t)bone < body_joints;
  }

  // The accessory's joints hung on the posed body (place() without emitting).
  void pose(const std::vector<FighterJointNode>& body) {
    if (dobjs.empty() || bone < 0 || (size_t)bone >= body.size()) return;
    compute_fighter_world_matrices(nodes, body[(size_t)bone].world, false);
  }

  void place(Scene& sc, const std::vector<FighterJointNode>& body) {
    if (dobjs.empty() || bone < 0 || (size_t)bone >= body.size()) return;
    compute_fighter_world_matrices(nodes, body[(size_t)bone].world, false);
    for (const auto& n : nodes) sc.world[n.offset] = n.world;
    for (size_t i = 0; i < dobjs.size(); ++i) {
      int pguard = 0;
      for (uint32_t pobj = sc.arc.u32(dobjs[i].second + 0x0C); pobj && sc.arc.ok(pobj, 0x18) && pguard < 512;
           pobj = sc.arc.u32(pobj + 4), ++pguard) {
        read_pobj(sc, pobj, dobjs[i].first, mps[i]);
      }
    }
  }
};

bool append_fighter_to_scene(Scene& dst,
                             const uint8_t* costume_dat, size_t costume_size,
                             const uint8_t* fighter_dat, size_t fighter_size,
                             const uint8_t* anim_dat, size_t anim_size,
                             int ckind, int costume,
                             const char* preferred_anim, const char* anim_root_substr,
                             float anim_frame, bool hide_ic_hammer,
                             const Mat34& root_parent,
                             bool* out_used_result_pose) {
  Scene local;
  local.enhance_lowres_textures = true;
  if (!local.arc.parse(costume_dat, costume_size)) return false;

  // Locate main fighter joint root (*_joint, excluding *_matanim_joint)
  uint32_t root_joint = 0;
  bool found = false;
  bool is_kirby = (ckind == 4);
  for (const auto& kv : local.arc.roots) {
    const std::string& name = kv.first;
    if (name.size() >= 6 && name.compare(name.size() - 6, 6, "_joint") == 0 &&
        !(name.size() >= 14 && name.compare(name.size() - 14, 14, "_matanim_joint") == 0)) {
      root_joint = kv.second;
      found = true;
      if (name.rfind("PlyKirby", 0) == 0) is_kirby = true;
      break;
    }
  }
  if (!found || !local.arc.ok(root_joint, 0x40)) return false;

  // Mr. Game & Watch (ftgamewatch.c:533-544): flat unlit 2D costume silhouette fill
  if (ckind == 3) setup_gw_scene(local, costume);

  std::vector<JointPoseOverride> poses;
  bool used_result = false;
  if (anim_dat && anim_size >= 0x40) {
    load_fighter_anim_poses(anim_dat, anim_size, preferred_anim, anim_root_substr,
                            anim_frame, poses, &used_result);
  }
  if (out_used_result_pose) *out_used_result_pose = used_result;

  // 1. Collect skeleton in DFS order & compute rest-pose world matrices (for ftDynamics segment lengths)
  std::vector<FighterJointNode> nodes;
  nodes.reserve(128);
  std::unordered_set<uint32_t> jseen;
  collect_fighter_joints(local.arc, root_joint, -1, false, nodes, jseen, 0);
  if (nodes.empty()) return false;
  compute_fighter_world_matrices(nodes, mat_identity(), true);

  // 2. Parse ftDynamics chains + sphere colliders from PlXx.dat -> ftData->x2C
  const FighterDynamicsSpec dyn = parse_fighter_dynamics(fighter_dat, fighter_size);
  for (const auto& ch : dyn.chains) {
    int cur_j = ch.bone_id;
    for (size_t k = 0; k < ch.nodes.size() && cur_j >= 0 && (size_t)cur_j < nodes.size(); ++k) {
      nodes[(size_t)cur_j].is_dynamic = true;
      cur_j = nodes[(size_t)cur_j].first_child_idx;
    }
  }

  // 3. Apply animation tracks to non-dynamic bones ONLY (suppressing raw tracks on dynamic chains,
  //    matching Melee ftCo_8009CB40 flags_b0 = 1!)
  for (size_t i = 0; i < nodes.size() && i < poses.size(); ++i) {
    if (nodes[i].is_dynamic) continue;
    const JointPoseOverride& p = poses[i];
    if (p.has_rx) nodes[i].rx = p.rx;
    if (p.has_ry) nodes[i].ry = p.ry;
    if (p.has_rz) nodes[i].rz = p.rz;
    if (p.has_sx) nodes[i].sx = p.sx;
    if (p.has_sy) nodes[i].sy = p.sy;
    if (p.has_sz) nodes[i].sz = p.sz;
    if (i > 0) {  // Keep root anchored at origin (mu_live3d.c:560)
      if (p.has_tx) nodes[i].tx = p.tx;
      if (p.has_ty) nodes[i].ty = p.ty;
      if (p.has_tz) nodes[i].tz = p.tz;
    }
  }

  // Mr. Game & Watch 2D flattening (ftgamewatch.c:542: fp->x34_scale.z = 0.01f)
  Mat34 effective_root = root_parent;
  if (ckind == 3) {
    // Flatten along the profile thickness axis (Z in Melee stage coords after animation facing)
    nodes[0].sz *= 0.01f;
  }

  // 4. Compute posed world matrices, then settle ftDynamics chains under gravity + body colliders!
  compute_fighter_world_matrices(nodes, effective_root, false);
  if (!dyn.chains.empty()) {
    simulate_fighter_dynamics(nodes, dyn, effective_root);
  }
  for (const auto& n : nodes) {
    local.world[n.offset] = n.world;
  }

  // 5. Collect flat DObj list in exact joint DFS order (matching ftParts_SetupParts / l3_apply_parts)
  struct DObjEntry {
    uint32_t joint_off;
    uint32_t dobj_off;
    bool joint_hidden;
  };
  std::vector<DObjEntry> dobj_entries;
  dobj_entries.reserve(160);
  for (const auto& jn : nodes) {
    const uint32_t jflags = local.arc.u32(jn.offset + 4);
    const bool skip_j = jn.hidden || ((jflags & kJointParticleOrSpline) != 0);
    int guard = 0;
    for (uint32_t dobj = local.arc.u32(jn.offset + 0x10);
         dobj && local.arc.ok(dobj, 0x10) && guard < 512;
         dobj = local.arc.u32(dobj + 4), ++guard) {
      dobj_entries.push_back({jn.offset, dobj, skip_j});
    }
  }
  if (dobj_entries.empty()) return false;

  // For Ice Climbers BustIcon, optionally hide held hammer group (group 1) so no stray wooden
  // hammer corner intrudes into the tight face crop.
  const int vis_ckind = (ckind == 14 && hide_ic_hammer) ? -1 : ckind;
  std::vector<bool> dobj_vis = compute_fighter_dobj_visibility(
      fighter_dat, fighter_size, vis_ckind, costume, dobj_entries.size());

  const bool kirby_no_ftdata = is_kirby && (!fighter_dat || fighter_size < 0x40);
  uint32_t first_kirby_joint = 0;

  for (size_t i = 0; i < dobj_entries.size(); ++i) {
    const auto& de = dobj_entries[i];
    if (de.joint_hidden || !dobj_vis[i]) continue;
    if (kirby_no_ftdata) {
      if (first_kirby_joint == 0) first_kirby_joint = de.joint_off;
      else if (de.joint_off != first_kirby_joint) continue;
    }
    MaterialParams mp{};
    const uint32_t mobj = local.arc.u32(de.dobj_off + 8);
    read_mobj_material(local, mobj, true, mp);

    int pguard = 0;
    for (uint32_t pobj = local.arc.u32(de.dobj_off + 0x0C);
         pobj && local.arc.ok(pobj, 0x18) && pguard < 512;
         pobj = local.arc.u32(pobj + 4), ++pguard) {
      read_pobj(local, pobj, de.joint_off, mp);
    }
  }
  {
    AttachedAccessory acc;
    if (acc.init(local, ckind, costume, nodes.size())) acc.place(local, nodes);
  }
  if (local.triangles.size() < 8) return false;

  // Merge local textures and triangles into dst scene
  const int tex_base = (int)dst.textures.size();
  for (auto& t : local.textures) dst.textures.push_back(std::move(t));
  for (auto& tri : local.triangles) {
    if (tri.texture >= 0) tri.texture += tex_base;
    if (tri.texture2 >= 0) tri.texture2 += tex_base;
    dst.triangles.push_back(tri);
  }
  return true;
}

// A pose that differs by surface. Sheik's Win2Wait buries her eyes
// under her bangs at bust distance; Win3Wait seen slightly from below shows both red eyes.
FighterStyleHint fighter_hint_for(int ckind, FighterPreset preset) {
  FighterStyleHint h = fighter_hint(ckind);
  if (preset != FighterPreset::BustIcon) {
    // The doors' (and VS Splash's) idle loops, picked on pose and motion (head-audit section 4)
    switch (ckind) {
      case 0: h.result_anim = "Lose"; break;          // Captain Falcon: upright clap (SelectedWait lunges; Win2Wait, tried, is a crouch with a knee to the camera)
      case 2: h.result_anim = "Win2Wait"; break;      // Fox: arms crossed, facing the camera (SelectedWait looks off-screen)
      case 8: h.result_anim = "Win1Wait"; break;      // Mario: faces the camera (SelectedWait turns him side-on)
      case 20: h.result_anim = "Win3Wait"; break;     // Falco: arms crossed, slow shift (SelectedWait is frozen)
      case 23: h.result_anim = "SelectedWait"; break; // Roy: hand on hip, chest to camera (Win1Wait is a profile behind the cape)
      default: break;
    }
  }
  if (preset != FighterPreset::BustIcon && ckind == 24) {
    // Pichu's SelectedWait sits and spins away from the camera; Win1Wait stands facing it
    h.result_anim = "Win1Wait";
  }
  if (preset == FighterPreset::BustIcon) {
    // The CSS bust's own pose: face to camera about 3/4, no hand, arm, sword or cannon across it
    // (checked against every result loop at three yaws; see kBustFaces for where each face lands)
    struct BustPose { int ckind; const char* anim; float yaw; float pitch; };
    static constexpr BustPose kBustPoses[] = {
      {0, "Win2Wait", 25.0f, 8.0f},        // Captain Falcon: head up, square to camera, collar under the mouth
      {1, "Lose", 25.0f, 6.0f},            // Donkey Kong: head up, eyes clear of the brow, the grin over the hand
      {2, "Win2Wait", -25.0f, 0.0f},       // Fox: upright, looking at the viewer, no blaster hand
      {3, "Win3Wait", 0.0f, 0.0f},         // Mr. Game & Watch: side profile, head and nose over the shoulders
      {5, "Lose", -25.0f, 0.0f},           // Bowser: 3/4 head, horns, mane, both eyes; shell behind
      {6, "Lose", -30.0f, 0.0f},           // Link: no raised arm or sword across the face
      {9, "Lose", -25.0f, 0.0f},           // Marth: whole face clear of shoulder and cape, level chin
      {10, "Win3Wait", -15.0f, -40.0f},    // Mewtwo: face lifted to the camera, both eyes and the mouth, no arm
      {16, "Lose", 0.0f, 0.0f},            // Samus: helmet and visor, arm cannon down
      {17, "Lose", 45.0f, 0.0f},           // Yoshi: 3/4, both eyes, the snout as a shape, the smile
      {18, "Win1Wait", 25.0f, 0.0f},       // Zelda: level gaze, clasped hands under the chin
      {19, "Win2Wait", -40.0f, -15.0f},    // Sheik: head upright, a red eye under the bangs, cowl, guard hand
      {20, "Win3Wait", 10.0f, 0.0f},       // Falco: 3/4 with the eye to the viewer, arms crossed below
      {21, "Lose", 0.0f, 0.0f},            // Young Link: no raised sword
      {23, "Win1", -25.0f, 0.0f},          // Roy: Win1's first frame, the only one with the collar under his mouth
      {24, "Win1Wait", -15.0f, 0.0f},      // Pichu: standing, facing the viewer, both ears whole
      {25, "Lose", -25.0f, -22.0f},        // Ganondorf: head up, both eyes lit, the sneer
    };
    for (const BustPose& bp : kBustPoses) {
      if (bp.ckind != ckind) continue;
      h.result_anim = bp.anim;
      h.result_yaw_deg = bp.yaw;
      h.pitch_deg = bp.pitch;
    }
  }
  return h;
}

bool build_fighter_scene(Scene& s, const uint8_t* costume_dat, size_t costume_size,
                         const uint8_t* fighter_dat, size_t fighter_size,
                         const uint8_t* wait_anim_dat, size_t wait_anim_size,
                         const FighterRenderOptions& opts,
                         bool* out_used_result_pose) {
  const FighterStyleHint hint = fighter_hint_for(opts.ckind, opts.preset);
  const char* pref_anim = (opts.preferred_anim && *opts.preferred_anim) ? opts.preferred_anim : hint.result_anim;
  const float aframe = opts.use_custom_anim_frame ? opts.anim_frame : hint.result_frame;
  const bool is_bust = (opts.preset == FighterPreset::BustIcon);
  const char* root_sub = (opts.ckind == 14) ? "Popo" : nullptr;

  bool used_result = false;
  if (!append_fighter_to_scene(s, costume_dat, costume_size, fighter_dat, fighter_size,
                               wait_anim_dat, wait_anim_size, opts.ckind, opts.costume,
                               pref_anim, root_sub, aframe, is_bust, mat_identity(), &used_result)) {
    return false;
  }

  // Ice Climbers (ckind == 14): compose Nana alongside Popo when partner_costume_dat is provided!
  if (opts.ckind == 14 && opts.partner_costume_dat && opts.partner_costume_size >= 0x40) {
    // Position Nana snugly to Popo's right/slightly behind so both faces read side-by-side!
    const Mat34 nana_xform = used_result
                                 ? mat_srt(0.0f, 0.12f, 0.0f, 0.96f, 0.96f, 0.96f, -4.6f, 0.0f, -1.6f)
                                 : mat_srt(0.0f, 0.0f, 0.0f, 0.96f, 0.96f, 0.96f, -2.6f, 0.0f, -4.4f);
    append_fighter_to_scene(s, opts.partner_costume_dat, opts.partner_costume_size,
                            opts.partner_fighter_dat, opts.partner_fighter_size,
                            wait_anim_dat, wait_anim_size, 14, opts.costume,
                            pref_anim, "Nana", aframe, is_bust, nana_xform, nullptr);
  }

  if (out_used_result_pose) *out_used_result_pose = used_result;
  return s.triangles.size() >= 8;
}

// ---- Stage Scene Loader ----
struct StageBounds {
  bool valid = false;
  float min_x = -60.0f, max_x = 60.0f;
  float min_y = -10.0f, max_y = 40.0f;
  float center_x = 0.0f, center_y = 12.0f;
  float span_x = 120.0f, span_y = 50.0f;
};

StageBounds parse_stage_coll_bounds(const DatArchive& z) {
  StageBounds b{};
  const auto it = z.roots.find("coll_data");
  if (it == z.roots.end()) return b;
  const uint32_t c = it->second;
  if (!z.ok(c, 0x14) || !z.has_ptr(c) || !z.has_ptr(c + 8)) return b;
  const uint32_t pts = z.u32(c + 0);
  const uint32_t lines = z.u32(c + 8);
  const int start = (int16_t)z.u16(c + 0x10);
  const int count = (int16_t)z.u16(c + 0x12);
  if (start < 0 || count <= 0 || count > 4096) return b;

  std::vector<float> xs, ys;
  xs.reserve((size_t)count * 2u);
  ys.reserve((size_t)count * 2u);
  for (int i = start; i < start + count; ++i) {
    const uint32_t l = lines + (uint32_t)i * 16u;
    if (!z.ok(l, 4)) break;
    const uint32_t v0 = pts + z.u16(l) * 8u;
    const uint32_t v1 = pts + z.u16(l + 2) * 8u;
    if (!z.ok(v0, 8) || !z.ok(v1, 8)) continue;
    const float x0 = z.f32(v0), y0 = z.f32(v0 + 4);
    const float x1 = z.f32(v1), y1 = z.f32(v1 + 4);
    if (std::fabs(x0) > 600.0f || std::fabs(y0) > 600.0f) continue;
    xs.push_back(x0); ys.push_back(y0);
    xs.push_back(x1); ys.push_back(y1);
  }
  if (xs.size() < 4) return b;
  // Use 5th..95th percentile so outlier off-stage blast/moving tracks don't blow up framing
  std::sort(xs.begin(), xs.end());
  std::sort(ys.begin(), ys.end());
  b.min_x = xs[(size_t)(xs.size() * 0.04)];
  b.max_x = xs[(size_t)(xs.size() * 0.96)];
  b.min_y = ys[(size_t)(ys.size() * 0.05)];
  b.max_y = ys[(size_t)(ys.size() * 0.95)];
  b.span_x = std::max(40.0f, b.max_x - b.min_x);
  b.span_y = std::max(25.0f, b.max_y - b.min_y);
  b.center_x = 0.5f * (b.min_x + b.max_x);
  b.center_y = 0.5f * (b.min_y + b.max_y);
  b.valid = true;
  return b;
}

void walk_stage_joints(Scene& s, uint32_t j, const Mat34& parent, int depth) {
  for (int guard = 0; j && depth < 160 && guard < 4096 && s.arc.ok(j, 0x40) && !s.world.count(j); ++guard) {
    const DatArchive& f = s.arc;
    const Mat34 here = mat_mul(parent, mat_srt(
        f.f32(j + 0x14), f.f32(j + 0x18), f.f32(j + 0x1C),
        f.f32(j + 0x20), f.f32(j + 0x24), f.f32(j + 0x28),
        f.f32(j + 0x2C), f.f32(j + 0x30), f.f32(j + 0x34)));
    s.world[j] = here;
    if (f.has_ptr(j + 8)) walk_stage_joints(s, f.u32(j + 8), here, depth + 1);
    if (!f.has_ptr(j + 12)) break;
    j = f.u32(j + 12);
  }
}

void collect_stage_drawn_joints(const Scene& s, uint32_t j, std::vector<uint32_t>& out,
                                std::unordered_set<uint32_t>& seen, int depth) {
  for (int guard = 0; j && depth < 160 && guard < 4096 && s.world.count(j) && seen.insert(j).second; ++guard) {
    const uint32_t flags = s.arc.u32(j + 4);
    if (!(flags & kJointInstance)) {
      // Exact HSD_JObjDispAll pass-bit filter (stage_floor_fit.h:234)
      if ((flags & 0x1C0000u) && !(flags & kJointHidden) && !(flags & kJointParticleOrSpline)) {
        out.push_back(j);
      }
      if (s.arc.has_ptr(j + 8)) collect_stage_drawn_joints(s, s.arc.u32(j + 8), out, seen, depth + 1);
    }
    if (!s.arc.has_ptr(j + 12)) break;
    j = s.arc.u32(j + 12);
  }
}

bool build_stage_scene(Scene& s, const uint8_t* stage_dat, size_t stage_size, int stage_icon_idx,
                       uint64_t model_mask, StageBounds* out_bounds) {
  if (!s.arc.parse(stage_dat, stage_size)) return false;
  const auto mh_it = s.arc.roots.find("map_head");
  if (mh_it == s.arc.roots.end()) return false;
  const uint32_t mh = mh_it->second;
  if (!s.arc.ok(mh, 0x14) || !s.arc.has_ptr(mh + 8)) return false;
  const uint32_t models = s.arc.u32(mh + 8);
  const uint32_t count = s.arc.u32(mh + 12);
  if (count == 0 || count > 256 || !s.arc.ok(models, count * 52u)) return false;

  *out_bounds = parse_stage_coll_bounds(s.arc);

  const uint64_t mask = model_mask ? model_mask : stage_start_models(stage_icon_idx);
  auto skip_stage_model = [&](uint32_t idx) -> bool { return idx >= 64 || !(mask & (1ull << idx)); };

  for (uint32_t i = 0; i < count; ++i) {
    if (skip_stage_model(i)) continue;
    if (s.arc.has_ptr(models + i * 52u)) {
      walk_stage_joints(s, s.arc.u32(models + i * 52u), mat_identity(), 0);
    }
  }

  std::vector<uint32_t> drawn;
  std::unordered_set<uint32_t> seen;
  for (uint32_t i = 0; i < count; ++i) {
    if (skip_stage_model(i)) continue;
    if (s.arc.has_ptr(models + i * 52u)) {
      collect_stage_drawn_joints(s, s.arc.u32(models + i * 52u), drawn, seen, 0);
    }
  }

  for (uint32_t j : drawn) {
    if (!s.arc.has_ptr(j + 0x10)) continue;
    uint32_t dobj = s.arc.u32(j + 0x10);
    for (int dg = 0; dobj && s.arc.ok(dobj, 0x10) && dg < 256; ++dg) {
      MaterialParams mp{};
      const uint32_t mobj = s.arc.u32(dobj + 8);
      read_mobj_material(s, mobj, false, mp);
      if (s.arc.has_ptr(dobj + 0x0C)) {
        uint32_t pobj = s.arc.u32(dobj + 0x0C);
        for (int pg = 0; pobj && s.arc.ok(pobj, 0x18) && pg < 256; ++pg) {
          read_pobj(s, pobj, j, mp);
          if (!s.arc.has_ptr(pobj + 4)) break;
          pobj = s.arc.u32(pobj + 4);
        }
      }
      if (!s.arc.has_ptr(dobj + 4)) break;
      dobj = s.arc.u32(dobj + 4);
    }
  }
  return s.triangles.size() >= 8;
}

struct StageStyleHint {
  uint8_t sky_top[3];
  uint8_t sky_bot[3];
  float yaw_deg;
  float pitch_deg;
  float dist_mul;
};

StageStyleHint stage_hint(int idx) {
  static constexpr StageStyleHint kTable[29] = {
    {{ 58, 114, 188}, { 20,  42,  82}, -16.0f, 13.0f, 1.00f}, // 0  Peach's Castle
    {{ 86, 136, 214}, { 34,  64, 124}, -18.0f, 14.0f, 1.05f}, // 1  Rainbow Cruise
    {{ 48, 120,  80}, { 16,  46,  32}, -14.0f, 12.0f, 1.00f}, // 2  Kongo Jungle
    {{ 40, 108,  72}, { 14,  40,  28}, -14.0f, 12.0f, 1.00f}, // 3  Jungle Japes
    {{ 42, 122, 178}, { 16,  48,  84}, -16.0f, 12.0f, 1.05f}, // 4  Great Bay
    {{ 86, 116, 168}, { 28,  42,  72}, -14.0f, 14.0f, 1.10f}, // 5  Hyrule Temple
    {{ 88, 162,  98}, { 34,  78,  48}, -14.0f, 11.0f, 1.00f}, // 6  Yoshi's Story
    {{ 76, 148, 112}, { 28,  68,  52}, -14.0f, 12.0f, 1.00f}, // 7  Yoshi's Island
    {{ 46,  36, 112}, { 14,  16,  52}, -15.0f, 13.0f, 1.00f}, // 8  Fountain of Dreams
    {{ 62, 152,  92}, { 22,  64,  38}, -14.0f, 12.0f, 1.00f}, // 9  Green Greens
    {{ 54,  82, 142}, { 18,  28,  58}, -16.0f, 13.0f, 1.00f}, // 10 Corneria (Great Fox clear shot)
    {{132,  82,  48}, { 46,  26,  18}, -18.0f, 14.0f, 1.05f}, // 11 Venom
    {{128,  52,  38}, { 42,  16,  14}, -14.0f, 12.0f, 1.00f}, // 12 Brinstar
    {{ 94,  36,  48}, { 28,  12,  20}, -14.0f, 12.0f, 1.05f}, // 13 Brinstar Depths
    {{ 76, 114, 168}, { 28,  44,  76}, -14.0f, 12.0f, 1.00f}, // 14 Onett
    {{ 26,  34,  76}, { 10,  14,  32}, -16.0f, 12.0f, 1.00f}, // 15 Fourside
    {{ 42,  54, 124}, { 16,  20,  52},  -8.0f,  6.0f, 0.80f}, // 16 Mute City (under track canopy)
    {{ 36,  98, 178}, { 14,  38,  84}, -16.0f, 14.0f, 1.05f}, // 17 Big Blue
    {{ 48,  78, 124}, { 18,  28,  52}, -12.0f, 13.0f, 0.96f}, // 18 Pokemon Stadium
    {{ 86, 126, 184}, { 34,  54,  96}, -14.0f, 12.0f, 1.05f}, // 19 Poke Floats
    {{ 74, 136, 192}, { 28,  60,  96}, -12.0f, 11.0f, 1.00f}, // 20 Mushroom Kingdom
    {{ 82, 138, 168}, { 32,  62,  82}, -12.0f, 11.0f, 1.00f}, // 21 Mushroom Kingdom II
    {{ 76, 138, 206}, { 24,  54, 108}, -12.0f, 11.0f, 0.82f}, // 22 Icicle Mountain (clear icy sky)
    {{ 98, 110,  94}, { 42,  48,  40},  -4.0f,  4.0f, 1.00f}, // 23 Flat Zone
    {{ 26,  38,  84}, {  8,  12,  32}, -16.0f, 13.0f, 0.90f}, // 24 Battlefield
    {{ 72,  26, 118}, { 12,   8,  34}, -15.0f, 13.0f, 0.94f}, // 25 Final Destination
    {{ 68, 146, 122}, { 24,  66,  58}, -15.0f, 13.0f, 1.00f}, // 26 Dream Land N64
    {{ 76, 152,  96}, { 28,  70,  44}, -14.0f, 12.0f, 1.00f}, // 27 Yoshi's Island N64
    {{ 52, 118,  76}, { 18,  48,  32}, -14.0f, 12.0f, 1.00f}, // 28 Kongo Jungle N64
  };
  if (idx >= 0 && idx < 29) return kTable[idx];
  return {{24, 34, 68}, {10, 14, 30}, -16.0f, 13.0f, 1.00f};
}

}  // namespace

// ---- Public API ----

uint32_t renderer_cache_version() { return kRendererCacheVersion; }

int64_t render_cache_file_version(const std::string& name, bool* is_tmp) {
  if (is_tmp) *is_tmp = false;
  static const char* const kPrefixes[] = {"icon_", "portrait_", "stage_", "anim_"};
  bool prefixed = false;
  for (const char* p : kPrefixes) {
    if (name.compare(0, std::strlen(p), p) == 0) { prefixed = true; break; }
  }
  if (!prefixed) return -1;
  // The tail after ".png": nothing, ".fps", or ".tmp.<digits>".
  const size_t png = name.rfind(".png");
  if (png == std::string::npos) return -1;
  const std::string tail = name.substr(png + 4);
  bool tmp = false;
  if (tail.empty() || tail == ".fps") {
  } else if (tail.size() > 5 && tail.compare(0, 5, ".tmp.") == 0) {
    for (size_t i = 5; i < tail.size(); ++i) if (tail[i] < '0' || tail[i] > '9') return -1;
    tmp = true;
  } else {
    return -1;
  }
  // "..._v<N>_<16 hex>" right before ".png".
  if (png < 17 + 3) return -1;
  const size_t hex_at = png - 16;
  for (size_t i = hex_at; i < png; ++i) {
    const char c = name[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return -1;
  }
  if (name[hex_at - 1] != '_') return -1;
  size_t d = hex_at - 1;   // one past the version's last digit
  size_t b = d;
  while (b > 0 && name[b - 1] >= '0' && name[b - 1] <= '9') --b;
  if (b == d || d - b > 9 || b < 2 || name[b - 1] != 'v' || name[b - 2] != '_') return -1;
  if (is_tmp) *is_tmp = tmp;
  return std::strtoll(name.substr(b, d - b).c_str(), nullptr, 10);
}

size_t prune_render_cache(const std::filesystem::path& dir, uint32_t current_version) {
  namespace fs = std::filesystem;
  if (dir.empty()) return 0;
  size_t removed = 0;
  std::error_code ec;
  const auto now = fs::file_time_type::clock::now();
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code e2;
    if (!it->is_regular_file(e2) || e2) continue;
    bool tmp = false;
    const int64_t v = render_cache_file_version(it->path().filename().u8string(), &tmp);
    if (v < 0) continue;
    bool stale = v != (int64_t)current_version;
    if (!stale && tmp) {
      // A write in flight (another worker, another instance) is young; an interrupted one is not.
      const auto t = it->last_write_time(e2);
      stale = !e2 && now - t > std::chrono::hours(1);
    }
    if (stale && fs::remove(it->path(), e2) && !e2) ++removed;
  }
  return removed;
}

// How many evenly spaced frames of the idle loop to render: `exact` frames, or (exact 0) one per
// 60 Hz tick when `cap` is 0, else the fewest-skipped-ticks count that fits under `cap`.
struct LoopFramePlan {
  int exact = 0;
  int cap = 0;
};
// Receives frame k of n (straight-alpha RGBA8, fw x fh); returning false stops the loop.
using LoopFrameSink = std::function<bool(int k, int n, const std::vector<uint8_t>& cell)>;
bool render_fighter_loop(const uint8_t* costume_dat, size_t costume_size,
                         const uint8_t* fighter_dat, size_t fighter_size,
                         const uint8_t* anim_dat, size_t anim_size,
                         const FighterRenderOptions& opts, int fw_in, int fh_in, LoopFramePlan plan,
                         const LoopFrameSink& sink, FighterAnimLoopInfo* info);

namespace {

// Where the CSS bust's face sits in the square frame the v4 framing below produces, measured per
// fighter on the retail models (eye line and top of the head, as fractions of the frame height from
// the top), and a zoom factor (1 = standard). The bust is then re-aimed so the eye line lands at
// kBustEyeV for everyone: the roster tile shows the band v 0.14..0.58 of the bust (a 2.25:1 cover
// crop) and the HUD plate v 0.06..0.82, so a face anchored there reads on both; and it is scaled so
// every head the same size (top of the head to the eye line = kBustHeadSpan of the frame).
struct BustFace {
  float eye_v;
  float top_v;
  float zoom;
};
// How each fighter fills a portrait (CSS door, VS Splash, Results, Rank Reveal): the share of the
// figure's height kept from the top of the head down (tall fighters to about the knees, the rest of
// the legs run off the bottom behind the name plate; round fighters whole), and the share of
// vertices on each side allowed past the side edges (sword, tail and hand tips) before the body
// would have to shrink.
struct PortraitFrame {
  float keep;
  float x_trim;
};
constexpr PortraitFrame kPortraitFrames[26] = {
  {0.80f, 0.020f},  // Captain Falcon
  {0.92f, 0.020f},  // Donkey Kong
  {0.86f, 0.020f},  // Fox
  {0.90f, 0.015f},  // Mr. Game & Watch
  {1.00f, 0.000f},  // Kirby
  {0.86f, 0.025f},  // Bowser
  {0.80f, 0.020f},  // Link
  {0.86f, 0.020f},  // Luigi
  {0.86f, 0.020f},  // Mario
  {0.78f, 0.020f},  // Marth
  {0.78f, 0.025f},  // Mewtwo
  {0.88f, 0.020f},  // Ness
  {0.80f, 0.020f},  // Peach
  {1.00f, 0.010f},  // Pikachu
  {0.92f, 0.025f},  // Ice Climbers
  {1.00f, 0.000f},  // Jigglypuff
  {0.80f, 0.010f},  // Samus
  {1.00f, 0.015f},  // Yoshi
  {0.80f, 0.020f},  // Zelda
  {0.78f, 0.020f},  // Sheik
  {0.86f, 0.020f},  // Falco
  {0.84f, 0.020f},  // Young Link
  {0.86f, 0.020f},  // Dr. Mario
  {0.78f, 0.020f},  // Roy
  {1.00f, 0.010f},  // Pichu
  {0.80f, 0.020f},  // Ganondorf
};
inline PortraitFrame portrait_frame(int ckind) {
  return (ckind >= 0 && ckind < 26) ? kPortraitFrames[ckind] : PortraitFrame{1.0f, 0.0f};
}

constexpr float kBustEyeV = 0.36f;
void fit_camera_to_frames(const std::vector<const std::vector<Triangle>*>& frames, float yaw_rad, float pitch_rad,
                          float fov_deg, int width, int height, float m_top, float m_side, float m_bottom,
                          Vec3* io_target, float* io_dist, float keep_frac, float x_trim);
constexpr float kBustHeadSpan = 0.29f;
// What the measured face alone cannot say: dv moves the eye line down by that share of the frame
// (Yoshi: his face centre sits under his eyes), du moves the face right by that share of the frame
// width (looking room, or a head that sits off the body's centre), scale enlarges about the eye line.
// Every fighter's face is measured in the pose it is shown in, so scale stays 1.
struct BustTweak {
  float scale;
  float dv;
  float du;
};
constexpr BustTweak kBustTweaks[26] = {
  {1.00f, 0.00f, 0.05f},    // Captain Falcon
  {1.00f, 0.00f, 0.00f},    // Donkey Kong
  {1.00f, 0.00f, 0.00f},    // Fox
  {1.00f, 0.00f, 0.03f},    // Mr. Game & Watch (head and nose centred together)
  {1.00f, 0.00f, 0.00f},    // Kirby
  {1.00f, 0.00f, 0.01f},    // Bowser
  {1.00f, 0.00f, 0.00f},    // Link
  {1.00f, 0.00f, 0.00f},    // Luigi
  {1.00f, 0.00f, 0.00f},    // Mario
  {1.00f, 0.00f, 0.00f},    // Marth
  {1.00f, 0.00f, 0.00f},    // Mewtwo
  {1.00f, 0.00f, 0.00f},    // Ness
  {1.00f, 0.00f, 0.00f},    // Peach
  {1.00f, 0.00f, 0.00f},    // Pikachu
  {1.00f, 0.00f, 0.00f},    // Ice Climbers
  {1.00f, 0.00f, 0.00f},    // Jigglypuff
  {1.00f, 0.00f, 0.00f},    // Samus
  {1.00f, -0.05f, 0.00f},   // Yoshi
  {1.00f, 0.00f, 0.00f},    // Zelda
  {1.00f, 0.00f, 0.10f},    // Sheik
  {1.00f, 0.00f, 0.18f},    // Falco
  {1.00f, 0.00f, 0.00f},    // Young Link
  {1.00f, 0.00f, 0.00f},    // Dr. Mario
  {1.00f, 0.00f, 0.00f},    // Roy
  {1.00f, 0.00f, 0.00f},    // Pichu
  {1.00f, 0.00f, 0.06f},    // Ganondorf
};
// Measured in each fighter's bust pose (kBustPoses, or the default result pose) before the re-aim:
// eye line, head top, and zoom (1 = the cast's face size; set on the face, brow to chin, not on
// hats, crowns, ears or crests).
constexpr BustFace kBustFaces[26] = {
  {0.520f, 0.220f, 1.59f},  // Captain Falcon (Win2Wait, eyes under the visor)
  {0.740f, 0.300f, 1.07f},  // Donkey Kong (Lose)
  {0.452f, 0.042f, 0.89f},  // Fox (Win2Wait, ear tips)
  {0.500f, 0.098f, 1.25f},  // Mr. Game & Watch (Win3Wait profile; the nose line stands in for the eyes,
                            // and his round head is set a size down so the nose and shoulders stay in)
  {0.387f, 0.247f, 2.42f},  // Kirby
  {0.612f, 0.172f, 0.68f},  // Bowser (Lose)
  {0.560f, 0.240f, 1.20f},  // Link (Lose)
  {0.634f, 0.054f, 0.89f},  // Luigi (cap)
  {0.575f, 0.135f, 1.01f},  // Mario
  {0.620f, 0.290f, 0.91f},  // Marth (Lose)
  {0.675f, 0.360f, 1.05f},  // Mewtwo (Win3Wait from below, both eyes and the mouth; top on the skull, ears above)
  {0.685f, 0.215f, 1.05f},  // Ness
  {0.712f, 0.222f, 0.88f},  // Peach (crown)
  {0.508f, 0.148f, 0.97f},  // Pikachu (ear tips)
  {0.520f, 0.200f, 1.00f},  // Ice Climbers
  {0.533f, 0.213f, 1.22f},  // Jigglypuff
  {0.468f, 0.348f, 2.72f},  // Samus (Lose, visor)
  {0.370f, 0.130f, 1.98f},  // Yoshi (Lose)
  {0.562f, 0.332f, 1.23f},  // Zelda (Win1Wait)
  {0.513f, 0.163f, 0.81f},  // Sheik (Win2Wait from below)
  {0.348f, 0.108f, 1.25f},  // Falco (Win3Wait)
  {0.510f, 0.270f, 1.61f},  // Young Link (Lose)
  {0.490f, 0.120f, 1.19f},  // Dr. Mario (head mirror)
  {0.659f, 0.234f, 0.95f},  // Roy (Win1, frame 0)
  {0.600f, 0.220f, 0.83f},  // Pichu (Win1Wait)
  {0.500f, 0.250f, 1.16f},  // Ganondorf (Lose)
};

}  // namespace

bool render_fighter(const uint8_t* costume_dat, size_t costume_size,
                    const uint8_t* fighter_dat, size_t fighter_size,
                    const uint8_t* wait_anim_dat, size_t wait_anim_size,
                    int width, int height,
                    const FighterRenderOptions& opts,
                    std::vector<uint8_t>* rgba) {
  if (!costume_dat || !rgba || width < 16 || height < 16 || width > 2048 || height > 2048) return false;
  // The still hero portrait is the first frame of the idle loop, framed on the whole loop, so the
  // animated sheet that replaces it later neither jumps nor resizes the figure.
  if (opts.preset == FighterPreset::HeroPortrait && wait_anim_dat && wait_anim_size >= 0x40 &&
      width <= 1024 && height <= 1024 && !opts.use_custom_anim_frame) {
    LoopFramePlan still_plan;
    still_plan.exact = 1;  // tick 0 of the loop, framed on the whole loop like the sheet
    if (render_fighter_loop(costume_dat, costume_size, fighter_dat, fighter_size, wait_anim_dat, wait_anim_size,
                            opts, width, height, still_plan,
                            [&](int, int, const std::vector<uint8_t>& cell) {
                              *rgba = cell;
                              return true;
                            },
                            nullptr)) {
      return true;
    }
  }
  Scene scene;
  bool used_result_pose = false;
  if (!build_fighter_scene(scene, costume_dat, costume_size, fighter_dat, fighter_size,
                           wait_anim_dat, wait_anim_size, opts, &used_result_pose)) {
    return false;
  }

  // Compute robust vertex percentiles for framing (outliers like swords/tails don't push the face tiny)
  std::vector<float> xs, ys, zs;
  xs.reserve(scene.triangles.size() * 3u);
  ys.reserve(scene.triangles.size() * 3u);
  zs.reserve(scene.triangles.size() * 3u);
  for (const Triangle& t : scene.triangles) {
    for (const Vertex& v : t.v) {
      xs.push_back(v.pos.x);
      ys.push_back(v.pos.y);
      zs.push_back(v.pos.z);
    }
  }
  auto pct = [](std::vector<float>& v, double p) -> float {
    const size_t i = (size_t)std::clamp<double>(p * (double)(v.size() - 1), 0.0, (double)(v.size() - 1));
    std::nth_element(v.begin(), v.begin() + (ptrdiff_t)i, v.end());
    return v[i];
  };
  const float y_min = pct(ys, 0.005);
  const float y_max = pct(ys, 0.996);
  const float x_lo = pct(xs, 0.15);
  const float x_hi = pct(xs, 0.85);
  const float z_mid = pct(zs, 0.50);
  const float total_h = std::max(y_max - y_min, 1.0f);
  const float core_w = std::max(x_hi - x_lo, 1.0f);
  const float cx = 0.5f * (x_lo + x_hi);

  const FighterStyleHint hint = fighter_hint_for(opts.ckind, opts.preset);
  const float default_yaw = used_result_pose ? hint.result_yaw_deg : hint.wait_yaw_deg;
  const float yaw_rad = (opts.use_custom_yaw ? opts.yaw_deg : default_yaw) * kDegToRad;
  const float fov_deg = 22.0f;
  const float half_tan = std::tan(fov_deg * 0.5f * kDegToRad);
  const float aspect = (float)width / (float)height;

  // Approximate camera horizontal right axis in world space (for accurate ear/cheek width protection)
  const Vec3 cam_right_xz{std::cos(-yaw_rad), 0.0f, -std::sin(-yaw_rad)};

  float target_x = cx;
  float target_y = y_min + total_h * 0.52f;
  float target_z = z_mid;
  float shown_h = total_h * 1.12f;
  float pitch_rad = (opts.use_custom_pitch ? opts.pitch_deg : 4.0f) * kDegToRad;
  float head_proj_w = core_w;
  float bust_lens_u = 0.0f, bust_lens_v = 0.0f;   // the bust's picture shift, in frame widths / heights
  float bust_fov_deg = fov_deg;                    // the bust's lens (re-aim)

  if (opts.preset == FighterPreset::BustIcon) {
    // Lock onto the upper-head vertex cluster so leaning fighters center cleanly on their face
    const float head_y_cut = y_max - total_h * hint.bust_head_slice;
    std::vector<float> hxs, hzs, hproj;
    hxs.reserve(512);
    hzs.reserve(512);
    hproj.reserve(512);
    for (const Triangle& t : scene.triangles) {
      for (const Vertex& v : t.v) {
        if (v.pos.y >= head_y_cut) {
          hxs.push_back(v.pos.x);
          hzs.push_back(v.pos.z);
          hproj.push_back(v.pos.x * cam_right_xz.x + v.pos.z * cam_right_xz.z);
        }
      }
    }
    if (hxs.size() >= 12) {
      target_x = 0.5f * (pct(hxs, 0.16) + pct(hxs, 0.84));
      target_z = pct(hzs, 0.50);
      head_proj_w = std::max(1.0f, pct(hproj, 0.992) - pct(hproj, 0.008));
    }

    shown_h = total_h * hint.bust_span_frac * 1.04f;
    // Slight breathing room at top so crests/ears/horns never clip the top border
    const float head_top = y_max + total_h * 0.065f;
    target_y = head_top - shown_h * 0.49f;
    if (hint.bust_span_frac >= 0.72f) {
      // Compact full-body mascots (Pikachu, Pichu, Kirby, Puff): keep ears strictly below top margin
      target_y = std::max(y_min + total_h * 0.52f, head_top - shown_h * 0.48f);
    }
    pitch_rad = (opts.use_custom_pitch ? opts.pitch_deg : hint.pitch_deg) * kDegToRad;
  } else if (opts.preset == FighterPreset::HeroPortrait) {
    shown_h = total_h * hint.hero_span_frac * 1.12f;
    if (hint.hero_span_frac >= 0.92f) {
      target_y = y_min + total_h * 0.51f;
    } else {
      target_y = (y_max + total_h * 0.07f) - shown_h * 0.50f;
    }
    pitch_rad = (opts.use_custom_pitch ? opts.pitch_deg : std::min(3.5f, hint.pitch_deg + 3.0f)) * kDegToRad;
  }

  float dist = (shown_h * 0.5f) / half_tan;
  Vec3 target{target_x, target_y, target_z};
  if (opts.preset == FighterPreset::HeroPortrait) {
    // Whole figure on its true projected extent (the loop path above does the same over every frame)
    const PortraitFrame pf = portrait_frame(opts.ckind);
    fit_camera_to_frames({&scene.triangles}, yaw_rad, pitch_rad, fov_deg, width, height, 0.045f, 0.02f, 0.012f,
                         &target, &dist, pf.keep, pf.x_trim);
  } else if (opts.preset != FighterPreset::BustIcon) {
    // Measure projected horizontal width across all vertices along camera right vector
    std::vector<float> all_proj;
    all_proj.reserve(scene.triangles.size() * 3u);
    for (const Triangle& t : scene.triangles) {
      for (const Vertex& v : t.v) {
        all_proj.push_back(v.pos.x * cam_right_xz.x + v.pos.z * cam_right_xz.z);
      }
    }
    const float proj_w = (all_proj.size() >= 12) ? std::max(1.0f, pct(all_proj, 0.94) - pct(all_proj, 0.06)) : core_w;
    const float min_dist_w = (proj_w * 0.68f) / (half_tan * aspect);
    dist = std::max(dist, min_dist_w);
  } else {
    // Horizontal width protection for wide ears/cheeks/horns/duo (Pichu, Pikachu, Puff, Bowser, ICs)
    if (hint.bust_width_guard > 0.01f) {
      dist = std::max(dist, (head_proj_w * hint.bust_width_guard) / (half_tan * aspect));
    }
    dist = std::max(dist, 5.0f);
    // Re-aim on the face (kBustFaces): eye line at kBustEyeV, head top kBustHeadSpan above it
    if (opts.ckind >= 0 && opts.ckind < 26 && !opts.use_custom_yaw && !opts.use_custom_pitch &&
        !(opts.preferred_anim && *opts.preferred_anim)) {
      // The camera stays where the measured frame had it, aimed at the head; the lens widens or
      // narrows to scale the head, and the picture is shifted (an off-centre lens) so the eye line
      // lands on kBustEyeV. The picture is then exactly the measured frame, scaled and moved: a
      // camera moved down or back instead would see a collar, a hand or a shoulder in front of the
      // chin rise over the mouth.
      const BustFace& bf = kBustFaces[opts.ckind];
      const BustTweak& tw = kBustTweaks[opts.ckind];
      // Every head the same size: the top of the head to the eye line spans kBustHeadSpan of the frame
      const float z = std::clamp(bf.zoom * (bf.eye_v - bf.top_v) / kBustHeadSpan / tw.scale, 0.25f, 4.0f);
      dist = std::max(dist, 5.0f);
      bust_fov_deg = 2.0f * std::atan(half_tan * z) / kDegToRad;
      bust_lens_v = (kBustEyeV + tw.dv) - (0.5f + (bf.eye_v - 0.5f) / z);
      bust_lens_u = tw.du;
    }
  }
  dist = std::max(dist, 5.0f);
  // Camera orbits around fighter at yaw_rad (turning fighter toward viewer)
  const Vec3 eye{
    target.x + dist * std::sin(-yaw_rad) * std::cos(pitch_rad),
    target.y + dist * std::sin(pitch_rad),
    target.z + dist * std::cos(-yaw_rad) * std::cos(pitch_rad),
  };

  Camera cam;
  cam.look_at(eye, target, bust_fov_deg, width, height, std::max(0.20f, dist * 0.04f), dist * 8.0f);
  cam.cx += bust_lens_u * (float)width;
  cam.cy += bust_lens_v * (float)height;

  // Main Stage Stylized Cel-Lite Broadcast lighting rig (clean sculptural key + indigo shadow fill
  // + vibrant rim + thin dark graphic ink outline; Mr. Game & Watch's flat figure is lit through his
  // form normals, inside a paper-white sticker edge)
  const bool is_bust = (opts.preset == FighterPreset::BustIcon);
  const bool is_gw = (opts.ckind == 3);
  LightingRig light{};
  light.cel_lite_broadcast = true;
  light.filmic_studio = false;
  light.ao_strength = is_gw ? 0.0f : (is_bust ? 0.20f : 0.16f);
  light.sharpen_amount = 0.0f;  // Zero noisy unsharp mask (2x edge-directed texture upscale handles crispness!)
  light.studio_slash_bg = is_bust && (opts.backdrop == BackdropMode::StudioIndigo);
  light.silhouette_outline = is_bust || is_gw;
  if (is_gw) {
    // A paper-white sticker edge, about 4px on a 512x640 portrait, so a red, blue or green figure
    // still reads on a door or splash of the same colour.
    light.outline_px = std::clamp((float)height / 160.0f, 2.0f, 4.0f);
    light.outline_rgb[0] = 240; light.outline_rgb[1] = 244; light.outline_rgb[2] = 250;
  } else {
    light.outline_px = 1.5f;
    light.outline_rgb[0] = 9; light.outline_rgb[1] = 12; light.outline_rgb[2] = 26;
  }

  // Balanced neutral-clean broadcast key (fixes Link's warm yellowing while keeping rich depth)
  light.key_dir = normalize({-0.38f, 0.44f, 0.81f});
  light.key_rgb[0] = 0.82f; light.key_rgb[1] = 0.80f; light.key_rgb[2] = 0.78f;
  light.fill_dir = normalize({0.74f, 0.14f, 0.56f});
  light.fill_rgb[0] = 0.18f; light.fill_rgb[1] = 0.21f; light.fill_rgb[2] = 0.34f;
  light.rim_dir = normalize({0.58f, 0.36f, -0.72f});
  light.rim_rgb[0] = opts.rim_rgb[0] / 255.0f;
  light.rim_rgb[1] = opts.rim_rgb[1] / 255.0f;
  light.rim_rgb[2] = opts.rim_rgb[2] / 255.0f;
  light.rim_strength = is_bust ? 0.42f : 0.34f;
  light.sky_amb[0] = 0.34f; light.sky_amb[1] = 0.36f; light.sky_amb[2] = 0.44f;
  light.gnd_amb[0] = 0.18f; light.gnd_amb[1] = 0.19f; light.gnd_amb[2] = 0.27f;
  light.spec_strength = is_bust ? 0.34f : 0.28f;
  light.exposure = 1.04f;

  const bool draw_bg = (opts.backdrop == BackdropMode::StudioIndigo);
  const uint8_t bg_top[3] = {18, 22, 48};
  const uint8_t bg_bot[3] = {9, 12, 28};
  const uint8_t* accent = (opts.ckind >= 0 && opts.ckind < 26) ? hint.bg_rgb : opts.backdrop_rgb;

  rasterize_scene(scene, cam, light, width, height, opts.ssaa,
                  draw_bg, bg_top, bg_bot, draw_bg, accent, rgba);
  return true;
}

bool render_fighter_bust_icon(const uint8_t* costume_dat, size_t costume_size,
                              const uint8_t* fighter_dat, size_t fighter_size,
                              const uint8_t* wait_anim_dat, size_t wait_anim_size,
                              int ckind, int costume,
                              int width, int height,
                              std::vector<uint8_t>* rgba) {
  FighterRenderOptions opts{};
  opts.preset = FighterPreset::BustIcon;
  opts.backdrop = BackdropMode::StudioIndigo;
  opts.ckind = ckind;
  opts.costume = costume;
  opts.ssaa = 2;
  return render_fighter(costume_dat, costume_size, fighter_dat, fighter_size,
                        wait_anim_dat, wait_anim_size, width, height, opts, rgba);
}

bool render_fighter_portrait(const uint8_t* costume_dat, size_t costume_size,
                             const uint8_t* fighter_dat, size_t fighter_size,
                             const uint8_t* wait_anim_dat, size_t wait_anim_size,
                             int ckind, int costume,
                             int width, int height,
                             std::vector<uint8_t>* rgba) {
  FighterRenderOptions opts{};
  opts.preset = FighterPreset::HeroPortrait;
  opts.backdrop = BackdropMode::Transparent;
  opts.ckind = ckind;
  opts.costume = costume;
  opts.ssaa = 2;
  return render_fighter(costume_dat, costume_size, fighter_dat, fighter_size,
                        wait_anim_dat, wait_anim_size, width, height, opts, rgba);
}

// ---- Multi-Frame Animated 3D Fighter Sprite-Sheet Renderer (Wave 2B) ----

namespace {

struct PreparedDObj {
  uint32_t joint_off = 0;
  uint32_t dobj_off = 0;
  MaterialParams mp{};
};

struct PreparedFighter {
  Scene model_scene;  // Owns parsed DatArchive + pre-decoded & 2x-upscaled textures (decoded ONCE!)
  std::vector<FighterJointNode> nodes;
  FighterDynamicsSpec dyn;
  std::vector<PreparedDObj> dobjs;
  AttachedAccessory accessory;
  DynSimState dyn_state;  // the chains' carried state across an idle loop's ticks
  int ckind = -1;
  bool valid = false;

  bool init(const uint8_t* costume_dat, size_t costume_size,
            const uint8_t* fighter_dat, size_t fighter_size,
            int in_ckind, int costume, bool hide_ic_hammer) {
    ckind = in_ckind;
    model_scene.enhance_lowres_textures = true;
    if (!model_scene.arc.parse(costume_dat, costume_size)) return false;

    uint32_t root_joint = 0;
    bool found = false;
    bool is_kirby = (ckind == 4);
    for (const auto& kv : model_scene.arc.roots) {
      const std::string& name = kv.first;
      if (name.size() >= 6 && name.compare(name.size() - 6, 6, "_joint") == 0 &&
          !(name.size() >= 14 && name.compare(name.size() - 14, 14, "_matanim_joint") == 0)) {
        root_joint = kv.second;
        found = true;
        if (name.rfind("PlyKirby", 0) == 0) is_kirby = true;
        break;
      }
    }
    if (!found || !model_scene.arc.ok(root_joint, 0x40)) return false;

    if (ckind == 3) setup_gw_scene(model_scene, costume);

    nodes.reserve(128);
    std::unordered_set<uint32_t> jseen;
    collect_fighter_joints(model_scene.arc, root_joint, -1, false, nodes, jseen, 0);
    if (nodes.empty()) return false;
    compute_fighter_world_matrices(nodes, mat_identity(), true);

    dyn = parse_fighter_dynamics(fighter_dat, fighter_size);
    for (const auto& ch : dyn.chains) {
      int cur_j = ch.bone_id;
      for (size_t k = 0; k < ch.nodes.size() && cur_j >= 0 && (size_t)cur_j < nodes.size(); ++k) {
        nodes[(size_t)cur_j].is_dynamic = true;
        cur_j = nodes[(size_t)cur_j].first_child_idx;
      }
    }

    struct RawDObj { uint32_t joint_off; uint32_t dobj_off; bool joint_hidden; };
    std::vector<RawDObj> raw_dobjs;
    raw_dobjs.reserve(160);
    for (const auto& jn : nodes) {
      const uint32_t jflags = model_scene.arc.u32(jn.offset + 4);
      const bool skip_j = jn.hidden || ((jflags & kJointParticleOrSpline) != 0);
      int guard = 0;
      for (uint32_t dobj = model_scene.arc.u32(jn.offset + 0x10);
           dobj && model_scene.arc.ok(dobj, 0x10) && guard < 512;
           dobj = model_scene.arc.u32(dobj + 4), ++guard) {
        raw_dobjs.push_back({jn.offset, dobj, skip_j});
      }
    }
    if (raw_dobjs.empty()) return false;

    const int vis_ckind = (ckind == 14 && hide_ic_hammer) ? -1 : ckind;
    const std::vector<bool> vis = compute_fighter_dobj_visibility(
        fighter_dat, fighter_size, vis_ckind, costume, raw_dobjs.size());
    const bool kirby_no_ftdata = is_kirby && (!fighter_dat || fighter_size < 0x40);
    uint32_t first_kirby_joint = 0;

    dobjs.reserve(raw_dobjs.size());
    for (size_t i = 0; i < raw_dobjs.size(); ++i) {
      const auto& de = raw_dobjs[i];
      if (de.joint_hidden || !vis[i]) continue;
      if (kirby_no_ftdata) {
        if (first_kirby_joint == 0) first_kirby_joint = de.joint_off;
        else if (de.joint_off != first_kirby_joint) continue;
      }
      PreparedDObj pd{};
      pd.joint_off = de.joint_off;
      pd.dobj_off = de.dobj_off;
      read_mobj_material(model_scene, model_scene.arc.u32(de.dobj_off + 8), true, pd.mp);
      dobjs.push_back(pd);
    }
    accessory.init(model_scene, ckind, costume, nodes.size());
    valid = !dobjs.empty();
    return valid;
  }

  void apply_pose_and_dynamics(const std::vector<JointPoseOverride>& poses,
                               const Mat34& root_parent, int dyn_steps) {
    set_pose(poses);
    compute_fighter_world_matrices(nodes, root_parent, false);
    if (!dyn.chains.empty()) {
      simulate_fighter_dynamics(nodes, dyn, root_parent, dyn_steps, &dyn_state);
    }
  }

  // The dynamic bones' rotations (the only state the chains leave on the skeleton), in node order.
  std::vector<Vec3> dyn_rotations() const {
    std::vector<Vec3> out;
    for (const auto& n : nodes) if (n.is_dynamic) out.push_back({n.rx, n.ry, n.rz});
    return out;
  }

  // Poses the skeleton at `poses` with the dynamic bones at `dyn_rot` (from dyn_rotations), no
  // simulation: an in-between of two ticks the loop already ran.
  void apply_pose_with_dyn(const std::vector<JointPoseOverride>& poses, const Mat34& root_parent,
                           const std::vector<Vec3>& dyn_rot) {
    set_pose(poses);
    size_t d = 0;
    for (auto& n : nodes) {
      if (!n.is_dynamic) continue;
      if (d < dyn_rot.size()) {
        n.rx = dyn_rot[d].x; n.ry = dyn_rot[d].y; n.rz = dyn_rot[d].z;
      }
      ++d;
    }
    compute_fighter_world_matrices(nodes, root_parent, false);
  }

  void set_pose(const std::vector<JointPoseOverride>& poses) {
    // Reset non-dynamic bones to rest SRT; dynamic bones carry settled rotations across frames!
    for (size_t i = 0; i < nodes.size(); ++i) {
      auto& n = nodes[i];
      if (!n.is_dynamic) {
        n.rx = n.rest_rx; n.ry = n.rest_ry; n.rz = n.rest_rz;
        n.sx = n.rest_sx; n.sy = n.rest_sy; n.sz = n.rest_sz;
        n.tx = n.rest_tx; n.ty = n.rest_ty; n.tz = n.rest_tz;
      }
      if (!n.is_dynamic && i < poses.size()) {
        const JointPoseOverride& p = poses[i];
        if (p.has_rx) n.rx = p.rx;
        if (p.has_ry) n.ry = p.ry;
        if (p.has_rz) n.rz = p.rz;
        if (p.has_sx) n.sx = p.sx;
        if (p.has_sy) n.sy = p.sy;
        if (p.has_sz) n.sz = p.sz;
        if (i > 0) {
          if (p.has_tx) n.tx = p.tx;
          if (p.has_ty) n.ty = p.ty;
          if (p.has_tz) n.tz = p.tz;
        }
      }
    }
    if (ckind == 3 && !nodes.empty()) {
      nodes[0].sz = nodes[0].rest_sz * 0.01f;
    }
  }

  // The posed skeleton's triangles (after apply_pose_and_dynamics or apply_pose_with_dyn).
  void emit(int tex_base, std::vector<Triangle>& out_tris) {
    model_scene.world.clear();
    for (const auto& n : nodes) model_scene.world[n.offset] = n.world;

    model_scene.triangles.clear();
    for (const auto& pd : dobjs) {
      int pguard = 0;
      for (uint32_t pobj = model_scene.arc.u32(pd.dobj_off + 0x0C);
           pobj && model_scene.arc.ok(pobj, 0x18) && pguard < 512;
           pobj = model_scene.arc.u32(pobj + 4), ++pguard) {
        read_pobj(model_scene, pobj, pd.joint_off, pd.mp);
      }
    }
    accessory.place(model_scene, nodes);
    for (auto& tri : model_scene.triangles) {
      if (tri.texture >= 0) tri.texture += tex_base;
      if (tri.texture2 >= 0) tri.texture2 += tex_base;
      out_tris.push_back(tri);
    }
  }
};

// Fits a perspective camera at a fixed yaw, pitch and field of view to the figure across every
// frame of its loop, the way the CSS doors, VS Splash and Results show a fighter (DIRECTION mockups):
// the top of the head sits m_top under the top edge at every pose (never cut); the figure's top
// `keep_frac` of its height fills the frame down to the bottom edge, so a tall fighter's legs run off
// the bottom behind the name plate (keep_frac 1 keeps the whole body, standing m_bottom above the
// edge); sideways, the outermost `x_trim` of the vertices on each side (a sword or tail tip, an
// outstretched hand) may leave the frame rather than shrink the body. Iterates a few times, since
// perspective makes the fit depend on distance.
void fit_camera_to_points(const std::vector<Vec3>& world_pts, float yaw_rad, float pitch_rad,
                          float fov_deg, int width, int height, float m_top, float m_side, float m_bottom,
                          Vec3* io_target, float* io_dist, float keep_frac, float x_trim);

void fit_camera_to_frames(const std::vector<const std::vector<Triangle>*>& frames, float yaw_rad, float pitch_rad,
                          float fov_deg, int width, int height, float m_top, float m_side, float m_bottom,
                          Vec3* io_target, float* io_dist, float keep_frac, float x_trim) {
  std::vector<Vec3> pts;
  for (const auto* tris : frames) {
    for (const Triangle& t : *tris) {
      for (const Vertex& v : t.v) pts.push_back(v.pos);
    }
  }
  fit_camera_to_points(pts, yaw_rad, pitch_rad, fov_deg, width, height, m_top, m_side, m_bottom, io_target, io_dist,
                       keep_frac, x_trim);
}

// The same fit on the vertices of every frame at once (the union is all the fit looks at).
void fit_camera_to_points(const std::vector<Vec3>& world_pts, float yaw_rad, float pitch_rad,
                          float fov_deg, int width, int height, float m_top, float m_side, float m_bottom,
                          Vec3* io_target, float* io_dist, float keep_frac, float x_trim) {
  const float half_tan = std::tan(fov_deg * 0.5f * kDegToRad);
  const float aspect = (float)width / (float)height;
  const Vec3 dir{std::sin(-yaw_rad) * std::cos(pitch_rad), std::sin(pitch_rad), std::cos(-yaw_rad) * std::cos(pitch_rad)};
  keep_frac = std::clamp(keep_frac, 0.3f, 1.0f);
  x_trim = std::clamp(x_trim, 0.0f, 0.2f);
  const bool whole = keep_frac >= 0.999f;
  Vec3 target = *io_target;
  float dist = std::max(*io_dist, 5.0f);
  std::vector<float> xs;
  std::vector<std::pair<float, float>> pts;
  for (int it = 0; it < 8; ++it) {
    Camera cam;
    cam.look_at(target + dir * dist, target, fov_deg, width, height);
    float y0 = 1e30f, y1 = -1e30f;
    pts.clear();
    for (const Vec3& wp : world_pts) {
      const Vec3 c = cam.to_view(wp);
      if (c.z < dist * 0.05f) continue;
      const float ny = c.y / (c.z * half_tan);
      pts.push_back({c.x / (c.z * half_tan * aspect), ny});
      y0 = std::min(y0, ny); y1 = std::max(y1, ny);
    }
    if (pts.empty() || y0 > y1) break;
    const float yb = whole ? y0 : (y1 - keep_frac * (y1 - y0));  // lowest point that must show
    // Only what stays in the picture counts sideways (a lunging stance's feet are below the crop)
    xs.clear();
    for (const auto& pt : pts) if (pt.second >= yb) xs.push_back(pt.first);
    if (xs.empty()) break;
    float x0, x1;
    if (x_trim > 0.0f) {
      const size_t lo = (size_t)((double)x_trim * (double)(xs.size() - 1));
      const size_t hi = xs.size() - 1 - lo;
      std::nth_element(xs.begin(), xs.begin() + (ptrdiff_t)lo, xs.end());
      x0 = xs[lo];
      std::nth_element(xs.begin(), xs.begin() + (ptrdiff_t)hi, xs.end());
      x1 = xs[hi];
    } else {
      x0 = *std::min_element(xs.begin(), xs.end());
      x1 = *std::max_element(xs.begin(), xs.end());
    }
    const float mb = whole ? m_bottom : 0.0f;
    const float avail_w = 2.0f - 4.0f * m_side;
    const float avail_h = 2.0f - 2.0f * (m_top + mb);
    const float sw = (x1 - x0) / avail_w;
    const float sh = (y1 - yb) / avail_h;
    const float s = std::max(sw, sh);
    const float cx_n = 0.5f * (x0 + x1);
    // Height is the usual limit: the head goes m_top under the top edge. When the width limits
    // instead, the figure keeps its head at the top all the same (the spare room goes below).
    const float top_target = 1.0f - 2.0f * m_top;
    const float shift_y = y1 - top_target * s;  // NDC offset that puts y1 at top_target after scaling by s
    target = target + cam.right * (cx_n * dist * half_tan * aspect) + cam.up * (shift_y * dist * half_tan);
    dist = std::max(dist * s, 5.0f);
    if (std::fabs(s - 1.0f) < 0.002f && std::fabs(cx_n) < 0.002f && std::fabs(shift_y) < 0.002f) break;
  }
  *io_target = target;
  *io_dist = dist;
}

// The idle loop behind the animated sheet, the still hero portrait and the live GPU fighter. It runs
// the way the game plays it: one animation frame and one ftDynamics step per 60 Hz tick, the chains
// carrying their state (lb_8001044C) from tick to tick, after a warm-up of two whole loops so the
// hair, capes and tails are already on their periodic path; whatever they still drift over one loop
// is spread evenly across it, so the last tick leads into the first exactly. The camera is locked on
// the union of the whole loop (every other tick), independent of how many frames are rendered, so
// the still (frame 0) and every sheet frame show the same figure.
struct FighterLoopRig {
  struct PoseGap {
    std::vector<JointPoseOverride> d;  // pose(0) - pose(end), on the channels both have
  };

  FighterRenderOptions opts{};
  FighterStyleHint hint{};
  std::string pref_anim;
  bool is_bust = false;
  const char* root_sub = nullptr;
  const uint8_t* anim_dat = nullptr;
  size_t anim_size = 0;
  bool have_anim = false;
  int fw = 0, fh = 0;

  PreparedFighter main_f;
  PreparedFighter nana_f;
  bool has_nana = false;
  Scene render_scene;  // the shared texture table (and the CPU path's triangles)
  int main_tex_base = 0;
  int nana_tex_base = 0;

  bool used_result_pose = false;
  int loop_ticks = 60;
  PoseGap main_gap, nana_gap;
  std::vector<std::vector<JointPoseOverride>> tick_poses, nana_tick_poses;
  Mat34 nana_xform{};
  // The chains' rotations after each tick 0..loop_ticks (the last equals tick 0: the loop is closed)
  std::vector<std::vector<Vec3>> dyn_main, dyn_nana;
  float dyn_seam = 0.0f;

  Camera cam;
  LightingRig light{};
  bool draw_bg = false;
  uint8_t bg_top[3] = {18, 22, 48};
  uint8_t bg_bot[3] = {9, 12, 28};
  const uint8_t* accent = nullptr;

  std::vector<JointPoseOverride> pose_buf, nana_pose_buf;

  static float wrap_pi(float a) { return std::remainder(a, 6.28318530718f); }

  PoseGap pose_gap(const char* sub) const {
    PoseGap g;
    if (!have_anim) return g;
    std::vector<JointPoseOverride> a, b;
    load_fighter_anim_poses(anim_dat, anim_size, pref_anim.c_str(), sub, 0.0f, a, nullptr, nullptr);
    load_fighter_anim_poses(anim_dat, anim_size, pref_anim.c_str(), sub, (float)loop_ticks, b, nullptr, nullptr);
    g.d.resize(std::min(a.size(), b.size()));
    for (size_t j = 0; j < g.d.size(); ++j) {
      JointPoseOverride& o = g.d[j];
      o.has_rx = a[j].has_rx && b[j].has_rx; o.rx = o.has_rx ? wrap_pi(a[j].rx - b[j].rx) : 0.0f;
      o.has_ry = a[j].has_ry && b[j].has_ry; o.ry = o.has_ry ? wrap_pi(a[j].ry - b[j].ry) : 0.0f;
      o.has_rz = a[j].has_rz && b[j].has_rz; o.rz = o.has_rz ? wrap_pi(a[j].rz - b[j].rz) : 0.0f;
      o.has_tx = a[j].has_tx && b[j].has_tx; o.tx = o.has_tx ? a[j].tx - b[j].tx : 0.0f;
      o.has_ty = a[j].has_ty && b[j].has_ty; o.ty = o.has_ty ? a[j].ty - b[j].ty : 0.0f;
      o.has_tz = a[j].has_tz && b[j].has_tz; o.tz = o.has_tz ? a[j].tz - b[j].tz : 0.0f;
      o.has_sx = a[j].has_sx && b[j].has_sx; o.sx = o.has_sx ? a[j].sx - b[j].sx : 0.0f;
      o.has_sy = a[j].has_sy && b[j].has_sy; o.sy = o.has_sy ? a[j].sy - b[j].sy : 0.0f;
      o.has_sz = a[j].has_sz && b[j].has_sz; o.sz = o.has_sz ? a[j].sz - b[j].sz : 0.0f;
    }
    return g;
  }

  // The animation at time t (ticks), with the loop's end-to-start gap spread over it. Not every idle
  // ends where it starts (the Ice Climbers' does not: the whole pair jumps back when it wraps).
  void anim_at(float t, const char* sub, std::vector<JointPoseOverride>& out) const {
    out.clear();
    if (!have_anim) return;
    float ft = std::fmod(t, (float)loop_ticks);
    if (ft < 0.0f) ft += (float)loop_ticks;
    load_fighter_anim_poses(anim_dat, anim_size, pref_anim.c_str(), sub, ft, out, nullptr, nullptr);
    const PoseGap& g = (sub && std::strcmp(sub, "Nana") == 0) ? nana_gap : main_gap;
    const float w = ft / (float)loop_ticks;
    for (size_t j = 0; j < std::min(out.size(), g.d.size()); ++j) {
      JointPoseOverride& o = out[j];
      const JointPoseOverride& d = g.d[j];
      if (o.has_rx && d.has_rx) o.rx += d.rx * w;
      if (o.has_ry && d.has_ry) o.ry += d.ry * w;
      if (o.has_rz && d.has_rz) o.rz += d.rz * w;
      if (o.has_tx && d.has_tx) o.tx += d.tx * w;
      if (o.has_ty && d.has_ty) o.ty += d.ty * w;
      if (o.has_tz && d.has_tz) o.tz += d.tz * w;
      if (o.has_sx && d.has_sx) o.sx += d.sx * w;
      if (o.has_sy && d.has_sy) o.sy += d.sy * w;
      if (o.has_sz && d.has_sz) o.sz += d.sz * w;
    }
  }

  static std::vector<Vec3> lerp_rot(const std::vector<Vec3>& a, const std::vector<Vec3>& b, float f) {
    std::vector<Vec3> out(a.size());
    for (size_t j = 0; j < a.size(); ++j) {
      const Vec3 bj = (j < b.size()) ? b[j] : a[j];
      out[j] = {a[j].x + wrap_pi(bj.x - a[j].x) * f, a[j].y + wrap_pi(bj.y - a[j].y) * f,
                a[j].z + wrap_pi(bj.z - a[j].z) * f};
    }
    return out;
  }

  bool init(const uint8_t* costume_dat, size_t costume_size, const uint8_t* fighter_dat, size_t fighter_size,
            const uint8_t* in_anim_dat, size_t in_anim_size, const FighterRenderOptions& in_opts, int fw_in,
            int fh_in) {
    if (!costume_dat) return false;
    opts = in_opts;
    fw = std::clamp(fw_in, 32, 1024);
    fh = std::clamp(fh_in, 32, 1024);
    anim_dat = in_anim_dat;
    anim_size = in_anim_size;

    hint = fighter_hint_for(opts.ckind, opts.preset);
    pref_anim = (opts.preferred_anim && *opts.preferred_anim) ? opts.preferred_anim
                                                              : (hint.result_anim ? hint.result_anim : "");
    opts.preferred_anim = nullptr;
    is_bust = (opts.preset == FighterPreset::BustIcon);
    root_sub = (opts.ckind == 14) ? "Popo" : nullptr;

    if (!main_f.init(costume_dat, costume_size, fighter_dat, fighter_size, opts.ckind, opts.costume, is_bust)) {
      return false;
    }
    has_nana = (opts.ckind == 14 && opts.partner_costume_dat && opts.partner_costume_size >= 0x40 &&
                nana_f.init(opts.partner_costume_dat, opts.partner_costume_size, opts.partner_fighter_dat,
                            opts.partner_fighter_size, 14, opts.costume, is_bust));

    // Build shared texture table once across all frames (zero texture re-decoding!)
    main_tex_base = 0;
    render_scene.textures = main_f.model_scene.textures;
    nana_tex_base = (int)render_scene.textures.size();
    if (has_nana) {
      for (const auto& t : nana_f.model_scene.textures) render_scene.textures.push_back(t);
    }

    // The loop's length in ticks (the figatree's end frame; the game wraps the frame there)
    have_anim = anim_dat && anim_size >= 0x40;
    float end_frame = 60.0f;
    std::vector<JointPoseOverride> probe;
    if (have_anim) {
      load_fighter_anim_poses(anim_dat, anim_size, pref_anim.c_str(), root_sub, 0.0f, probe, &used_result_pose,
                              &end_frame);
    }
    loop_ticks = std::clamp((int)std::lround(end_frame), 2, 1200);
    main_gap = pose_gap(root_sub);
    nana_gap = has_nana ? pose_gap("Nana") : PoseGap{};
    // One pose per tick, decoded once
    tick_poses.assign((size_t)loop_ticks, {});
    nana_tick_poses.clear();
    if (has_nana) nana_tick_poses.resize((size_t)loop_ticks);
    for (int t = 0; t < loop_ticks; ++t) {
      anim_at((float)t, root_sub, tick_poses[(size_t)t]);
      if (has_nana) anim_at((float)t, "Nana", nana_tick_poses[(size_t)t]);
    }
    nana_xform = used_result_pose ? mat_srt(0.0f, 0.12f, 0.0f, 0.96f, 0.96f, 0.96f, -4.6f, 0.0f, -1.6f)
                                  : mat_srt(0.0f, 0.0f, 0.0f, 0.96f, 0.96f, 0.96f, -2.6f, 0.0f, -4.4f);

    // Warm-up: settle on the first pose, then two whole loops at one step per tick
    main_f.apply_pose_and_dynamics(tick_poses[0], mat_identity(), 120);
    if (has_nana) nana_f.apply_pose_and_dynamics(nana_tick_poses[0], nana_xform, 120);
    for (int t = 0; t < 2 * loop_ticks; ++t) {
      main_f.apply_pose_and_dynamics(tick_poses[(size_t)(t % loop_ticks)], mat_identity(), 1);
      if (has_nana) nana_f.apply_pose_and_dynamics(nana_tick_poses[(size_t)(t % loop_ticks)], nana_xform, 1);
    }

    // The recorded loop: the chains' rotations after each tick 0..loop_ticks (the last is tick 0
    // again), and the vertices of every other tick (at most 64 ticks) for the camera fit
    const int fit_stride = std::max(2, (loop_ticks + 63) / 64);
    dyn_main.assign((size_t)loop_ticks + 1, {});
    dyn_nana.assign((size_t)loop_ticks + 1, {});
    std::vector<Vec3> fit_pts;
    std::vector<float> xs, ys, zs;
    float y_min = 1e30f, y_max = -1e30f;
    auto pct = [](std::vector<float>& v, double p) -> float {
      const size_t i = (size_t)std::clamp<double>(p * (double)(v.size() - 1), 0.0, (double)(v.size() - 1));
      std::nth_element(v.begin(), v.begin() + (ptrdiff_t)i, v.end());
      return v[i];
    };
    std::vector<Triangle> tris;
    for (int t = 0; t <= loop_ticks; ++t) {
      const size_t ti = (size_t)(t % loop_ticks);
      main_f.apply_pose_and_dynamics(tick_poses[ti], mat_identity(), 1);
      dyn_main[(size_t)t] = main_f.dyn_rotations();
      if (has_nana) {
        nana_f.apply_pose_and_dynamics(nana_tick_poses[ti], nana_xform, 1);
        dyn_nana[(size_t)t] = nana_f.dyn_rotations();
      }
      if (t == loop_ticks || (t % fit_stride) != 0) continue;
      tris.clear();
      main_f.emit(main_tex_base, tris);
      if (has_nana) nana_f.emit(nana_tex_base, tris);
      if (tris.size() < 8) return false;
      ys.clear();
      for (const Triangle& tr : tris) {
        for (const Vertex& v : tr.v) {
          fit_pts.push_back(v.pos);
          ys.push_back(v.pos.y);
          if (t == 0) {
            xs.push_back(v.pos.x);
            zs.push_back(v.pos.z);
          }
        }
      }
      y_min = std::min(y_min, pct(ys, 0.005));
      y_max = std::max(y_max, pct(ys, 0.998));  // Ear/crest tips sit above the still's 99.6th percentile
    }
    if (xs.empty() || zs.empty() || fit_pts.empty()) return false;

    // Close the loop: spread what the chains still drift over one loop evenly across it, so the
    // rotations after the last tick equal tick 0's
    dyn_seam = 0.0f;
    auto close_loop = [&](std::vector<std::vector<Vec3>>& d) {
      const std::vector<Vec3> first = d[0];
      const std::vector<Vec3> last = d[(size_t)loop_ticks];
      if (first.size() != last.size()) return;
      for (size_t j = 0; j < first.size(); ++j) {
        const Vec3 drift{wrap_pi(first[j].x - last[j].x), wrap_pi(first[j].y - last[j].y),
                         wrap_pi(first[j].z - last[j].z)};
        dyn_seam = std::max({dyn_seam, std::fabs(drift.x), std::fabs(drift.y), std::fabs(drift.z)});
        for (int t = 1; t <= loop_ticks; ++t) {
          const float w = (float)t / (float)loop_ticks;
          Vec3& r = d[(size_t)t][j];
          r.x += drift.x * w;
          r.y += drift.y * w;
          r.z += drift.z * w;
        }
      }
    };
    close_loop(dyn_main);
    if (has_nana) close_loop(dyn_nana);

    const float x_lo = pct(xs, 0.15);
    const float x_hi = pct(xs, 0.85);
    const float z_mid = pct(zs, 0.50);
    const float total_h = std::max(y_max - y_min, 1.0f);
    const float cx = 0.5f * (x_lo + x_hi);

    const float default_yaw = used_result_pose ? hint.result_yaw_deg : hint.wait_yaw_deg;
    const float yaw_rad = (opts.use_custom_yaw ? opts.yaw_deg : default_yaw) * kDegToRad;
    const float fov_deg = 22.0f;
    const float half_tan = std::tan(fov_deg * 0.5f * kDegToRad);

    float target_x = cx;
    float target_y = y_min + total_h * 0.52f;
    float target_z = z_mid;
    float shown_h = total_h * hint.hero_span_frac * 1.16f;  // Extra 4% breathing room for idle sway
    float pitch_rad = (opts.use_custom_pitch ? opts.pitch_deg : std::min(3.5f, hint.pitch_deg + 3.0f)) * kDegToRad;
    if (is_bust) {
      shown_h = total_h * hint.bust_span_frac * 1.08f;
      const float head_top = y_max + total_h * 0.065f;
      target_y = (hint.bust_span_frac >= 0.72f) ? std::max(y_min + total_h * 0.52f, head_top - shown_h * 0.48f)
                                                : (head_top - shown_h * 0.49f);
      pitch_rad = (opts.use_custom_pitch ? opts.pitch_deg : hint.pitch_deg) * kDegToRad;
    } else if (hint.hero_span_frac >= 0.92f) {
      target_y = y_min + total_h * 0.51f;
    } else {
      target_y = (y_max + total_h * 0.08f) - shown_h * 0.50f;
    }

    float dist = (shown_h * 0.5f) / half_tan;
    Vec3 target{target_x, target_y, target_z};
    if (!is_bust) {
      // Whole figure, every frame of the loop: fitted on the vertices' true projected extent (no
      // percentile trimming, so a sword tip, tail, hammer or outstretched arm is never cut), with a
      // little headroom and side room and the feet standing close to the bottom edge.
      const PortraitFrame pf = portrait_frame(opts.ckind);
      fit_camera_to_points(fit_pts, yaw_rad, pitch_rad, fov_deg, fw, fh, 0.045f, 0.02f, 0.012f, &target, &dist,
                           pf.keep, pf.x_trim);
    }
    dist = std::max(dist, 5.0f);

    const Vec3 eye{
      target.x + dist * std::sin(-yaw_rad) * std::cos(pitch_rad),
      target.y + dist * std::sin(pitch_rad),
      target.z + dist * std::cos(-yaw_rad) * std::cos(pitch_rad),
    };
    cam.look_at(eye, target, fov_deg, fw, fh, std::max(0.20f, dist * 0.04f), dist * 8.0f);

    const bool is_gw = (opts.ckind == 3);
    light = LightingRig{};
    light.cel_lite_broadcast = true;
    light.ao_strength = is_gw ? 0.0f : (is_bust ? 0.20f : 0.16f);
    light.sharpen_amount = 0.0f;
    light.studio_slash_bg = is_bust && (opts.backdrop == BackdropMode::StudioIndigo);
    light.silhouette_outline = is_bust || is_gw;
    if (is_gw) {
      // A paper-white sticker edge, about 4px on a 512x640 portrait, so a red, blue or green figure
      // still reads on a door or splash of the same colour.
      light.outline_px = std::clamp((float)fh / 160.0f, 2.0f, 4.0f);
      light.outline_rgb[0] = 240; light.outline_rgb[1] = 244; light.outline_rgb[2] = 250;
    } else {
      light.outline_px = 1.5f;
      light.outline_rgb[0] = 9; light.outline_rgb[1] = 12; light.outline_rgb[2] = 26;
    }
    light.key_dir = normalize({-0.38f, 0.44f, 0.81f});
    light.key_rgb[0] = 0.82f; light.key_rgb[1] = 0.80f; light.key_rgb[2] = 0.78f;
    light.fill_dir = normalize({0.74f, 0.14f, 0.56f});
    light.fill_rgb[0] = 0.18f; light.fill_rgb[1] = 0.21f; light.fill_rgb[2] = 0.34f;
    light.rim_dir = normalize({0.58f, 0.36f, -0.72f});
    light.rim_rgb[0] = opts.rim_rgb[0] / 255.0f;
    light.rim_rgb[1] = opts.rim_rgb[1] / 255.0f;
    light.rim_rgb[2] = opts.rim_rgb[2] / 255.0f;
    light.rim_strength = is_bust ? 0.42f : 0.34f;
    light.sky_amb[0] = 0.34f; light.sky_amb[1] = 0.36f; light.sky_amb[2] = 0.44f;
    light.gnd_amb[0] = 0.18f; light.gnd_amb[1] = 0.19f; light.gnd_amb[2] = 0.27f;
    light.spec_strength = is_bust ? 0.34f : 0.28f;
    light.exposure = 1.04f;

    draw_bg = (opts.backdrop == BackdropMode::StudioIndigo);
    accent = (opts.ckind >= 0 && opts.ckind < 26) ? hint.bg_rgb : opts.backdrop_rgb;
    return true;
  }

  // Poses (and emits) the loop at time `tau` in ticks, 0 <= tau < loop_ticks. A time between two
  // ticks takes the animation at that time and the chains' rotations in between.
  void pose_at(double tau, std::vector<Triangle>& out) {
    const int i = std::clamp((int)std::floor(tau + 1e-6), 0, loop_ticks - 1);
    const float f = std::clamp((float)(tau - (double)i), 0.0f, 1.0f);
    const bool on_tick = f < 1e-4f;
    if (on_tick) pose_buf = tick_poses[(size_t)i];
    else anim_at((float)tau, root_sub, pose_buf);
    main_f.apply_pose_with_dyn(pose_buf, mat_identity(),
                               on_tick ? dyn_main[(size_t)i] : lerp_rot(dyn_main[(size_t)i], dyn_main[(size_t)i + 1], f));
    out.clear();
    main_f.emit(main_tex_base, out);
    if (has_nana) {
      if (on_tick) nana_pose_buf = nana_tick_poses[(size_t)i];
      else anim_at((float)tau, "Nana", nana_pose_buf);
      nana_f.apply_pose_with_dyn(nana_pose_buf, nana_xform,
                                 on_tick ? dyn_nana[(size_t)i] : lerp_rot(dyn_nana[(size_t)i], dyn_nana[(size_t)i + 1], f));
      nana_f.emit(nana_tex_base, out);
    }
  }
};

}  // namespace

bool render_fighter_loop(const uint8_t* costume_dat, size_t costume_size,
                         const uint8_t* fighter_dat, size_t fighter_size,
                         const uint8_t* anim_dat, size_t anim_size,
                         const FighterRenderOptions& opts, int fw_in, int fh_in, LoopFramePlan plan,
                         const LoopFrameSink& sink, FighterAnimLoopInfo* info) {
  if (!costume_dat || !sink) return false;
  auto rig = std::make_unique<FighterLoopRig>();
  if (!rig->init(costume_dat, costume_size, fighter_dat, fighter_size, anim_dat, anim_size, opts, fw_in, fh_in)) {
    return false;
  }
  const int loop_ticks = rig->loop_ticks;
  // Frames to render, evenly spaced over one loop
  int n_frames = 1;
  if (plan.exact > 0) {
    n_frames = std::min(plan.exact, 1200);
  } else if (plan.cap <= 0) {
    n_frames = loop_ticks;
  } else {
    n_frames = fighter_anim_frame_count(loop_ticks, plan.cap);
  }
  std::vector<uint8_t> cell_rgba;
  for (int k = 0; k < n_frames; ++k) {
    const double tau = (double)k * (double)loop_ticks / (double)n_frames;
    rig->pose_at(tau, rig->render_scene.triangles);
    rasterize_scene(rig->render_scene, rig->cam, rig->light, rig->fw, rig->fh, std::clamp(opts.ssaa, 1, 2),
                    rig->draw_bg, rig->bg_top, rig->bg_bot, rig->draw_bg, rig->accent, &cell_rgba);
    if (!sink(k, n_frames, cell_rgba)) return false;
  }

  if (info) {
    info->loop_frames = (float)loop_ticks;
    info->frames = n_frames;
    info->fps = (float)n_frames * 60.0f / (float)loop_ticks;
    info->dyn_seam_rad = rig->dyn_seam;
  }
  return true;
}

// ---- Live GPU fighter ----

struct LiveFighterAsset::Impl {
  // The DATs the rig's archives point into (kept for the asset's life)
  std::vector<uint8_t> costume, fighter, anim, nana_costume, nana_fighter;
  std::unique_ptr<FighterLoopRig> rig;
  mutable std::mutex mutex;   // the rig's skeleton is scratch state for posing

  struct ResolvedJoint {
    const Mat34* world = nullptr;
    float weight = 1.0f;
    bool has_inv = false;
    Mat34 inv{};
  };
  struct ResolvedDef {
    int kind = 0;
    std::vector<ResolvedJoint> joints;
  };
  std::vector<ResolvedDef> defs;   // main fighter's, then Nana's
  size_t main_defs = 0;

  std::vector<LiveFighterVertex> vertices;
  uint32_t opaque_vertices = 0;
  std::vector<uint32_t> tri_order;   // vertices() triangle -> the rig's emitted triangle
  std::vector<LiveFighterMaterial> materials;
  std::vector<LiveFighterTexture> textures;
  std::vector<uint32_t> texels;
  LiveFighterShading shading{};

  mutable std::vector<JointPoseOverride> pose_a, pose_b;

  static void lerp_pose(const std::vector<JointPoseOverride>& a, const std::vector<JointPoseOverride>& b, float f,
                        std::vector<JointPoseOverride>& out) {
    out = a;
    if (f <= 0.0f) return;
    auto wrap = [](float x) { return std::remainder(x, 6.28318530718f); };
    for (size_t j = 0; j < std::min(a.size(), b.size()); ++j) {
      JointPoseOverride& o = out[j];
      const JointPoseOverride& q = b[j];
      if (o.has_rx && q.has_rx) o.rx += wrap(q.rx - o.rx) * f;
      if (o.has_ry && q.has_ry) o.ry += wrap(q.ry - o.ry) * f;
      if (o.has_rz && q.has_rz) o.rz += wrap(q.rz - o.rz) * f;
      if (o.has_tx && q.has_tx) o.tx += (q.tx - o.tx) * f;
      if (o.has_ty && q.has_ty) o.ty += (q.ty - o.ty) * f;
      if (o.has_tz && q.has_tz) o.tz += (q.tz - o.tz) * f;
      if (o.has_sx && q.has_sx) o.sx += (q.sx - o.sx) * f;
      if (o.has_sy && q.has_sy) o.sy += (q.sy - o.sy) * f;
      if (o.has_sz && q.has_sz) o.sz += (q.sz - o.sz) * f;
    }
  }

  // Poses one fighter of the rig at tau (ticks, already wrapped into [0, loop)).
  void pose_fighter(PreparedFighter& pf, const std::vector<std::vector<JointPoseOverride>>& ticks,
                    const std::vector<std::vector<Vec3>>& dyn, const Mat34& root, double tau) const {
    const int n = rig->loop_ticks;
    const int i = std::clamp((int)std::floor(tau + 1e-6), 0, n - 1);
    const float f = std::clamp((float)(tau - (double)i), 0.0f, 1.0f);
    const bool on_tick = f < 1e-4f;
    if (on_tick) {
      pf.apply_pose_with_dyn(ticks[(size_t)i], root, dyn[(size_t)i]);
    } else {
      lerp_pose(ticks[(size_t)i], ticks[(size_t)((i + 1) % n)], f, pose_a);
      pf.apply_pose_with_dyn(pose_a, root, FighterLoopRig::lerp_rot(dyn[(size_t)i], dyn[(size_t)i + 1], f));
    }
    pf.accessory.pose(pf.nodes);
  }

  static void write_entry(const Mat34& m, float* o) {
    for (int r = 0; r < 3; ++r)
      for (int c = 0; c < 4; ++c) o[r * 4 + c] = m.m[r][c];
    const std::array<float, 9> nm = mat_normal33(m);
    for (int r = 0; r < 3; ++r) {
      o[12 + r * 4 + 0] = nm[(size_t)r * 3 + 0];
      o[12 + r * 4 + 1] = nm[(size_t)r * 3 + 1];
      o[12 + r * 4 + 2] = nm[(size_t)r * 3 + 2];
      o[12 + r * 4 + 3] = 0.0f;
    }
  }

  void write_defs(size_t from, size_t to, float* out) const {
    for (size_t d = from; d < to; ++d) {
      const ResolvedDef& def = defs[d];
      Mat34 m = mat_identity();
      if (def.kind == 1 && !def.joints.empty() && def.joints[0].world) {
        m = *def.joints[0].world;
      } else if (def.kind == 2) {
        Mat34 sum = mat_zero();
        float wsum = 0.0f;
        for (const ResolvedJoint& j : def.joints) {
          if (!j.world) continue;
          const Mat34 contrib = j.has_inv ? mat_mul(*j.world, j.inv) : *j.world;
          for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c) sum.m[r][c] += j.weight * contrib.m[r][c];
          wsum += j.weight;
        }
        if (wsum > 1e-4f) m = sum;
      }
      write_entry(m, out + d * 24u);
    }
  }

  static void resolve(const PreparedFighter& pf, const SkinCapture& cap, std::vector<ResolvedDef>& out) {
    std::unordered_map<uint32_t, const Mat34*> world;
    for (const auto& n : pf.nodes) world[n.offset] = &n.world;
    for (const auto& n : pf.accessory.nodes) world[n.offset] = &n.world;
    for (const SkinDef& d : cap.defs) {
      ResolvedDef r;
      r.kind = d.kind;
      for (const SkinDefJoint& j : d.joints) {
        ResolvedJoint rj;
        const auto it = world.find(j.joint);
        rj.world = it != world.end() ? it->second : nullptr;
        rj.weight = j.weight;
        rj.has_inv = j.has_inv;
        rj.inv = j.inv;
        r.joints.push_back(rj);
      }
      out.push_back(std::move(r));
    }
  }
};

LiveFighterAsset::LiveFighterAsset() : impl_(new Impl) {}
LiveFighterAsset::~LiveFighterAsset() = default;

std::shared_ptr<LiveFighterAsset> LiveFighterAsset::build(const uint8_t* costume_dat, size_t costume_size,
                                                          const uint8_t* fighter_dat, size_t fighter_size,
                                                          const uint8_t* anim_dat, size_t anim_size,
                                                          const FighterRenderOptions& opts_in, int frame_w,
                                                          int frame_h) {
  if (!costume_dat || costume_size < 0x40) return nullptr;
  std::shared_ptr<LiveFighterAsset> asset(new LiveFighterAsset());
  Impl& im = *asset->impl_;
  im.costume.assign(costume_dat, costume_dat + costume_size);
  if (fighter_dat && fighter_size) im.fighter.assign(fighter_dat, fighter_dat + fighter_size);
  if (anim_dat && anim_size) im.anim.assign(anim_dat, anim_dat + anim_size);
  FighterRenderOptions opts = opts_in;
  if (opts.partner_costume_dat && opts.partner_costume_size) {
    im.nana_costume.assign(opts.partner_costume_dat, opts.partner_costume_dat + opts.partner_costume_size);
    opts.partner_costume_dat = im.nana_costume.data();
  }
  if (opts.partner_fighter_dat && opts.partner_fighter_size) {
    im.nana_fighter.assign(opts.partner_fighter_dat, opts.partner_fighter_dat + opts.partner_fighter_size);
    opts.partner_fighter_dat = im.nana_fighter.data();
  }
  im.rig = std::make_unique<FighterLoopRig>();
  FighterLoopRig& rig = *im.rig;
  if (!rig.init(im.costume.data(), im.costume.size(), im.fighter.empty() ? nullptr : im.fighter.data(),
                im.fighter.size(), im.anim.empty() ? nullptr : im.anim.data(), im.anim.size(), opts, frame_w,
                frame_h)) {
    return nullptr;
  }

  // Frame 0 posed with the capture on: every triangle the sheet draws, before skinning
  SkinCapture cap_main, cap_nana;
  std::vector<Triangle> tris;
  rig.main_f.model_scene.skin_capture = &cap_main;
  if (rig.has_nana) rig.nana_f.model_scene.skin_capture = &cap_nana;
  rig.pose_at(0.0, tris);
  rig.main_f.model_scene.skin_capture = nullptr;
  rig.nana_f.model_scene.skin_capture = nullptr;
  const size_t main_tris = cap_main.flat.size();
  if (cap_main.verts.size() != main_tris * 3u || cap_nana.verts.size() != cap_nana.flat.size() * 3u ||
      tris.size() != main_tris + cap_nana.flat.size() || tris.size() < 8) {
    return nullptr;
  }
  Impl::resolve(rig.main_f, cap_main, im.defs);
  im.main_defs = im.defs.size();
  if (rig.has_nana) Impl::resolve(rig.nana_f, cap_nana, im.defs);

  // Materials: one per distinct set of what the rasterizer reads off a triangle
  struct MatKey {
    LiveFighterMaterial m;
    bool operator<(const MatKey& o) const { return std::memcmp(&m, &o.m, sizeof m) < 0; }
  };
  std::map<MatKey, uint32_t> mat_index;
  auto material_of = [&](const Triangle& t) -> uint32_t {
    MatKey k{};
    std::memset(&k.m, 0, sizeof k.m);
    k.m.mat_rgba[0] = t.mat_r; k.m.mat_rgba[1] = t.mat_g; k.m.mat_rgba[2] = t.mat_b; k.m.mat_rgba[3] = t.mat_a;
    k.m.spec_rgb[0] = t.spec_r; k.m.spec_rgb[1] = t.spec_g; k.m.spec_rgb[2] = t.spec_b;
    k.m.shininess = t.shininess;
    const int nt = (int)rig.render_scene.textures.size();
    k.m.tex0 = (t.texture >= 0 && t.texture < nt) ? t.texture : -1;
    k.m.tex1 = (t.texture2 >= 0 && t.texture2 < nt && t.tex1_blend > 0.01f) ? t.texture2 : -1;
    k.m.tex0_flags = t.tex0_flags;
    k.m.tex1_flags = t.tex1_flags;
    k.m.tex1_blend = t.tex1_blend;
    k.m.tex1_uv_slot = t.tex1_uv_slot;
    k.m.flags = (t.unlit ? kLiveMatUnlit : 0u) | (t.emissive_boost ? kLiveMatEmissive : 0u) |
                (t.translucent ? kLiveMatTranslucent : 0u) | t.cull;
    const auto it = mat_index.find(k);
    if (it != mat_index.end()) return it->second;
    const uint32_t i = (uint32_t)im.materials.size();
    im.materials.push_back(k.m);
    mat_index.emplace(k, i);
    return i;
  };

  // Opaque first, then the translucent ones back to front at frame 0 (the rasterizer sorts each frame;
  // the idle barely moves them)
  std::vector<uint32_t> opaque;
  std::vector<std::pair<float, uint32_t>> trans;
  for (size_t i = 0; i < tris.size(); ++i) {
    const Triangle& t = tris[i];
    if (t.translucent) {
      const Vec3 c = (t.v[0].pos + t.v[1].pos + t.v[2].pos) * (1.0f / 3.0f);
      trans.push_back({rig.cam.to_view(c).z, (uint32_t)i});
    } else {
      opaque.push_back((uint32_t)i);
    }
  }
  std::stable_sort(trans.begin(), trans.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
  im.tri_order = opaque;
  for (const auto& p : trans) im.tri_order.push_back(p.second);
  im.opaque_vertices = (uint32_t)opaque.size() * 3u;
  im.vertices.reserve(im.tri_order.size() * 3u);
  const uint32_t nana_def_base = (uint32_t)im.main_defs;
  for (uint32_t ti : im.tri_order) {
    const Triangle& t = tris[ti];
    const bool is_nana = ti >= main_tris;
    const SkinCapture& cap = is_nana ? cap_nana : cap_main;
    const size_t local = is_nana ? ti - main_tris : ti;
    const uint32_t mat = material_of(t) | (cap.flat[local] ? 0x80000000u : 0u);
    for (int k = 0; k < 3; ++k) {
      const SkinVert& sv = cap.verts[local * 3u + (size_t)k];
      const Vertex& v = t.v[k];
      LiveFighterVertex o{};
      o.pos[0] = sv.pos.x; o.pos[1] = sv.pos.y; o.pos[2] = sv.pos.z;
      o.nrm[0] = sv.nrm.x; o.nrm[1] = sv.nrm.y; o.nrm[2] = sv.nrm.z;
      o.uv0[0] = v.u; o.uv0[1] = v.v;
      o.uv1[0] = v.u1; o.uv1[1] = v.v1;
      o.rgba[0] = v.cr; o.rgba[1] = v.cg; o.rgba[2] = v.cb; o.rgba[3] = v.ca;
      o.skin = (uint32_t)sv.def + (is_nana ? nana_def_base : 0u);
      o.material = mat;
      im.vertices.push_back(o);
    }
  }

  // Textures, every texel once
  for (const Texture& t : rig.render_scene.textures) {
    LiveFighterTexture o{};
    const bool ok = t.w > 0 && t.h > 0 && t.rgba.size() >= (size_t)t.w * (size_t)t.h * 4u;
    o.w = ok ? t.w : 1;
    o.h = ok ? t.h : 1;
    o.texel_offset = (uint32_t)im.texels.size();
    o.wrap = (t.wrap_u & 0xFFu) | ((t.wrap_v & 0xFFu) << 8);
    o.repeat_u = t.repeat_u; o.repeat_v = t.repeat_v; o.offset_u = t.offset_u; o.offset_v = t.offset_v;
    if (ok) {
      const size_t n = (size_t)t.w * (size_t)t.h;
      im.texels.resize(im.texels.size() + n);
      std::memcpy(&im.texels[o.texel_offset], t.rgba.data(), n * 4u);
    } else {
      im.texels.push_back(0xFFFFFFFFu);
    }
    im.textures.push_back(o);
  }
  if (im.texels.empty()) im.texels.push_back(0xFFFFFFFFu);

  // Camera and lighting
  LiveFighterShading& sh = im.shading;
  auto put3 = [](float* d, const Vec3& v) { d[0] = v.x; d[1] = v.y; d[2] = v.z; };
  put3(sh.eye, rig.cam.eye);
  put3(sh.right, rig.cam.right);
  put3(sh.up, rig.cam.up);
  put3(sh.forward, rig.cam.forward);
  sh.fov_y_deg = rig.cam.fov_y_rad / kDegToRad;
  sh.near_z = rig.cam.near_z;
  sh.far_z = rig.cam.far_z;
  sh.aspect = (float)rig.fw / (float)rig.fh;
  const LightingRig& L = rig.light;
  put3(sh.key_dir, L.key_dir);
  put3(sh.fill_dir, L.fill_dir);
  put3(sh.rim_dir, L.rim_dir);
  for (int c = 0; c < 3; ++c) {
    sh.key_rgb[c] = L.key_rgb[c];
    sh.fill_rgb[c] = L.fill_rgb[c];
    sh.rim_rgb[c] = L.rim_rgb[c];
    sh.sky_amb[c] = L.sky_amb[c];
    sh.gnd_amb[c] = L.gnd_amb[c];
    sh.outline_rgb[c] = L.outline_rgb[c];
  }
  sh.rim_strength = L.rim_strength;
  sh.spec_strength = L.spec_strength;
  sh.exposure = L.exposure;
  sh.ao_strength = L.ao_strength;
  sh.outline = L.silhouette_outline;
  return asset;
}

const std::vector<LiveFighterVertex>& LiveFighterAsset::vertices() const { return impl_->vertices; }
uint32_t LiveFighterAsset::opaque_vertex_count() const { return impl_->opaque_vertices; }
const std::vector<LiveFighterMaterial>& LiveFighterAsset::materials() const { return impl_->materials; }
const std::vector<LiveFighterTexture>& LiveFighterAsset::textures() const { return impl_->textures; }
const std::vector<uint32_t>& LiveFighterAsset::texels() const { return impl_->texels; }
const LiveFighterShading& LiveFighterAsset::shading() const { return impl_->shading; }
int LiveFighterAsset::loop_ticks() const { return impl_->rig->loop_ticks; }
int LiveFighterAsset::palette_size() const { return (int)impl_->defs.size(); }
size_t LiveFighterAsset::gpu_bytes() const {
  return impl_->vertices.size() * sizeof(LiveFighterVertex) + impl_->materials.size() * sizeof(LiveFighterMaterial) +
         impl_->textures.size() * sizeof(LiveFighterTexture) + impl_->texels.size() * 4u;
}

void LiveFighterAsset::evaluate_skin_matrices(double tau, float* out) const {
  if (!out) return;
  Impl& im = *impl_;
  std::lock_guard<std::mutex> lock(im.mutex);
  FighterLoopRig& rig = *im.rig;
  const double n = (double)rig.loop_ticks;
  double t = std::fmod(tau, n);
  if (!(t >= 0.0)) t = t < 0.0 ? t + n : 0.0;
  if (t >= n) t = 0.0;
  im.pose_fighter(rig.main_f, rig.tick_poses, rig.dyn_main, mat_identity(), t);
  im.write_defs(0, im.main_defs, out);
  if (rig.has_nana) {
    im.pose_fighter(rig.nana_f, rig.nana_tick_poses, rig.dyn_nana, rig.nana_xform, t);
    im.write_defs(im.main_defs, im.defs.size(), out);
  }
}

bool LiveFighterAsset::reference_positions(double tau, std::vector<float>* xyz) const {
  if (!xyz) return false;
  Impl& im = *impl_;
  std::lock_guard<std::mutex> lock(im.mutex);
  std::vector<Triangle> tris;
  const double n = (double)im.rig->loop_ticks;
  double t = std::fmod(tau, n);
  if (t < 0.0) t += n;
  im.rig->pose_at(t, tris);
  xyz->clear();
  xyz->reserve(im.tri_order.size() * 9u);
  for (uint32_t ti : im.tri_order) {
    if (ti >= tris.size()) return false;
    for (const Vertex& v : tris[ti].v) {
      xyz->push_back(v.pos.x);
      xyz->push_back(v.pos.y);
      xyz->push_back(v.pos.z);
    }
  }
  return true;
}

bool LiveFighterAsset::render_cpu(double tau, int width, int height, int ssaa, std::vector<uint8_t>* rgba) const {
  if (!rgba) return false;
  Impl& im = *impl_;
  std::lock_guard<std::mutex> lock(im.mutex);
  FighterLoopRig& rig = *im.rig;
  const double n = (double)rig.loop_ticks;
  double t = std::fmod(tau, n);
  if (t < 0.0) t += n;
  rig.pose_at(t, rig.render_scene.triangles);
  Camera cam = rig.cam;
  cam.look_at(cam.eye, cam.eye + cam.forward, cam.fov_y_rad / kDegToRad, width, height, cam.near_z, cam.far_z);
  LightingRig light = rig.light;
  if (light.silhouette_outline && rig.opts.ckind == 3) light.outline_px = std::clamp((float)height / 160.0f, 2.0f, 4.0f);
  rasterize_scene(rig.render_scene, cam, light, width, height, std::clamp(ssaa, 1, 4), rig.draw_bg, rig.bg_top,
                  rig.bg_bot, rig.draw_bg, rig.accent, rgba);
  return true;
}

int fighter_anim_frame_count(int loop_ticks, int max_frames) {
  loop_ticks = std::max(loop_ticks, 1);
  max_frames = std::max(max_frames, 1);
  // Skip as few ticks as fit: every tick (60 fps), every other (30 fps), every third (20 fps), ...
  for (int stride = 1; stride <= loop_ticks; ++stride) {
    const int n = std::max(1, (int)std::lround((double)loop_ticks / (double)stride));
    if (n <= max_frames) return n;
  }
  return 1;
}

void fighter_anim_sheet_grid(int frames, int frame_w, int frame_h, int* cols, int* rows) {
  frames = std::max(frames, 1);
  frame_w = std::max(frame_w, 1);
  frame_h = std::max(frame_h, 1);
  // At most 8 frames wide and within the atlas edge limit: the fewest unused cells, then the most
  // square atlas
  int best_c = 1;
  long long best_waste = -1;
  double best_shape = 0.0;
  for (int c = 1; c <= std::min(8, frames); ++c) {
    const int r = (frames + c - 1) / c;
    if (c * frame_w > kMaxAnimSheetSide || r * frame_h > kMaxAnimSheetSide) continue;
    const long long waste = (long long)c * r - frames;
    const double shape = std::fabs(std::log((double)(c * frame_w) / (double)(r * frame_h)));
    if (best_waste < 0 || waste < best_waste || (waste == best_waste && shape < best_shape)) {
      best_c = c;
      best_waste = waste;
      best_shape = shape;
    }
  }
  if (cols) *cols = best_c;
  if (rows) *rows = (frames + best_c - 1) / best_c;
}

bool render_fighter_anim_strip(const uint8_t* costume_dat, size_t costume_size,
                               const uint8_t* fighter_dat, size_t fighter_size,
                               const uint8_t* anim_dat, size_t anim_size,
                               const FighterRenderOptions& opts,
                               const FighterAnimStripSpec& strip,
                               std::vector<uint8_t>* rgba,
                               float* out_fps,
                               FighterAnimLoopInfo* out_info) {
  if (!rgba) return false;
  const int fw = std::clamp(strip.frame_w, 32, 1024);
  const int fh = std::clamp(strip.frame_h, 32, 1024);
  const bool fixed_grid = strip.cols > 0 && strip.rows > 0;
  LoopFramePlan plan;
  if (fixed_grid) {
    plan.exact = std::clamp(strip.cols, 1, 16) * std::clamp(strip.rows, 1, 16);
  } else {
    plan.cap = std::clamp(strip.max_frames, 1, 256);
  }
  int cols = 0, rows = 0, atlas_w = 0;
  FighterAnimLoopInfo info{};
  const bool ok = render_fighter_loop(
      costume_dat, costume_size, fighter_dat, fighter_size, anim_dat, anim_size, opts, fw, fh, plan,
      [&](int k, int n, const std::vector<uint8_t>& cell) {
        if (k == 0) {
          if (fixed_grid) {
            cols = std::clamp(strip.cols, 1, 16);
            rows = std::clamp(strip.rows, 1, 16);
          } else {
            fighter_anim_sheet_grid(n, fw, fh, &cols, &rows);
          }
          atlas_w = cols * fw;
          const int atlas_h = rows * fh;
          if (cols * rows < n || atlas_w > kMaxAnimSheetSide || atlas_h > kMaxAnimSheetSide) return false;
          rgba->assign((size_t)atlas_w * (size_t)atlas_h * 4u, 0);
        }
        const int ox = (k % cols) * fw;
        const int oy = (k / cols) * fh;
        for (int y = 0; y < fh; ++y) {
          std::memcpy(&(*rgba)[((size_t)(oy + y) * (size_t)atlas_w + (size_t)ox) * 4u],
                      &cell[(size_t)y * (size_t)fw * 4u], (size_t)fw * 4u);
        }
        return true;
      },
      &info);
  if (!ok) return false;
  info.cols = cols;
  info.rows = rows;
  if (out_fps) *out_fps = info.fps;
  if (out_info) *out_info = info;
  return true;
}

bool render_fighter_anim_frames(const uint8_t* costume_dat, size_t costume_size,
                                const uint8_t* fighter_dat, size_t fighter_size,
                                const uint8_t* anim_dat, size_t anim_size,
                                const FighterRenderOptions& opts, int frame_w, int frame_h, int frames,
                                const AnimFrameSink& sink, FighterAnimLoopInfo* out_info) {
  if (!sink) return false;
  LoopFramePlan plan;
  plan.exact = std::max(frames, 0);
  FighterAnimLoopInfo info{};
  if (!render_fighter_loop(costume_dat, costume_size, fighter_dat, fighter_size, anim_dat, anim_size, opts,
                           frame_w, frame_h, plan, sink, &info)) {
    return false;
  }
  info.cols = info.frames;
  info.rows = 1;
  if (out_info) *out_info = info;
  return true;
}

// ---- Real Model-Sampled Costume Swatch Extractor (Wave 2B) ----

namespace {

// 16 hue bins (saturated colors) + 2 neutral bins (16=crisp white, 17=dark charcoal/black)
struct SwatchBin {
  double weight = 0.0;
  double r = 0.0, g = 0.0, b = 0.0;
};
constexpr int kSwatchBins = 18;

// Area-weighted color histogram of a costume's visible rest-pose surface (no rasterization, ~2 ms).
bool sample_costume_swatch_bins(const uint8_t* costume_dat, size_t costume_size,
                                const uint8_t* fighter_dat, size_t fighter_size,
                                int ckind, int costume, SwatchBin bins[kSwatchBins]) {
  if (!costume_dat || costume_size < 0x40) return false;
  Scene s;
  s.enhance_lowres_textures = false;  // Fast raw decode (<2 ms per costume)
  if (!s.arc.parse(costume_dat, costume_size)) return false;

  uint32_t root_joint = 0;
  bool found = false;
  for (const auto& kv : s.arc.roots) {
    const std::string& name = kv.first;
    if (name.size() >= 6 && name.compare(name.size() - 6, 6, "_joint") == 0 &&
        !(name.size() >= 14 && name.compare(name.size() - 14, 14, "_matanim_joint") == 0)) {
      root_joint = kv.second;
      found = true;
      break;
    }
  }
  if (!found || !s.arc.ok(root_joint, 0x40)) return false;

  std::vector<FighterJointNode> nodes;
  std::unordered_set<uint32_t> jseen;
  collect_fighter_joints(s.arc, root_joint, -1, false, nodes, jseen, 0);
  if (nodes.empty()) return false;
  compute_fighter_world_matrices(nodes, mat_identity(), true);
  for (const auto& n : nodes) s.world[n.offset] = n.world;

  struct RawDObj { uint32_t joint_off; uint32_t dobj_off; bool hidden; };
  std::vector<RawDObj> raw_dobjs;
  for (const auto& jn : nodes) {
    const uint32_t jflags = s.arc.u32(jn.offset + 4);
    const bool skip_j = jn.hidden || ((jflags & kJointParticleOrSpline) != 0);
    int guard = 0;
    for (uint32_t dobj = s.arc.u32(jn.offset + 0x10);
         dobj && s.arc.ok(dobj, 0x10) && guard < 512;
         dobj = s.arc.u32(dobj + 4), ++guard) {
      raw_dobjs.push_back({jn.offset, dobj, skip_j});
    }
  }
  if (raw_dobjs.empty()) return false;

  const std::vector<bool> vis = compute_fighter_dobj_visibility(
      fighter_dat, fighter_size, ckind, costume, raw_dobjs.size());

  // Decode visible geometry in rest pose (no 2x texture upscaling, no rasterization -> ~2 ms)
  // so every color sample is weighted by true 3D surface area (cape/tunic/suit/jacket beats tiny gold trim!).
  const bool is_kirby = (ckind == 4);
  const bool kirby_no_ftdata = is_kirby && (!fighter_dat || fighter_size < 0x40);
  uint32_t first_kirby_joint = 0;
  for (size_t i = 0; i < raw_dobjs.size(); ++i) {
    if (raw_dobjs[i].hidden || !vis[i]) continue;
    if (kirby_no_ftdata) {
      if (first_kirby_joint == 0) first_kirby_joint = raw_dobjs[i].joint_off;
      else if (raw_dobjs[i].joint_off != first_kirby_joint) continue;
    }
    MaterialParams mp{};
    read_mobj_material(s, s.arc.u32(raw_dobjs[i].dobj_off + 8), true, mp);
    int pguard = 0;
    for (uint32_t pobj = s.arc.u32(raw_dobjs[i].dobj_off + 0x0C);
         pobj && s.arc.ok(pobj, 0x18) && pguard < 512;
         pobj = s.arc.u32(pobj + 4), ++pguard) {
      read_pobj(s, pobj, raw_dobjs[i].joint_off, mp);
    }
  }
  if (s.triangles.empty()) return false;

  auto add_sample = [&](float r, float g, float b, double area_w) {
    if (area_w <= 1e-6) return;
    const float mx = std::max({r, g, b});
    const float mn = std::min({r, g, b});
    const float delta = mx - mn;
    const float sat = (mx > 1e-4f) ? (delta / mx) : 0.0f;
    int bi = 17;
    double w = area_w;
    if (sat >= 0.20f && mx >= 0.14f) {
      float hue = 0.0f;
      if (delta > 1e-5f) {
        if (mx == r) hue = std::fmod((g - b) / delta + 6.0f, 6.0f) * 60.0f;
        else if (mx == g) hue = ((b - r) / delta + 2.0f) * 60.0f;
        else hue = ((r - g) / delta + 4.0f) * 60.0f;
      }
      bi = std::clamp((int)(hue / 22.5f), 0, 15);
      // Down-weight pale human peach skin tones so clothing/armor/cape dominates
      if (hue >= 10.0f && hue <= 40.0f && sat < 0.48f && mx > 0.52f) {
        w *= 0.14;
      } else {
        // Gentle saturation lift without letting bright yellow/gold trim beat dark navy/forest/crimson fabric
        w *= (0.85 + 0.55 * (double)sat);
      }
    } else if (mx >= 0.68f) {
      bi = 16;  // Crisp white/ivory costumes (White Marth/Zelda/Sheik/Dr. Mario/Default Fox jacket)
      w *= 0.72;
    } else if (mx >= 0.04f && mx < 0.26f) {
      bi = 17;  // Dark charcoal/black costumes (Black Marth/Falcon/Link/Mario)
      w *= 0.62;
    } else {
      // Mid-grey metallic armor/boots/mechanical legs: down-weight strongly
      bi = 17;
      w *= 0.15;
    }
    bins[bi].weight += w;
    bins[bi].r += (double)r * w;
    bins[bi].g += (double)g * w;
    bins[bi].b += (double)b * w;
  };

  auto sample_tex_uv = [](const Texture& t, float u, float v, float& tr, float& tg, float& tb, float& ta) {
    float fu = u - std::floor(u);
    float fv = v - std::floor(v);
    const int ix = std::clamp((int)(fu * (float)t.w), 0, t.w - 1);
    const int iy = std::clamp((int)(fv * (float)t.h), 0, t.h - 1);
    const uint8_t* px = &t.rgba[((size_t)iy * (size_t)t.w + (size_t)ix) * 4u];
    tr = px[0] / 255.0f;
    tg = px[1] / 255.0f;
    tb = px[2] / 255.0f;
    ta = px[3] / 255.0f;
  };

  for (const Triangle& tri : s.triangles) {
    if (tri.translucent && tri.mat_a < 0.5f) continue;
    const Vec3 e1 = tri.v[1].pos - tri.v[0].pos;
    const Vec3 e2 = tri.v[2].pos - tri.v[0].pos;
    const Vec3 cr = cross(e1, e2);
    const double area = 0.5 * std::sqrt((double)cr.x * cr.x + (double)cr.y * cr.y + (double)cr.z * cr.z);
    if (!std::isfinite(area) || area < 1e-5) continue;

    float r = tri.mat_r, g = tri.mat_g, b = tri.mat_b, a = tri.mat_a;
    if (tri.texture >= 0 && tri.texture < (int)s.textures.size()) {
      const Texture& tex = s.textures[(size_t)tri.texture];
      const float uc = (tri.v[0].u + tri.v[1].u + tri.v[2].u) * (1.0f / 3.0f);
      const float vc = (tri.v[0].v + tri.v[1].v + tri.v[2].v) * (1.0f / 3.0f);
      float tr = 1.0f, tg = 1.0f, tb = 1.0f, ta = 1.0f;
      sample_tex_uv(tex, uc, vc, tr, tg, tb, ta);
      if (ta < 0.5f) continue;
      r *= tr; g *= tg; b *= tb;
    } else {
      const float vr = (tri.v[0].cr + tri.v[1].cr + tri.v[2].cr) * (1.0f / 3.0f);
      const float vg = (tri.v[0].cg + tri.v[1].cg + tri.v[2].cg) * (1.0f / 3.0f);
      const float vb = (tri.v[0].cb + tri.v[1].cb + tri.v[2].cb) * (1.0f / 3.0f);
      r *= vr; g *= vg; b *= vb;
    }
    if (a < 0.5f) continue;
    add_sample(std::clamp(r, 0.0f, 1.0f), std::clamp(g, 0.0f, 1.0f), std::clamp(b, 0.0f, 1.0f), area);
  }
  return true;
}

int dominant_swatch_bin(const SwatchBin bins[kSwatchBins], double* total_out) {
  int best = -1;
  double best_w = 0.0, total = 0.0;
  for (int i = 0; i < kSwatchBins; ++i) {
    total += bins[i].weight;
    if (bins[i].weight > best_w) {
      best_w = bins[i].weight;
      best = i;
    }
  }
  if (total_out) *total_out = total;
  return (best_w > 1e-6) ? best : -1;
}

}  // namespace

bool extract_costume_swatch_rgb(const uint8_t* costume_dat, size_t costume_size,
                                const uint8_t* fighter_dat, size_t fighter_size,
                                int ckind, int costume,
                                uint8_t out_rgb[3],
                                const uint8_t* base_costume_dat, size_t base_costume_size) {
  if (!out_rgb) return false;

  // Mr. Game & Watch: exact runtime flat costume palette (ftgamewatch.c:544)
  if (ckind == 3) {
    static constexpr uint8_t kGwSwatch[4][3] = {
      {34, 40, 54},    // Default obsidian-slate
      {194, 44, 52},   // Red
      {42, 92, 196},   // Blue
      {44, 152, 82},   // Green
    };
    const int c = std::clamp(costume, 0, 3);
    out_rgb[0] = kGwSwatch[c][0];
    out_rgb[1] = kGwSwatch[c][1];
    out_rgb[2] = kGwSwatch[c][2];
    return true;
  }

  SwatchBin bins[kSwatchBins];
  if (!sample_costume_swatch_bins(costume_dat, costume_size, fighter_dat, fighter_size, ckind, costume, bins)) {
    return false;
  }
  double total_w = 0.0;
  int best = dominant_swatch_bin(bins, &total_w);
  if (best < 0) return false;

  // "What differs from costume 0": fighters whose largest surface never changes colour (Fox's and
  // Falco's fur, Pikachu's body) would otherwise sample the same swatch for every costume. When the
  // dominant bin matches costume 0's, take the bin whose share of the surface grew the most instead
  // (the recoloured jacket, cap, or scarf), provided the gain is a real part of the model.
  if (costume > 0 && base_costume_dat && base_costume_size >= 0x40 &&
      !(base_costume_dat == costume_dat && base_costume_size == costume_size)) {
    SwatchBin base_bins[kSwatchBins];
    double base_total = 0.0;
    if (sample_costume_swatch_bins(base_costume_dat, base_costume_size, fighter_dat, fighter_size,
                                   ckind, 0, base_bins) &&
        dominant_swatch_bin(base_bins, &base_total) == best && base_total > 1e-6 && total_w > 1e-6) {
      int gain_bin = -1;
      double best_gain = 0.0;
      for (int i = 0; i < kSwatchBins; ++i) {
        const double gain = bins[i].weight / total_w - base_bins[i].weight / base_total;
        if (gain > best_gain) {
          best_gain = gain;
          gain_bin = i;
        }
      }
      if (gain_bin >= 0 && gain_bin != best && best_gain >= 0.03) best = gain_bin;
    }
  }
  const double best_w = bins[best].weight;

  float r = (float)(bins[best].r / best_w);
  float g = (float)(bins[best].g / best_w);
  float b = (float)(bins[best].b / best_w);
  // Ensure clean UI readability on dark ink-900 top bars (while preserving charcoal/black costumes)
  const float luma = 0.299f * r + 0.587f * g + 0.114f * b;
  if (best == 17) {
    // Charcoal swatch: clamp to crisp dark slate (#242834 .. #3C4252) so it reads against #0E101D
    const float lift = (luma < 0.15f) ? (0.15f / std::max(luma, 0.03f)) : 1.0f;
    r = std::clamp(r * lift, 0.14f, 0.30f);
    g = std::clamp(g * lift, 0.15f, 0.32f);
    b = std::clamp(b * lift, 0.18f, 0.36f);
  } else if (luma < 0.20f) {
    const float lift = 0.20f / std::max(luma, 0.03f);
    r = std::min(1.0f, r * lift);
    g = std::min(1.0f, g * lift);
    b = std::min(1.0f, b * lift);
  }
  out_rgb[0] = to_u8(r);
  out_rgb[1] = to_u8(g);
  out_rgb[2] = to_u8(b);
  return true;
}

bool render_stage(const uint8_t* stage_dat, size_t stage_size,
                  int width, int height,
                  const StageRenderOptions& opts,
                  std::vector<uint8_t>* rgba) {
  if (!stage_dat || !rgba || width < 32 || height < 32 || width > 2560 || height > 1440) return false;
  Scene scene;
  StageBounds bounds{};
  if (!build_stage_scene(scene, stage_dat, stage_size, opts.stage_icon_idx, opts.model_mask, &bounds)) return false;

  // Fallback bounds from stage geometry near play plane if coll_data had no floors
  if (!bounds.valid) {
    std::vector<float> xs, ys;
    for (const Triangle& t : scene.triangles) {
      for (const Vertex& v : t.v) {
        if (std::fabs(v.pos.z) < 80.0f && std::fabs(v.pos.x) < 400.0f && std::fabs(v.pos.y) < 300.0f) {
          xs.push_back(v.pos.x);
          ys.push_back(v.pos.y);
        }
      }
    }
    if (xs.size() >= 8) {
      std::sort(xs.begin(), xs.end());
      std::sort(ys.begin(), ys.end());
      bounds.min_x = xs[(size_t)(xs.size() * 0.10)];
      bounds.max_x = xs[(size_t)(xs.size() * 0.90)];
      bounds.min_y = ys[(size_t)(ys.size() * 0.10)];
      bounds.max_y = ys[(size_t)(ys.size() * 0.90)];
      bounds.span_x = std::max(50.0f, bounds.max_x - bounds.min_x);
      bounds.span_y = std::max(30.0f, bounds.max_y - bounds.min_y);
      bounds.center_x = 0.5f * (bounds.min_x + bounds.max_x);
      bounds.center_y = 0.5f * (bounds.min_y + bounds.max_y);
      bounds.valid = true;
    }
  }

  const StageStyleHint hint = stage_hint(opts.stage_icon_idx);
  const float yaw = (opts.use_custom_camera ? opts.yaw_deg : hint.yaw_deg) * kDegToRad;
  const float pitch = (opts.use_custom_camera ? opts.pitch_deg : hint.pitch_deg) * kDegToRad;
  const float fov_deg = 30.0f;
  const float half_tan = std::tan(fov_deg * 0.5f * kDegToRad);
  const float aspect = (float)width / (float)height;

  // Frame the playable stage span comfortably inside the 16:9 shot with scenic breathing room
  const float req_h = bounds.span_y * 1.95f;
  const float req_w = bounds.span_x * 1.48f;
  const float dist = std::max(req_h * 0.5f / half_tan, req_w * 0.5f / (half_tan * aspect)) * hint.dist_mul;

  const Vec3 target{bounds.center_x, bounds.center_y + bounds.span_y * 0.08f, 0.0f};
  const Vec3 eye{
    target.x + dist * std::sin(-yaw) * std::cos(pitch),
    target.y + dist * std::sin(pitch),
    target.z + dist * std::cos(-yaw) * std::cos(pitch),
  };

  Camera cam;
  cam.look_at(eye, target, fov_deg, width, height, std::max(1.0f, dist * 0.02f), std::max(4000.0f, dist * 20.0f));

  LightingRig light{};
  light.key_dir = normalize({-0.38f, 0.68f, 0.62f});
  light.key_rgb[0] = 0.62f; light.key_rgb[1] = 0.60f; light.key_rgb[2] = 0.56f;
  light.fill_dir = normalize({0.62f, 0.25f, 0.55f});
  light.fill_rgb[0] = 0.22f; light.fill_rgb[1] = 0.25f; light.fill_rgb[2] = 0.34f;
  light.rim_dir = normalize({0.40f, 0.45f, -0.78f});
  light.rim_rgb[0] = 0.72f; light.rim_rgb[1] = 0.82f; light.rim_rgb[2] = 1.0f;
  light.rim_strength = 0.16f;
  light.sky_amb[0] = 0.68f; light.sky_amb[1] = 0.70f; light.sky_amb[2] = 0.78f;
  light.gnd_amb[0] = 0.48f; light.gnd_amb[1] = 0.48f; light.gnd_amb[2] = 0.55f;
  light.spec_strength = 0.10f;
  // Slightly boost exposure on darker night/indoor stages (Jungle Japes, Fourside, Pokemon Stadium, KJ64)
  const bool dark_stage = (opts.stage_icon_idx == 3 || opts.stage_icon_idx == 15 ||
                           opts.stage_icon_idx == 18 || opts.stage_icon_idx == 28);
  light.exposure = dark_stage ? 1.24f : 1.08f;

  const uint8_t* sky_top = opts.use_custom_sky ? opts.sky_top_rgb : hint.sky_top;
  const uint8_t* sky_bot = opts.use_custom_sky ? opts.sky_bot_rgb : hint.sky_bot;
  const uint8_t accent[3] = {
    (uint8_t)std::min(255, (int)sky_top[0] + 30),
    (uint8_t)std::min(255, (int)sky_top[1] + 30),
    (uint8_t)std::min(255, (int)sky_top[2] + 35),
  };

  rasterize_scene(scene, cam, light, width, height, opts.ssaa,
                  true, sky_top, sky_bot, true, accent, rgba);
  return true;
}

bool render_stage_preview(const uint8_t* stage_dat, size_t stage_size,
                          int stage_icon_idx,
                          int width, int height,
                          std::vector<uint8_t>* rgba) {
  StageRenderOptions opts{};
  opts.stage_icon_idx = stage_icon_idx;
  opts.ssaa = 2;
  return render_stage(stage_dat, stage_size, width, height, opts, rgba);
}

bool render_stage_card(const uint8_t* stage_dat, size_t stage_size,
                       int stage_icon_idx,
                       int width, int height,
                       std::vector<uint8_t>* rgba) {
  StageRenderOptions opts{};
  opts.stage_icon_idx = stage_icon_idx;
  opts.ssaa = 2;
  return render_stage(stage_dat, stage_size, width, height, opts, rgba);
}

bool extract_stage_schematic(const uint8_t* stage_dat, size_t stage_size,
                             StageSchematic* out) {
  if (!stage_dat || stage_size < 0x40 || !out) return false;
  *out = StageSchematic{};

  DatArchive z;
  if (!z.parse(stage_dat, stage_size)) return false;

  // 1. Read stage scale from grGroundParam (+0x00 float scale; e.g. 0.8 Battlefield, 0.7 Yoshi's Story)
  float scale = 1.0f;
  if (const auto gp_it = z.roots.find("grGroundParam"); gp_it != z.roots.end()) {
    const uint32_t gp = gp_it->second;
    if (z.ok(gp, 4)) {
      const float sc = z.f32(gp);
      if (std::isfinite(sc) && sc >= 0.25f && sc <= 4.0f) scale = sc;
    }
  }
  out->stage_scale = scale;

  // 2. Extract exact blast zones from map_head->unk0 joint-map nodes 0x97 & 0x98 (Ground_801C3BB4)
  if (const auto mh_it = z.roots.find("map_head"); mh_it != z.roots.end()) {
    const uint32_t mh = mh_it->second;
    if (z.ok(mh, 8) && z.has_ptr(mh)) {
      const uint32_t entries_off = z.u32(mh + 0);
      const uint32_t ecnt = std::min(z.u32(mh + 4), 64u);
      bool have97 = false, have98 = false;
      Vec3 p97{}, p98{};
      for (uint32_t e = 0; e < ecnt; ++e) {
        const uint32_t eo = entries_off + e * 12u;
        if (!z.ok(eo, 12)) break;
        if (!z.has_ptr(eo) || !z.has_ptr(eo + 4)) continue;
        const uint32_t jroot = z.u32(eo + 0);
        const uint32_t pairs = z.u32(eo + 4);
        const uint32_t pcnt = z.u32(eo + 8);
        if (pcnt == 0 || pcnt > 1024 || !z.ok(pairs, pcnt * 4u)) continue;

        // Walk DFS joint list matching Ground_801C34AC
        std::vector<Mat34> jworld;
        jworld.reserve(128);
        std::unordered_set<uint32_t> jseen;
        auto walk_map_j = [&](auto& self, uint32_t j, const Mat34& parent, int depth) -> void {
          if (depth > 80 || jworld.size() >= 2048 || !z.ok(j, 0x40) || !jseen.insert(j).second) return;
          const uint32_t flags = z.u32(j + 4);
          const Mat34 here = mat_mul(parent, mat_srt(
              z.f32(j + 0x14), z.f32(j + 0x18), z.f32(j + 0x1C),
              z.f32(j + 0x20), z.f32(j + 0x24), z.f32(j + 0x28),
              z.f32(j + 0x2C), z.f32(j + 0x30), z.f32(j + 0x34)));
          jworld.push_back(here);
          if (!(flags & kJointInstance) && z.has_ptr(j + 8)) {
            self(self, z.u32(j + 8), here, depth + 1);
          }
          if (z.has_ptr(j + 12)) {
            self(self, z.u32(j + 12), parent, depth);
          }
        };
        walk_map_j(walk_map_j, jroot, mat_identity(), 0);

        for (uint32_t p = 0; p < pcnt; ++p) {
          const int16_t tidx = (int16_t)z.u16(pairs + p * 4u);
          const int16_t gid = (int16_t)z.u16(pairs + p * 4u + 2u);
          if (tidx < 0 || (size_t)tidx >= jworld.size()) continue;
          const Mat34& m = jworld[(size_t)tidx];
          if (gid == 0x97) { p97 = {m.m[0][3] * scale, m.m[1][3] * scale, 0.0f}; have97 = true; }
          if (gid == 0x98) { p98 = {m.m[0][3] * scale, m.m[1][3] * scale, 0.0f}; have98 = true; }
        }
      }
      if (have97 && have98) {
        out->blast_left = std::min(p97.x, p98.x);
        out->blast_right = std::max(p97.x, p98.x);
        out->blast_bottom = std::min(p97.y, p98.y);
        out->blast_top = std::max(p97.y, p98.y);
        out->has_blast_zones = true;
      }
    }
  }

  // 3. Extract collision lines from coll_data (MapCollData: +0 verts, +8 lines, +0x10 ranges[5])
  const auto cd_it = z.roots.find("coll_data");
  if (cd_it == z.roots.end()) return false;
  const uint32_t c = cd_it->second;
  if (!z.ok(c, 0x24) || !z.has_ptr(c) || !z.has_ptr(c + 8)) return false;
  const uint32_t pts = z.u32(c + 0);
  const uint32_t vert_cnt = z.u32(c + 4);
  const uint32_t lines = z.u32(c + 8);
  const uint32_t line_cnt = z.u32(c + 12);
  if (vert_cnt == 0 || vert_cnt > 16384 || line_cnt == 0 || line_cnt > 16384) return false;

  // Read ranges: 0=Floor, 1=Ceiling, 2=RightWall, 3=LeftWall, plus 4=Dynamic (e.g. Brinstar Depths!)
  static constexpr uint8_t kGroupToKind[4] = {0u, 3u, 2u, 2u};
  out->segments.reserve(std::min<size_t>(line_cnt, 256u));

  // Collision vertices are stored in the space of the map joint each collision group is bound to
  // (mpLib_800552B0 + mpLib_80055E9C): map_head model i lists GrJoint {coll joint id, -, DFS index
  // under the model root}. Rest-pose world matrices put moving and offset pieces where the match starts
  // them (Kongo Jungle's raft, Fountain of Dreams' top platform, Randall, ...). Unbound vertices stay raw.
  std::vector<int> vtx_joint(vert_cnt, -1);
  std::vector<Mat34> joint_world;
  if (const auto mh_it = z.roots.find("map_head"); mh_it != z.roots.end() && z.has_ptr(c + 0x24)) {
    const uint32_t mh = mh_it->second;
    const uint32_t mjoints = z.u32(c + 0x24);
    const uint32_t mjoint_cnt = std::min(z.u32(c + 0x28), 512u);
    std::vector<int> coll_to_world(mjoint_cnt, -1);
    if (z.ok(mh, 0x10) && z.has_ptr(mh + 8)) {
      const uint32_t models = z.u32(mh + 8);
      const uint32_t mcount = std::min(z.u32(mh + 12), 256u);
      for (uint32_t mi = 0; mi < mcount; ++mi) {
        const uint32_t m = models + mi * 0x34u;
        if (!z.ok(m, 0x34) || !z.has_ptr(m) || !z.has_ptr(m + 0x20)) continue;
        const uint32_t list = z.u32(m + 0x20);
        const uint32_t lcnt = std::min(z.u32(m + 0x24), 512u);
        if (lcnt == 0 || !z.ok(list, lcnt * 6u)) continue;
        // DFS order of mpLib_800552B0: index 0 is the root's first child; instances are not entered.
        const uint32_t root = z.u32(m);
        if (!z.ok(root, 0x40)) continue;
        const Mat34 root_w = mat_srt(z.f32(root + 0x14), z.f32(root + 0x18), z.f32(root + 0x1C),
                                     z.f32(root + 0x20), z.f32(root + 0x24), z.f32(root + 0x28),
                                     z.f32(root + 0x2C), z.f32(root + 0x30), z.f32(root + 0x34));
        std::vector<Mat34> dfs;
        std::unordered_set<uint32_t> seen;
        auto walk = [&](auto& self, uint32_t j, const Mat34& parent, int depth) -> void {
          for (int guard = 0; j && depth < 80 && guard < 4096 && dfs.size() < 4096 && z.ok(j, 0x40) &&
                              seen.insert(j).second; ++guard) {
            const Mat34 here = mat_mul(parent, mat_srt(
                z.f32(j + 0x14), z.f32(j + 0x18), z.f32(j + 0x1C),
                z.f32(j + 0x20), z.f32(j + 0x24), z.f32(j + 0x28),
                z.f32(j + 0x2C), z.f32(j + 0x30), z.f32(j + 0x34)));
            dfs.push_back(here);
            if (!(z.u32(j + 4) & kJointInstance) && z.has_ptr(j + 8)) self(self, z.u32(j + 8), here, depth + 1);
            if (!z.has_ptr(j + 12)) break;
            j = z.u32(j + 12);
          }
        };
        if (z.has_ptr(root + 8)) walk(walk, z.u32(root + 8), root_w, 1);
        for (uint32_t k = 0; k < lcnt; ++k) {
          const int cj = (int16_t)z.u16(list + k * 6u);
          const int di = (int16_t)z.u16(list + k * 6u + 4u);
          if (cj < 0 || (uint32_t)cj >= mjoint_cnt || di < 0 || (size_t)di >= dfs.size()) continue;
          coll_to_world[(size_t)cj] = (int)joint_world.size();
          joint_world.push_back(dfs[(size_t)di]);
        }
      }
    }
    for (uint32_t cj = 0; cj < mjoint_cnt; ++cj) {
      if (coll_to_world[cj] < 0) continue;
      const uint32_t mj = mjoints + cj * 0x28u;
      if (!z.ok(mj, 0x28)) break;
      const int vs = (int16_t)z.u16(mj + 0x24), vc = (int16_t)z.u16(mj + 0x26);
      // Scrolling and animated pieces (Rainbow Cruise, Big Blue, Poke Floats) rest far outside the play
      // field in the archive pose; keep their joint-local layout unless the bound pose stays in bounds.
      const Mat34& jm = joint_world[(size_t)coll_to_world[cj]];
      bool inside = true;
      for (int v = std::max(0, vs); v < vs + vc && (uint32_t)v < vert_cnt && inside; ++v) {
        const uint32_t vo = pts + (uint32_t)v * 8u;
        if (!z.ok(vo, 8)) { inside = false; break; }
        const Vec3 p = mat_point(jm, Vec3{z.f32(vo), z.f32(vo + 4), 0.0f});
        const float wx = p.x * scale, wy = p.y * scale;
        inside = std::isfinite(wx) && std::isfinite(wy) &&
                 wx > out->blast_left && wx < out->blast_right && wy > out->blast_bottom && wy < out->blast_top;
      }
      if (!inside) continue;
      for (int v = std::max(0, vs); v < vs + vc && (uint32_t)v < vert_cnt; ++v) vtx_joint[(size_t)v] = coll_to_world[cj];
    }
  }
  const float blast_l = out->blast_left, blast_r = out->blast_right;
  const float blast_b = out->blast_bottom, blast_t = out->blast_top;
  auto outside_blast = [&](float x, float y) { return x < blast_l || x > blast_r || y < blast_b || y > blast_t; };
  auto vtx_world = [&](uint16_t vi, float* wx, float* wy) {
    const uint32_t v = pts + (uint32_t)vi * 8u;
    const float rx = z.f32(v), ry = z.f32(v + 4);
    const int jw = vtx_joint[vi];
    if (jw >= 0) {
      const Vec3 p = mat_point(joint_world[(size_t)jw], Vec3{rx, ry, 0.0f});
      *wx = p.x * scale; *wy = p.y * scale;
    } else {
      *wx = rx * scale; *wy = ry * scale;
    }
  };

  std::vector<float> all_x, all_y;
  float best_floor_len = 0.0f;
  std::vector<std::pair<float, float>> plat_spans;

  for (int g = 0; g < 5; ++g) {
    // Only include Dynamic group (4) if it has lines and either static groups were empty or
    // it contains main stage platforms (e.g. rotating Brinstar Depths GrKr.dat has all 98 lines here).
    if (g == 4 && !out->segments.empty()) continue;
    const int start = (int16_t)z.u16(c + 0x10u + (uint32_t)g * 4u);
    const int count = (int16_t)z.u16(c + 0x12u + (uint32_t)g * 4u);
    if (start < 0 || count <= 0 || (uint32_t)(start + count) > line_cnt) continue;
    for (int i = start; i < start + count; ++i) {
      const uint32_t l = lines + (uint32_t)i * 16u;
      if (!z.ok(l, 16)) break;
      const uint16_t vi0 = z.u16(l + 0);
      const uint16_t vi1 = z.u16(l + 2);
      const uint16_t hi_flags = z.u16(l + 12);
      const uint16_t lo_flags = z.u16(l + 14);
      if ((hi_flags & 0x0080u) != 0) continue;  // LINE_FLAG_EMPTY
      if (vi0 >= vert_cnt || vi1 >= vert_cnt) continue;
      const uint32_t v0 = pts + (uint32_t)vi0 * 8u;
      const uint32_t v1 = pts + (uint32_t)vi1 * 8u;
      if (!z.ok(v0, 8) || !z.ok(v1, 8)) continue;
      float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
      vtx_world(vi0, &x0, &y0);
      vtx_world(vi1, &x1, &y1);
      if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) || !std::isfinite(y1)) continue;
      // Clip to the blast-zone box (Liang-Barsky): Onett's street and Big Blue's track run far past it.
      bool clipped = false;
      if (outside_blast(x0, y0) || outside_blast(x1, y1)) {
        float t0 = 0.0f, t1 = 1.0f;
        const float dx = x1 - x0, dy = y1 - y0;
        const float p[4] = {-dx, dx, -dy, dy};
        const float q[4] = {x0 - blast_l, blast_r - x0, y0 - blast_b, blast_t - y0};
        bool keep = true;
        for (int e = 0; e < 4 && keep; ++e) {
          if (std::fabs(p[e]) < 1e-6f) { if (q[e] < 0.0f) keep = false; continue; }
          const float r = q[e] / p[e];
          if (p[e] < 0.0f) { if (r > t1) keep = false; else if (r > t0) t0 = r; }
          else { if (r < t0) keep = false; else if (r < t1) t1 = r; }
        }
        if (!keep || t1 - t0 < 1e-4f) continue;  // off the play field entirely
        const float nx0 = x0 + dx * t0, ny0 = y0 + dy * t0, nx1 = x0 + dx * t1, ny1 = y0 + dy * t1;
        x0 = nx0; y0 = ny0; x1 = nx1; y1 = ny1;
        clipped = true;
      }
      if (std::fabs(x0) > 850.0f || std::fabs(y0) > 850.0f ||
          std::fabs(x1) > 850.0f || std::fabs(y1) > 850.0f) continue;

      StageSegment seg{};
      seg.x0 = x0; seg.y0 = y0; seg.x1 = x1; seg.y1 = y1;
      bool is_floor_grp = (g == 0);
      uint8_t kind = (g < 4) ? kGroupToKind[g] : 0u;
      if (g == 4) {
        // Classify dynamic lines by CollLineKind bits (hi_flags & 0xF) or orientation
        if (hi_flags & 0x01u) { kind = 0u; is_floor_grp = true; }
        else if (hi_flags & 0x02u) { kind = 3u; }
        else if (hi_flags & 0x0Cu) { kind = 2u; }
        else if (std::fabs(x1 - x0) >= std::fabs(y1 - y0)) { kind = (y0 + y1 >= 0.0f) ? 0u : 3u; is_floor_grp = (kind == 0u); }
        else { kind = 2u; }
      }
      const bool is_plat = is_floor_grp && ((lo_flags & 0x0100u) != 0);  // LINE_FLAG_PLATFORM
      seg.kind = is_plat ? 1u : kind;
      seg.is_ledge = !clipped && is_floor_grp && ((lo_flags & 0x0200u) != 0);  // LINE_FLAG_LEDGE
      out->segments.push_back(seg);
      all_x.push_back(x0); all_x.push_back(x1);
      all_y.push_back(y0); all_y.push_back(y1);

      if (is_plat) {
        const float px_mid = 0.5f * (x0 + x1);
        const float py_mid = 0.5f * (y0 + y1);
        bool merged = false;
        for (const auto& ps : plat_spans) {
          if (std::fabs(ps.first - px_mid) < 18.0f && std::fabs(ps.second - py_mid) < 8.0f) {
            merged = true;
            break;
          }
        }
        if (!merged) plat_spans.push_back({px_mid, py_mid});
      } else if (is_floor_grp) {
        const float len = std::fabs(x1 - x0);
        if (len > best_floor_len) {
          best_floor_len = len;
          out->main_left_x = std::min(x0, x1);
          out->main_right_x = std::max(x0, x1);
          out->main_floor_y = 0.5f * (y0 + y1);
        }
      }
    }
  }
  if (out->segments.empty() || all_x.size() < 2) return false;

  // Drop platform chains buried inside the solid body (Venom's two parked Arwing platforms sit inside
  // the Great Fox hull at rest): a segment is buried when solid floor lies above its middle and a
  // ceiling below it; a connected chain goes when most of its segments are buried.
  {
    auto covers_y = [](const StageSegment& s, float x, float* y) {
      const float lx = std::min(s.x0, s.x1), rx = std::max(s.x0, s.x1);
      if (x < lx || x > rx || rx - lx < 1e-3f) return false;
      *y = s.y0 + (s.y1 - s.y0) * (x - s.x0) / (s.x1 - s.x0);
      return true;
    };
    auto buried = [&](const StageSegment& p) {
      const float mx = 0.5f * (p.x0 + p.x1), my = 0.5f * (p.y0 + p.y1);
      bool above = false, below = false;
      for (const auto& s : out->segments) {
        float y = 0.0f;
        if (s.kind == 0 && covers_y(s, mx, &y) && y > my + 0.5f) above = true;
        if (s.kind == 3 && covers_y(s, mx, &y) && y < my - 0.5f) below = true;
      }
      return above && below;
    };
    const size_t n = out->segments.size();
    std::vector<int> chain(n, -1);
    int chains = 0;
    for (size_t i = 0; i < n; ++i) {
      if (out->segments[i].kind != 1 || chain[i] >= 0) continue;
      std::vector<size_t> stack{i};
      chain[i] = chains;
      while (!stack.empty()) {
        const StageSegment& a = out->segments[stack.back()];
        stack.pop_back();
        for (size_t j = 0; j < n; ++j) {
          const StageSegment& b = out->segments[j];
          if (b.kind != 1 || chain[j] >= 0) continue;
          auto same_pt = [](float ax, float ay, float bx, float by) { return std::fabs(ax - bx) < 0.05f && std::fabs(ay - by) < 0.05f; };
          if (same_pt(a.x0, a.y0, b.x0, b.y0) || same_pt(a.x0, a.y0, b.x1, b.y1) ||
              same_pt(a.x1, a.y1, b.x0, b.y0) || same_pt(a.x1, a.y1, b.x1, b.y1)) {
            chain[j] = chains;
            stack.push_back(j);
          }
        }
      }
      ++chains;
    }
    std::vector<int> total(chains, 0), sunk(chains, 0);
    for (size_t i = 0; i < n; ++i) {
      if (chain[i] < 0) continue;
      ++total[chain[i]];
      if (buried(out->segments[i])) ++sunk[chain[i]];
    }
    std::vector<StageSegment> kept;
    kept.reserve(n);
    for (size_t i = 0; i < n; ++i) {
      if (chain[i] >= 0 && sunk[chain[i]] * 2 > total[chain[i]]) continue;
      kept.push_back(out->segments[i]);
    }
    if (kept.size() != n) {
      out->segments = std::move(kept);
      all_x.clear(); all_y.clear(); plat_spans.clear();
      for (const auto& s : out->segments) {
        all_x.push_back(s.x0); all_x.push_back(s.x1);
        all_y.push_back(s.y0); all_y.push_back(s.y1);
        if (s.kind != 1) continue;
        const float px_mid = 0.5f * (s.x0 + s.x1), py_mid = 0.5f * (s.y0 + s.y1);
        bool merged = false;
        for (const auto& ps : plat_spans) {
          if (std::fabs(ps.first - px_mid) < 18.0f && std::fabs(ps.second - py_mid) < 8.0f) { merged = true; break; }
        }
        if (!merged) plat_spans.push_back({px_mid, py_mid});
      }
    }
  }

  // Expand main floor span across contiguous connected solid floor segments at the same level
  bool changed = true;
  while (changed) {
    changed = false;
    for (const auto& seg : out->segments) {
      if (seg.kind != 0u) continue;
      if (std::fabs(0.5f * (seg.y0 + seg.y1) - out->main_floor_y) > 12.0f) continue;
      const float lx = std::min(seg.x0, seg.x1);
      const float rx = std::max(seg.x0, seg.x1);
      if (lx <= out->main_right_x + 2.0f && rx >= out->main_left_x - 2.0f) {
        if (lx < out->main_left_x - 0.1f) { out->main_left_x = lx; changed = true; }
        if (rx > out->main_right_x + 0.1f) { out->main_right_x = rx; changed = true; }
      }
    }
  }
  // Ledge to ledge is the span between the outermost grabbable ledges when the stage has one on each
  // side (Kongo Jungle's two rocks, Green Greens' three islands), not the longest single floor.
  {
    float ll = FLT_MAX, rl = -FLT_MAX;
    for (const auto& seg : out->segments) {
      if (!seg.is_ledge) continue;
      ll = std::min(ll, std::min(seg.x0, seg.x1));
      rl = std::max(rl, std::max(seg.x0, seg.x1));
    }
    if (ll < 0.0f && rl > 0.0f && rl - ll > out->main_right_x - out->main_left_x) {
      out->main_left_x = ll;
      out->main_right_x = rl;
    }
  }

  std::sort(all_x.begin(), all_x.end());
  std::sort(all_y.begin(), all_y.end());
  out->bounds_min_x = all_x.front();
  out->bounds_max_x = all_x.back();
  out->bounds_min_y = all_y.front();
  out->bounds_max_y = all_y.back();
  out->platform_count = (int)plat_spans.size();
  out->valid = true;
  return true;
}

// ---- Shared Canonical Melee Metadata Tables ----

namespace {
struct FighterMeta {
  const char* code;
  const char* slug;
  const char* colors;  // space-separated 2-letter Melee costume codes in retail order
};

constexpr FighterMeta kFighters[26] = {
  {"Ca", "captain_falcon", "Nr Gy Re Wh Gr Bu"},  // 0
  {"Dk", "donkey_kong",    "Nr Bk Re Bu Gr"},     // 1
  {"Fx", "fox",            "Nr Or La Gr"},        // 2
  {"Gw", "game_and_watch", "Nr"},                 // 3
  {"Kb", "kirby",          "Nr Ye Bu Re Gr Wh"},  // 4
  {"Kp", "bowser",         "Nr Re Bu Bk"},        // 5
  {"Lk", "link",           "Nr Re Bu Bk Wh"},     // 6
  {"Lg", "luigi",          "Nr Wh Aq Pi"},        // 7
  {"Mr", "mario",          "Nr Ye Bk Bu Gr"},     // 8
  {"Ms", "marth",          "Nr Re Gr Bk Wh"},     // 9
  {"Mt", "mewtwo",         "Nr Re Bu Gr"},        // 10
  {"Ns", "ness",           "Nr Ye Bu Gr"},        // 11
  {"Pe", "peach",          "Nr Ye Wh Bu Gr"},     // 12
  {"Pk", "pikachu",        "Nr Re Bu Gr"},        // 13
  {"Pp", "ice_climbers",   "Nr Gr Or Re"},        // 14
  {"Pr", "jigglypuff",     "Nr Re Bu Gr Ye"},     // 15
  {"Ss", "samus",          "Nr Pi Bk Gr La"},     // 16
  {"Ys", "yoshi",          "Nr Re Bu Ye Pi Aq"},  // 17
  {"Zd", "zelda",          "Nr Re Bu Gr Wh"},     // 18
  {"Sk", "sheik",          "Nr Re Bu Gr Wh"},     // 19
  {"Fc", "falco",          "Nr Re Bu Gr"},        // 20
  {"Cl", "young_link",     "Nr Re Bu Wh Bk"},     // 21
  {"Dr", "dr_mario",       "Nr Re Bu Gr Bk"},     // 22
  {"Fe", "roy",            "Nr Re Bu Gr Ye"},     // 23
  {"Pc", "pichu",          "Nr Re Bu Gr"},        // 24
  {"Gn", "ganondorf",      "Nr Re Bu Gr La"},     // 25
};

struct StageMeta {
  const char* dat;
  const char* slug;
};

constexpr StageMeta kStages[29] = {
  {"GrCs.dat",  "peachs_castle"},      // 0
  {"GrRc.dat",  "rainbow_cruise"},     // 1
  {"GrKg.dat",  "kongo_jungle"},       // 2
  {"GrGd.dat",  "jungle_japes"},       // 3
  {"GrGb.dat",  "great_bay"},          // 4
  {"GrSh.dat",  "hyrule_temple"},      // 5
  {"GrSt.dat",  "yoshis_story"},       // 6
  {"GrYt.dat",  "yoshis_island"},      // 7  (stkind 0x10, Yoshi series row)
  {"GrIz.dat",  "fountain_of_dreams"}, // 8
  {"GrGr.dat",  "green_greens"},       // 9  (stkind 0x11, Kirby series row)
  {"GrCn.dat",  "corneria"},           // 10
  {"GrVe.dat",  "venom"},              // 11
  {"GrZe.dat",  "brinstar"},           // 12
  {"GrKr.dat",  "brinstar_depths"},    // 13
  {"GrOt.dat",  "onett"},              // 14
  {"GrFs.dat",  "fourside"},           // 15
  {"GrMc.dat",  "mute_city"},          // 16
  {"GrBb.dat",  "big_blue"},           // 17
  {"GrPs.dat",  "pokemon_stadium"},    // 18
  {"GrPu.dat",  "poke_floats"},        // 19
  {"GrI1.dat",  "mushroom_kingdom"},   // 20
  {"GrI2.dat",  "mushroom_kingdom_2"}, // 21
  {"GrIm.dat",  "icicle_mountain"},    // 22
  {"GrFz.dat",  "flat_zone"},          // 23
  {"GrNBa.dat", "battlefield"},        // 24
  {"GrNLa.dat", "final_destination"},  // 25
  {"GrOp.dat",  "dream_land"},         // 26
  {"GrOy.dat",  "yoshis_island_64"},   // 27
  {"GrOk.dat",  "kongo_jungle_64"},    // 28
};
}  // namespace

const char* fighter_code(int ckind) {
  return (ckind >= 0 && ckind < 26) ? kFighters[ckind].code : nullptr;
}

const char* fighter_slug(int ckind) {
  return (ckind >= 0 && ckind < 26) ? kFighters[ckind].slug : nullptr;
}

std::string fighter_data_filename(int ckind) {
  if (ckind < 0 || ckind >= 26) return {};
  return std::string("Pl") + kFighters[ckind].code + ".dat";
}

std::string fighter_wait_anim_filename(int ckind) {
  if (ckind < 0 || ckind >= 26) return {};
  return std::string("Pl") + kFighters[ckind].code + "DViWaitAJ.dat";
}

std::string fighter_result_anim_filename(int ckind) {
  if (ckind < 0 || ckind >= 26) return {};
  // Ice Climbers share GmRstMPn.dat (Popo + Nana)
  if (ckind == 14) return "GmRstMPn.dat";
  return std::string("GmRstM") + kFighters[ckind].code + ".dat";
}

std::string fighter_costume_filename(int ckind, int costume) {
  if (ckind < 0 || ckind >= 26) return {};
  const FighterMeta& fm = kFighters[ckind];
  const size_t clen = std::strlen(fm.colors);
  const size_t at = (costume >= 0) ? (size_t)costume * 3u : 0u;
  const char* col = (at + 2u <= clen) ? (fm.colors + at) : "Nr";
  return std::string("Pl") + fm.code + std::string(col, 2) + ".dat";
}

std::string fighter_nana_costume_filename(int costume) {
  static constexpr const char* kNanaCols[4] = {"Nr", "Ye", "Aq", "Wh"};
  const int c = std::clamp(costume, 0, 3);
  return std::string("PlNn") + kNanaCols[c] + ".dat";
}

int fighter_costume_count(int ckind) {
  if (ckind < 0 || ckind >= 26) return 0;
  if (ckind == 3) return 4;  // Mr. Game & Watch shares PlGwNr.dat across 4 tinted costumes
  const size_t len = std::strlen(kFighters[ckind].colors);
  return (int)((len + 1u) / 3u);
}

const char* stage_dat_filename(int stage_icon_idx) {
  return (stage_icon_idx >= 0 && stage_icon_idx < 29) ? kStages[stage_icon_idx].dat : nullptr;
}

const char* stage_slug(int stage_icon_idx) {
  return (stage_icon_idx >= 0 && stage_icon_idx < 29) ? kStages[stage_icon_idx].slug : nullptr;
}

uint64_t stage_start_models(int stage_icon_idx) {
  // The map ids each stage's OnInit builds with Ground_GetStageGObj (decomp gr*.c), less the ones its
  // init or gobj setup hides at once. A model the ground code only brings in later is a background
  // change, a transformation or an event: Battlefield's model 3 is the white-ray tunnel its background
  // flies through between its backdrops 1, 2 and 4, so drawing every model put the tunnel over the
  // match's dark warp (model 1, the one the match opens on).
  auto bits = [](std::initializer_list<int> ids) {
    uint64_t m = 0;
    for (int id : ids) m |= 1ull << id;
    return m;
  };
  switch (stage_icon_idx) {
    case 0:  return bits({0, 3, 4, 6});              // Peach's Castle
    case 1:  return bits({0, 1, 2, 4, 5, 6});        // Rainbow Cruise (3: the scroll root, hidden)
    case 2:  return bits({0, 3, 4, 5, 6, 10});       // Kongo Jungle
    case 3:  return bits({0, 1, 2, 3, 4, 5, 6});     // Jungle Japes
    case 4:  return bits({0, 1, 2, 3, 4, 9, 10});    // Great Bay
    case 5:  return bits({0, 1, 2});                 // Hyrule Temple
    case 6:  return bits({0, 1, 2, 3});              // Yoshi's Story
    case 7:  return bits({0, 1});                    // Yoshi's Island
    case 8:  return bits({0, 1, 3});                 // Fountain of Dreams
    case 9:  return bits({0, 2, 4, 5, 6});           // Green Greens
    case 10: return bits({3, 4, 9, 11});             // Corneria (7, 8: the city that scrolls past, in front of the Great Fox)
    case 11: return bits({0, 4, 5, 7, 9});           // Venom
    case 12: return bits({0, 1, 4, 6, 8});           // Brinstar
    case 13: return bits({0, 2, 3});                 // Brinstar Depths (1, 4: built hidden)
    case 14: return bits({0, 2, 3, 4, 5});           // Onett
    case 15: return bits({0, 1, 2, 3, 4, 5, 6});     // Fourside
    case 16: return bits({0, 2, 29, 30});            // Mute City (29: the platform, 30: the track and city, 2: a car)
    case 17: return bits({0, 1, 2, 31, 33, 34, 35}); // Big Blue (32, 36: built hidden)
    case 18: return bits({0, 1, 2});                 // Pokemon Stadium (the transformations come later)
    case 19: return bits({0, 1, 4, 5});              // Poke Floats (+5: Venusaur, a float the match brings in)
    case 20: return bits({0, 3});                    // Mushroom Kingdom
    case 21: return bits({0, 2});                    // Mushroom Kingdom II
    case 22: return bits({0, 1, 8});                 // Icicle Mountain (one climb section of the six the match stacks, in its cliffs and clouds)
    case 23: return bits({0, 1, 2, 3, 4, 5, 6, 8});  // Flat Zone
    case 24: return bits({0, 1, 6});                 // Battlefield
    case 25: return bits({0, 1, 2, 3});              // Final Destination
    case 26: return bits({0, 1, 3, 4, 5, 6, 7, 8});  // Dream Land N64
    case 27: return bits({0, 1, 2, 3, 4, 5});        // Yoshi's Island N64
    case 28: return bits({0, 1, 2, 3});              // Kongo Jungle N64
    default: return ~0ull;
  }
}

}  // namespace host::hsd_render
