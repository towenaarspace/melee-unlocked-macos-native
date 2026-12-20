// The launcher's language (port/app/launcher_lang.h, shared with Windows): launcher.ini's language= line, else the
// desktop's language; lang/<code>.txt beside the launcher. Changing it starts the launcher again, as on Windows.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "launcher_core.h"
#include "core_internal.h"
#include "launcher_lang.h"

#include <climits>
#include <unistd.h>

namespace host { void log(const char* fmt, ...); void request_exit(int); }

namespace core::internal {
namespace {
std::wstring wide_path(const std::string& s) { return launcher::lang::wide(s); }
#ifdef __APPLE__
}  // namespace
}  // namespace core::internal
#include "../../../mac/platform_paths.h"
namespace core::internal {
namespace {
std::string exe_dir() { return mac_host::resources().string(); }   // the bundle's lang folder
#else
std::string exe_dir() {
  char buf[PATH_MAX] = {};
  const ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
  if (n <= 0) return {};
  std::string p(buf, size_t(n));
  return p.substr(0, p.rfind('/'));
}
#endif
}  // namespace
void apply_language() {
  std::string code = ini_extra("language");
  if (code.empty()) code = launcher::lang::system_default();
  launcher::lang::set_language(code, {wide_path(g_dir + "/lang"), wide_path(exe_dir() + "/lang")});
}
}  // namespace core::internal

namespace core::lang {
std::vector<Language> languages() {
  std::vector<Language> out;
  for (const auto& l : launcher::lang::languages()) out.push_back({l.code, launcher::lang::utf8(l.native)});
  return out;
}
std::string current() { return launcher::lang::current(); }
std::string tx(const std::string& english) { return launcher::lang::tx(english); }
std::string tr(const std::string& key) { return launcher::lang::tr(key); }
void set(const std::string& code) {
  if (code == current()) return;
  internal::set_ini_extra("language", code);
  host::log("language: %s; the launcher starts again", code.c_str());
  internal::g_restart_self = true;
  host::request_exit(0);
}
}  // namespace core::lang
