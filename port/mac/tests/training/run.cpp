// SPDX-License-Identifier: GPL-2.0-or-later
// Link the shipping policy implementation, using its real bundled runtime and models.
#include "phillip_ai.h"
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

namespace host {
void log(const char* fmt, ...) {
  va_list args;
  va_start(args,fmt); std::vfprintf(stderr, fmt, args); va_end(args);
  std::fputc('\n', stderr);
}
double now_seconds() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
namespace updater {
bool fetch_verified(const std::string&, const std::string&, const std::string&, std::string*) {
  std::abort();
}
}
}
namespace yougame { bool active() { return false; } }

int main() {
  namespace ai = phillip_ai;
  struct StopInference { ~StopInference() { phillip_ai::shutdown_inference(); } } stop_inference;
  if (ai::available(80)) return 1;
  ai::set_stronger_choice(ai::kStrongerNever);
  for (auto [pro, fighter] : {std::pair<int,int>{3,1}, {1,18}, {4,14}, {0,22}}) {
    double deadline = host::now_seconds()+20;
    while (!ai::available(pro) && host::now_seconds() < deadline) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    if (!ai::available(pro)) {
      const char* message = ai::unavailable_reason();
      std::fprintf(stderr, "Unavailable %d, %s\n", pro, message ? message : "no model");
      return 2;
    }
    MuGhostObs obs{};
    obs.version = MU_GHOST_VERSION;
    obs.stage = 31;
    obs.pro = pro;
    obs.self.kind = fighter;
    obs.opp.kind = fighter == 1 ? 18 : 1;
    obs.self.num[2] = 1; obs.opp.num[2] = -1;
    obs.self.num[4] = obs.opp.num[4] = 60;
    obs.self.num[5] = obs.opp.num[5] = 4;
    obs.self.num[9] = obs.opp.num[9] = 2;
    obs.self.motion = obs.opp.motion = 14;
    unsigned answered = 0, active = 0;
    for (unsigned i=0; i<128; ++i) {
      obs.reset = i == 0 || i == 64;
      obs.frame = i; obs.match_frame = int(i);
      obs.self.num[0] = -18 + i%11; obs.opp.num[0] = 18 - float(i%9);
      MuGhostAct out{}, replay{};
      if (!ai::act(obs, out)) return 3;
      const bool due = i%64 >= 18;
      if (due != bool(out.buttons & MU_GHOST_ACT_OWN_RECOVERY)) return 4;
      answered += due;
      if (!obs.reset && (!ai::act(obs, replay) || std::memcmp(&out, &replay, sizeof out))) return 5;
      for (float axis : {out.lx, out.ly, out.cx, out.cy, out.l, out.r})
        if (!std::isfinite(axis) || std::abs(axis)>1.001f) return 6;
      active += bool((out.buttons & ~MU_GHOST_ACT_OWN_RECOVERY) || out.lx || out.ly || out.cx || out.cy || out.l || out.r);
      obs.applied = out;
    }
    if (answered != 92 || !active) return 7;
    std::printf("PASS fighter %d, 128 observations, %u timely decisions, %u active inputs\n",
                fighter, answered, active);
  }
}
