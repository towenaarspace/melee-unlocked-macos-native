// The GameCube adapter (WUP-028, 057E:0337, and the Lossless adapter's lag-test id 2E8A:102B) as a HID
// device on macOS, for port/runtime/host/gc_adapter.cpp's HID route. Apple's HID driver owns the adapter's
// interface, so libusb cannot claim it without a driver change; IOKit's HID API reads and writes its
// reports as it is. Reports carry their id in the first byte, as the Windows HID route reads them.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace mac_gc_hid {
// Opens the first adapter found. in_len/out_len: the longest input and output reports, with the id byte.
// `seen` is set when an adapter is present (even if it could not be opened); `error` says why not.
bool open(uint32_t* in_len, uint32_t* out_len, bool* seen, std::string* error);
// One output report (data[0] is its id). 0 on success, else a negative libusb-style error.
int write(const uint8_t* data, size_t length);
// The next input report, waiting up to timeout_ms. 0 on success, -7 (timeout) or another error.
int read(uint8_t* data, size_t capacity, size_t* got, unsigned timeout_ms);
// Drops queued input reports.
void flush();
void close();
}
