// Melee Unlocked Launcher for Linux, Dear ImGui front end: the pages (Play, Replays with Watch live, Mods, Friends,
// Online lobby, Help) drawn with Dear ImGui on SDL2 and OpenGL over the UI-free core (core/launcher_core.h). It is
// kept until the Qt front end replaces it (kept as a fallback for now). Compiled without the compat force-include:
// it sees no Win32 names, only the core's API.
// SPDX-License-Identifier: GPL-2.0-or-later
#include <SDL.h>
#include <GL/glew.h>
#include "imgui.h"
#include "backends/imgui_impl_sdl2.h"
#include "backends/imgui_impl_opengl3.h"
#include "launcher_core.h"
#include "launcher_beta.h"
#include "launcher_stage_builder.h"
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

extern char** environ;
namespace fs = std::filesystem;

namespace {
bool file_exists(const std::string& p) { std::error_code ec; return fs::is_regular_file(p, ec); }

ImVec4 tone_colour(core::Tone tone) {
  switch (tone) {
    case core::Tone::Ok: return ImVec4(0.5f, 0.9f, 0.6f, 1);
    case core::Tone::Warn: return ImVec4(1, 0.8f, 0.4f, 1);
    case core::Tone::Bad: return ImVec4(1, 0.55f, 0.5f, 1);
    default: return ImVec4(0.6f, 0.6f, 0.7f, 1);
  }
}

// ---------------------------------------------------------------------------- dialogs (zenity or kdialog)
// The Qt front end uses QFileDialog; these go when this front end is removed.
bool have_program(const char* name) {
  const char* path = std::getenv("PATH");
  if (!path) return false;
  std::stringstream ss(path); std::string dir;
  while (std::getline(ss, dir, ':')) if (!dir.empty() && access((dir + "/" + name).c_str(), X_OK) == 0) return true;
  return false;
}
std::string run_capture(const std::vector<std::string>& argv) {
  int pipefd[2];
  if (pipe(pipefd) != 0) return {};
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_adddup2(&actions, pipefd[1], 1);
  posix_spawn_file_actions_addclose(&actions, pipefd[0]);
  std::vector<char*> args;
  for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
  args.push_back(nullptr);
  pid_t pid = 0;
  const int rc = posix_spawnp(&pid, args[0], &actions, nullptr, args.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  close(pipefd[1]);
  std::string out;
  if (rc == 0) {
    char buf[4096]; ssize_t n;
    while ((n = read(pipefd[0], buf, sizeof buf)) > 0) out.append(buf, (size_t)n);
    int st = 0; waitpid(pid, &st, 0);
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) out.clear();
  }
  close(pipefd[0]);
  while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
  return out;
}
std::string choose_file(const std::string& title, const std::string& label, const std::string& patterns) {
  if (have_program("zenity"))
    return run_capture({"zenity", "--file-selection", "--title=" + title, "--file-filter=" + label + " | " + patterns, "--file-filter=All files | *"});
  if (have_program("kdialog")) return run_capture({"kdialog", "--title", title, "--getopenfilename", ".", patterns + "|" + label});
  core::status::set("Install zenity or kdialog to choose files, or type the path.");
  return {};
}
std::string choose_folder(const std::string& title) {
  if (have_program("zenity")) return run_capture({"zenity", "--file-selection", "--directory", "--title=" + title});
  if (have_program("kdialog")) return run_capture({"kdialog", "--title", title, "--getexistingdirectory", "."});
  core::status::set("Install zenity or kdialog to choose a folder, or type the path.");
  return {};
}

// ---------------------------------------------------------------------------- the window
void style() {
  ImGui::StyleColorsDark();
  auto& s = ImGui::GetStyle();
  s.WindowRounding = 0; s.FrameRounding = 6; s.ChildRounding = 8; s.GrabRounding = 6;
  s.FramePadding = ImVec2(12, 8); s.ItemSpacing = ImVec2(10, 10);
  auto* c = s.Colors;
  c[ImGuiCol_WindowBg] = ImVec4(0.055f, 0.063f, 0.14f, 1);
  c[ImGuiCol_ChildBg] = ImVec4(0.075f, 0.08f, 0.19f, 0.8f);
  c[ImGuiCol_FrameBg] = ImVec4(0.14f, 0.16f, 0.30f, 1);
  c[ImGuiCol_Button] = ImVec4(0.32f, 0.20f, 0.52f, 1);
  c[ImGuiCol_ButtonHovered] = ImVec4(0.45f, 0.28f, 0.68f, 1);
  c[ImGuiCol_ButtonActive] = ImVec4(0.55f, 0.35f, 0.80f, 1);
  c[ImGuiCol_Header] = ImVec4(0.25f, 0.18f, 0.42f, 1);
  c[ImGuiCol_HeaderHovered] = ImVec4(0.35f, 0.24f, 0.56f, 1);
  c[ImGuiCol_CheckMark] = ImVec4(0.85f, 0.57f, 0.98f, 1);
}

void game_friends_room_line() {
  const auto room = core::friends::current_game_room();
  if (!room.active) return;
  ImGui::Separator();
  ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.6f, 1), "%s", room.name.c_str());
  ImGui::SameLine(); ImGui::TextDisabled("%s", room.code.c_str());
  ImGui::TextWrapped("%s", room.summary.c_str());
  if (!room.members.empty()) ImGui::TextWrapped("Players: %s", room.members.c_str());
  if (!room.status.empty()) ImGui::TextDisabled("%s", room.status.c_str());
}

void show_yougame_watch() {
  const auto w = core::friends::watch_poll();
  if (!w.shown) return;
  ImGui::Separator();
  ImGui::TextUnformatted("Watch friends");
  if (w.matches.empty()) {
    ImGui::TextDisabled("%s", w.loading ? "Checking for matches..." :
                        w.failed ? "Live matches unavailable. Retrying automatically." : "No friends are playing a match you can watch.");
    return;
  }
  for (const auto& m : w.matches) {
    ImGui::PushID(m.room.c_str());
    ImGui::Text("%s - %s", m.name.c_str(), m.mode.c_str());
    ImGui::SameLine();
    ImGui::BeginDisabled(core::game::playing());
    if (ImGui::SmallButton("Watch")) core::friends::watch(m.room);
    ImGui::EndDisabled();
    ImGui::PopID();
  }
}

void page_friends() {
  core::friends::refresh_rooms(30);
  const auto account = core::yougame::state();
  ImGui::TextWrapped("Open or join a YouGame Friends room. The game handles room setup, character select, and match rules.");
  ImGui::TextDisabled("Signed in as %s", account.signed_in ? account.name.c_str() : "not connected");
  ImGui::BeginDisabled(!account.signed_in);
  if (ImGui::Button("Create private room")) core::friends::create(false);
  ImGui::SameLine();
  if (ImGui::Button("Create public room")) core::friends::create(true);
  ImGui::EndDisabled();

  static char code[512] = {};
  static int seats = 4;
  const char* seat_options[] = {"2 seats", "4 seats", "6 seats"};
  int seat_option = seats == 2 ? 0 : seats == 6 ? 2 : 1;
  ImGui::SetNextItemWidth(280);
  ImGui::BeginDisabled(!account.signed_in);
  const bool enter = ImGui::InputTextWithHint("##friends-code", "Code, room name, or invite link", code, sizeof code,
                                             ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::SameLine();
  ImGui::SetNextItemWidth(130);
  if (ImGui::Combo("##friends-seats", &seat_option, seat_options, 3)) seats = seat_option == 0 ? 2 : seat_option == 2 ? 6 : 4;
  ImGui::SameLine();
  if (ImGui::Button("Join") || enter) core::friends::join(code, seats);
  ImGui::EndDisabled();

  ImGui::Separator();
  show_yougame_watch();
  ImGui::Separator();
  ImGui::Text("Public rooms");
  ImGui::SameLine();
  const bool loading = core::friends::rooms_loading();
  ImGui::BeginDisabled(loading);
  if (ImGui::SmallButton(loading ? "Refreshing..." : "Refresh")) core::friends::refresh_rooms();
  ImGui::EndDisabled();
  ImGui::BeginChild("friends-rooms", ImVec2(0, 0), true);
  const std::string message = core::friends::rooms_status();
  if (!message.empty()) ImGui::TextDisabled("%s", message.c_str());
  for (const auto& room : core::friends::rooms()) {
    ImGui::PushID(room.code.c_str());
    ImGui::Text("%s  %s  %d/%d", room.name.empty() ? "Friends room" : room.name.c_str(), room.mode_label.c_str(), room.players, room.size);
    if (!room.host.empty()) ImGui::TextDisabled("Host: %s", room.host.c_str());
    if (!room.rules.empty()) ImGui::TextDisabled("Rules: %s", room.rules.c_str());
    ImGui::SameLine(ImGui::GetContentRegionAvail().x - 90);
    ImGui::BeginDisabled(!account.signed_in || !room.joinable);
    if (ImGui::SmallButton(room.joinable ? "Join" : room.players >= room.size ? "Full" : "Unavailable")) {
      std::snprintf(code, sizeof code, "%s", room.code.c_str());
      seats = core::friends::join_listed(room);
    }
    ImGui::EndDisabled();
    ImGui::Separator();
    ImGui::PopID();
  }
  ImGui::EndChild();
}

// YouGame: the account line, Connect (sign-in by code) or Disconnect, and Open YouGame (the Melee Unlocked page on
// the YouGame site, in the browser).
void yougame_line() {
  const auto a = core::yougame::state();
  if (a.coming_soon) { ImGui::TextDisabled("YouGame online: coming soon"); return; }
  const std::string text = a.signed_in ? "YouGame: " + a.name + (a.code.empty() ? "" : " (" + a.code + ")") : "YouGame: not connected";
  ImGui::TextColored(a.signed_in ? ImVec4(0.75f, 0.8f, 1, 1) : ImVec4(0.6f, 0.62f, 0.7f, 1), "%s", text.c_str());
  ImGui::SameLine();
  if (a.signed_in) {
    if (ImGui::SmallButton("Disconnect##yg")) core::yougame::disconnect();
  } else if (ImGui::SmallButton("Connect##yg")) {
    core::yougame::connect_code();
  }
  ImGui::SameLine();
  if (!a.signed_in && ImGui::SmallButton("Use YouGame app##yg")) core::yougame::connect_app();
  ImGui::SameLine();
  if (ImGui::SmallButton("Open YouGame")) core::open_path(core::yougame::game_page());
  // As the Windows launcher's box (TheeOP 11-30: "please allow linux players to turn it off").
  auto o = core::settings::options();
  if (ImGui::Checkbox("Launch with YouGame extension", &o.yg_extension)) core::settings::set_options(o);
  // As the Windows launcher's version menu: saved, then the launcher starts again in that mode.
  if (launcher::beta::kShips && ImGui::Checkbox(launcher::beta::kLabel, &o.lobby_beta)) core::settings::set_options(o);
  // Stage Builder: "Opponent stages", under the Beta's switch as in the Qt window. Applies from the next game start.
  if (ImGui::Checkbox("Opponent stages: download Slippi Direct opponents' custom stages", &o.sb_downloads)) core::settings::set_options(o);
  if (!a.message.empty() && !a.signed_in) ImGui::TextWrapped("%s", a.message.c_str());
  game_friends_room_line();
}

// ---------------------------------------------------------------------------- updates
void update_row() {
  const auto r = core::updates::row();
  ImGui::TextColored(tone_colour(r.tone), "%s", r.text.c_str());
  ImGui::BeginDisabled(!r.button_enabled);
  if (ImGui::Button(r.button.c_str())) core::updates::press();
  ImGui::EndDisabled();
}
// One yes/no per launch when a newer release exists (the Windows launcher's words). Nothing installs without a Yes.
void update_prompt() {
  if (core::updates::take_prompt()) ImGui::OpenPopup("Update available");
  if (!ImGui::BeginPopupModal("Update available", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
  ImGui::Text("Melee Unlocked %s is available (you have %s).", core::updates::latest_version().c_str(), core::version());
  ImGui::Spacing();
  ImGui::TextUnformatted("Update now? The game folder is updated in place; settings, saves and replays are kept.");
  ImGui::Spacing();
  ImGui::TextUnformatted("No keeps this version; the Update button stays on the Play page.");
  ImGui::Spacing();
  if (ImGui::Button("Yes", ImVec2(90, 0))) { core::updates::install(); ImGui::CloseCurrentPopup(); }
  ImGui::SameLine();
  if (ImGui::Button("No", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

void page_play() {
  ImGui::TextColored(ImVec4(0.85f, 0.7f, 1, 1), "MELEE UNLOCKED %s", core::version());
  ImGui::Separator();
  ImGui::Text("Melee NTSC 1.02 disc image");
  static char iso[1024] = "";
  static bool init = false;
  if (!init || core::settings::take_iso_changed()) { std::snprintf(iso, sizeof iso, "%s", core::settings::iso().c_str()); init = true; }
  if (core::mods::unpacking()) ImGui::Text("Unpacking the disc image: %d%%", core::mods::unpack_percent());
  ImGui::SetNextItemWidth(-130);
  if (ImGui::InputText("##iso", iso, sizeof iso)) core::settings::set_iso(iso);
  ImGui::SameLine();
  if (ImGui::Button("Browse...", ImVec2(-1, 0)))
    core::settings::choose_disc(choose_file("Choose your Melee NTSC 1.02 disc image", "Disc images", "*.iso *.gcm *.rvz *.wia *.ISO *.GCM *.RVZ *.WIA"));
  std::string why;
  if (const std::string disc = core::settings::iso(); !disc.empty()) {
    if (core::settings::verify_iso(disc, &why)) ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.6f, 1), "Disc image OK");
    else ImGui::TextColored(ImVec4(1, 0.55f, 0.5f, 1), "This disc image is %s.", why.c_str());
  }
  const auto account = core::slippi::account();
  ImGui::TextColored(account.ok ? ImVec4(0.75f, 0.8f, 1, 1) : ImVec4(1, 0.8f, 0.5f, 1), "%s", account.message.c_str());
  yougame_line();
  ImGui::Spacing();
  const bool playing = core::game::playing();
  ImGui::BeginDisabled(playing);
  if (ImGui::Button(playing ? "RUNNING" : "PLAY", ImVec2(260, 64))) core::game::play();
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::BeginGroup();
  if (ImGui::Button("Settings", ImVec2(180, 28))) core::game::open_settings();
  if (ImGui::Button("Choose skins", ImVec2(180, 28))) core::game::open_settings("mods");
  ImGui::EndGroup();
  ImGui::Spacing();
  auto o = core::settings::options();
  if (ImGui::Checkbox("Save my replays", &o.save_replays)) core::settings::set_options(o);
  ImGui::SameLine();
  // .slpz: the same replay 8 to 12 times smaller; the game compresses earlier sessions' replays as it starts.
  if (ImGui::Checkbox("Keep replays compressed (.slpz)", &o.compress_replays)) core::settings::set_options(o);
  ImGui::SameLine();
  // Lunar Melee: each finished match's replay, and earlier ones Lunar lacks (core::lunar).
  if (bool lunar = core::lunar::auto_upload(); ImGui::Checkbox("Upload to Lunar Melee", &lunar)) core::lunar::set_auto_upload(lunar);
  if (const std::string ls = core::lunar::status(); !ls.empty()) ImGui::TextDisabled("%s", ls.c_str());
  {
    // The player's own upload key, from their lunarmelee.com Account page (Uploads). Empty + Save removes it.
    static char key[260];
    ImGui::SetNextItemWidth(260);
    const bool enter = ImGui::InputTextWithHint("##lunar-key", core::lunar::has_key() ? "Upload key saved" : "Lunar upload key (lunar_up_...)",
                                                key, sizeof key, ImGuiInputTextFlags_Password | ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("Save key") || enter) {
      if (core::lunar::set_key(key)) key[0] = 0;
      else core::status::set("That is not a Lunar Melee upload key: it starts with lunar_up_.");
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%s", core::lunar::key_page());
  }
  {
    static char folder[1024] = "";
    static bool filled = false;
    if (!filled) { std::snprintf(folder, sizeof folder, "%s", core::replays::replay_dir().c_str()); filled = true; }
    ImGui::SetNextItemWidth(360);
    if (ImGui::InputText("Replay folder", folder, sizeof folder)) core::settings::set_replay_folder(folder);
    ImGui::SameLine();
    if (ImGui::Button("Choose...##replaydir")) {
      const std::string picked = choose_folder("Replay folder");
      if (!picked.empty()) {
        o = core::settings::options(); o.replay_folder = picked; core::settings::set_options(o);
        std::snprintf(folder, sizeof folder, "%s", picked.c_str());
      }
    }
    ImGui::SameLine();
    if (ImGui::Button("Default##replaydir")) {
      o = core::settings::options(); o.replay_folder.clear(); core::settings::set_options(o);
      std::snprintf(folder, sizeof folder, "%s", core::replays::replay_dir().c_str());
    }
  }
  ImGui::Separator();
  // Updates, as on the Windows launcher's Play page: the version line and one button. Check for updates asks
  // GitHub again; with a newer release found it is Update and restart (download, SHA-256 check, unpack, update.sh).
  update_row();
  // What's new: each release's notes from GitHub (the same text as the release pages), newest first.
  const auto releases = core::updates::whats_new();
  if (!releases.empty() && ImGui::CollapsingHeader("What's new")) {
    ImGui::BeginChild("##whatsnew", ImVec2(0, 320), true);
    for (const auto& r : releases) {
      ImGui::SeparatorText(("v" + r.version + (r.published.empty() ? "" : "   " + r.published)).c_str());
      for (const auto& line : r.notes) {
        using Kind = core::updates::NoteLine::Kind;
        if (line.kind == Kind::Heading) ImGui::TextDisabled("%s", line.text.c_str());
        else if (line.kind == Kind::Bullet) ImGui::BulletText("%s", line.text.c_str());
        else ImGui::TextWrapped("%s", line.text.c_str());
      }
    }
    ImGui::EndChild();
  }
}

void page_replays() {
  const bool playing = core::game::playing();
  ImGui::BeginDisabled(playing);
  if (ImGui::Button(core::replays::live_watching() ? "Stop watching live" : "Watch live")) core::replays::live_toggle();
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Refresh")) core::replays::refresh();
  ImGui::SameLine();
  if (ImGui::Button("Open replay...")) {
    const auto picked = choose_file("Open a replay", "Slippi replays", "*.slp *.slpz");
    if (!picked.empty()) core::replays::start(picked);
  }
  ImGui::SameLine();
  const auto queue = core::replays::queue();
  ImGui::BeginDisabled(queue.empty() || playing);
  if (ImGui::Button(("Watch queue (" + std::to_string(queue.size()) + ")").c_str())) core::replays::play_queue();
  ImGui::EndDisabled();
  ImGui::SameLine();
  auto o = core::settings::options();
  if (ImGui::Checkbox("Show it as it was played", &o.replay_as_played)) core::settings::set_options(o);
  static char filter[128] = "";
  static int selected = -1;
  ImGui::SetNextItemWidth(320);
  ImGui::InputTextWithHint("##filter", "Search players, codes, stages", filter, sizeof filter);
  ImGui::SameLine();
  if (ImGui::Checkbox("Hide short games", &o.replay_hide_short)) core::settings::set_options(o);
  if (core::replays::scanning()) { ImGui::SameLine(); ImGui::TextDisabled("reading replays..."); }
  const auto rows = core::replays::snapshot(filter, o.replay_hide_short);
  ImGui::BeginChild("replays", ImVec2(0, 0), true);
  if (ImGui::BeginTable("list", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) {
    ImGui::TableSetupColumn("Date", ImGuiTableColumnFlags_WidthFixed, 150);
    ImGui::TableSetupColumn("Players");
    ImGui::TableSetupColumn("Stage", ImGuiTableColumnFlags_WidthFixed, 170);
    ImGui::TableSetupColumn("Length", ImGuiTableColumnFlags_WidthFixed, 70);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 220);
    ImGui::TableHeadersRow();
    for (const auto& row : rows) {
      ImGui::TableNextRow();
      ImGui::PushID((int)row.index);
      ImGui::TableNextColumn();
      if (ImGui::Selectable(row.date.c_str(), selected == (int)row.index, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap))
        selected = (int)row.index;
      if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) core::replays::start(row.path);
      ImGui::TableNextColumn(); ImGui::TextUnformatted(row.players.c_str());
      ImGui::TableNextColumn(); ImGui::TextUnformatted(row.stage.c_str());
      ImGui::TableNextColumn(); ImGui::Text("%d:%02d", row.seconds / 60, row.seconds % 60);
      ImGui::TableNextColumn();
      if (ImGui::SmallButton("Watch")) core::replays::start(row.path);
      ImGui::SameLine();
      if (ImGui::SmallButton(core::replays::queued(row.path) ? "Unqueue" : "Queue")) core::replays::toggle_queue(row.path);
      ImGui::SameLine();
      switch (core::lunar::state(row.path)) {
        case core::lunar::State::Sent: case core::lunar::State::InLunar: ImGui::TextDisabled("In Lunar"); break;
        case core::lunar::State::Uploading: ImGui::TextDisabled("Uploading"); break;
        case core::lunar::State::Queued:   // paused by Lunar (403, 404, ...): sending one by hand asks again now
          if (!core::lunar::paused()) { ImGui::TextDisabled("Uploading"); break; }
          if (ImGui::SmallButton("Upload")) core::lunar::upload(row.path);
          break;
        default:
          if (!core::lunar::auto_upload() && ImGui::SmallButton("Upload")) core::lunar::upload(row.path);
      }
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  ImGui::EndChild();
}

void page_mods() {
  if (core::mods::unpacking()) ImGui::Text("Unpacking the disc image: %d%%", core::mods::unpack_percent());
  ImGui::TextWrapped("Mod discs (.iso) go in Mods/Discs and training mode saves (.gci) in Mods/Saves. Skins, stages and music are chosen in Settings.");
  if (ImGui::Button("Open the Mods folder")) core::open_path(core::settings::dir() + "/Mods");
  ImGui::SameLine();
  if (ImGui::Button("Add a mod..."))
    core::mods::add_file(choose_file("Add a mod disc or save", "Mods", "*.iso *.gcm *.rvz *.wia *.gci *.ISO *.GCI *.RVZ *.WIA"));
  ImGui::SameLine();
  if (ImGui::Button("Skins and stages")) core::game::open_settings("mods");
  ImGui::SameLine();
  if (ImGui::Button("Refresh")) core::mods::refresh();
  ImGui::BeginChild("mods", ImVec2(0, 0), true);
  const auto mods = core::mods::list();
  for (size_t i = 0; i < mods.size(); ++i) {
    ImGui::PushID((int)i);
    ImGui::Text("%s  (%s)", mods[i].file_name.c_str(), mods[i].kind == "te" ? "training save" : "mod disc");
    ImGui::SameLine(ImGui::GetContentRegionAvail().x - 60);
    ImGui::BeginDisabled(core::game::playing());
    if (ImGui::Button("Play")) core::mods::play(mods[i]);
    ImGui::EndDisabled();
    ImGui::PopID();
  }
  if (mods.empty()) ImGui::TextDisabled("No installed mods yet.");
  ImGui::Separator();
  ImGui::TextUnformatted(launcher::stage_builder::kName);
  ImGui::SameLine();
  ImGui::TextDisabled("%s", launcher::stage_builder::kCredit);
  ImGui::TextWrapped("%s", launcher::stage_builder::kSummary);
  ImGui::TextWrapped("%s", launcher::stage_builder::kNote);
  if (ImGui::Button("Open latest release")) core::open_path(launcher::stage_builder::kLatestRelease);
  ImGui::EndChild();
}

void page_help() {
  ImGui::TextWrapped("Report a problem: your note and the game's log go to the developer. Nothing else on your PC is read.");
  static char note[2048] = "";
  ImGui::InputTextMultiline("##note", note, sizeof note, ImVec2(-1, 160));
  ImGui::BeginDisabled(core::crash::sending());
  if (ImGui::Button("Send logs")) core::crash::send_report(note);
  ImGui::EndDisabled();
  ImGui::Separator();
  if (ImGui::Button("Open the game folder")) core::open_path(core::settings::dir());
  ImGui::SameLine();
  if (ImGui::Button("GitHub issues")) core::open_path("https://github.com/hero88go/melee-unlocked/issues");
  ImGui::Spacing();
  ImGui::TextWrapped("GameCube adapter: install the udev rule that comes with the game once "
                     "(sudo install -m 644 51-melee-unlocked-gc-adapter.rules /etc/udev/rules.d/ && sudo udevadm control --reload-rules), "
                     "then replug the adapter. Box controllers and PlayStation or Switch Pro pads use the same rule.");
}
}  // namespace

#include "launcher_imgui_lobby.inl"   // page_online()

int main(int argc, char** argv) {
  if (const auto code = core::run_cli(argc, argv)) return *code;   // --update, --play: no window
  core::init(argc, argv);
  const std::string dir = core::settings::dir();
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) { std::fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
  SDL_Window* window = SDL_CreateWindow("Melee Unlocked Launcher", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1080, 700,
                                        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
  if (!window) { std::fprintf(stderr, "SDL window: %s\n", SDL_GetError()); return 1; }
  SDL_GLContext gl = SDL_GL_CreateContext(window);
  SDL_GL_SetSwapInterval(1);
  glewExperimental = GL_TRUE; glewInit(); glGetError();
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.ConfigDebugHighlightIdConflicts = false; io.ConfigDebugHighlightIdConflictsShowItemPicker = false;
  for (const char* font : {"ui_sources/gd_melee/kit/SourceSans3-Regular.otf", "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
                           "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/TTF/DejaVuSans.ttf"}) {
    const std::string path = font[0] == '/' ? font : dir + "/" + font;
    if (file_exists(path)) { io.Fonts->AddFontFromFileTTF(path.c_str(), 18.0f); break; }
  }
  style();
  ImGui_ImplSDL2_InitForOpenGL(window, gl);
  ImGui_ImplOpenGL3_Init("#version 330 core");
  // Bailey, under the page list as in the Windows launcher: ui/bailey.bmp (the same cut-out, 32-bit
  // BGRA with premultiplied alpha, top-down or bottom-up), drawn at her own aspect.
  GLuint dog = 0; int dog_w = 0, dog_h = 0;
  if (std::ifstream f{dir + "/ui/bailey.bmp", std::ios::binary}) {
    std::vector<unsigned char> b((std::istreambuf_iterator<char>(f)), {});
    auto u32 = [&](size_t o) { return o + 4 <= b.size() ? (uint32_t)b[o] | (uint32_t)b[o + 1] << 8 | (uint32_t)b[o + 2] << 16 | (uint32_t)b[o + 3] << 24 : 0u; };
    const uint32_t data = u32(10); const int w = (int32_t)u32(18), h = (int32_t)u32(22);
    const int bpp = b.size() > 29 ? b[28] | b[29] << 8 : 0, rows = h < 0 ? -h : h;
    if (bpp == 32 && w > 0 && rows > 0 && w < 4096 && rows < 4096 && data + (size_t)w * rows * 4 <= b.size()) {
      std::vector<unsigned char> rgba((size_t)w * rows * 4);
      for (int y = 0; y < rows; ++y) {
        const unsigned char* src = b.data() + data + (size_t)(h < 0 ? y : rows - 1 - y) * w * 4;
        for (int x = 0; x < w; ++x, src += 4) {
          unsigned char* d = &rgba[((size_t)y * w + x) * 4];
          const unsigned a = src[3];
          // Undo the premultiplied alpha: ImGui blends straight alpha.
          d[0] = a ? (unsigned char)std::min(255u, src[2] * 255u / a) : 0;
          d[1] = a ? (unsigned char)std::min(255u, src[1] * 255u / a) : 0;
          d[2] = a ? (unsigned char)std::min(255u, src[0] * 255u / a) : 0;
          d[3] = (unsigned char)a;
        }
      }
      glGenTextures(1, &dog);
      glBindTexture(GL_TEXTURE_2D, dog);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, rows, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
      dog_w = w; dog_h = rows;
    }
  }
  int page = 0;
  const char* pages[] = {"Play", "Replays", "Mods", "Friends", "Online", "Help"};
  bool running = true;
  while (running && !core::exit_requested()) {
    SDL_Event e;
    if (SDL_WaitEventTimeout(&e, core::busy() ? 50 : 250)) {
      do {
        ImGui_ImplSDL2_ProcessEvent(&e);
        if (e.type == SDL_QUIT || (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_CLOSE)) running = false;
      } while (SDL_PollEvent(&e));
    }
    if (core::tick().game_ended) SDL_RestoreWindow(window);
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();
    const ImVec2 size = io.DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(size);
    ImGui::Begin("##launcher", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::BeginChild("rail", ImVec2(180, -32), true);
    ImGui::TextColored(ImVec4(0.85f, 0.6f, 1, 1), "Melee Unlocked");
    ImGui::Spacing();
    for (int i = 0; i < (int)(sizeof pages / sizeof pages[0]); ++i)
      if (ImGui::Selectable(pages[i], page == i, 0, ImVec2(0, 34))) page = i;
    if (dog) {
      // Centred in what is left of the rail under the pages.
      const ImVec2 room = ImGui::GetContentRegionAvail();
      const float scale = std::min(room.x / dog_w, (room.y - 8) / dog_h);
      if (scale > 0.05f) {
        const ImVec2 at = ImGui::GetCursorPos();
        const float dw = dog_w * scale, dh = dog_h * scale;
        ImGui::SetCursorPos(ImVec2(at.x + (room.x - dw) / 2, at.y + (room.y - dh) / 2));
        ImGui::Image((ImTextureID)(intptr_t)dog, ImVec2(dw, dh));
      }
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("page", ImVec2(0, -32), false);
    switch (page) {
      case 0: page_play(); break;
      case 1: page_replays(); break;
      case 2: page_mods(); break;
      case 3: page_friends(); break;
      case 4: page_online(); break;
      default: page_help(); break;
    }
    ImGui::EndChild();
    ImGui::TextDisabled("%s", core::status::text().c_str());
    update_prompt();
    const std::string crash_offer = core::crash::offer();
    if (!crash_offer.empty()) ImGui::OpenPopup("Crash report");
    if (ImGui::BeginPopupModal("Crash report", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      ImGui::TextUnformatted(crash_offer.c_str());
      if (ImGui::Button("Send")) { core::crash::send_report(std::string()); core::crash::clear_offer(); ImGui::CloseCurrentPopup(); }
      ImGui::SameLine();
      if (ImGui::Button("Not now")) { core::crash::clear_offer(); ImGui::CloseCurrentPopup(); }
      ImGui::EndPopup();
    }
    ImGui::End();
    ImGui::Render();
    int w = 0, h = 0;
    SDL_GL_GetDrawableSize(window, &w, &h);
    glViewport(0, 0, w, h);
    glClearColor(0.05f, 0.06f, 0.12f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    SDL_GL_SwapWindow(window);
  }
  core::shutdown();
  ImGui_ImplOpenGL3_Shutdown();
  ImGui_ImplSDL2_Shutdown();
  ImGui::DestroyContext();
  SDL_GL_DeleteContext(gl);
  SDL_DestroyWindow(window);
  SDL_Quit();
  if (core::restart_requested()) core::restart_self(argv);
  return 0;
}
