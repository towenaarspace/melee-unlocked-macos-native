#pragma once
#include "../abi/mu_look_snapshot.h"
#include <atomic>
#include <mutex>

namespace blast_map {
inline std::atomic<bool> enabled{false};
inline std::mutex lock;
inline MuBlastMap frame{};
inline bool visible = false;
}
