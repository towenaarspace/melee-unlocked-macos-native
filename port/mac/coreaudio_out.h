// Mac audio output device: a CoreAudio output unit (AUHAL), apart from the host's headers so the
// Win32 compatibility types never meet CoreAudio's. audio_coreaudio.cpp owns the game's sound and
// calls in here only to list devices and to open the one it plays on.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace mac_audio {

struct OutputDevice {
  std::string uid;    // CoreAudio's persistent device UID: what the settings file keeps
  std::string name;   // what the settings menu shows
};

// Every device with at least one output channel, in CoreAudio's order.
std::vector<OutputDevice> list_outputs();

// Called on CoreAudio's real-time thread for each device period: fill `frames` interleaved stereo
// float frames at the opened rate. No locks, no allocation.
using RenderFn = void (*)(float* out, size_t frames);

struct Opened {
  uint32_t rate = 48000;            // the device's own rate: the unit does no second conversion
  uint32_t period_frames = 0;       // the I/O buffer CoreAudio granted this process
  uint32_t device_latency_frames = 0;   // the device's own latency, safety offset and stream latency
  std::string name;                 // the device that plays
  std::string uid;                  // its CoreAudio UID (the system output's current device when following it)
  bool follows_default = false;     // the system output: switching it in macOS moves the game with it
};

// uid empty: the system output, followed when it changes. A uid that is not connected opens the
// system output instead (opened->follows_default says so). want_period_frames is clamped to the
// device's allowed range.
bool open(const std::string& uid, uint32_t want_period_frames, RenderFn render, Opened* opened, std::string* error);
void close();

// True once after the system output changed while the opened unit follows it. The unit moves on its own, but
// keeps the old device's buffer size and the caller's numbers: reopen to set them up for the new device.
bool system_output_changed();

}  // namespace mac_audio
