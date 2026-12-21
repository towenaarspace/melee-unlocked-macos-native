// The fork's Mac app updates (Metal, CoreAudio, High FPS on top of the official app), included by updater.cpp inside
// its anonymous namespace. Official releases would replace the fork's features, so this reads the fork's own: the
// newest release tagged mac-v<version> with MeleeUnlocked-macos-arm64-<version>.zip (port/mac/launcher/ci-release.sh).
// The download must match the SHA-256 GitHub lists for it, unpack to MeleeUnlocked.app with the same bundle id and
// version, and pass codesign before it replaces the running MeleeUnlocked.app (renamed aside first, put back when the
// swap fails). A helper waits for this process to exit, deletes the old copy and opens the new one. The old separate
// Qt launcher's releases (mac-launcher-v...) are a different app and are never offered.
// Its system headers are included at the top of updater.cpp, outside any namespace.

#ifndef MELEE_MAC_LAUNCHER_VERSION
#define MELEE_MAC_LAUNCHER_VERSION MELEE_PORT_VERSION
#endif

constexpr const char* kMacRepo = "towenaarspace/melee-unlocked-macos-native";
constexpr const char* kMacTagPrefix = "mac-v";
constexpr const char* kMacBundleId = "co.yougame.meleeunlocked";

std::string mac_api() {
  const std::string base = test_base().empty() ? "https://api.github.com" : test_base();
  return base + "/repos/" + kMacRepo + "/releases?per_page=30";
}
std::string mac_download_prefix() {
  const std::string base = test_base().empty() ? "https://github.com" : test_base();
  return base + "/" + kMacRepo + "/releases/download/";
}
std::string mac_asset(const std::string& version) { return "MeleeUnlocked-macos-arm64-" + version + ".zip"; }

// "1.0.89" or "1.0.89.2" (a Mac-only fix on top of the game's 1.0.89): up to four numbers, compared in order.
bool mac_version_ok(const std::string& v) {
  if (v.empty() || v.size() > 24) return false;
  int dots = 0;
  for (size_t i = 0; i < v.size(); ++i) {
    if (v[i] == '.') { if (i == 0 || i + 1 == v.size() || v[i - 1] == '.' || ++dots > 3) return false; }
    else if (v[i] < '0' || v[i] > '9') return false;
  }
  return dots >= 2;
}
bool mac_newer(const std::string& a, const std::string& b) {
  long x[4] = {0, 0, 0, 0}, y[4] = {0, 0, 0, 0};
  std::sscanf(a.c_str(), "%ld.%ld.%ld.%ld", &x[0], &x[1], &x[2], &x[3]);
  std::sscanf(b.c_str(), "%ld.%ld.%ld.%ld", &y[0], &y[1], &y[2], &y[3]);
  for (int i = 0; i < 4; ++i) if (x[i] != y[i]) return x[i] > y[i];
  return false;
}

// Runs a program (no shell) and waits; `out` gets its standard output. True when it exits with 0.
bool mac_run(const std::vector<std::string>& argv, std::string* out = nullptr) {
  int fds[2] = {-1, -1};
  if (out && pipe(fds) != 0) return false;
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  if (out) { posix_spawn_file_actions_adddup2(&fa, fds[1], 1); posix_spawn_file_actions_addclose(&fa, fds[0]); posix_spawn_file_actions_addclose(&fa, fds[1]); }
  else posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
  posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
  std::vector<char*> args;
  for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
  args.push_back(nullptr);
  pid_t pid = 0;
  const int rc = posix_spawn(&pid, args[0], &fa, nullptr, args.data(), environ);
  posix_spawn_file_actions_destroy(&fa);
  if (out) {
    close(fds[1]);
    if (rc == 0) { char buf[4096]; ssize_t n; while ((n = read(fds[0], buf, sizeof buf)) > 0) out->append(buf, (size_t)n); }
    close(fds[0]);
  }
  if (rc != 0) return false;
  int st = 0;
  while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
  return WIFEXITED(st) && WEXITSTATUS(st) == 0;
}
std::string mac_plist_value(const std::filesystem::path& app, const char* key) {
  std::string v;
  if (!mac_run({"/usr/bin/plutil", "-extract", key, "raw", "-o", "-", (app / "Contents" / "Info.plist").string()}, &v)) return {};
  while (!v.empty() && (v.back() == '\n' || v.back() == '\r')) v.pop_back();
  return v;
}
// The running bundle: .../MeleeUnlocked.app/Contents/MacOS/MeleeUnlockedLauncher -> .../MeleeUnlocked.app
std::filesystem::path mac_running_bundle() {
  char raw[PATH_MAX]{}; uint32_t size = sizeof raw;
  if (_NSGetExecutablePath(raw, &size) != 0) return {};
  char real[PATH_MAX]{};
  const std::filesystem::path exe(realpath(raw, real) ? real : raw);
  const auto bundle = exe.parent_path().parent_path().parent_path();
  if (bundle.extension() != ".app" || exe.parent_path().filename() != "MacOS") return {};
  return bundle;
}

// The version this copy is: its bundle's CFBundleVersion, the same field an update is checked against before it
// is installed (so a bundle can never be offered itself again), else the version it was built as.
std::string mac_current_version() {
  static const std::string v = [] {
    const auto bundle = mac_running_bundle();
    std::string got = bundle.empty() ? std::string() : mac_plist_value(bundle, "CFBundleVersion");
    return mac_version_ok(got) ? got : std::string(MELEE_MAC_LAUNCHER_VERSION);
  }();
  return v;
}

void mac_check() {
  g_check_failed = false;
  g_state = State::Checking;
  set_message("Checking for updates...");
  g_thread = std::thread([] {
    std::string body; int status = 0;
    const bool answered = http_get(mac_api(), &body, &status) && status == 200;
    const nlohmann::json list = answered ? nlohmann::json::parse(body, nullptr, false) : nlohmann::json();
    if (!list.is_array()) {
      host::log("updater: mac: GET %s failed (HTTP %d)", mac_api().c_str(), status);
      set_message(status == 403 || status == 429 ? "GitHub is busy; the launcher checks for updates again next time it opens"
                                                 : "Could not check for updates (no answer from GitHub)");
      g_check_failed = true; g_state = State::Failed; return;
    }
    std::string best, url, digest; size_t size = 0;
    for (const auto& r : list) {
      if (!r.is_object() || r.value("draft", false)) continue;
      const std::string tag = r.value("tag_name", std::string());
      if (tag.rfind(kMacTagPrefix, 0) != 0) continue;
      const std::string version = tag.substr(std::strlen(kMacTagPrefix));
      if (!mac_version_ok(version) || (!best.empty() && !mac_newer(version, best))) continue;
      if (!r.count("assets") || !r["assets"].is_array()) continue;
      for (const auto& a : r["assets"]) {
        if (!a.is_object() || a.value("name", std::string()) != mac_asset(version)) continue;
        const std::string u = a.value("browser_download_url", std::string());
        if (u.rfind(mac_download_prefix(), 0) != 0) break;
        best = version; url = u; size = a.value("size", size_t(0)); digest = asset_digest(a);
        break;
      }
    }
    { std::lock_guard<std::mutex> lk(g_mutex); g_latest = best; g_zip_url = url; g_zip_size = size; g_zip_digest = digest; g_releases.clear(); }
    const std::string current = mac_current_version();
    host::log("updater: mac: running %s, newest Mac launcher %s", current.c_str(), best.empty() ? "(none)" : best.c_str());
    if (!best.empty() && mac_newer(best, current)) {
      set_message("Update available: " + best); g_state = State::UpdateAvailable;
    } else {
      set_message("Up to date (" + current + ")"); g_state = State::UpToDate;
    }
  });
}

void mac_download_and_install() {
  g_state = State::Downloading;
  set_message("Downloading update...");
  g_thread = std::thread([] {
    namespace fs = std::filesystem;
    const auto fail = [](const std::string& why, const char* log) { set_message(why); g_state = State::Failed; host::log("updater: mac: %s", log); };
    std::string url, digest, version; size_t expected = 0;
    { std::lock_guard<std::mutex> lk(g_mutex); url = g_zip_url; expected = g_zip_size; digest = g_zip_digest; version = g_latest; }
    const fs::path bundle = mac_running_bundle();
    if (bundle.empty()) return fail("Cannot find MeleeUnlocked.app; download the update from GitHub", "no bundle");
    if (digest.empty()) return fail("The release lists no checksum for its download; not installed", "no digest");
    // Unpacked beside the bundle, so both renames stay on one volume; refused when that folder is read-only.
    const fs::path stage = bundle.parent_path() / ".MeleeUnlocked update";
    std::error_code ec;
    fs::remove_all(stage, ec);
    fs::create_directories(stage, ec);
    if (ec || access(stage.c_str(), W_OK) != 0)
      return fail("Cannot write in " + bundle.parent_path().string() + "; download the update from GitHub", "staging not writable");
    std::string body; int status = 0;
    if (!http_get(url, &body, &status, "Downloading update...") || status != 200 || body.size() < 1000000 || (expected && body.size() != expected)) {
      fs::remove_all(stage, ec);
      return fail("Download failed or incomplete", "download failed");
    }
    set_message("Checking the download...");
    if (!digest_matches(body, digest)) {
      fs::remove_all(stage, ec);
      return fail("Download is damaged (checksum does not match the release); try again", "digest mismatch");
    }
    const fs::path zip = stage / "update.zip", unpacked = stage / "unpacked";
    { std::ofstream f(zip, std::ios::binary); f.write(body.data(), (std::streamsize)body.size()); if (!f) { fs::remove_all(stage, ec); return fail("Cannot write the update", "write failed"); } }
    std::string().swap(body);
    set_message("Unpacking the update...");
    const fs::path fresh = unpacked / "MeleeUnlocked.app";
    if (!mac_run({"/usr/bin/ditto", "-x", "-k", zip.string(), unpacked.string()}) ||
        !fs::is_regular_file(fresh / "Contents" / "MacOS" / "MeleeUnlockedLauncher", ec) ||
        !fs::is_regular_file(fresh / "Contents" / "MacOS" / "MeleeUnlocked", ec)) {
      fs::remove_all(stage, ec);
      return fail("Could not unpack the update; not installed", "unpack failed");
    }
    const std::string id = mac_plist_value(fresh, "CFBundleIdentifier"), got = mac_plist_value(fresh, "CFBundleVersion");
    if (id != kMacBundleId || got != version) {
      fs::remove_all(stage, ec);
      host::log("updater: mac: unpacked %s %s, expected %s %s", id.c_str(), got.c_str(), kMacBundleId, version.c_str());
      return fail("The update is not the Melee Unlocked version it should be; not installed", "wrong bundle");
    }
    if (!mac_run({"/usr/bin/codesign", "--verify", "--deep", "--strict", fresh.string()})) {
      fs::remove_all(stage, ec);
      return fail("The update's signature does not check out; not installed", "codesign failed");
    }
    // The swap: the running copy aside (its open files stay valid), the new one in its place.
    const fs::path old = stage / "previous.app";
    if (rename(bundle.c_str(), old.c_str()) != 0) {
      fs::remove_all(stage, ec);
      return fail("Cannot replace " + bundle.string() + "; download the update from GitHub", "rename old failed");
    }
    if (rename(fresh.c_str(), bundle.c_str()) != 0) {
      rename(old.c_str(), bundle.c_str());
      fs::remove_all(stage, ec);
      return fail("Cannot replace " + bundle.string() + "; download the update from GitHub", "rename new failed");
    }
    // After this process exits: the old copy and the download go, and the new launcher opens.
    const std::string pid = std::to_string(getpid());
    const char* script = "while kill -0 \"$1\" 2>/dev/null; do sleep 0.2; done; /bin/rm -rf \"$2\"; /usr/bin/open \"$3\"";
    std::vector<std::string> argv{"/bin/sh", "-c", script, "melee-launcher-update", pid, stage.string(), bundle.string()};
    std::vector<char*> args;
    for (auto& a : argv) args.push_back(a.data());
    args.push_back(nullptr);
    posix_spawnattr_t attr; posix_spawnattr_init(&attr);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID | POSIX_SPAWN_CLOEXEC_DEFAULT);
    posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
    for (int fd = 0; fd < 3; ++fd) posix_spawn_file_actions_addopen(&fa, fd, "/dev/null", fd ? O_WRONLY : O_RDONLY, 0);
    pid_t helper = 0;
    const int rc = posix_spawn(&helper, "/bin/sh", &fa, &attr, args.data(), environ);
    posix_spawn_file_actions_destroy(&fa); posix_spawnattr_destroy(&attr);
    host::log("updater: mac: %s installed in place of %s, restarting%s", version.c_str(), mac_current_version().c_str(), rc ? " (open it again yourself)" : "");
    set_message(rc ? "Update installed; open the launcher again" : "Update installed; restarting");
    g_state = State::ReadyToInstall;
    host::request_exit(0);
  });
}
