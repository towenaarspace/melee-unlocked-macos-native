// Mac audio latency: CoreAudio (the fork's mac_audio output, port/mac/coreaudio_out.cpp) against SDL2's audio
// (the settings of port/linux/full/audio_sdl.cpp), measured the same way. Both play a short click into a loopback
// device; a CoreAudio input unit on the same device hears it. Latency = when the click comes back in (input
// timestamp) minus when the output callback handed it over (mach time at callback entry). The input side is the
// same for every run, so the difference between paths is exact even though the absolute numbers include the
// loopback's own input time. The game adds its sound queue on top (32 ms Auto on CoreAudio, 40 ms Auto on SDL, the
// slider in Low latency on both).
// Build and run: port/mac/tests/audio_latency/run.sh [device name, default "Pro Tools Audio Bridge 2-A"]
// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../coreaudio_out.h"
#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
#include <SDL2/SDL.h>
#include <mach/mach_time.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

namespace {
constexpr double kRate = 48000.0;
constexpr int kInterval = 4800;        // frames between clicks: 100 ms after the last one came back
constexpr int kClick = 16;             // click length in frames
constexpr int kSamples = 60;           // measured clicks per run
constexpr float kThreshold = 0.3f;

mach_timebase_info_data_t g_timebase;
double ticks_to_ms(double ticks) { return ticks * g_timebase.numer / g_timebase.denom / 1e6; }
double ms_to_ticks(double ms) { return ms * 1e6 * g_timebase.denom / g_timebase.numer; }

enum State { kArmed, kWaiting };
std::atomic<int> g_state{kArmed};
std::atomic<uint64_t> g_emit_time{0};
std::atomic<int> g_since{0};
std::vector<double> g_results;
std::atomic<int> g_count{0};

// Output side (both paths): every kInterval frames while armed, start the buffer with a click.
void render(float* out, size_t frames) {
  std::fill_n(out, frames * 2, 0.0f);
  const int since = g_since.fetch_add((int)frames) + (int)frames;
  if (g_state.load() == kArmed && since >= kInterval) {
    g_emit_time.store(mach_absolute_time());
    for (size_t i = 0; i < std::min<size_t>(kClick, frames); ++i) out[i * 2] = out[i * 2 + 1] = 0.9f;
    g_since.store(0);
    g_state.store(kWaiting);
  }
}
void sdl_callback(void*, Uint8* stream, int bytes) { render((float*)stream, (size_t)bytes / 8); }

// Input side: a HAL input unit on the loopback device.
AudioComponentInstance g_input = nullptr;
std::vector<float> g_in_buffer(8192 * 8);
UInt32 g_in_channels = 2;

OSStatus input_proc(void*, AudioUnitRenderActionFlags* flags, const AudioTimeStamp* stamp, UInt32 bus, UInt32 frames,
                    AudioBufferList*) {
  AudioBufferList list{};
  list.mNumberBuffers = 1;
  list.mBuffers[0].mNumberChannels = g_in_channels;
  list.mBuffers[0].mDataByteSize = frames * g_in_channels * sizeof(float);
  list.mBuffers[0].mData = g_in_buffer.data();
  if (AudioUnitRender(g_input, flags, stamp, bus, frames, &list) != noErr) return noErr;
  if (g_state.load() != kWaiting) return noErr;
  const uint64_t emitted = g_emit_time.load();
  for (UInt32 i = 0; i < frames; ++i) {
    if (std::fabs(g_in_buffer[i * g_in_channels]) < kThreshold) continue;
    const double heard = (double)stamp->mHostTime + ms_to_ticks(i * 1000.0 / kRate);
    const double ms = ticks_to_ms(heard - (double)emitted);
    if (ms > 0 && g_count.load() < kSamples) { g_results[g_count.load()] = ms; g_count.fetch_add(1); }
    g_since.store(0);
    g_state.store(kArmed);
    break;
  }
  return noErr;
}

AudioObjectID find_device(const std::string& uid) {
  CFStringRef cf = CFStringCreateWithCString(nullptr, uid.c_str(), kCFStringEncodingUTF8);
  AudioObjectID id = kAudioObjectUnknown;
  AudioValueTranslation t{&cf, sizeof cf, &id, sizeof id};
  const AudioObjectPropertyAddress a{kAudioHardwarePropertyDeviceForUID, kAudioObjectPropertyScopeGlobal,
                                     kAudioObjectPropertyElementMain};
  UInt32 size = sizeof t;
  AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, nullptr, &size, &t);
  CFRelease(cf);
  return id;
}

bool open_input(AudioObjectID device) {
  AudioComponentDescription d{kAudioUnitType_Output, kAudioUnitSubType_HALOutput, kAudioUnitManufacturer_Apple, 0, 0};
  AudioComponent c = AudioComponentFindNext(nullptr, &d);
  if (!c || AudioComponentInstanceNew(c, &g_input) != noErr) return false;
  UInt32 on = 1, off = 0;
  AudioUnitSetProperty(g_input, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Input, 1, &on, sizeof on);
  AudioUnitSetProperty(g_input, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Output, 0, &off, sizeof off);
  if (AudioUnitSetProperty(g_input, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &device,
                           sizeof device) != noErr) return false;
  UInt32 period = 64;   // short input periods: the click is timed to the sample anyway
  AudioUnitSetProperty(g_input, kAudioDevicePropertyBufferFrameSize, kAudioUnitScope_Global, 0, &period, sizeof period);
  AudioStreamBasicDescription f{};
  f.mSampleRate = kRate; f.mFormatID = kAudioFormatLinearPCM;
  f.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
  f.mChannelsPerFrame = g_in_channels; f.mBitsPerChannel = 32; f.mFramesPerPacket = 1;
  f.mBytesPerFrame = f.mBytesPerPacket = 4 * g_in_channels;
  if (AudioUnitSetProperty(g_input, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 1, &f, sizeof f) != noErr)
    return false;
  AURenderCallbackStruct cb{input_proc, nullptr};
  AudioUnitSetProperty(g_input, kAudioOutputUnitProperty_SetInputCallback, kAudioUnitScope_Global, 0, &cb, sizeof cb);
  return AudioUnitInitialize(g_input) == noErr && AudioOutputUnitStart(g_input) == noErr;
}

void reset() {
  g_results.assign(kSamples, 0.0);
  g_count.store(0); g_since.store(0); g_state.store(kArmed);
}

// Wait for the clicks; a click lost for a second is sent again.
bool collect() {
  std::this_thread::sleep_for(std::chrono::milliseconds(500));   // settle
  g_count.store(0);
  for (int waited = 0; g_count.load() < kSamples && waited < 30000; waited += 10) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (g_state.load() == kWaiting && ticks_to_ms((double)(mach_absolute_time() - g_emit_time.load())) > 1000) {
      g_since.store(0); g_state.store(kArmed);
    }
  }
  return g_count.load() >= kSamples;
}

void report(const char* name, const std::string& detail) {
  std::vector<double> r(g_results.begin(), g_results.begin() + g_count.load());
  if (r.empty()) { std::printf("%-26s no clicks came back\n", name); return; }
  std::sort(r.begin(), r.end());
  double sum = 0; for (double v : r) sum += v;
  std::printf("%-26s median %6.2f ms  min %6.2f  max %6.2f  mean %6.2f  (%zu clicks; %s)\n", name, r[r.size() / 2],
              r.front(), r.back(), sum / r.size(), r.size(), detail.c_str());
}
}  // namespace

int main(int argc, char** argv) {
  mach_timebase_info(&g_timebase);
  const std::string want = argc > 1 ? argv[1] : "Pro Tools Audio Bridge 2-A";
  std::string uid;
  for (const auto& d : mac_audio::list_outputs()) if (d.name == want) uid = d.uid;
  if (uid.empty()) { std::fprintf(stderr, "No output device named \"%s\"\n", want.c_str()); return 2; }
  if (!open_input(find_device(uid))) { std::fprintf(stderr, "Cannot open the input of \"%s\"\n", want.c_str()); return 2; }
  std::printf("Loopback: %s\n\n", want.c_str());

  // CoreAudio, as audio_coreaudio.cpp opens it: Auto 256-frame periods, Low latency 128.
  for (uint32_t period : {256u, 128u}) {
    reset();
    mac_audio::Opened opened;
    std::string error;
    if (!mac_audio::open(uid, period, render, &opened, &error)) { std::printf("CoreAudio: %s\n", error.c_str()); continue; }
    collect();
    mac_audio::close();
    report(period == 256 ? "CoreAudio Auto" : "CoreAudio Low latency",
           std::to_string(opened.period_frames) + "-frame periods, device latency " +
               std::to_string(opened.device_latency_frames) + " frames");
  }

  // SDL2, as audio_sdl.cpp opens it: Auto 512 samples, Low latency 256.
  if (SDL_Init(SDL_INIT_AUDIO) != 0) { std::printf("SDL: %s\n", SDL_GetError()); return 1; }
  for (Uint16 samples : {(Uint16)512, (Uint16)256}) {
    reset();
    SDL_AudioSpec w{}, have{};
    w.freq = 48000; w.format = AUDIO_F32SYS; w.channels = 2; w.samples = samples; w.callback = sdl_callback;
    SDL_AudioDeviceID dev = SDL_OpenAudioDevice(want.c_str(), 0, &w, &have,
                                                SDL_AUDIO_ALLOW_FREQUENCY_CHANGE | SDL_AUDIO_ALLOW_SAMPLES_CHANGE);
    if (!dev) { std::printf("SDL: %s\n", SDL_GetError()); continue; }
    SDL_PauseAudioDevice(dev, 0);
    collect();
    SDL_CloseAudioDevice(dev);
    report(samples == 512 ? "SDL Auto" : "SDL Low latency",
           std::string(SDL_GetCurrentAudioDriver()) + ", " + std::to_string(have.samples) + "-sample periods, " +
               std::to_string(have.freq) + " Hz");
  }
  SDL_Quit();
  AudioOutputUnitStop(g_input);
  return 0;
}
