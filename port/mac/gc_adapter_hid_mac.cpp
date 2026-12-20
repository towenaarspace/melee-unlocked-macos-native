// macOS HID route for the GameCube adapter (gc_adapter_hid_mac.h).
// SPDX-License-Identifier: GPL-2.0-or-later
#include "gc_adapter_hid_mac.h"
#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/hid/IOHIDDevice.h>
#include <IOKit/hid/IOHIDKeys.h>
#include <IOKit/hid/IOHIDManager.h>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace mac_gc_hid {
namespace {
// libusb's error numbers, which the adapter reader understands.
constexpr int kErrIo = -1, kErrNoDevice = -4, kErrTimeout = -7;

std::mutex g_mutex;
std::condition_variable g_ready;
std::deque<std::vector<uint8_t>> g_reports;   // newest last; old ones dropped past a few
IOHIDDeviceRef g_device = nullptr;
bool g_removed = false;
std::vector<uint8_t> g_input_buffer;
std::thread g_loop_thread;
CFRunLoopRef g_loop = nullptr;
uint32_t g_in_len = 37, g_out_len = 5;

int number(IOHIDDeviceRef device, CFStringRef key) {
  int value = 0;
  if (CFTypeRef ref = IOHIDDeviceGetProperty(device, key))
    if (CFGetTypeID(ref) == CFNumberGetTypeID()) CFNumberGetValue((CFNumberRef)ref, kCFNumberIntType, &value);
  return value;
}

void on_input(void*, IOReturn result, void*, IOHIDReportType, uint32_t report_id, uint8_t* report, CFIndex length) {
  if (result != kIOReturnSuccess || length <= 0) return;
  std::vector<uint8_t> copy;
  // IOKit hands numbered reports over with their id first; add it if a device leaves it out.
  if (report_id && report[0] != (uint8_t)report_id) copy.push_back((uint8_t)report_id);
  copy.insert(copy.end(), report, report + length);
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_reports.push_back(std::move(copy));
    while (g_reports.size() > 8) g_reports.pop_front();   // the reader wants the newest state
  }
  g_ready.notify_one();
}

void on_removed(void*, IOReturn, void*) {
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_removed = true;
  }
  g_ready.notify_all();
}

IOHIDDeviceRef find_adapter(bool* seen) {
  IOHIDManagerRef manager = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
  if (!manager) return nullptr;
  IOHIDManagerSetDeviceMatching(manager, nullptr);
  IOHIDDeviceRef found = nullptr;
  if (CFSetRef devices = IOHIDManagerCopyDevices(manager)) {
    const CFIndex count = CFSetGetCount(devices);
    std::vector<const void*> list((size_t)count);
    CFSetGetValues(devices, list.data());
    for (const void* item : list) {
      auto device = (IOHIDDeviceRef)item;
      const int vendor = number(device, CFSTR(kIOHIDVendorIDKey)), product = number(device, CFSTR(kIOHIDProductIDKey));
      if ((vendor == 0x057E && product == 0x0337) || (vendor == 0x2E8A && product == 0x102B)) {
        *seen = true;
        found = (IOHIDDeviceRef)CFRetain(device);
        break;
      }
    }
    CFRelease(devices);
  }
  CFRelease(manager);
  return found;
}
}  // namespace

bool open(uint32_t* in_len, uint32_t* out_len, bool* seen, std::string* error) {
  close();
  *seen = false;
  IOHIDDeviceRef device = find_adapter(seen);
  if (!device) return false;
  const IOReturn opened = IOHIDDeviceOpen(device, kIOHIDOptionsTypeNone);
  if (opened != kIOReturnSuccess) {
    if (error) *error = "IOHIDDeviceOpen 0x" + [&] { char b[16]; std::snprintf(b, sizeof b, "%08X", (unsigned)opened); return std::string(b); }();
    CFRelease(device);
    return false;
  }
  g_in_len = (uint32_t)number(device, CFSTR(kIOHIDMaxInputReportSizeKey));
  g_out_len = (uint32_t)number(device, CFSTR(kIOHIDMaxOutputReportSizeKey));
  if (!g_in_len) g_in_len = 37;
  if (!g_out_len) g_out_len = 5;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_reports.clear();
    g_removed = false;
    g_device = device;
  }
  g_input_buffer.assign(g_in_len + 1, 0);
  // The callbacks run on a run loop of their own, so they never wait on the game's threads.
  std::mutex started;
  std::condition_variable started_cv;
  bool running = false;
  // `device` by value: the thread outlives this call (it unschedules the device when close() stops it).
  g_loop_thread = std::thread([&started, &started_cv, &running, device] {
    CFRunLoopRef loop = CFRunLoopGetCurrent();
    IOHIDDeviceRegisterInputReportCallback(device, g_input_buffer.data(), (CFIndex)g_input_buffer.size(), on_input, nullptr);
    IOHIDDeviceRegisterRemovalCallback(device, on_removed, nullptr);
    IOHIDDeviceScheduleWithRunLoop(device, loop, kCFRunLoopDefaultMode);
    {
      std::lock_guard<std::mutex> lock(started);
      g_loop = loop;
      running = true;
    }
    started_cv.notify_one();
    CFRunLoopRun();
    IOHIDDeviceUnscheduleFromRunLoop(device, loop, kCFRunLoopDefaultMode);
  });
  std::unique_lock<std::mutex> lock(started);
  started_cv.wait(lock, [&] { return running; });
  *in_len = g_in_len;
  *out_len = g_out_len;
  return true;
}

int write(const uint8_t* data, size_t length) {
  IOHIDDeviceRef device;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_device || g_removed) return kErrNoDevice;
    device = g_device;
  }
  // As hidapi does on macOS: a numbered report goes out with its id still in the buffer.
  const IOReturn r = IOHIDDeviceSetReport(device, kIOHIDReportTypeOutput, data[0], data, (CFIndex)length);
  return r == kIOReturnSuccess ? 0 : kErrIo;
}

int read(uint8_t* data, size_t capacity, size_t* got, unsigned timeout_ms) {
  *got = 0;
  std::unique_lock<std::mutex> lock(g_mutex);
  if (!g_device) return kErrNoDevice;
  if (!g_ready.wait_for(lock, std::chrono::milliseconds(timeout_ms), [] { return !g_reports.empty() || g_removed; }))
    return kErrTimeout;
  if (g_reports.empty()) return kErrNoDevice;   // unplugged
  std::vector<uint8_t> report = std::move(g_reports.front());
  g_reports.pop_front();
  *got = report.size() < capacity ? report.size() : capacity;
  std::memcpy(data, report.data(), *got);
  return 0;
}

void flush() {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_reports.clear();
}

void close() {
  IOHIDDeviceRef device;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    device = g_device;
    g_device = nullptr;
    g_reports.clear();
  }
  g_ready.notify_all();
  if (g_loop) CFRunLoopStop(g_loop);
  if (g_loop_thread.joinable()) g_loop_thread.join();
  g_loop = nullptr;
  if (device) {
    IOHIDDeviceClose(device, kIOHIDOptionsTypeNone);
    CFRelease(device);
  }
}
}  // namespace mac_gc_hid
#endif
