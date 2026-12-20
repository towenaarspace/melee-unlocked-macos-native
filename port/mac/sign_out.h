// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <dispatch/dispatch.h>
#include <functional>
#include <memory>

namespace mac_sign_out {
inline dispatch_group_t requests() {
  static dispatch_group_t group = dispatch_group_create();
  return group;
}

// Keep sign-out asynchronous, including when the service is unreachable.
inline void submit(std::function<void()> job) {
  using Job = std::function<void()>;
  dispatch_group_async_f(requests(), dispatch_get_global_queue(QOS_CLASS_UTILITY, 0),
                         new Job(std::move(job)), [](void* context) {
    std::unique_ptr<Job> run(static_cast<Job*>(context));
    try { (*run)(); } catch (...) { /* Local sign-out already completed. */ }
  });
}

// A normal Quit immediately after Sign Out used to abort the detached request.
inline void drain() {
  dispatch_group_wait(requests(), dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC));
}
}  // namespace mac_sign_out
