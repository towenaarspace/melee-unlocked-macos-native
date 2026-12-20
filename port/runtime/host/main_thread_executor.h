// Runs work on the process's main thread while the game runs on another (macOS threaded renderer).
//
// macOS lets only the main thread create windows and read their events. The threaded renderer owns the
// window and draws on a thread of its own, so on the Mac that thread is the main thread: main() starts the
// game on a second thread (start_game) and the main thread runs what is posted here (the renderer's loop)
// until the game thread ends. Elsewhere nothing posts and nothing changes.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <condition_variable>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>

namespace host::main_thread {
inline std::mutex g_mutex;
inline std::condition_variable g_wake;
inline std::deque<std::function<void()>> g_jobs;
inline bool g_active = false;   // a main thread is serving (main() started the game elsewhere)
inline bool g_done = false;     // the game thread has ended

// True when the main thread is free to run posted work (the game runs on another thread).
inline bool active() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_active;
}
// Runs `job` on the main thread; the future is ready when it has returned (or thrown).
inline std::future<void> post(std::function<void()> job) {
  auto task = std::make_shared<std::packaged_task<void()>>(std::move(job));
  auto done = task->get_future();
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_jobs.push_back([task] { (*task)(); });
  }
  g_wake.notify_one();
  return done;
}
// The main thread: serve jobs until finish() is called.
inline void serve() {
  for (;;) {
    std::function<void()> job;
    {
      std::unique_lock<std::mutex> lock(g_mutex);
      g_wake.wait(lock, [] { return g_done || !g_jobs.empty(); });
      if (g_jobs.empty()) return;
      job = std::move(g_jobs.front());
      g_jobs.pop_front();
    }
    job();
  }
}
inline void begin() {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_active = true;
}
inline void finish() {
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_done = true;
  }
  g_wake.notify_all();
}
}  // namespace host::main_thread
