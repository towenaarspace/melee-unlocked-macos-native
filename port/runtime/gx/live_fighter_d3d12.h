// Direct3D 12 drawing of the Redesigned UI's live GPU fighters (live_fighter.h).
//
// Each slot draws its fighter into its own 4x MSAA RGBA8 + depth target: the mesh is pulled from
// structured buffers by vertex id and skinned by the frame's palette (LiveFighterAsset::
// evaluate_skin_matrices), and lit by a pixel shader that is the CPU rasterizer's cel_lite_broadcast
// look line for line (hemisphere ambient, soft-cel key, fill, Fresnel rim in the rim colour,
// per-material specular, the second texture's gloss / reflection / overlay, alpha cutout then blended
// translucency, G&W's flat unlit fill). A resolve pass averages the samples (premultiplied, as the
// rasterizer's box filter), darkens the contact creases from the depth (the rasterizer's 12-tap
// AO), draws G&W's paper-white silhouette edge, and writes straight alpha into the slot's RGBA8
// texture, which the overlay draws like any portrait. Textures are filtered by hand (the rasterizer's
// premultiplied bilinear with its clamp / repeat / mirror wrap) from one texel buffer per fighter, so
// a fighter needs no descriptors at all; only the resolve reads its two multisampled targets through
// this renderer's own small descriptor heap. Nothing here touches the game's frame or its state.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "live_fighter.h"

namespace gx::live_fighter {

namespace d3d12_detail {

inline const char* kMeshShader = R"(
cbuffer C : register(b0) {
  float4 eye; float4 right_; float4 up_; float4 fwd;
  float4 proj;      // sx, sy, A, B
  float4 key_v;     // view space; w rim_strength
  float4 fill_v;    // w spec_strength
  float4 rim_v;     // w exposure
  float4 up_v;      // w vertex base
  float4 key_rgb; float4 fill_rgb; float4 rim_rgb; float4 sky_amb; float4 gnd_amb;
};
struct Vtx { float3 pos; float3 nrm; float2 uv0; float2 uv1; float4 rgba; uint skin; uint material; };
struct Mat { float4 rgba; float4 spec; int tex0; int tex1; uint f0; uint f1; float blend; uint uvslot; uint flags; uint pad; };
struct Tex { int w; int h; uint off; uint wrap; float4 xf; };
StructuredBuffer<float4> Pal : register(t0);
StructuredBuffer<Vtx> Verts : register(t1);
StructuredBuffer<Mat> Mats : register(t2);
StructuredBuffer<Tex> Texs : register(t3);
StructuredBuffer<uint> Texels : register(t4);

struct VO {
  float4 pos : SV_Position;
  float3 vp : VPOS;
  float3 vn : VNRM;
  float2 uv0 : UVA;
  float2 uv1 : UVB;
  float4 col : COLOR0;
  nointerpolation uint mat : MATID;
};

VO VS(uint vid : SV_VertexID) {
  Vtx v = Verts[vid + (uint)up_v.w];
  uint b = v.skin * 6;
  float4 p4 = float4(v.pos, 1.0);
  float3 wp = float3(dot(Pal[b], p4), dot(Pal[b + 1], p4), dot(Pal[b + 2], p4));
  float3 wn = float3(dot(Pal[b + 3].xyz, v.nrm), dot(Pal[b + 4].xyz, v.nrm), dot(Pal[b + 5].xyz, v.nrm));
  float3 d = wp - eye.xyz;
  VO o;
  o.vp = float3(dot(d, right_.xyz), dot(d, up_.xyz), dot(d, fwd.xyz));
  float3 vn = float3(dot(wn, right_.xyz), dot(wn, up_.xyz), dot(wn, fwd.xyz));
  o.vn = vn * rsqrt(max(dot(vn, vn), 1e-20));
  o.pos = float4(o.vp.x * proj.x, o.vp.y * proj.y, o.vp.z * proj.z + proj.w, o.vp.z);
  o.uv0 = v.uv0;
  o.uv1 = v.uv1;
  o.col = v.rgba;
  o.mat = v.material;
  return o;
}

float wrap_coord(float t, uint mode) {
  if (mode == 1) return t - floor(t);
  if (mode == 2) { float p = t - 2.0 * floor(t * 0.5); return p > 1.0 ? 2.0 - p : p; }
  return saturate(t);
}
int idx_coord(int i, int n, uint mode) {
  if (mode == 1) { int r = i % n; return r < 0 ? r + n : r; }
  if (mode == 2) { int p = i % (2 * n); if (p < 0) p += 2 * n; return p >= n ? (2 * n - 1 - p) : p; }
  return clamp(i, 0, n - 1);
}
float4 texel(Tex t, int x, int y) {
  uint c = Texels[t.off + (uint)(y * t.w + x)];
  return float4(c & 255, (c >> 8) & 255, (c >> 16) & 255, c >> 24) * (1.0 / 255.0);
}
// The rasterizer's sample_bilinear: premultiplied bilinear, straight result
float4 sample_tex(int ti, float2 uv) {
  Tex t = Texs[ti];
  uint wu_m = t.wrap & 255, wv_m = (t.wrap >> 8) & 255;
  float wu = wrap_coord(uv.x * t.xf.x + t.xf.z, wu_m);
  float wv = wrap_coord(uv.y * t.xf.y + t.xf.w, wv_m);
  float fx = wu * t.w - 0.5, fy = wv * t.h - 0.5;
  int ix0 = (int)floor(fx), iy0 = (int)floor(fy);
  float tx = fx - ix0, ty = fy - iy0;
  int x0 = idx_coord(ix0, t.w, wu_m), x1 = idx_coord(ix0 + 1, t.w, wu_m);
  int y0 = idx_coord(iy0, t.h, wv_m), y1 = idx_coord(iy0 + 1, t.h, wv_m);
  float4 p00 = texel(t, x0, y0), p10 = texel(t, x1, y0), p01 = texel(t, x0, y1), p11 = texel(t, x1, y1);
  float w00 = (1 - tx) * (1 - ty), w10 = tx * (1 - ty), w01 = (1 - tx) * ty, w11 = tx * ty;
  float a = w00 * p00.a + w10 * p10.a + w01 * p01.a + w11 * p11.a;
  float3 pm = w00 * p00.rgb * p00.a + w10 * p10.rgb * p10.a + w01 * p01.rgb * p01.a + w11 * p11.rgb * p11.a;
  return a > 1e-4 ? float4(saturate(pm / a), a) : float4(0, 0, 0, a);
}
float soft_shoulder(float c) { return c <= 0.82 ? max(0.0, c) : 0.82 + 0.18 * tanh((c - 0.82) / 0.34); }

float4 shade(VO i, bool trans_pass, bool front) {
  uint mid = i.mat & 0x7FFFFFFF;
  Mat m = Mats[mid];
  if (m.flags & (front ? 0x4000u : 0x8000u)) discard;
  bool unlit = (m.flags & 1) != 0, emissive = (m.flags & 2) != 0;
  bool refl0 = (m.f0 & 15) == 1, refl1 = (m.f1 & 15) == 1;
  float3 N = float3(0, 0, 1), V = float3(0, 0, 1);
  if (!unlit || refl0 || refl1 || emissive) {
    if (i.mat & 0x80000000) N = normalize(cross(ddx(i.vp), ddy(i.vp)));   // no vertex normals: the face's
    else N = normalize(i.vn);
    V = normalize(-i.vp);
    if (dot(N, V) < 0.0) N = -N;
  }
  float3 base = m.rgba.rgb * i.col.rgb;
  float alpha = m.rgba.a * i.col.a;
  if (m.tex0 >= 0) {
    float2 uv = refl0 ? float2(0.5 + 0.48 * N.x, 0.5 - 0.48 * N.y) : i.uv0;
    float4 ts = sample_tex(m.tex0, uv);
    alpha *= ts.a;
    base *= ts.rgb;
  }
  if (!trans_pass) { if (alpha < 0.45) discard; alpha = 1.0; }
  else if (alpha < 0.02) discard;

  float multi_spec_boost = 0.0;
  float3 multi_env = 0;
  if (m.tex1 >= 0) {
    float2 uv2 = refl1 ? float2(0.5 + 0.48 * N.x, 0.5 - 0.48 * N.y) : (m.uvslot == 1 ? i.uv1 : i.uv0);
    float4 ts2 = sample_tex(m.tex1, uv2);
    uint lm = m.f1 & 0xF0, cm = (m.f1 >> 16) & 15;
    float bl = m.blend;
    if ((lm & 0x20) || (lm & 0x80) || refl1) {
      float luma2 = dot(ts2.rgb, float3(0.299, 0.587, 0.114));
      float ndv2 = saturate(dot(N, V));
      float fr2 = 0.30 + 0.70 * pow(1.0 - ndv2, 2.0);
      if (refl1 || cm == 7) multi_env = ts2.rgb * bl * 0.45 * fr2;
      else { multi_spec_boost = luma2 * bl * 0.42; multi_env = ts2.rgb * bl * 0.16 * fr2; }
    } else if (lm & 0x10) {
      if (cm == 3) { float k = bl * ts2.a; base = base * (1.0 - k) + ts2.rgb * k; }
      else if (cm == 7) base = min(1.0, base + ts2.rgb * bl);
      else if (cm == 4) base *= (1.0 - bl) + ts2.rgb * bl;
    }
  }
  float3 outc = base;
  if (unlit) {
    if (emissive) {
      float ndv_e = saturate(dot(N, V));
      float sheen = 0.96 + 0.34 * pow(1.0 - ndv_e, 1.4);
      outc = saturate(base * sheen + multi_env);
    }
  } else {
    float hemi = saturate(0.5 + 0.5 * dot(N, up_v.xyz));
    float3 l = gnd_amb.rgb + (sky_amb.rgb - gnd_amb.rgb) * hemi;
    float ndl_k = dot(N, key_v.xyz);
    float u_cel = saturate((ndl_k + 0.14) / 0.42);
    float cel_step = u_cel * u_cel * (3.0 - 2.0 * u_cel);
    float hl = saturate(ndl_k * 0.50 + 0.50);
    l += key_rgb.rgb * (0.58 * cel_step + 0.42 * hl * hl);
    l += fill_rgb.rgb * saturate(dot(N, fill_v.xyz) * 0.55 + 0.45);
    float ndv = saturate(dot(N, V));
    float rim = pow(1.0 - ndv, 2.3) * saturate(dot(N, rim_v.xyz) * 0.55 + 0.58) * key_v.w;
    float3 spec = 0;
    float spec_luma = dot(m.spec.rgb, float3(0.299, 0.587, 0.114));
    if (spec_luma > 0.02 || multi_spec_boost > 0.01) {
      float3 H = normalize(key_v.xyz + V);
      float exp_s = clamp(m.spec.w * 0.45, 12.0, 72.0);
      float spec_raw = pow(max(0.0, dot(N, H)), exp_s);
      float spec_cel = 0.55 * spec_raw + 0.45 * saturate((spec_raw - 0.18) * 2.2);
      float3 sc = spec_luma > 0.02 ? m.spec.rgb : float3(0.85, 0.88, 0.95);
      spec = spec_cel * sc * (fill_v.w + multi_spec_boost);
    }
    float bluma = dot(base, float3(0.299, 0.587, 0.114));
    float3 vib = saturate(bluma + (base - bluma) * 1.12);
    outc = (vib * l + rim_rgb.rgb * rim * (0.45 + 0.55 * vib) + spec + multi_env) * rim_v.w;
    outc = float3(soft_shoulder(outc.r), soft_shoulder(outc.g), soft_shoulder(outc.b));
  }
  // 8-bit, as the rasterizer stores each pass
  outc = saturate(outc);
  return float4(outc * alpha, alpha);   // premultiplied
}

float4 PS_Opaque(VO i, bool front : SV_IsFrontFace) : SV_Target { return shade(i, false, front); }
// Triangles whose alpha can never fall under the cutout (prepare): depth tested and written before
// the shading, so hidden fragments are never shaded
[earlydepthstencil] float4 PS_OpaqueEarly(VO i) : SV_Target { return shade(i, false, true); }
float4 PS_Trans(VO i, bool front : SV_IsFrontFace) : SV_Target { return shade(i, true, front); }
)";

inline const char* kResolveShader = R"(
Texture2DMS<float4> Col : register(t0);
Texture2DMS<float> Dep : register(t1);
Texture2D<float2> Aux : register(t2);    // per pixel: the nearest sample's depth, the coverage (AuxPS)
SamplerState Pt : register(s0);          // border: depth 0, coverage 0 (outside the picture)
cbuffer P : register(b0) {
  float w, h, ao_strength, ao_rad;
  float zn, zf, outline_px, outline_on;
  float orr, org, orb, samples;
  float translucent, paper_white, pad1, pad2;
};
#define NS 4
static const float2 kVogel[12] = {
  float2( 0.2041,  0.0000), float2(-0.2602,  0.2389), float2( 0.0394, -0.4547),
  float2( 0.3694,  0.3917), float2(-0.5944, -0.0684), float2( 0.4272, -0.5179),
  float2(-0.0029,  0.7360), float2(-0.5439, -0.5797), float2( 0.8180,  0.1945),
  float2(-0.6331,  0.6085), float2( 0.0970, -0.9222), float2( 0.6299,  0.7286)};
float viewz(float d) { return zn * zf / (zf - d * (zf - zn)); }
float4 VS(uint id : SV_VertexID) : SV_Position {
  float2 t = float2((id << 1) & 2, id & 2);
  return float4(t * float2(2, -2) + float2(-1, 1), 0, 1);
}
// First pass: each pixel's samples read once, for the taps of the second (the AO's neighbours'
// nearest depth, the G&W edge's neighbours' coverage)
float2 AuxPS(float4 pos : SV_Position) : SV_Target {
  int2 p = int2(pos.xy);
  float dmin = 1.0, fg = 0.0;
  [unroll] for (int s = 0; s < NS; ++s) {
    float d = Dep.Load(p, s);
    dmin = min(dmin, d);
    fg += d < 1.0 ? 1.0 : 0.0;
  }
  return float2(dmin, fg * (1.0 / NS));
}
float4 PS(float4 pos : SV_Position) : SV_Target {
  int2 p = int2(pos.xy);
  // Each sample's depth once: which samples are the figure's
  float dep[NS];
  float dmin = 1.0, fg = 0.0;
  [unroll] for (int s = 0; s < NS; ++s) {
    dep[s] = Dep.Load(p, s);
    dmin = min(dmin, dep[s]);
    fg += dep[s] < 1.0 ? 1.0 : 0.0;
  }
  // Nothing drawn here (no opaque sample, no translucent layer, no edge to draw): empty
  if (fg == 0.0 && translucent < 0.5 && outline_on < 0.5) return float4(0, 0, 0, 0);
  // Contact AO from the nearest foreground sample's depth (the rasterizer's 12 Vogel taps)
  float ao = 1.0;
  if (dmin < 1.0 && ao_strength > 0.001) {
    float z = viewz(dmin);
    float bias = z * 0.0045, range = z * 0.085;
    uint hh = ((uint)p.x * 73856093u) ^ ((uint)p.y * 19349663u);
    float ang = (float)(hh & 255u) * (6.28318530718 / 256.0);
    float ca = cos(ang), sa = sin(ang);
    float occ = 0.0;
    [unroll] for (int k = 0; k < 12; ++k) {
      float2 o = float2(kVogel[k].x * ca - kVogel[k].y * sa, kVogel[k].x * sa + kVogel[k].y * ca) * ao_rad;
      int2 q = p + int2(round(o));
      if (q.x < 0 || q.y < 0 || q.x >= (int)w || q.y >= (int)h) continue;
      float nd = Aux.Load(int3(q, 0)).x;
      if (nd >= 1.0) continue;
      float dz = z - viewz(nd);
      if (dz > bias && dz < range) { float wq = 1.0 - dz / range; occ += wq * wq; }
    }
    ao = clamp(1.0 - ao_strength * (occ / 7.5), 0.68, 1.0);
  }
  float4 acc = 0;
  [unroll] for (int s3 = 0; s3 < NS; ++s3) {
    float4 c = Col.Load(p, s3);
    if (dep[s3] < 1.0) c.rgb *= ao;
    acc += c;
  }
  acc *= (1.0 / NS);
  float3 rgb = acc.a > 1e-4 ? acc.rgb / acc.a : float3(0, 0, 0);
  float a = acc.a;
  float self_c = fg * (1.0 / NS);
  if (outline_on > 0.5 && self_c < 0.99) {
    // The rasterizer's silhouette edge (G&W): coverage dilated outwards (up to 4.65 px: the 11 x 11
    // pixels around, four at a time), composited under the figure
    float rad = clamp(outline_px, 0.5, 4.0);
    float reach = rad + 0.65;
    float2 inv = float2(1.0 / w, 1.0 / h);
    float max_cov = 0.0;
    [unroll] for (int by = 0; by < 6; ++by) {
      [unroll] for (int bx = 0; bx < 6; ++bx) {
        int ox = -5 + 2 * bx, oy = -5 + 2 * by;
        float4 c = Aux.GatherGreen(Pt, (float2(p + int2(ox, oy)) + 1.0) * inv);
        // w (ox, oy), z (ox + 1, oy), x (ox, oy + 1), y (ox + 1, oy + 1)
        float4 d = float4(sqrt((float)(ox * ox + (oy + 1) * (oy + 1))), sqrt((float)((ox + 1) * (ox + 1) + (oy + 1) * (oy + 1))),
                          sqrt((float)((ox + 1) * (ox + 1) + oy * oy)), sqrt((float)(ox * ox + oy * oy)));
        float4 wt = saturate((reach - d) / 0.85);
        float4 v = c * wt;
        max_cov = max(max_cov, max(max(v.x, v.y), max(v.z, v.w)));
      }
    }
    float ring = saturate(max_cov * (1.0 - self_c));
    if (ring > 0.01) {
      float tot = a + ring * (1.0 - a);
      if (tot > 1e-4) { rgb = (rgb * a + float3(orr, org, orb) * ring * (1.0 - a)) / tot; a = tot; }
    }
  }
  // The overlay consumes PQ in HDR10. Convert the straight RGB once, preserving coverage.
  if (paper_white > 0.0) {
    float3 c = saturate(rgb);
    float3 l = c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
    const float3x3 to2020 = {0.6274, 0.3293, 0.0433, 0.0691, 0.9195, 0.0114, 0.0164, 0.0880, 0.8956};
    float3 p = pow(mul(to2020, l) * (paper_white / 10000.0), 0.1593017578125);
    rgb = pow((0.8359375 + 18.8515625 * p) / (1.0 + 18.6875 * p), 78.84375);
  }
  return float4(rgb, a);
}
)";

struct alignas(16) MeshConstants {
  float eye[4], right[4], up[4], fwd[4];
  float proj[4];
  float key_v[4], fill_v[4], rim_v[4], up_v[4];
  float key_rgb[4], fill_rgb[4], rim_rgb[4], sky_amb[4], gnd_amb[4];
};
static_assert(sizeof(MeshConstants) == 14 * 16, "mesh constants");

struct ResolveConstants {
  float w, h, ao_strength, ao_rad;
  float zn, zf, outline_px, outline_on;
  float orr, org, orb, samples;
  float translucent, paper_white, pad1, pad2;
};
static_assert(sizeof(ResolveConstants) == 64, "resolve constants");

inline void set3(float* d, const float* s, float w = 0.0f) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = w; }

// The pixels of a w x h picture the posed figure can cover: each skinning matrix's vertex box
// (`boxes`, 6 floats each) moved by its matrix (`pal`, 24 floats each) and projected as the vertex
// shader does, all eight corners, joined and widened by `margin`. False when there are no bounds
// (no boxes, a corner at or behind the eye): the whole picture then.
inline bool figure_rect(const std::vector<float>& boxes, const float* pal, int np, const MeshConstants& mc, int w,
                        int h, int margin, D3D12_RECT* out) {
  if (boxes.size() < (size_t)np * 6u || np <= 0) return false;
  float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
  bool any = false;
  for (int s = 0; s < np; ++s) {
    const float* b = &boxes[(size_t)s * 6u];
    if (b[0] > b[3]) continue;   // no vertex uses this matrix
    const float* m = pal + (size_t)s * 24u;
    for (int c = 0; c < 8; ++c) {
      const float p[3] = {(c & 1) ? b[3] : b[0], (c & 2) ? b[4] : b[1], (c & 4) ? b[5] : b[2]};
      float d[3];
      for (int r = 0; r < 3; ++r) d[r] = m[r * 4] * p[0] + m[r * 4 + 1] * p[1] + m[r * 4 + 2] * p[2] + m[r * 4 + 3] - mc.eye[r];
      const float vx = d[0] * mc.right[0] + d[1] * mc.right[1] + d[2] * mc.right[2];
      const float vy = d[0] * mc.up[0] + d[1] * mc.up[1] + d[2] * mc.up[2];
      const float vz = d[0] * mc.fwd[0] + d[1] * mc.fwd[1] + d[2] * mc.fwd[2];
      if (!(vz > 1e-3f)) return false;
      const float px = (vx * mc.proj[0] / vz * 0.5f + 0.5f) * (float)w;
      const float py = (0.5f - vy * mc.proj[1] / vz * 0.5f) * (float)h;
      x0 = std::min(x0, px); x1 = std::max(x1, px);
      y0 = std::min(y0, py); y1 = std::max(y1, py);
      any = true;
    }
  }
  if (!any) {
    *out = D3D12_RECT{0, 0, 0, 0};
    return true;
  }
  out->left = (LONG)std::clamp((int)std::floor(x0) - margin, 0, w);
  out->top = (LONG)std::clamp((int)std::floor(y0) - margin, 0, h);
  out->right = (LONG)std::clamp((int)std::ceil(x1) + margin, 0, w);
  out->bottom = (LONG)std::clamp((int)std::ceil(y1) + margin, 0, h);
  return true;
}
inline void dir_to_view(const host::hsd_render::LiveFighterShading& sh, const float* d, float* out, float w) {
  float v[3] = {d[0] * sh.right[0] + d[1] * sh.right[1] + d[2] * sh.right[2],
                d[0] * sh.up[0] + d[1] * sh.up[1] + d[2] * sh.up[2],
                d[0] * sh.forward[0] + d[1] * sh.forward[1] + d[2] * sh.forward[2]};
  const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
  if (l > 1e-12f) { v[0] /= l; v[1] /= l; v[2] /= l; }
  out[0] = v[0]; out[1] = v[1]; out[2] = v[2]; out[3] = w;
}

// The renderer's own thread for the work that must not land on the presentation thread: making a
// slot's targets (three committed textures, 1.5 to 3 ms) and letting go of video memory (releasing
// a fighter's buffers or a slot's old targets costs as much). Jobs run in order; never destroyed
// (the detached thread may outlive static teardown).
class Background {
 public:
  static Background& get() {
    static Background* b = new Background();
    return *b;
  }
  void post(std::function<void()> job) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!started_) {
      started_ = true;
      std::thread([this] { run(); }).detach();
    }
    jobs_.push_back(std::move(job));
    cv_.notify_one();
  }
  // The last reference to `p` goes on this thread.
  template <class T>
  void release(T p) {
    if (!p) return;
    auto held = std::make_shared<T>(std::move(p));
    post([held]() mutable { held->Reset(); });
  }
  void release_shared(std::shared_ptr<void> p) {
    if (!p) return;
    post([held = std::move(p)]() mutable { held.reset(); });
  }

 private:
  void run() {
    for (;;) {
      std::function<void()> job;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [&] { return !jobs_.empty(); });
        job = std::move(jobs_.front());
        jobs_.pop_front();
      }
      job();
      job = nullptr;   // whatever the job held goes here, on this thread
    }
  }
  std::mutex mutex_;
  std::condition_variable cv_;
  std::deque<std::function<void()>> jobs_;
  bool started_ = false;
};

// A new slot's targets take their first clears here, on the background thread, before the slot gets
// them: the driver's first use of a fresh 4x color or depth surface costs a quarter of a millisecond
// of the recording thread (measured in the first Clear*View of a new fighter's door), which this
// moves off the presentation thread. Its own direct queue, used by the one background thread only.
class TargetWarmer {
 public:
  bool init(ID3D12Device* device) {
    D3D12_COMMAND_QUEUE_DESC cq{};
    cq.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    D3D12_DESCRIPTOR_HEAP_DESC rh{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 3, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    D3D12_DESCRIPTOR_HEAP_DESC dh{D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    ok_ = SUCCEEDED(device->CreateCommandQueue(&cq, IID_PPV_ARGS(&queue_))) &&
          SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc_))) &&
          SUCCEEDED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc_.Get(), nullptr, IID_PPV_ARGS(&list_))) &&
          SUCCEEDED(list_->Close()) && SUCCEEDED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_))) &&
          SUCCEEDED(device->CreateDescriptorHeap(&rh, IID_PPV_ARGS(&rtv_))) &&
          SUCCEEDED(device->CreateDescriptorHeap(&dh, IID_PPV_ARGS(&dsv_))) &&
          (event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr)) != nullptr;
    rtv_size_ = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    return ok_;
  }
  ~TargetWarmer() {
    if (event_) CloseHandle(event_);
  }
  // Clears the four surfaces (left in the pixel-shader-resource state they were made in) and waits
  // for the GPU. False when anything failed: the targets are still good, only not warmed.
  bool warm(ID3D12Device* device, ID3D12Resource* color, ID3D12Resource* depth, ID3D12Resource* fin, ID3D12Resource* aux) {
    if (!ok_ || !color || !depth || !fin || !aux) return false;
    if (FAILED(alloc_->Reset()) || FAILED(list_->Reset(alloc_.Get(), nullptr))) return ok_ = false;
    ID3D12Resource* rts[3] = {color, fin, aux};
    D3D12_RESOURCE_BARRIER b[4]{};
    for (int k = 0; k < 4; ++k) {
      b[k].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
      b[k].Transition = {k < 3 ? rts[k] : depth, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                         D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                         k < 3 ? D3D12_RESOURCE_STATE_RENDER_TARGET : D3D12_RESOURCE_STATE_DEPTH_WRITE};
    }
    list_->ResourceBarrier(4, b);
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtv_->GetCPUDescriptorHandleForHeapStart();
    const float zero[4] = {0, 0, 0, 0}, far_empty[4] = {1, 0, 0, 0};
    for (int k = 0; k < 3; ++k) {
      D3D12_CPU_DESCRIPTOR_HANDLE h = rtv;
      h.ptr += (SIZE_T)k * rtv_size_;
      device->CreateRenderTargetView(rts[k], nullptr, h);
      list_->ClearRenderTargetView(h, k == 2 ? far_empty : zero, 0, nullptr);
    }
    D3D12_DEPTH_STENCIL_VIEW_DESC dv{};
    dv.Format = DXGI_FORMAT_D32_FLOAT;
    dv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DMS;
    const D3D12_CPU_DESCRIPTOR_HANDLE dsv = dsv_->GetCPUDescriptorHandleForHeapStart();
    device->CreateDepthStencilView(depth, &dv, dsv);
    list_->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
    for (auto& x : b) std::swap(x.Transition.StateBefore, x.Transition.StateAfter);
    list_->ResourceBarrier(4, b);
    if (FAILED(list_->Close())) return ok_ = false;
    ID3D12CommandList* lists[] = {list_.Get()};
    queue_->ExecuteCommandLists(1, lists);
    const uint64_t v = ++fence_value_;
    if (FAILED(queue_->Signal(fence_.Get(), v))) return ok_ = false;
    if (fence_->GetCompletedValue() < v && SUCCEEDED(fence_->SetEventOnCompletion(v, event_))) WaitForSingleObject(event_, 10000);
    if (fence_->GetCompletedValue() < v) ok_ = false;   // the list may still be in use: never reset again
    return ok_;
  }

 private:
  Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue_;
  Microsoft::WRL::ComPtr<ID3D12CommandAllocator> alloc_;
  Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> list_;
  Microsoft::WRL::ComPtr<ID3D12Fence> fence_;
  Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtv_, dsv_;
  HANDLE event_ = nullptr;
  UINT rtv_size_ = 0;
  uint64_t fence_value_ = 0;
  bool ok_ = false;
};

}  // namespace d3d12_detail

// One fighter's buffers on the GPU: vertices, materials, texture table and texels in one buffer,
// filled on the worker (an upload copy, copied into video memory there on the renderer's copy
// queue). Its memory is given back on the background thread.
struct D3D12Asset {
  Microsoft::WRL::ComPtr<ID3D12Resource> buffer;    // default heap
  Microsoft::WRL::ComPtr<ID3D12Resource> staging;   // upload heap, until the copy (worker or first draw)
  uint64_t size = 0;
  uint64_t off_vertices = 0, off_materials = 0, off_textures = 0, off_texels = 0;
  uint32_t opaque_vertices = 0, vertices = 0;
  uint32_t solid_vertices = 0;   // of the opaque ones, first: those no cutout can discard (early depth)
  bool copied = false;
  bool drawn = false;   // drawn once (the budget line counts first draws)
  // Per skinning matrix, the box of the vertices it moves (min xyz, max xyz; empty: min > max): the
  // posed figure's bounds on the picture, so the resolve covers only that part of the target
  std::vector<float> skin_boxes;
  ~D3D12Asset() {
    d3d12_detail::Background::get().release(std::move(buffer));
    d3d12_detail::Background::get().release(std::move(staging));
  }
};

class D3D12Renderer {
 public:
  static constexpr int kSamples = 4;
  static constexpr int kMaxFrames = 4;
  static constexpr int kStamps = 3;   // timestamps a frame: start, mesh pass done, resolve done

  D3D12Renderer() = default;
  D3D12Renderer(const D3D12Renderer&) = delete;
  D3D12Renderer& operator=(const D3D12Renderer&) = delete;
  ~D3D12Renderer() {
    if (copy_event_) CloseHandle(copy_event_);
  }
  static constexpr uint64_t kPaletteBytes = 1024ull * 96ull;   // 1024 skinning matrices a slot

  bool init(ID3D12Device* device, int frames_in_flight) {
    using Microsoft::WRL::ComPtr;
    device_ = device;
    frames_ = std::clamp(frames_in_flight, 1, kMaxFrames);
    if (!device_) return false;
    D3D12_FEATURE_DATA_D3D12_OPTIONS o{};
    // Mesh pass: CBV, five SRVs (root descriptors), and the vertex base as a root constant
    D3D12_ROOT_PARAMETER rp[6]{};
    rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    rp[0].Descriptor.ShaderRegister = 0;
    rp[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    for (int i = 0; i < 5; ++i) {
      rp[1 + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
      rp[1 + i].Descriptor.ShaderRegister = (UINT)i;
      rp[1 + i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    }
    (void)o;
    D3D12_ROOT_SIGNATURE_DESC rd{};
    rd.NumParameters = 6;
    rd.pParameters = rp;
    if (!make_root(rd, &mesh_root_)) return fail("mesh root signature");
    // Resolve: a table of the two multisampled targets and 12 constants
    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 3, 0, 0, 0};
    D3D12_ROOT_PARAMETER rq[2]{};
    rq[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rq[0].DescriptorTable.NumDescriptorRanges = 1;
    rq[0].DescriptorTable.pDescriptorRanges = &range;
    rq[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    rq[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    rq[1].Constants.Num32BitValues = sizeof(d3d12_detail::ResolveConstants) / 4;
    rq[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC ss{};
    ss.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
    ss.AddressU = ss.AddressV = ss.AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    ss.BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
    ss.MaxLOD = D3D12_FLOAT32_MAX;
    ss.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rd2{};
    rd2.NumParameters = 2;
    rd2.pParameters = rq;
    rd2.NumStaticSamplers = 1;
    rd2.pStaticSamplers = &ss;
    if (!make_root(rd2, &resolve_root_)) return fail("resolve root signature");

    ComPtr<ID3DBlob> vs, ps_o, ps_oe, ps_t, rvs, rps, aps;
    if (!compile(d3d12_detail::kMeshShader, "VS", "vs_5_0", &vs) || !compile(d3d12_detail::kMeshShader, "PS_Opaque", "ps_5_0", &ps_o) ||
        !compile(d3d12_detail::kMeshShader, "PS_Trans", "ps_5_0", &ps_t) ||
        !compile(d3d12_detail::kMeshShader, "PS_OpaqueEarly", "ps_5_0", &ps_oe) ||
        !compile(d3d12_detail::kResolveShader, "VS", "vs_5_0", &rvs) || !compile(d3d12_detail::kResolveShader, "PS", "ps_5_0", &rps) ||
        !compile(d3d12_detail::kResolveShader, "AuxPS", "ps_5_0", &aps)) {
      return fail("shader compile");
    }
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
    pd.pRootSignature = mesh_root_.Get();
    pd.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
    pd.PS = {ps_o->GetBufferPointer(), ps_o->GetBufferSize()};
    pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pd.SampleMask = 0xFFFFFFFFu;
    pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pd.RasterizerState.DepthClipEnable = TRUE;
    pd.RasterizerState.MultisampleEnable = TRUE;
    pd.DepthStencilState.DepthEnable = TRUE;
    pd.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    pd.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
    pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pd.NumRenderTargets = 1;
    pd.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    pd.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    pd.SampleDesc.Count = kSamples;
    if (FAILED(device_->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&pso_opaque_)))) return fail("opaque pipeline");
    pd.PS = {ps_oe->GetBufferPointer(), ps_oe->GetBufferSize()};
    if (FAILED(device_->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&pso_opaque_early_)))) return fail("early opaque pipeline");
    pd.PS = {ps_t->GetBufferPointer(), ps_t->GetBufferSize()};
    pd.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    auto& bt = pd.BlendState.RenderTarget[0];
    bt.BlendEnable = TRUE;
    bt.SrcBlend = D3D12_BLEND_ONE;
    bt.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    bt.BlendOp = D3D12_BLEND_OP_ADD;
    bt.SrcBlendAlpha = D3D12_BLEND_ONE;
    bt.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    bt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    if (FAILED(device_->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&pso_trans_)))) return fail("translucent pipeline");
    D3D12_GRAPHICS_PIPELINE_STATE_DESC rpd{};
    rpd.pRootSignature = resolve_root_.Get();
    rpd.VS = {rvs->GetBufferPointer(), rvs->GetBufferSize()};
    rpd.PS = {rps->GetBufferPointer(), rps->GetBufferSize()};
    rpd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    rpd.SampleMask = 0xFFFFFFFFu;
    rpd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    rpd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    rpd.RasterizerState.DepthClipEnable = TRUE;
    rpd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    rpd.NumRenderTargets = 1;
    rpd.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    rpd.SampleDesc.Count = 1;
    if (FAILED(device_->CreateGraphicsPipelineState(&rpd, IID_PPV_ARGS(&pso_resolve_)))) return fail("resolve pipeline");
    rpd.PS = {aps->GetBufferPointer(), aps->GetBufferSize()};
    rpd.RTVFormats[0] = DXGI_FORMAT_R32G32_FLOAT;
    if (FAILED(device_->CreateGraphicsPipelineState(&rpd, IID_PPV_ARGS(&pso_aux_)))) return fail("resolve taps pipeline");

    D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 3 * kSlots, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    if (FAILED(device_->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&rtv_heap_)))) return fail("rtv heap");
    hd = {D3D12_DESCRIPTOR_HEAP_TYPE_DSV, kSlots, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    if (FAILED(device_->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&dsv_heap_)))) return fail("dsv heap");
    // The resolve's views: kept in a CPU heap (written when a target is made) and copied each frame
    // into that frame's part of the shader-visible heap, so a new target never rewrites a view a
    // frame still in flight reads
    hd = {D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 3 * kSlots, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    if (FAILED(device_->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&srv_cpu_heap_)))) return fail("srv cpu heap");
    hd = {D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, (UINT)(3 * kSlots * frames_), D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
    if (FAILED(device_->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&srv_heap_)))) return fail("srv heap");
    // The worker's copies of new fighters into video memory: its own copy queue, waited on there
    D3D12_COMMAND_QUEUE_DESC cq{};
    cq.Type = D3D12_COMMAND_LIST_TYPE_COPY;
    if (SUCCEEDED(device_->CreateCommandQueue(&cq, IID_PPV_ARGS(&copy_queue_))) &&
        SUCCEEDED(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COPY, IID_PPV_ARGS(&copy_alloc_))) &&
        SUCCEEDED(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_COPY, copy_alloc_.Get(), nullptr,
                                             IID_PPV_ARGS(&copy_list_))) &&
        SUCCEEDED(copy_list_->Close()) &&
        SUCCEEDED(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&copy_fence_))) &&
        (copy_event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr)) != nullptr) {
      copy_ready_ = true;
    } else {
      copy_queue_.Reset();   // the first draw copies instead
    }
    warmer_ = std::make_shared<d3d12_detail::TargetWarmer>();
    if (!warmer_->init(device_.Get())) warmer_.reset();   // new targets are then first cleared by their first draw
    rtv_size_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    dsv_size_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    srv_size_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    // Per frame in flight: every slot's palette and constants
    ring_per_frame_ = (uint64_t)kSlots * (kPaletteBytes + 3 * 256ull);   // a palette and three constant blocks a slot
    if (!make_buffer(D3D12_HEAP_TYPE_UPLOAD, ring_per_frame_ * (uint64_t)frames_, D3D12_RESOURCE_STATE_GENERIC_READ, &ring_)) {
      return fail("upload ring");
    }
    D3D12_RANGE none{0, 0};
    if (FAILED(ring_->Map(0, &none, (void**)&ring_ptr_))) return fail("upload ring map");
    // GPU time of the whole live pass and of its mesh part (three timestamps a frame in flight)
    D3D12_QUERY_HEAP_DESC qd{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, (UINT)(kStamps * frames_), 0};
    if (SUCCEEDED(device_->CreateQueryHeap(&qd, IID_PPV_ARGS(&query_heap_)))) {
      if (!make_buffer(D3D12_HEAP_TYPE_READBACK, 8ull * kStamps * (uint64_t)frames_, D3D12_RESOURCE_STATE_COPY_DEST, &query_rb_)) {
        query_heap_.Reset();
      }
    }
    ready_ = true;
    return true;
  }

  bool ready() const { return ready_; }
  // Tests: the resolve covers the whole target (false) or only the posed figure's bounds (true).
  void set_resolve_bounds(bool on) { resolve_bounds_ = on; }

  // The worker's preparation of an asset (any thread: the device is free-threaded).
  std::shared_ptr<void> prepare(const Asset& a) const {
    // Nothing to draw, or more skinning matrices than a slot's palette holds: no buffers (the still
    // portrait shows; render would skip it every frame)
    if (!ready_ || a.vertices().empty() || a.palette_size() > (int)(kPaletteBytes / 96ull)) return nullptr;
    auto g = std::make_shared<D3D12Asset>();
    auto align = [](uint64_t v) { return (v + 255ull) & ~255ull; };
    g->off_vertices = 0;
    g->off_materials = align(a.vertices().size() * sizeof(host::hsd_render::LiveFighterVertex));
    g->off_textures = align(g->off_materials + std::max<size_t>(1, a.materials().size()) * sizeof(host::hsd_render::LiveFighterMaterial));
    g->off_texels = align(g->off_textures + std::max<size_t>(1, a.textures().size()) * sizeof(host::hsd_render::LiveFighterTexture));
    g->size = align(g->off_texels + a.texels().size() * 4u);
    g->vertices = (uint32_t)a.vertices().size();
    g->opaque_vertices = a.opaque_vertex_count();
    g->skin_boxes.assign((size_t)std::max(0, a.palette_size()) * 6u, 0.0f);
    for (size_t s = 0; s < g->skin_boxes.size(); s += 6) {
      g->skin_boxes[s + 0] = g->skin_boxes[s + 1] = g->skin_boxes[s + 2] = 1e30f;
      g->skin_boxes[s + 3] = g->skin_boxes[s + 4] = g->skin_boxes[s + 5] = -1e30f;
    }
    for (const auto& v : a.vertices()) {
      if ((size_t)v.skin * 6u + 6u > g->skin_boxes.size()) {
        g->skin_boxes.clear();   // a vertex outside the palette: no bounds, the whole target is resolved
        break;
      }
      float* b = &g->skin_boxes[(size_t)v.skin * 6u];
      for (int c = 0; c < 3; ++c) {
        b[c] = std::min(b[c], v.pos[c]);
        b[3 + c] = std::max(b[3 + c], v.pos[c]);
      }
    }
    if (!make_buffer(D3D12_HEAP_TYPE_UPLOAD, g->size, D3D12_RESOURCE_STATE_GENERIC_READ, &g->staging) ||
        !make_buffer(D3D12_HEAP_TYPE_DEFAULT, g->size, D3D12_RESOURCE_STATE_COMMON, &g->buffer)) {
      return nullptr;
    }
    uint8_t* p = nullptr;
    D3D12_RANGE none{0, 0};
    if (FAILED(g->staging->Map(0, &none, (void**)&p)) || !p) return nullptr;
    std::memset(p, 0, (size_t)g->size);
    {
      // The opaque triangles in two runs: first those whose alpha (material x vertex x the first
      // texture's lowest texel) stays over the 0.45 cutout everywhere, drawn with early depth, then
      // those a cutout may discard; then the translucent ones as built
      using host::hsd_render::LiveFighterVertex;
      const auto& vs = a.vertices();
      const auto& mats = a.materials();
      const auto& texs = a.textures();
      const auto& texels = a.texels();
      std::vector<float> tex_min(texs.size(), 1.0f);
      for (size_t t = 0; t < texs.size(); ++t) {
        uint32_t lo = 255;
        const size_t n = (size_t)std::max(0, texs[t].w) * (size_t)std::max(0, texs[t].h);
        for (size_t k = 0; k < n && texs[t].texel_offset + k < texels.size() && lo; ++k)
          lo = std::min(lo, texels[texs[t].texel_offset + k] >> 24);
        tex_min[t] = (float)lo / 255.0f;
      }
      auto solid = [&](size_t v0) {
        const uint32_t mid = vs[v0].material & 0x7FFFFFFFu;
        if (mid >= mats.size()) return false;
        const auto& m = mats[mid];
        if (m.flags & 0xC000u) return false;  // Face rejection must precede depth writes.
        float va = 1.0f;
        for (int c = 0; c < 3; ++c) va = std::min(va, vs[v0 + c].rgba[3]);
        const float ta = m.tex0 >= 0 && (size_t)m.tex0 < tex_min.size() ? tex_min[(size_t)m.tex0] : 1.0f;
        return m.mat_rgba[3] * va * ta >= 0.46f;
      };
      LiveFighterVertex* out = reinterpret_cast<LiveFighterVertex*>(p + g->off_vertices);
      const size_t opaque = std::min<size_t>(g->opaque_vertices, vs.size()) / 3u * 3u;
      size_t at = 0;
      for (int pass = 0; pass < 2; ++pass) {
        for (size_t v = 0; v < opaque; v += 3) {
          if (solid(v) != (pass == 0)) continue;
          std::memcpy(out + at, &vs[v], 3 * sizeof(LiveFighterVertex));
          at += 3;
        }
        if (pass == 0) g->solid_vertices = (uint32_t)at;
      }
      std::memcpy(out + at, vs.data() + at, (vs.size() - at) * sizeof(LiveFighterVertex));
    }
    if (!a.materials().empty())
      std::memcpy(p + g->off_materials, a.materials().data(), a.materials().size() * sizeof(host::hsd_render::LiveFighterMaterial));
    if (!a.textures().empty())
      std::memcpy(p + g->off_textures, a.textures().data(), a.textures().size() * sizeof(host::hsd_render::LiveFighterTexture));
    std::memcpy(p + g->off_texels, a.texels().data(), a.texels().size() * 4u);
    g->staging->Unmap(0, nullptr);
    {
      // Into video memory here, on the copy queue, waited for on this thread: the presentation
      // thread neither records the copy nor releases the upload buffer. The buffer decays to the
      // common state after the copy and is promoted to a shader resource by its first draw. Without
      // the copy queue (none made, or given up below) the first draw copies instead.
      std::lock_guard<std::mutex> lock(copy_mutex_);
      if (copy_ready_) {
        if (FAILED(copy_alloc_->Reset()) || FAILED(copy_list_->Reset(copy_alloc_.Get(), nullptr))) {
          copy_ready_ = false;   // nothing was submitted: the first draw copies
        } else {
          copy_list_->CopyBufferRegion(g->buffer.Get(), 0, g->staging.Get(), 0, g->size);
          if (FAILED(copy_list_->Close())) {
            copy_ready_ = false;   // nothing was submitted: the first draw copies
          } else {
            ID3D12CommandList* lists[] = {copy_list_.Get()};
            copy_queue_->ExecuteCommandLists(1, lists);
            const uint64_t v = ++copy_fence_value_;
            const bool signalled = SUCCEEDED(copy_queue_->Signal(copy_fence_.Get(), v));
            if (signalled && copy_fence_->GetCompletedValue() < v && SUCCEEDED(copy_fence_->SetEventOnCompletion(v, copy_event_))) {
              WaitForSingleObject(copy_event_, 10000);
            }
            const bool simulated = simulate_timeout_;
            simulate_timeout_ = false;
            if (!signalled || simulated || copy_fence_->GetCompletedValue() < v) {
              // The copy may still run (a hung or lost device): its list and allocator are never
              // reset again, and this fighter's buffers (the copy's source and destination) are
              // not used; the still portrait shows. Later fighters copy on their first draw.
              copy_ready_ = false;
              abandoned_.push_back(g);   // kept alive: the copy may still read and write them
              copy_timeouts_ += 1;
              return nullptr;
            }
            g->staging.Reset();
            g->copied = true;
          }
        }
      }
    }
    return g;
  }

  // Slot i's targets at w x h, made now on this thread: kept, or made anew (*recreated). The old
  // ones go to `garbage` when given (the caller keeps them until frames in flight finish), else they
  // are retired like retire_target's. Null when there is no room. Tests and tools; the game asks
  // with request_target, which never makes anything on its own thread.
  ID3D12Resource* ensure_target(int i, int w, int h, bool* recreated,
                                std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>>* garbage) {
    if (recreated) *recreated = false;
    if (!ready_ || i < 0 || i >= kSlots || w < 1 || h < 1) return nullptr;
    Target& t = targets_[i];
    t.idle_frames = 0;
    if (t.final && t.w == w && t.h == h) return t.final.Get();
    Target made;
    if (!make_target(device_.Get(), w, h, &made)) {
      drop_target(i, garbage);
      return nullptr;
    }
    drop_target(i, garbage);
    install(i, std::move(made));
    if (recreated) *recreated = true;
    return t.final.Get();
  }

  // Slot i's targets at w x h for this frame, never made on this thread: the ones it has when they
  // are that size; otherwise they are made on the background thread (null meanwhile; the overlay
  // shows the still portrait) and put in place on a later call that allows it (`may_install`: the
  // caller's view of the old texture is no longer read by a frame in flight). *installed: they were
  // put in place by this call (the old ones are retired, released once this frame index is done).
  ID3D12Resource* request_target(int i, int w, int h, bool may_install, bool* installed) {
    if (installed) *installed = false;
    if (!ready_ || i < 0 || i >= kSlots || w < 1 || h < 1) return nullptr;
    Target& t = targets_[i];
    t.idle_frames = 0;
    if (t.final && t.w == w && t.h == h) {
      pending_[i].reset();   // a size asked for in between is not wanted any more
      return t.final.Get();
    }
    std::shared_ptr<PendingTarget>& pt = pending_[i];
    if (pt && (pt->w != w || pt->h != h)) pt.reset();   // made for another size: dropped on the background thread
    if (!pt) {
      if (fail_cooldown_[i] > 0) {
        --fail_cooldown_[i];
        return nullptr;
      }
      pt = std::make_shared<PendingTarget>();
      pt->w = w;
      pt->h = h;
      Microsoft::WRL::ComPtr<ID3D12Device> device = device_;
      std::weak_ptr<PendingTarget> weak = pt;
      d3d12_detail::Background::get().post([device, weak, w, h, warmer = warmer_] {
        std::shared_ptr<PendingTarget> p = weak.lock();
        if (!p) return;   // not wanted any more
        Target made;
        p->ok = make_target(device.Get(), w, h, &made);
        if (p->ok && warmer) warmer->warm(device.Get(), made.color.Get(), made.depth.Get(), made.final.Get(), made.aux.Get());
        p->target = std::move(made);
        p->done.store(true, std::memory_order_release);
      });
      ++targets_requested_;
      return nullptr;
    }
    if (!pt->done.load(std::memory_order_acquire)) return nullptr;
    if (!pt->ok) {
      pt.reset();
      fail_cooldown_[i] = 120;   // no room in video memory: ask again in two seconds
      return nullptr;
    }
    if (!may_install) return nullptr;
    retire_target(i);
    install(i, std::move(pt->target));
    pt.reset();
    if (installed) *installed = true;
    return t.final.Get();
  }

  // A frame in which slot i was not asked for: its targets are kept (the next fighter in that door
  // draws at once) until it has been idle for `keep_frames`, then retired.
  void idle_target(int i, int keep_frames = 900) {
    if (i < 0 || i >= kSlots) return;
    pending_[i].reset();
    Target& t = targets_[i];
    if (t.final && ++t.idle_frames > keep_frames) retire_target(i);
  }

  // Slot i's targets go now; their memory is released on the background thread once the frame
  // index recorded next (render) is done.
  void retire_target(int i) {
    if (i < 0 || i >= kSlots) return;
    Target& t = targets_[i];
    if (t.color) retire_pending_.push_back(std::move(t.color));
    if (t.depth) retire_pending_.push_back(std::move(t.depth));
    if (t.aux) retire_pending_.push_back(std::move(t.aux));
    if (t.final) {
      retire_pending_.push_back(std::move(t.final));
      ++targets_dropped_;
    }
    t = Target{};
  }

  void drop_target(int i, std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>>* garbage) {
    if (i < 0 || i >= kSlots) return;
    if (!garbage) {
      retire_target(i);
      return;
    }
    Target& t = targets_[i];
    if (t.color) garbage->push_back(t.color);
    if (t.depth) garbage->push_back(t.depth);
    if (t.aux) garbage->push_back(t.aux);
    if (t.final) garbage->push_back(t.final);
    if (t.final) ++targets_dropped_;
    t = Target{};
  }
  bool has_target(int i) const { return i >= 0 && i < kSlots && targets_[i].final; }
  ID3D12Resource* target(int i) const { return (i >= 0 && i < kSlots) ? targets_[i].final.Get() : nullptr; }

  // Records the frame's draws on `list` (its own heap, root signatures and pipelines; the caller sets
  // its own state again afterwards). `frame` is the frame in flight (0..frames-1) whose previous use
  // the GPU has finished; `timer_hz` the queue's timestamp frequency (0: no GPU timing).
  void render(ID3D12GraphicsCommandList* list, const SlotDraw* draws, int n, int frame, uint64_t timer_hz, float paper_white = 0.0f) {
    const auto t0 = std::chrono::steady_clock::now();
    if (!ready_ || !list) return;
    frame = std::clamp(frame, 0, frames_ - 1);
    // What the frame that last used this index kept alive is done with now: released on the
    // background thread (a fighter's buffers or a slot's old targets cost milliseconds to free)
    for (auto& r : staging_garbage_[frame]) d3d12_detail::Background::get().release(std::move(r));
    staging_garbage_[frame].clear();
    for (auto& p : in_use_[frame]) {
      if (p.use_count() == 1) d3d12_detail::Background::get().release_shared(std::move(p));   // the last holder
    }
    in_use_[frame].clear();
    for (auto& r : retired_[frame]) d3d12_detail::Background::get().release(std::move(r));
    retired_[frame].clear();
    retired_[frame].swap(retire_pending_);   // retired since the last call: kept until this index is done
    read_timer(frame, timer_hz);
    finish_dumps(frame);
    last_slots_ = 0;
    if (n <= 0) {
      rt_us_ = 0.0;
      return;
    }
    if (query_heap_) list->EndQuery(query_heap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, (UINT)(kStamps * frame));
    uint8_t* ring = ring_ptr_ + ring_per_frame_ * (uint64_t)frame;
    const D3D12_GPU_VIRTUAL_ADDRESS ring_gpu = ring_->GetGPUVirtualAddress() + ring_per_frame_ * (uint64_t)frame;
    uint64_t ring_at = 0;
    D3D12_RESOURCE_BARRIER b[4 * kSlots]{};
    int nb = 0;
    auto transition = [&](ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
      D3D12_RESOURCE_BARRIER& x = b[nb++];
      x.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
      x.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to};
    };
    struct Job {
      const SlotDraw* d;
      D3D12Asset* g;
      D3D12_RECT box;   // the part of the target the resolve covers
    } jobs[kSlots];
    int nj = 0;
    for (int k = 0; k < n && nj < kSlots; ++k) {
      const SlotDraw& d = draws[k];
      if (d.slot < 0 || d.slot >= kSlots || !d.entry || !d.entry->asset || !d.entry->backend) continue;
      Target& t = targets_[d.slot];
      if (!t.final || t.w != d.w || t.h != d.h) continue;
      D3D12Asset* g = static_cast<D3D12Asset*>(d.entry->backend.get());
      if (!g || !g->buffer || d.entry->asset->palette_size() > (int)(kPaletteBytes / 96ull)) continue;
      if (!g->copied) {
        // First draw: the worker's upload copy into video memory
        D3D12_RESOURCE_BARRIER c{};
        c.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        c.Transition = {g->buffer.Get(), 0, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST};
        list->ResourceBarrier(1, &c);
        list->CopyBufferRegion(g->buffer.Get(), 0, g->staging.Get(), 0, g->size);
        c.Transition = {g->buffer.Get(), 0, D3D12_RESOURCE_STATE_COPY_DEST,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
        list->ResourceBarrier(1, &c);
        in_use_[frame].push_back(d.entry->backend);   // the staging buffer lives until this frame is done
        staging_garbage_[frame].push_back(std::move(g->staging));
        g->copied = true;
        copies_on_draw_ += 1;
      }
      if (!g->drawn) {
        g->drawn = true;
        uploads_ += 1;
      }
      jobs[nj++] = {&d, g, D3D12_RECT{0, 0, (LONG)t.w, (LONG)t.h}};
      transition(t.color.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
      transition(t.depth.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    }
    if (nb) list->ResourceBarrier((UINT)nb, b);
    nb = 0;
    std::vector<float>& pal = palette_scratch_;
    for (int k = 0; k < nj; ++k) {
      const SlotDraw& d = *jobs[k].d;
      D3D12Asset* g = jobs[k].g;
      const Asset& a = *d.entry->asset;
      Target& t = targets_[d.slot];
      in_use_[frame].push_back(d.entry->backend);
      // The pose
      const int np = std::min(a.palette_size(), (int)(kPaletteBytes / 96ull));
      pal.resize((size_t)std::max(1, a.palette_size()) * 24u);
      a.evaluate_skin_matrices(d.tau, pal.data());
      const uint64_t pal_off = ring_at;
      std::memcpy(ring + pal_off, pal.data(), (size_t)np * 96u);
      ring_at += (kPaletteBytes + 255ull) & ~255ull;
      // The camera and lights for this target's aspect
      const auto& sh = a.shading();
      d3d12_detail::MeshConstants mc{};
      d3d12_detail::set3(mc.eye, sh.eye);
      d3d12_detail::set3(mc.right, sh.right);
      d3d12_detail::set3(mc.up, sh.up);
      d3d12_detail::set3(mc.fwd, sh.forward);
      const float th = std::tan(sh.fov_y_deg * 0.5f * 3.14159265f / 180.0f);
      const float aspect = (float)t.w / (float)t.h;
      mc.proj[0] = 1.0f / (th * aspect);
      mc.proj[1] = 1.0f / th;
      mc.proj[2] = sh.far_z / (sh.far_z - sh.near_z);
      mc.proj[3] = -sh.near_z * sh.far_z / (sh.far_z - sh.near_z);
      d3d12_detail::dir_to_view(sh, sh.key_dir, mc.key_v, sh.rim_strength);
      d3d12_detail::dir_to_view(sh, sh.fill_dir, mc.fill_v, sh.spec_strength);
      d3d12_detail::dir_to_view(sh, sh.rim_dir, mc.rim_v, sh.exposure);
      const float world_up[3] = {0.0f, 1.0f, 0.0f};
      d3d12_detail::dir_to_view(sh, world_up, mc.up_v, 0.0f);
      d3d12_detail::set3(mc.key_rgb, sh.key_rgb);
      d3d12_detail::set3(mc.fill_rgb, sh.fill_rgb);
      d3d12_detail::set3(mc.rim_rgb, sh.rim_rgb);
      d3d12_detail::set3(mc.sky_amb, sh.sky_amb);
      d3d12_detail::set3(mc.gnd_amb, sh.gnd_amb);
      {
        // Where the figure can be on the picture, widened by G&W's edge and a little
        const int margin = 3 + (sh.outline ? (int)std::ceil(std::clamp((float)t.h / 160.0f, 2.0f, 4.0f) + 0.65f) : 0);
        D3D12_RECT box;
        if (resolve_bounds_ && d3d12_detail::figure_rect(g->skin_boxes, pal.data(), np, mc, t.w, t.h, margin, &box)) {
          jobs[k].box = box;
        }
      }
      const uint64_t cb_off = ring_at;
      std::memcpy(ring + cb_off, &mc, sizeof mc);
      d3d12_detail::MeshConstants mc_t = mc;
      mc_t.up_v[3] = (float)g->opaque_vertices;
      const uint64_t cb_t_off = (cb_off + sizeof mc + 255ull) & ~255ull;
      std::memcpy(ring + cb_t_off, &mc_t, sizeof mc_t);
      mc_t.up_v[3] = (float)g->solid_vertices;
      const uint64_t cb_cut_off = (cb_t_off + sizeof mc_t + 255ull) & ~255ull;
      std::memcpy(ring + cb_cut_off, &mc_t, sizeof mc_t);
      ring_at = (cb_cut_off + sizeof mc_t + 255ull) & ~255ull;

      D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtv_heap_->GetCPUDescriptorHandleForHeapStart();
      rtv.ptr += (SIZE_T)(3 * d.slot) * rtv_size_;
      D3D12_CPU_DESCRIPTOR_HANDLE dsv = dsv_heap_->GetCPUDescriptorHandleForHeapStart();
      dsv.ptr += (SIZE_T)d.slot * dsv_size_;
      const float clear[4] = {0, 0, 0, 0};
      list->ClearRenderTargetView(rtv, clear, 0, nullptr);
      list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
      list->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
      D3D12_VIEWPORT vp{0, 0, (float)t.w, (float)t.h, 0, 1};
      D3D12_RECT sc{0, 0, (LONG)t.w, (LONG)t.h};
      list->RSSetViewports(1, &vp);
      list->RSSetScissorRects(1, &sc);
      list->SetGraphicsRootSignature(mesh_root_.Get());
      list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      const D3D12_GPU_VIRTUAL_ADDRESS base = g->buffer->GetGPUVirtualAddress();
      list->SetGraphicsRootShaderResourceView(1, ring_gpu + pal_off);
      list->SetGraphicsRootShaderResourceView(2, base + g->off_vertices);
      list->SetGraphicsRootShaderResourceView(3, base + g->off_materials);
      list->SetGraphicsRootShaderResourceView(4, base + g->off_textures);
      list->SetGraphicsRootShaderResourceView(5, base + g->off_texels);
      if (g->solid_vertices) {
        list->SetPipelineState(pso_opaque_early_.Get());
        list->SetGraphicsRootConstantBufferView(0, ring_gpu + cb_off);
        list->DrawInstanced(g->solid_vertices, 1, 0, 0);
      }
      if (g->opaque_vertices > g->solid_vertices) {
        list->SetPipelineState(pso_opaque_.Get());
        list->SetGraphicsRootConstantBufferView(0, ring_gpu + cb_cut_off);
        list->DrawInstanced(g->opaque_vertices - g->solid_vertices, 1, 0, 0);
      }
      if (g->vertices > g->opaque_vertices) {
        list->SetPipelineState(pso_trans_.Get());
        list->SetGraphicsRootConstantBufferView(0, ring_gpu + cb_t_off);
        list->DrawInstanced(g->vertices - g->opaque_vertices, 1, 0, 0);
      }
      transition(t.color.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
      transition(t.depth.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
      transition(t.final.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
      transition(t.aux.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    }
    if (nb) list->ResourceBarrier((UINT)nb, b);
    nb = 0;
    if (query_heap_) list->EndQuery(query_heap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, (UINT)(kStamps * frame + 1));
    // The resolve of each slot into its texture, its views copied into this frame's part of the heap
    const UINT frame_base = (UINT)(3 * kSlots * frame);
    for (int k = 0; k < nj; ++k) {
      const int s = jobs[k].d->slot;
      D3D12_CPU_DESCRIPTOR_HANDLE dst = srv_heap_->GetCPUDescriptorHandleForHeapStart();
      dst.ptr += (SIZE_T)(frame_base + 3 * s) * srv_size_;
      D3D12_CPU_DESCRIPTOR_HANDLE src = srv_cpu_heap_->GetCPUDescriptorHandleForHeapStart();
      src.ptr += (SIZE_T)(3 * s) * srv_size_;
      device_->CopyDescriptorsSimple(3, dst, src, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    }
    ID3D12DescriptorHeap* heaps[] = {srv_heap_.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetGraphicsRootSignature(resolve_root_.Get());
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    // First each pixel's samples once (nearest depth, coverage) for the resolve's neighbour taps:
    // the AO's 12 and G&W's edge's 121 read one texel each instead of every sample
    list->SetPipelineState(pso_aux_.Get());
    for (int k = 0; k < nj; ++k) {
      const int s = jobs[k].d->slot;
      Target& t = targets_[s];
      D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtv_heap_->GetCPUDescriptorHandleForHeapStart();
      rtv.ptr += (SIZE_T)(3 * s + 2) * rtv_size_;
      const float far_empty[4] = {1, 0, 0, 0};
      list->ClearRenderTargetView(rtv, far_empty, 0, nullptr);
      list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
      D3D12_VIEWPORT vp{0, 0, (float)t.w, (float)t.h, 0, 1};
      list->RSSetViewports(1, &vp);
      list->RSSetScissorRects(1, &jobs[k].box);
      D3D12_GPU_DESCRIPTOR_HANDLE table = srv_heap_->GetGPUDescriptorHandleForHeapStart();
      table.ptr += (UINT64)(frame_base + 3 * s) * srv_size_;
      list->SetGraphicsRootDescriptorTable(0, table);
      list->DrawInstanced(3, 1, 0, 0);
      transition(t.aux.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
    if (nb) list->ResourceBarrier((UINT)nb, b);
    nb = 0;
    list->SetPipelineState(pso_resolve_.Get());
    for (int k = 0; k < nj; ++k) {
      const SlotDraw& d = *jobs[k].d;
      const Asset& a = *d.entry->asset;
      const auto& sh = a.shading();
      Target& t = targets_[d.slot];
      D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtv_heap_->GetCPUDescriptorHandleForHeapStart();
      rtv.ptr += (SIZE_T)(3 * d.slot + 1) * rtv_size_;
      list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
      D3D12_VIEWPORT vp{0, 0, (float)t.w, (float)t.h, 0, 1};
      const D3D12_RECT sc = jobs[k].box;
      if (sc.left > 0 || sc.top > 0 || sc.right < t.w || sc.bottom < t.h) {
        // Only the figure's part is resolved: the rest of the picture is empty
        const float clear[4] = {0, 0, 0, 0};
        list->ClearRenderTargetView(rtv, clear, 0, nullptr);
      }
      list->RSSetViewports(1, &vp);
      list->RSSetScissorRects(1, &sc);
      D3D12_GPU_DESCRIPTOR_HANDLE table = srv_heap_->GetGPUDescriptorHandleForHeapStart();
      table.ptr += (UINT64)(frame_base + 3 * d.slot) * srv_size_;
      list->SetGraphicsRootDescriptorTable(0, table);
      d3d12_detail::ResolveConstants rc{};
      rc.w = (float)t.w;
      rc.h = (float)t.h;
      rc.ao_strength = sh.ao_strength;
      rc.ao_rad = std::max(2.0f, 0.022f * (float)std::min(t.w, t.h));
      rc.zn = sh.near_z;
      rc.zf = sh.far_z;
      // G&W's edge: about 4 px on a 640 px tall portrait (the rasterizer's fh / 160, 2..4 px)
      rc.outline_px = std::clamp((float)t.h / 160.0f, 2.0f, 4.0f);
      rc.outline_on = sh.outline ? 1.0f : 0.0f;
      rc.orr = sh.outline_rgb[0] / 255.0f;
      rc.org = sh.outline_rgb[1] / 255.0f;
      rc.orb = sh.outline_rgb[2] / 255.0f;
      rc.samples = (float)kSamples;
      rc.paper_white = paper_white;
      rc.translucent = jobs[k].g->vertices > jobs[k].g->opaque_vertices ? 1.0f : 0.0f;
      list->SetGraphicsRoot32BitConstants(1, sizeof rc / 4, &rc, 0);
      list->DrawInstanced(3, 1, 0, 0);
      transition(t.final.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
      ++last_slots_;
      note_drawn(d);   // the overlay may show this texture (a slot skipped above shows the still portrait)
    }
    if (nb) list->ResourceBarrier((UINT)nb, b);
    for (int k = 0; k < nj; ++k) record_dump(list, *jobs[k].d, frame);
    if (query_heap_) {
      list->EndQuery(query_heap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, (UINT)(kStamps * frame + 2));
      list->ResolveQueryData(query_heap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, (UINT)(kStamps * frame), kStamps,
                             query_rb_.Get(), 8ull * kStamps * (uint64_t)frame);
      timer_pending_[frame] = true;
    }
    rt_us_ = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
    rt_acc_ += rt_us_;
    rt_max_ = std::max(rt_max_, rt_us_);
    ++rt_n_;
  }

  // Averages since the last call (frames that drew at least one slot): render thread, its worst, GPU.
  void take_averages(double* rt, double* rt_max, double* gpu, int* frames) {
    *rt = rt_n_ ? rt_acc_ / rt_n_ : 0.0;
    *rt_max = rt_max_;
    *gpu = gpu_n_ ? gpu_acc_ / gpu_n_ : -1.0;
    *frames = rt_n_;
    rt_acc_ = gpu_acc_ = rt_max_ = 0.0;
    rt_n_ = gpu_n_ = 0;
  }

  // Timing: the last recorded frame's render-thread time (pose + recording) and the last GPU time read.
  double render_us() const { return rt_us_; }
  double gpu_us() const { return gpu_us_; }
  double gpu_mesh_us() const { return gpu_mesh_us_; }   // of gpu_us: the mesh pass (the rest: the resolve)
  int slots_drawn() const { return last_slots_; }
  uint64_t copies_on_draw() const { return copies_on_draw_; }   // fighters copied by a draw (no copy queue)
  // The worker's copy queue is in use (false: none, or given up after a copy that never finished).
  bool copy_queue_ready() const {
    std::lock_guard<std::mutex> lock(copy_mutex_);
    return copy_ready_;
  }
  uint64_t copy_timeouts() const {
    std::lock_guard<std::mutex> lock(copy_mutex_);
    return copy_timeouts_;
  }
  // Tests: the worker's next copy is treated as one that never finished (the timeout path).
  void simulate_copy_timeout() {
    std::lock_guard<std::mutex> lock(copy_mutex_);
    simulate_timeout_ = true;
  }
  uint64_t targets_requested() const { return targets_requested_; }
  bool target_pending(int i) const { return i >= 0 && i < kSlots && pending_[i] != nullptr; }
  uint64_t uploads() const { return uploads_; }
  int targets_live() const {
    int n = 0;
    for (const Target& t : targets_) n += t.final ? 1 : 0;
    return n;
  }
  uint64_t targets_made() const { return targets_made_; }

  // Saves slot `slot`'s next drawn picture to `path` (PNG, via the caller's writer) once the GPU has
  // made it. The writer gets straight-alpha RGBA8 rows, top-down.
  using PngWriter = bool (*)(const char* path, int w, int h, const uint8_t* rgba);
  void dump_next(int slot, const std::string& path, PngWriter writer) {
    if (slot < 0 || slot >= kSlots) return;
    dump_want_[slot] = path;
    writer_ = writer;
  }

 private:
  struct Target {
    Microsoft::WRL::ComPtr<ID3D12Resource> color, depth, final;
    Microsoft::WRL::ComPtr<ID3D12Resource> aux;   // single sample: nearest depth and coverage (the resolve's taps)
    int w = 0, h = 0;
    int idle_frames = 0;
  };
  struct PendingTarget {
    int w = 0, h = 0;
    std::atomic<bool> done{false};
    bool ok = false;
    Target target;
  };

  // A slot's three textures (any thread): 4x color and depth, and the single-sample picture.
  static bool make_target(ID3D12Device* device, int w, int h, Target* t) {
    D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = (UINT64)w;
    rd.Height = (UINT)h;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    rd.SampleDesc.Count = kSamples;
    rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE cc{};
    cc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    bool ok = SUCCEEDED(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                        &cc, IID_PPV_ARGS(&t->color)));
    rd.Format = DXGI_FORMAT_R32_TYPELESS;
    rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    D3D12_CLEAR_VALUE dc{};
    dc.Format = DXGI_FORMAT_D32_FLOAT;
    dc.DepthStencil.Depth = 1.0f;
    ok = ok && SUCCEEDED(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                         &dc, IID_PPV_ARGS(&t->depth)));
    rd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    rd.SampleDesc.Count = 1;
    rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    ok = ok && SUCCEEDED(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                         &cc, IID_PPV_ARGS(&t->final)));
    rd.Format = DXGI_FORMAT_R32G32_FLOAT;
    D3D12_CLEAR_VALUE ac{};
    ac.Format = DXGI_FORMAT_R32G32_FLOAT;
    ac.Color[0] = 1.0f;   // nothing drawn: the far plane, no coverage
    ok = ok && SUCCEEDED(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                         &ac, IID_PPV_ARGS(&t->aux)));
    if (!ok) {
      *t = Target{};
      return false;
    }
    t->w = w;
    t->h = h;
    return true;
  }

  // Slot i takes `made` (its old targets already let go): its render target, depth and resolve views.
  void install(int i, Target&& made) {
    Target& t = targets_[i];
    t = std::move(made);
    t.idle_frames = 0;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtv_heap_->GetCPUDescriptorHandleForHeapStart();
    rtv.ptr += (SIZE_T)(3 * i) * rtv_size_;
    device_->CreateRenderTargetView(t.color.Get(), nullptr, rtv);
    rtv.ptr += rtv_size_;
    device_->CreateRenderTargetView(t.final.Get(), nullptr, rtv);
    D3D12_DEPTH_STENCIL_VIEW_DESC dv{};
    dv.Format = DXGI_FORMAT_D32_FLOAT;
    dv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DMS;
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = dsv_heap_->GetCPUDescriptorHandleForHeapStart();
    dsv.ptr += (SIZE_T)i * dsv_size_;
    device_->CreateDepthStencilView(t.depth.Get(), &dv, dsv);
    D3D12_CPU_DESCRIPTOR_HANDLE srv = srv_cpu_heap_->GetCPUDescriptorHandleForHeapStart();
    srv.ptr += (SIZE_T)(3 * i) * srv_size_;
    D3D12_SHADER_RESOURCE_VIEW_DESC sv{};
    sv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
    sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    device_->CreateShaderResourceView(t.color.Get(), &sv, srv);
    srv.ptr += srv_size_;
    sv.Format = DXGI_FORMAT_R32_FLOAT;
    device_->CreateShaderResourceView(t.depth.Get(), &sv, srv);
    srv.ptr += srv_size_;
    device_->CreateShaderResourceView(t.aux.Get(), nullptr, srv);
    rtv.ptr += rtv_size_;
    device_->CreateRenderTargetView(t.aux.Get(), nullptr, rtv);
    ++targets_made_;
  }
  struct Dump {
    Microsoft::WRL::ComPtr<ID3D12Resource> rb;
    std::string path;
    int w = 0, h = 0;
    uint32_t pitch = 0;
    uint64_t bytes = 0;
  };

  void say(const char* fmt, ...) const {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    size_t n = std::strlen(buf);
    while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
    if (log_) log_(buf);
    else std::fprintf(stderr, "%s%c", buf, 10);
  }
  bool fail(const char* what) {
    std::fprintf(stderr, "live fighter d3d12: %s failed\n", what);
    error_ = what;
    ready_ = false;
    return false;
  }
  bool make_root(const D3D12_ROOT_SIGNATURE_DESC& d, Microsoft::WRL::ComPtr<ID3D12RootSignature>* out) {
    Microsoft::WRL::ComPtr<ID3DBlob> blob, err;
    if (FAILED(D3D12SerializeRootSignature(&d, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err))) return false;
    return SUCCEEDED(device_->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(out->GetAddressOf())));
  }
  bool compile(const char* src, const char* entry, const char* profile, Microsoft::WRL::ComPtr<ID3DBlob>* out) {
    Microsoft::WRL::ComPtr<ID3DBlob> err;
    const HRESULT hr = D3DCompile(src, std::strlen(src), "live_fighter", nullptr, nullptr, entry, profile,
                                  D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, out->GetAddressOf(), &err);
    if (FAILED(hr)) {
      if (err) std::fprintf(stderr, "live fighter shader %s: %s\n", entry, (const char*)err->GetBufferPointer());
      if (err) shader_error_ = (const char*)err->GetBufferPointer();
      return false;
    }
    return true;
  }
  bool make_buffer(D3D12_HEAP_TYPE type, uint64_t size, D3D12_RESOURCE_STATES state,
                   Microsoft::WRL::ComPtr<ID3D12Resource>* out) const {
    D3D12_HEAP_PROPERTIES hp{type};
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = std::max<uint64_t>(size, 256);
    rd.Height = 1;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return SUCCEEDED(device_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, state, nullptr,
                                                      IID_PPV_ARGS(out->GetAddressOf())));
  }
  void read_timer(int frame, uint64_t hz) {
    if (!query_heap_ || !timer_pending_[frame] || !hz) return;
    timer_pending_[frame] = false;
    uint64_t* p = nullptr;
    const D3D12_RANGE r{(SIZE_T)(8 * kStamps * frame), (SIZE_T)(8 * kStamps * (frame + 1))};
    if (SUCCEEDED(query_rb_->Map(0, &r, (void**)&p)) && p) {
      const uint64_t a = p[kStamps * frame], m = p[kStamps * frame + 1], e = p[kStamps * frame + 2];
      if (e > a) {
        gpu_us_ = (double)(e - a) * 1.0e6 / (double)hz;
        gpu_mesh_us_ = m > a && m <= e ? (double)(m - a) * 1.0e6 / (double)hz : 0.0;
        gpu_acc_ += gpu_us_;
        ++gpu_n_;
      }
      const D3D12_RANGE none{0, 0};
      query_rb_->Unmap(0, &none);
    }
  }
  void record_dump(ID3D12GraphicsCommandList* list, const SlotDraw& d, int frame) {
    std::string& want = dump_want_[d.slot];
    if (want.empty() || !writer_) return;
    if (std::getenv("MELEE_RUI_LIVE_GPU_DEBUG")) say("live fighter d3d12: recording %s (frame %d)", want.c_str(), frame);
    Target& t = targets_[d.slot];
    D3D12_RESOURCE_DESC rd = t.final->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
    UINT64 total = 0;
    device_->GetCopyableFootprints(&rd, 0, 1, 0, &fp, nullptr, nullptr, &total);
    Dump dump;
    if (!make_buffer(D3D12_HEAP_TYPE_READBACK, total, D3D12_RESOURCE_STATE_COPY_DEST, &dump.rb)) {
      say("live fighter d3d12: no readback buffer for %s\n", want.c_str());
      want.clear();
      return;
    }
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition = {t.final.Get(), 0, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE};
    list->ResourceBarrier(1, &b);
    D3D12_TEXTURE_COPY_LOCATION dst{dump.rb.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};
    dst.PlacedFootprint = fp;
    D3D12_TEXTURE_COPY_LOCATION src{t.final.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
    src.SubresourceIndex = 0;
    list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
    list->ResourceBarrier(1, &b);
    dump.path = want;
    dump.w = t.w;
    dump.h = t.h;
    dump.pitch = fp.Footprint.RowPitch;
    dump.bytes = total;
    dumps_[frame].push_back(std::move(dump));
    want.clear();
  }
  void finish_dumps(int frame) {
    for (Dump& d : dumps_[frame]) {
      if (std::getenv("MELEE_RUI_LIVE_GPU_DEBUG")) say("live fighter d3d12: finishing %s", d.path.c_str());
      uint8_t* p = nullptr;
      const D3D12_RANGE r{0, (SIZE_T)d.bytes};
      if (FAILED(d.rb->Map(0, &r, (void**)&p)) || !p) {
        say("live fighter d3d12: readback map failed for %s\n", d.path.c_str());
        continue;
      }
      std::vector<uint8_t> rgba((size_t)d.w * (size_t)d.h * 4u);
      for (int y = 0; y < d.h; ++y) std::memcpy(&rgba[(size_t)y * d.w * 4u], p + (size_t)y * d.pitch, (size_t)d.w * 4u);
      const D3D12_RANGE none{0, 0};
      d.rb->Unmap(0, &none);
      if (writer_) writer_(d.path.c_str(), d.w, d.h, rgba.data());
    }
    dumps_[frame].clear();
  }

 public:
  // Tests: the dumps recorded for `frame` are written now (the caller has waited for the GPU).
  void flush_dumps(int frame) { finish_dumps(std::clamp(frame, 0, frames_ - 1)); }
  const std::string& error() const { return error_; }
  const std::string& shader_error() const { return shader_error_; }

 private:
  Microsoft::WRL::ComPtr<ID3D12Device> device_;   // held: the worker may prepare an asset while the backend goes
  int frames_ = 2;
  bool ready_ = false;
  bool resolve_bounds_ = true;
  std::string error_, shader_error_;
  Microsoft::WRL::ComPtr<ID3D12RootSignature> mesh_root_, resolve_root_;
  Microsoft::WRL::ComPtr<ID3D12PipelineState> pso_opaque_, pso_opaque_early_, pso_trans_, pso_resolve_, pso_aux_;
  Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtv_heap_, dsv_heap_, srv_heap_, srv_cpu_heap_;
  UINT rtv_size_ = 0, dsv_size_ = 0, srv_size_ = 0;
  Microsoft::WRL::ComPtr<ID3D12Resource> ring_;
  uint8_t* ring_ptr_ = nullptr;
  uint64_t ring_per_frame_ = 0;
  Microsoft::WRL::ComPtr<ID3D12QueryHeap> query_heap_;
  Microsoft::WRL::ComPtr<ID3D12Resource> query_rb_;
  bool timer_pending_[kMaxFrames] = {};
  Target targets_[kSlots];
  std::shared_ptr<PendingTarget> pending_[kSlots];
  int fail_cooldown_[kSlots] = {};
  std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> retire_pending_;
  std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> retired_[kMaxFrames];
  // The worker's copy queue (prepare); one copy at a time
  Microsoft::WRL::ComPtr<ID3D12CommandQueue> copy_queue_;
  std::shared_ptr<d3d12_detail::TargetWarmer> warmer_;   // new targets' first clears (background thread)
  Microsoft::WRL::ComPtr<ID3D12CommandAllocator> copy_alloc_;
  Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> copy_list_;
  Microsoft::WRL::ComPtr<ID3D12Fence> copy_fence_;
  HANDLE copy_event_ = nullptr;
  mutable bool copy_ready_ = false;   // under copy_mutex_ once init is done
  mutable std::mutex copy_mutex_;
  mutable std::vector<std::shared_ptr<D3D12Asset>> abandoned_;   // under copy_mutex_: a copy that never finished
  mutable uint64_t copy_timeouts_ = 0;                           // under copy_mutex_
  mutable bool simulate_timeout_ = false;                        // under copy_mutex_ (tests)
  mutable uint64_t copy_fence_value_ = 0;
  std::vector<std::shared_ptr<void>> in_use_[kMaxFrames];
  std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> staging_garbage_[kMaxFrames];
  std::vector<Dump> dumps_[kMaxFrames];
  std::string dump_want_[kSlots];
  PngWriter writer_ = nullptr;
 public:
  void (*log_)(const char*) = nullptr;   // the host's log (a GUI build has no stderr)
 private:
  std::vector<float> palette_scratch_;
  double rt_us_ = 0.0, gpu_us_ = 0.0, gpu_mesh_us_ = 0.0;
  double rt_acc_ = 0.0, rt_max_ = 0.0, gpu_acc_ = 0.0;
  int rt_n_ = 0, gpu_n_ = 0;
  int last_slots_ = 0;
  uint64_t uploads_ = 0, targets_made_ = 0, targets_dropped_ = 0, copies_on_draw_ = 0, targets_requested_ = 0;
};

}  // namespace gx::live_fighter
