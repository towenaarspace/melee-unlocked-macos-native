// Exercise the Mac audio host without real hardware or changing the system output.
// Build from the repository root on macOS with
// clang++ -std=c++17 -DMELEE_NO_SLIPPI -DMELEE_LINUX -Iport/mac -Iport/linux/compat
//   -Iport/runtime/{host,gx,ppc,abi,mu_net} -Iport/app -Iport/third_party
//   -include port/linux/compat/windows.h port/mac/audio_coreaudio.cpp
//   port/tests/mac_audio_callback_test.cpp -o /tmp/mac_audio_callback_test
// SPDX-License-Identifier: GPL-2.0-or-later
#include "audio.h"
#include "coreaudio_out.h"
#include <algorithm>
#include <cassert>

namespace {
int mixes = 0;
mac_audio::RenderFn render = nullptr;
}

namespace host {
void log(const char*, ...) {}
namespace voice {
void mix(float*, size_t, uint32_t, double) { ++mixes; }
}
}

namespace mac_audio {
std::vector<OutputDevice> list_outputs() { return {}; }
void close() { render = nullptr; }

bool open(const std::string&, uint32_t period, RenderFn callback, Opened* out, std::string*) {
  // The hardware can request audio before it has returned its rate to the host.
  render = callback;
  float samples[32];
  std::fill_n(samples, 32, 1.0f);
  const int before = mixes;
  render(samples, 16);
  assert(mixes == before);
  for (float sample : samples) assert(sample == 0.0f);
  out->rate = 48000;
  out->period_frames = period;
  return true;
}
}

int main() {
  host::audio_set_buffering(1, 30);
  if (!host::audio_open(0, nullptr, true)) return 1;
  float samples[32]{};
  render(samples, 16);
  assert(mixes == 1);
  host::audio_set_buffering(1, 16);
  assert(host::audio_target_ms() == 16);
  host::audio_set_buffering(1, 5);
  assert(host::audio_target_ms() == 10);
  host::audio_set_buffering(0, 16);
  assert(host::audio_target_ms() == 32);
  host::audio_reset_stream();
  render(samples, 16);
  assert(mixes == 2);
  host::audio_close();
}
