// Offline, two-process test linked with the same objects as the launchers.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "launcher_core.h"
#include "launcher_room.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
namespace room = launcher::room;
template<class F> bool wait_until(const char* label, F check) {
  for (int i=0; i<300; ++i) {
    core::tick();
    const auto state = room::current();
    if (check(state)) { std::printf("PASS %s\n", label); return true; }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  std::printf("FAIL %s members=%zu\n",label,room::current().members.size());
  return false;
}
int main(int argc, char** argv) {
  if (argc!=3 || !room::test_loopback_room() || !getenv("MELEE_CHECK_DISC") ||
      !getenv("MELEE_LAUNCHER_TEST_NO_API")) return 2;
  setbuf(stdout,nullptr);
  core::init(1,argv);
  core::settings::set_dir(argv[1]);
  core::settings::load_ini();
  core::settings::set_iso(getenv("MELEE_CHECK_DISC"));
  bool leader = std::string(argv[2]) == "host";
  room::open(leader ? "" : argv[2],0,false);
  bool ok = wait_until("connected",[](auto& s){return s.connected;});
  if (ok && leader) std::printf("ROOM %s\n",room::current().code.c_str());
  ok = ok && wait_until("two members",[leader](auto& s){return s.members.size()==2 && s.hosting()==leader;});
  // Keep both peers idle for longer than the connection upgrade timeout.
  if (ok) std::this_thread::sleep_for(std::chrono::milliseconds(1600));
  if (ok) ok = core::yglobby::party_chat_send(leader ? "hello" : "こんにちは");
  ok = ok && wait_until("peer chat",[leader](auto& s){
    for (auto& line : s.chat) if (!line.self && line.body==(leader?"こんにちは":"hello")) return true;
    return false;
  });
  if (leader) ok = ok && wait_until("guest left",[](auto& s){return s.members.size()==1;});
  else std::this_thread::sleep_for(std::chrono::milliseconds(500));
  core::yglobby::party_leave();
  ok = ok && !room::current().connected;
  core::shutdown();
  return !ok;
}
