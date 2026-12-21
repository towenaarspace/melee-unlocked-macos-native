// Mac audio output device through CoreAudio's AUHAL output unit (see coreaudio_out.h).
// SPDX-License-Identifier: GPL-2.0-or-later
#include "coreaudio_out.h"
#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
#include <algorithm>
#include <atomic>
#include <dispatch/dispatch.h>
#include <cstdio>

namespace mac_audio {
namespace {
AudioComponentInstance g_unit = nullptr;
RenderFn g_render = nullptr;
std::atomic<bool> g_output_changed{false};
bool g_listening = false;
const AudioObjectPropertyAddress kDefaultOutput{kAudioHardwarePropertyDefaultOutputDevice,
                                                kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
// On a queue of its own: a plain listener is told on the main thread's run loop, which the game's main-thread
// renderer does not give it.
dispatch_queue_t listener_queue() {
  static dispatch_queue_t queue = dispatch_queue_create("melee.audio.output-change", DISPATCH_QUEUE_SERIAL);
  return queue;
}
const AudioObjectPropertyListenerBlock kDefaultOutputListener = ^(UInt32, const AudioObjectPropertyAddress*) {
  g_output_changed.store(true, std::memory_order_release);
};

std::string from_cf(CFStringRef s) {
  if (!s) return {};
  char buffer[512];
  if (CFStringGetCString(s, buffer, sizeof buffer, kCFStringEncodingUTF8)) return buffer;
  return {};
}

template <typename T>
bool get(AudioObjectID object, AudioObjectPropertySelector selector, AudioObjectPropertyScope scope, T* value) {
  const AudioObjectPropertyAddress address{selector, scope, kAudioObjectPropertyElementMain};
  UInt32 size = sizeof(T);
  return AudioObjectGetPropertyData(object, &address, 0, nullptr, &size, value) == noErr;
}

std::string string_property(AudioObjectID object, AudioObjectPropertySelector selector) {
  CFStringRef value = nullptr;
  if (!get(object, selector, kAudioObjectPropertyScopeGlobal, &value) || !value) return {};
  std::string out = from_cf(value);
  CFRelease(value);
  return out;
}

uint32_t output_channels(AudioObjectID device) {
  const AudioObjectPropertyAddress address{kAudioDevicePropertyStreamConfiguration, kAudioObjectPropertyScopeOutput,
                                           kAudioObjectPropertyElementMain};
  UInt32 size = 0;
  if (AudioObjectGetPropertyDataSize(device, &address, 0, nullptr, &size) != noErr || size == 0) return 0;
  std::vector<uint8_t> storage(size);
  auto* list = reinterpret_cast<AudioBufferList*>(storage.data());
  if (AudioObjectGetPropertyData(device, &address, 0, nullptr, &size, list) != noErr) return 0;
  uint32_t channels = 0;
  for (UInt32 i = 0; i < list->mNumberBuffers; ++i) channels += list->mBuffers[i].mNumberChannels;
  return channels;
}

AudioObjectID device_for_uid(const std::string& uid) {
  const AudioObjectPropertyAddress address{kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal,
                                           kAudioObjectPropertyElementMain};
  UInt32 size = 0;
  if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &address, 0, nullptr, &size) != noErr) return kAudioObjectUnknown;
  std::vector<AudioObjectID> ids(size / sizeof(AudioObjectID));
  if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &address, 0, nullptr, &size, ids.data()) != noErr) return kAudioObjectUnknown;
  for (AudioObjectID id : ids)
    if (output_channels(id) > 0 && string_property(id, kAudioDevicePropertyDeviceUID) == uid) return id;
  return kAudioObjectUnknown;
}

OSStatus render_callback(void*, AudioUnitRenderActionFlags* flags, const AudioTimeStamp*, UInt32, UInt32 frames,
                         AudioBufferList* data) {
  if (!data || data->mNumberBuffers == 0) return noErr;
  float* out = static_cast<float*>(data->mBuffers[0].mData);
  const size_t capacity = data->mBuffers[0].mDataByteSize / (2 * sizeof(float));
  const size_t n = std::min<size_t>(frames, capacity);
  if (g_render && out) g_render(out, n);
  else if (out) {
    std::fill(out, out + n * 2, 0.0f);
    if (flags) *flags |= kAudioUnitRenderAction_OutputIsSilence;
  }
  return noErr;
}

bool fail(std::string* error, const char* what, OSStatus status) {
  if (error) {
    char text[160];
    std::snprintf(text, sizeof text, "%s (CoreAudio error %d)", what, (int)status);
    *error = text;
  }
  if (g_unit) { AudioComponentInstanceDispose(g_unit); g_unit = nullptr; }
  return false;
}
}  // namespace

std::vector<OutputDevice> list_outputs() {
  std::vector<OutputDevice> out;
  const AudioObjectPropertyAddress address{kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal,
                                           kAudioObjectPropertyElementMain};
  UInt32 size = 0;
  if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &address, 0, nullptr, &size) != noErr) return out;
  std::vector<AudioObjectID> ids(size / sizeof(AudioObjectID));
  if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &address, 0, nullptr, &size, ids.data()) != noErr) return out;
  for (AudioObjectID id : ids) {
    if (output_channels(id) == 0) continue;
    OutputDevice d{string_property(id, kAudioDevicePropertyDeviceUID), string_property(id, kAudioObjectPropertyName)};
    if (!d.uid.empty()) out.push_back(d.name.empty() ? OutputDevice{d.uid, d.uid} : d);
  }
  return out;
}

bool open(const std::string& uid, uint32_t want_period_frames, RenderFn render, Opened* opened, std::string* error) {
  close();
  Opened result;
  AudioObjectID device = uid.empty() ? kAudioObjectUnknown : device_for_uid(uid);
  result.follows_default = device == kAudioObjectUnknown;

  // The default output unit follows the system output as it changes; a named device needs AUHAL.
  AudioComponentDescription description{kAudioUnitType_Output,
                                        result.follows_default ? kAudioUnitSubType_DefaultOutput : kAudioUnitSubType_HALOutput,
                                        kAudioUnitManufacturer_Apple, 0, 0};
  AudioComponent component = AudioComponentFindNext(nullptr, &description);
  if (!component) return fail(error, "no output unit", -1);
  OSStatus status = AudioComponentInstanceNew(component, &g_unit);
  if (status != noErr) return fail(error, "cannot create the output unit", status);
  if (!result.follows_default) {
    status = AudioUnitSetProperty(g_unit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &device, sizeof device);
    if (status != noErr) return fail(error, "cannot select the output device", status);
  } else {
    UInt32 size = sizeof device;
    AudioUnitGetProperty(g_unit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &device, &size);
  }

  Float64 rate = 48000.0;
  if (!get(device, kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeOutput, &rate) || rate < 8000.0) rate = 48000.0;
  result.rate = (uint32_t)rate;

  // This process's I/O buffer, inside what the device allows.
  AudioValueRange range{0, 0};
  UInt32 frames = want_period_frames;
  if (get(device, kAudioDevicePropertyBufferFrameSizeRange, kAudioObjectPropertyScopeGlobal, &range) && range.mMaximum > 0)
    frames = std::clamp<UInt32>(frames, (UInt32)range.mMinimum, (UInt32)range.mMaximum);
  {
    const AudioObjectPropertyAddress address{kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal,
                                             kAudioObjectPropertyElementMain};
    AudioObjectSetPropertyData(device, &address, 0, nullptr, sizeof frames, &frames);
  }
  UInt32 granted = 0;
  result.period_frames = get(device, kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal, &granted) ? granted : frames;

  UInt32 latency = 0, safety = 0;
  get(device, kAudioDevicePropertyLatency, kAudioObjectPropertyScopeOutput, &latency);
  get(device, kAudioDevicePropertySafetyOffset, kAudioObjectPropertyScopeOutput, &safety);
  result.device_latency_frames = latency + safety;
  result.name = string_property(device, kAudioObjectPropertyName);
  result.uid = string_property(device, kAudioDevicePropertyDeviceUID);

  AudioStreamBasicDescription format{};
  format.mSampleRate = rate;
  format.mFormatID = kAudioFormatLinearPCM;
  format.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
  format.mChannelsPerFrame = 2;
  format.mBitsPerChannel = 32;
  format.mFramesPerPacket = 1;
  format.mBytesPerFrame = format.mBytesPerPacket = 2 * sizeof(float);
  status = AudioUnitSetProperty(g_unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &format, sizeof format);
  if (status != noErr) return fail(error, "the device refused stereo float", status);

  g_render = render;
  AURenderCallbackStruct callback{render_callback, nullptr};
  status = AudioUnitSetProperty(g_unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &callback, sizeof callback);
  if (status != noErr) return fail(error, "cannot set the render callback", status);
  status = AudioUnitInitialize(g_unit);
  if (status != noErr) return fail(error, "cannot start the output unit", status);
  status = AudioOutputUnitStart(g_unit);
  if (status != noErr) { AudioUnitUninitialize(g_unit); return fail(error, "cannot start playback", status); }
  if (result.follows_default && !g_listening) {
    g_output_changed.store(false);
    g_listening = AudioObjectAddPropertyListenerBlock(kAudioObjectSystemObject, &kDefaultOutput, listener_queue(),
                                                      kDefaultOutputListener) == noErr;
  }
  if (opened) *opened = result;
  return true;
}

bool system_output_changed() { return g_output_changed.exchange(false, std::memory_order_acq_rel); }

void close() {
  if (g_listening) {
    AudioObjectRemovePropertyListenerBlock(kAudioObjectSystemObject, &kDefaultOutput, listener_queue(),
                                           kDefaultOutputListener);
    g_listening = false;
  }
  if (!g_unit) return;
  AudioOutputUnitStop(g_unit);
  AudioUnitUninitialize(g_unit);
  AudioComponentInstanceDispose(g_unit);
  g_unit = nullptr;
  g_render = nullptr;
}

}  // namespace mac_audio
