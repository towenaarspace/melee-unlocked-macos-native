// The Mac desktop (mac_desktop.h): open, link handlers and the Trash, through AppKit and LaunchServices.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "mac_desktop.h"

#import <AppKit/AppKit.h>
#include <spawn.h>
#include <sys/wait.h>
#include <thread>
#include <vector>

extern char** environ;

namespace mac_desktop {
bool open(const std::string& target, bool background) {
  if (target.empty()) return false;
  std::vector<char*> args{const_cast<char*>("/usr/bin/open")};
  if (background) args.push_back(const_cast<char*>("-g"));
  args.push_back(const_cast<char*>(target.c_str()));
  args.push_back(nullptr);
  pid_t pid = 0;
  if (posix_spawn(&pid, "/usr/bin/open", nullptr, nullptr, args.data(), environ) != 0) return false;
  std::thread([pid] { int status = 0; waitpid(pid, &status, 0); }).detach();   // reap it
  return true;
}
bool handles_scheme(const std::string& scheme) {
  @autoreleasepool {
    NSURL* url = [NSURL URLWithString:[NSString stringWithFormat:@"%s://", scheme.c_str()]];
    return url && [[NSWorkspace sharedWorkspace] URLForApplicationToOpenURL:url] != nil;
  }
}
bool trash(const std::string& path, std::string* why) {
  @autoreleasepool {
    NSError* error = nil;
    NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
    if ([[NSFileManager defaultManager] trashItemAtURL:url resultingItemURL:nil error:&error]) return true;
    if (why) *why = error ? std::string(error.localizedDescription.UTF8String) : "it could not be moved to the Trash";
    return false;
  }
}
}  // namespace mac_desktop

#include <libproc.h>
bool mac_desktop::game_running() {
  const int count = proc_listallpids(nullptr, 0);
  if (count < 1) return true;
  std::vector<pid_t> pids(count + 128);
  const int used = proc_listallpids(pids.data(), int(pids.size() * sizeof(pid_t)));
  if (used < 1 || used >= int(pids.size())) return true;
  for (int i = 0; i < used; ++i) {
    char name[PROC_PIDPATHINFO_MAXSIZE] = {};
    if (proc_name(pids[i], name, sizeof name) > 0 && std::string(name) == "MeleeUnlocked") return true;
  }
  return false;
}
