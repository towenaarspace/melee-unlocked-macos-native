// Mac audio output: the game's 32 kHz stereo AI blocks through CoreAudio's output unit (coreaudio_out.cpp),
// in place of SDL's AudioQueue path (port/linux/full/audio_sdl.cpp), so the game can ask for a short
// hardware buffer, report the device's own latency and follow the system output. The rest is the Linux
// design unchanged: a lock-free ring written by the simulation, read by the device callback through
// the shared Kaiser sinc resampler whose ratio follows the ring's fill to track the sound card's clock,
// with the music pack (jukebox), voice chat and the settings menu ticks mixed in after it.
// Auto sizes the ring like Windows Auto (host/audio.cpp, AudioBufferPolicy): it starts near the smallest queue
// this device can hold (or where it settled last time), grows 4 ms after a gap while the game kept its pace, and
// settles back 1 ms per 10 clean seconds. A match keeps its own queue, apart from what menus grew it to.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "audio.h"
#include "voice.h"
#include "host.h"
#include "audio_sinc.h"
#include "audio_sample_conversion.h"
#include "audio_buffer_policy.h"
#ifndef MELEE_NO_SLIPPI
#include "jukebox.h"
#endif
#include "../mac/coreaudio_out.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sys/stat.h>
#include <string>
#include <thread>
#include <vector>

namespace host {
namespace {
constexpr int SAMPLE_RATE = 32000;
constexpr int BLOCK_BYTES = 640;      // one 5 ms AI DMA frame: 160 stereo samples
constexpr size_t RING_FRAMES = 8192;  // 256 ms, power of two
constexpr size_t RING_MASK = RING_FRAMES - 1;
constexpr double MAX_RATE_SHIFT = 0.002;
constexpr double MAX_SKEW = 0.001;

std::atomic<int> g_volume{0};
std::atomic<bool> g_muted{false};
std::atomic<int> g_page_volume{100};  // audio_set_page_volume: the YouGame page's master
// What plays: the player's volume under the page's master (audio.h).
int output_volume() { return g_volume.load(std::memory_order_relaxed) * g_page_volume.load(std::memory_order_relaxed) / 100; }
std::atomic<double> g_speed{1.0};
std::atomic<bool> g_gameplay{false};
bool g_open = false;
bool g_remember = true;
FILE* g_wav = nullptr;
uint32_t g_wav_bytes = 0;
std::atomic<uint64_t> g_frames{0}, g_dropped{0};

int16_t g_ring[RING_FRAMES][2];
std::atomic<uint64_t> g_ring_write{0}, g_ring_read{0};
std::atomic<uint64_t> g_underruns{0}, g_underrun_frames{0};
std::atomic<double> g_rate_min{1.0}, g_rate_max{1.0};
std::atomic<int> g_requested_mode{0}, g_requested_buffer_ms{40};
std::atomic<uint32_t> g_target_ms{40}, g_device_queue_ms{0}, g_engine_period_us{0};
std::string g_requested_device;
bool g_device = false;
bool g_follows_default = true;
uint32_t g_device_rate = SAMPLE_RATE;
uint16_t g_device_samples = 0;

// Auto (Windows Auto's rules). The policy belongs to the callback once the device runs; other threads ask for a
// change through g_reconfigure.
constexpr int AUTO_FLOOR_MS = 10;
AudioBufferPolicy g_policy;
uint32_t g_floor_ms = AUTO_FLOOR_MS;
std::string g_auto_key;
std::atomic<bool> g_reconfigure{false};
std::atomic<int> g_reconfigure_mode{0}, g_reconfigure_ms{0};
std::atomic<int64_t> g_last_push_ns{0};   // when the game last handed over a block
std::atomic<uint32_t> g_match_target_ms{0}, g_grows{0}, g_menu_grows{0};
// Headphones in or out: the system output changed. A thread reopens the device for it (its own buffer size and
// Auto memory) while the game's blocks are dropped, so the game thread never waits on CoreAudio.
std::atomic<bool> g_reopening{false};

// Callback state (audio thread only).
double g_phase = 0.0, g_rate = 1.0, g_fill_average = 0.0, g_skew = 0.0;
bool g_priming = true;
float g_last_output[2] = {0, 0};
std::atomic<bool> g_callback_ready{false};
std::vector<int16_t> g_mix;

FILE* g_trace = [] {
  const char* path = std::getenv("MELEE_AUDIO_TRACE");
  return path && *path ? std::fopen(path, "w") : nullptr;
}();
std::mutex g_trace_mutex;
int64_t now_ns() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Where Auto settled on each device (and period), as Windows keeps it in audio-auto-v3.txt.
std::string auto_memory_path() {
  const char* home = std::getenv("HOME");
  return home ? std::string(home) + "/.melee-unlocked/audio-auto-mac-v1.txt" : std::string();
}
int auto_memory_load(const std::string& device) {
  const std::string path = auto_memory_path();
  FILE* f = path.empty() ? nullptr : std::fopen(path.c_str(), "r");
  if (!f) return 0;
  char line[1024];
  int found = 0;
  while (std::fgets(line, sizeof line, f)) {
    int ms = 0; char id[900] = {};
    if (std::sscanf(line, "%d %899[^\r\n]", &ms, id) == 2 && device == id) found = ms;
  }
  std::fclose(f);
  return found;
}
void auto_memory_save(const std::string& device, int ms) {
  const std::string path = auto_memory_path();
  if (path.empty() || device.empty()) return;
  std::vector<std::string> keep;
  if (FILE* f = std::fopen(path.c_str(), "r")) {
    char line[1024];
    while (std::fgets(line, sizeof line, f)) {
      int old = 0; char id[900] = {};
      if (std::sscanf(line, "%d %899[^\r\n]", &old, id) == 2 && device != id) keep.push_back(std::to_string(old) + " " + id);
    }
    std::fclose(f);
  }
  mkdir(path.substr(0, path.rfind('/')).c_str(), 0755);
  if (FILE* f = std::fopen(path.c_str(), "w")) {
    for (const auto& line : keep) std::fprintf(f, "%s\n", line.c_str());
    std::fprintf(f, "%d %s\n", ms, device.c_str());
    std::fclose(f);
  }
}

// The queue to start Auto at: where this device settled last time, else 8 ms above its floor (the Windows
// two-stage start: the Mac pulls a whole period per callback, as that path does).
int auto_start_ms() {
  const int remembered = g_auto_key.empty() ? 0 : auto_memory_load(g_auto_key);
  return std::clamp(remembered > 0 ? remembered : (int)g_floor_ms + 8, (int)g_floor_ms, 120);
}
// Mode 0 Auto (adaptive from start_ms, never below the floor); 1 Low latency (the slider, fixed).
void configure_policy(int mode, int ms) {
  if (mode == 0) {
    g_policy.configure(0, (int)g_floor_ms);
    g_policy.target_ms = (uint32_t)ms;
  } else g_policy.configure(1, std::max(10, ms));
  g_match_target_ms.store(0);
  g_target_ms.store(g_policy.target_ms);
}

void wav_header(FILE* f, uint32_t data_bytes, uint32_t rate = SAMPLE_RATE) {
  auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
  auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
  std::fwrite("RIFF", 1, 4, f); u32(36 + data_bytes); std::fwrite("WAVE", 1, 4, f);
  std::fwrite("fmt ", 1, 4, f); u32(16); u16(1); u16(2); u32(rate); u32(rate * 4); u16(4); u16(16);
  std::fwrite("data", 1, 4, f); u32(data_bytes);
}

// The same band-limited converter as the Windows output and the music player.
using audio_resampling::SINC_TAPS;
audio_resampling::SincTable g_sinc;

std::atomic<int> g_ui_sound_request{0};
struct UiTick { int remaining = 0, total = 0; double step = 0, phase = 0, level = 0; } g_ui_tick;
void mix_ui_sound(float* out, size_t frames, int volume, uint32_t rate) {
  if (const int kind = g_ui_sound_request.exchange(0)) {
    const double freq = kind == 1 ? 740.0 : kind == 2 ? 990.0 : 590.0;
    const double seconds = kind == 1 ? 0.030 : 0.055;
    g_ui_tick.total = g_ui_tick.remaining = (int)(rate * seconds);
    g_ui_tick.step = 6.283185307179586 * freq / rate;
    g_ui_tick.phase = 0.0;
    g_ui_tick.level = (kind == 1 ? 0.045 : 0.065) * 32767.0;
  }
  if (g_ui_tick.remaining <= 0 || volume <= 0) return;
  const double gain = g_ui_tick.level * volume / 100.0;
  for (size_t i = 0; i < frames && g_ui_tick.remaining > 0; ++i, --g_ui_tick.remaining) {
    const double env = (double)g_ui_tick.remaining / g_ui_tick.total;
    const double v = std::sin(g_ui_tick.phase) * env * env * gain;
    g_ui_tick.phase += g_ui_tick.step;
    for (int c = 0; c < 2; ++c) out[i * 2 + c] += (float)v;
  }
}

// One device period: resample the ring into `frames` stereo frames at the device rate.
void render(float* out, size_t frames) {
  const uint64_t write = g_ring_write.load(std::memory_order_acquire);
  uint64_t read = g_ring_read.load(std::memory_order_relaxed);
  const size_t fill = (size_t)(write - read);
  if (g_reconfigure.exchange(false, std::memory_order_acq_rel))
    configure_policy(g_reconfigure_mode.load(), g_reconfigure_ms.load());
  // A match keeps its own queue: what menus grew it to is put back to the match's value when a match starts.
  {
    static bool was_gameplay = false;
    const bool gameplay = g_gameplay.load(std::memory_order_relaxed);
    if (g_policy.adaptive) {
      if (!g_match_target_ms.load(std::memory_order_relaxed)) g_match_target_ms.store(g_policy.target_ms);
      if (gameplay != was_gameplay) {
        if (gameplay) { g_policy.target_ms = std::max(g_policy.floor_ms, g_match_target_ms.load()); g_policy.clean_frames = 0; }
        else g_match_target_ms.store(g_policy.target_ms);
      } else if (gameplay) g_match_target_ms.store(g_policy.target_ms);
      g_target_ms.store(g_policy.target_ms, std::memory_order_relaxed);
    }
    was_gameplay = gameplay;
  }
  // The queue can change while this callback runs. Use one snapshot per period.
  const size_t target = SAMPLE_RATE * g_target_ms.load(std::memory_order_relaxed) / 1000;
  if (g_priming) {
    if (fill < target + (size_t)g_sinc.taps) {   // not enough queued yet: silence, no underrun counted
      std::memset(out, 0, frames * 2 * sizeof(float));
      return;
    }
    g_priming = false;
  }
  // The clock correction: a slow average of the fill against the target nudges the ratio within
  // MAX_RATE_SHIFT, and a learned skew carries the steady part (the two crystals' difference).
  g_fill_average += (fill - g_fill_average) * 0.01;
  const double error = (g_fill_average - (double)target) / target;
  g_skew = std::clamp(g_skew + error * 1e-6, -MAX_SKEW, MAX_SKEW);
  const double shift = std::clamp(error * 0.004, -MAX_RATE_SHIFT, MAX_RATE_SHIFT);
  g_rate = (1.0 + g_skew + shift) * g_speed.load(std::memory_order_relaxed);
  const double step = g_rate * SAMPLE_RATE / g_device_rate;
  if (g_rate < g_rate_min.load()) g_rate_min.store(g_rate);
  if (g_rate > g_rate_max.load()) g_rate_max.store(g_rate);
  const int volume = output_volume();
  uint64_t starved = 0;
  for (size_t i = 0; i < frames; ++i) {
    const uint64_t base = read;
    if (base + g_sinc.taps / 2 + 1 >= write) {   // ran dry: hold the last sample
      out[i * 2] = g_last_output[0]; out[i * 2 + 1] = g_last_output[1];
      ++starved;
      continue;
    }
    const auto filtered = g_sinc.stereo(g_phase, [&](int offset) { return g_ring[(base + offset) & RING_MASK]; });
    for (int ch = 0; ch < 2; ++ch) {
      out[i * 2 + ch] = (float)(filtered[ch] * volume / 100.0);
      g_last_output[ch] = out[i * 2 + ch];
    }
    g_phase += step;
    const double whole = std::floor(g_phase);
    read += (uint64_t)whole;
    g_phase -= whole;
  }
  if (starved) {
    g_underruns.fetch_add(1, std::memory_order_relaxed);
    g_underrun_frames.fetch_add(starved, std::memory_order_relaxed);
    g_priming = true;   // refill to the target before playing again, as the Windows path does
    // A gap because the game stopped handing over blocks (a load, a hitch) is not the buffer's fault; only a gap
    // while the game kept its pace means the queue is too small for this Mac.
    const int64_t quiet_ms = (now_ns() - g_last_push_ns.load(std::memory_order_relaxed)) / 1000000;
    const bool game_stalled = quiet_ms > 10 + (int64_t)frames * 1000 / std::max<uint32_t>(g_device_rate, 1);
    if (!game_stalled && g_policy.gap(starved, g_device_rate))
      (g_gameplay.load(std::memory_order_relaxed) ? g_grows : g_menu_grows).fetch_add(1, std::memory_order_relaxed);
  } else g_policy.clean((uint32_t)frames, g_device_rate);
  if (g_policy.adaptive) g_target_ms.store(g_policy.target_ms, std::memory_order_relaxed);
  g_ring_read.store(read, std::memory_order_release);
}

void callback(float* out, size_t frames) {
  // AudioOutputUnitStart can call back before open() returns the device rate.
  if (!g_callback_ready.load(std::memory_order_acquire)) {
    std::fill_n(out, frames * 2, 0.0f);
    return;
  }
  render(out, frames);
#ifndef MELEE_NO_SLIPPI
  slippi::jukebox::mix(out, frames, output_volume() / 100.0, (double)g_device_rate / g_rate, g_device_rate);
#endif
  // Voice chat: its own volume, under the game's mute and the YouGame page's master (audio.cpp).
  voice::mix(out, frames, g_device_rate, output_volume() > 0 ? g_page_volume.load() / 100.0 : 0.0);
  mix_ui_sound(out, frames, output_volume(), g_device_rate);
  for (size_t i = 0; i < frames * 2; ++i) out[i] = audio_pcm_float(out[i]);
}

// Mac modes: 0 Auto (256-frame periods, the queue sized as Windows Auto sizes it), 1 Low latency (128-frame periods, the queue
// set by the slider). The Windows-only modes saved in a shared settings file play as Auto.
bool open_device() {
  g_callback_ready.store(false, std::memory_order_release);
  const int mode = g_requested_mode.load();
  const uint32_t period = mode == 1 ? 128 : 256;
  mac_audio::Opened opened;
  std::string error;
  if (!mac_audio::open(g_requested_device, period, callback, &opened, &error)) {
    log("audio: cannot open an output device (%s)", error.c_str());
    return false;
  }
  if (!g_requested_device.empty() && opened.follows_default)
    log("audio: the chosen device is not connected; using the system output");
  g_device = true;
  g_follows_default = opened.follows_default;
  g_device_rate = opened.rate;
  g_device_samples = (uint16_t)std::min<uint32_t>(opened.period_frames, 65535);
  g_sinc.build(g_device_rate);
  const uint32_t rate = std::max<uint32_t>(g_device_rate, 1);
  // The smallest ring that never runs dry by design: one device period taken per callback, one 5 ms block handed
  // over at a time, 2 ms of scheduling slack (Windows' two-stage floor).
  const uint32_t period_ms = (uint32_t)(((uint64_t)opened.period_frames * 1000 + rate - 1) / rate);
  g_floor_ms = std::max<uint32_t>(AUTO_FLOOR_MS, period_ms + 5 + 2);
  g_auto_key = (opened.uid.empty() ? opened.name : opened.uid) + " period " + std::to_string(opened.period_frames);
  configure_policy(mode, mode == 0 ? auto_start_ms() : g_requested_buffer_ms.load());
  g_grows.store(0); g_menu_grows.store(0);
  const int target_ms = (int)g_policy.target_ms;
  g_engine_period_us.store((uint32_t)((uint64_t)opened.period_frames * 1000000 / rate));
  // What the device adds after the game's queue: one period plus its own latency and safety offset.
  g_device_queue_ms.store((uint32_t)(((uint64_t)opened.period_frames + opened.device_latency_frames) * 1000 / rate));
  g_priming = true;
#ifndef MELEE_NO_SLIPPI
  slippi::jukebox::set_output_rate(g_device_rate);
#endif
  g_callback_ready.store(true, std::memory_order_release);
  log("audio: coreaudio (%s%s), %u Hz, %u-frame periods, device latency %u frames, buffer %d ms%s",
      opened.name.empty() ? "unnamed device" : opened.name.c_str(), opened.follows_default ? ", system output" : "",
      g_device_rate, opened.period_frames, opened.device_latency_frames, target_ms,
      mode == 0 ? (" (Auto, floor " + std::to_string(g_floor_ms) + " ms)").c_str() : " (Low latency)");
  return true;
}
}  // namespace

void audio_set_volume(int volume) { g_volume.store(std::clamp(volume, 0, 100)); }
void audio_set_page_volume(int volume) { g_page_volume.store(std::clamp(volume, 0, 100)); }
void audio_set_muted(bool muted) { g_muted.store(muted, std::memory_order_relaxed); }
void audio_set_device(const char* id) { g_requested_device = id ? id : ""; }
void audio_set_remember(bool remember) { g_remember = remember; }
void audio_set_speed(double speed) { g_speed.store(std::clamp(speed, 0.5, 2.0), std::memory_order_relaxed); }
void audio_set_gameplay(bool on) { g_gameplay.store(on, std::memory_order_relaxed); }
std::vector<AudioDevice> audio_list_devices() {
  std::vector<AudioDevice> out;
  for (const auto& d : mac_audio::list_outputs()) out.push_back({d.uid, d.name});
  return out;
}
bool audio_exclusive() { return false; }
// ASIO is a Windows driver model; CoreAudio's own short buffers are the Mac's low-latency path.
void audio_set_asio(const char*, int) {}
std::vector<std::string> audio_list_asio_drivers() { return {}; }
bool audio_asio_info(AsioStatus*) { return false; }
void audio_set_buffering(int mode, int milliseconds) {
  const int m = mode == 1 ? 1 : 0;
  const bool changed = m != g_requested_mode.load() || (m == 1 && milliseconds != g_requested_buffer_ms.load());
  g_requested_mode.store(m);
  g_requested_buffer_ms.store(std::clamp(milliseconds, 5, 200));
  if (!changed) return;
  // Auto keeps its own queue; switching modes or moving the Low latency slider hands the callback a new one.
  const int ms = m == 0 ? auto_start_ms() : std::clamp(milliseconds, 10, 200);
  g_reconfigure_mode.store(m); g_reconfigure_ms.store(ms);
  if (g_device) g_reconfigure.store(true, std::memory_order_release);
  else g_target_ms.store((uint32_t)ms);
}
uint32_t audio_target_ms() { return g_target_ms.load(); }
uint32_t audio_device_queue_ms() { return g_device_queue_ms.load(); }
uint32_t audio_engine_period_us() { return g_engine_period_us.load(); }
int audio_volume() { return g_volume.load(); }
bool audio_running() { return g_open; }

bool audio_open(int volume_percent, const char* wav_dump_path, bool open) {
  if (wav_dump_path && *wav_dump_path) {
    g_wav = std::fopen(wav_dump_path, "wb");
    if (g_wav) { wav_header(g_wav, 0); g_wav_bytes = 0; g_open = true; }
    else log("audio: cannot open %s", wav_dump_path);
  }
  if (!open) return g_open;
  g_volume = std::clamp(volume_percent, 0, 100);
  if (!open_device()) return g_open;
  g_open = true;
  return true;
}

void audio_reset_stream() {
  const bool had_device = g_device != 0;
  const int volume = audio_volume();
  auto* wav = g_wav; g_wav = nullptr; // a data sink continues across a device reset
  audio_close();
  g_ring_write.store(0); g_ring_read.store(0); g_phase = 0;
  g_rate = 1; g_fill_average = 0; g_skew = 0;
  std::memset(g_ring, 0, sizeof g_ring); g_last_output[0] = g_last_output[1] = 0;
  g_ui_sound_request.store(0);
  if (had_device) audio_open(volume, nullptr, true);
  g_wav = wav;
  if (wav) g_open = true;
}
void audio_close() {
  if (g_device) {
    mac_audio::close();
    g_device = false;
    if (g_policy.adaptive) {
      const uint32_t match = g_match_target_ms.load() ? g_match_target_ms.load() : g_policy.target_ms;
      if (g_remember && !g_wav) auto_memory_save(g_auto_key, (int)match);   // the match's queue, not a menu's
      log("audio: Auto ended at %u ms (floor %u ms, %u increases after gaps, %u more in menus; matches at %u ms)",
          g_policy.target_ms, g_floor_ms, g_grows.load(), g_menu_grows.load(), match);
    }
  }
  if (g_wav) {
    std::fseek(g_wav, 0, SEEK_SET);
    wav_header(g_wav, g_wav_bytes);
    std::fclose(g_wav); g_wav = nullptr;
  }
  g_open = false;
}

static void push_ordered(const uint8_t* samples, size_t bytes, bool little_endian) {
  if (g_reopening.load(std::memory_order_acquire)) return;
  if (g_device && g_follows_default && mac_audio::system_output_changed()) {
    g_reopening.store(true, std::memory_order_release);
    std::thread([] {
      log("audio: the system output changed; reopening");
      audio_reset_stream();
      g_reopening.store(false, std::memory_order_release);
    }).detach();
    return;
  }
  if (!g_open || g_muted.load(std::memory_order_relaxed)) return;
  for (size_t off = 0; off + BLOCK_BYTES <= bytes; off += BLOCK_BYTES) {
    int16_t converted[BLOCK_BYTES / 2];
    const uint8_t* src = samples + off;
    for (int i = 0; i < BLOCK_BYTES / 4; ++i) {
      const int16_t r = little_endian ? (int16_t)(src[i * 4] | (src[i * 4 + 1] << 8)) : (int16_t)((src[i * 4] << 8) | src[i * 4 + 1]);
      const int16_t l = little_endian ? (int16_t)(src[i * 4 + 2] | (src[i * 4 + 3] << 8)) : (int16_t)((src[i * 4 + 2] << 8) | src[i * 4 + 3]);
      converted[i * 2] = l; converted[i * 2 + 1] = r;
    }
    if (g_wav) { std::fwrite(converted, 1, BLOCK_BYTES, g_wav); g_wav_bytes += BLOCK_BYTES; }
    constexpr size_t frames = BLOCK_BYTES / 4;
    if (!g_device) { g_frames += frames; continue; }
    const uint64_t write = g_ring_write.load(std::memory_order_relaxed);
    if (write + frames - g_ring_read.load(std::memory_order_acquire) > RING_FRAMES - SINC_TAPS * 4) { ++g_dropped; continue; }
    for (size_t i = 0; i < frames; ++i) {
      g_ring[(write + i) & RING_MASK][0] = converted[i * 2];
      g_ring[(write + i) & RING_MASK][1] = converted[i * 2 + 1];
    }
    g_ring_write.store(write + frames, std::memory_order_release);
    g_last_push_ns.store(now_ns(), std::memory_order_relaxed);
    g_frames += frames;
  }
}
void audio_push(const uint8_t* be_samples, size_t bytes) { push_ordered(be_samples, bytes, false); }
void audio_push_native(const uint8_t* le_samples, size_t bytes) { push_ordered(le_samples, bytes, true); }

void audio_trace_event(const char* name) {
  if (!g_trace) return;
  std::lock_guard<std::mutex> lock(g_trace_mutex);
  std::fprintf(g_trace, "%s %lld\n", name, (long long)now_ns());
  std::fflush(g_trace);
}
bool audio_tracing() { return g_trace != nullptr; }
uint64_t audio_pushed_frames() { return g_frames.load(); }
void audio_ui_sound(int kind) { g_ui_sound_request.store(kind); }
uint64_t audio_dropped_blocks() { return g_dropped.load(); }
uint64_t audio_underruns(uint64_t* silent_ms) {
  if (silent_ms) *silent_ms = g_underrun_frames.load() * 1000 / std::max<uint32_t>(g_device_rate, 1);
  return g_underruns.load();
}
void audio_rate_range(double* low, double* high) { if (low) *low = g_rate_min.load(); if (high) *high = g_rate_max.load(); }
uint32_t audio_buffered_ms() { return (uint32_t)((g_ring_write.load() - g_ring_read.load()) * 1000 / SAMPLE_RATE); }

}  // namespace host
