// pc_settings_lang.h: which language F1 picks, how its file reads, and the forms the drawing code asks for.
// Also checks every shipped lang/pc-settings/<code>.txt: each line parses, and no translation drops or adds a
// printf placeholder or an ImGui id marker.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "pc_settings_lang.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

static int g_failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_failures; } } while (0)

namespace fs = std::filesystem;

static int count(const std::string& s, const std::string& what) {
  int n = 0;
  for (size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + what.size())) ++n;
  return n;
}

int main(int argc, char** argv) {
  CHECK(settings_lang::normalize("es-ES") == "es");
  CHECK(settings_lang::normalize("pt_PT.UTF-8") == "pt-BR");
  CHECK(settings_lang::normalize("zh_CN.UTF-8") == "zh-Hans");
  CHECK(settings_lang::normalize("ja_JP") == "ja");
  CHECK(settings_lang::normalize("de") == "de");
  CHECK(settings_lang::normalize("en_US.UTF-8") == "en");
  CHECK(settings_lang::normalize("ko-KR") == "ko");
  CHECK(settings_lang::normalize("fy-NL") == "en");   // not "fr": a prefix must end at the tag's dash

  const fs::path dir = fs::temp_directory_path() / "mu_pc_settings_lang_test";
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir / "lang/pc-settings");
  { std::ofstream(dir / "launcher.ini") << "iso=/x\r\nlanguage=de\r\n"; }
  { std::ofstream(dir / "lang/pc-settings/de.txt") << "\xEF\xBB\xBF# comment\nVideo = Bild\nTap jump off = Tippspringen aus\n"
                                                   "Background = Hintergrund\nKeys (Ctrl+F3, Ctrl+M) = Tasten (Ctrl+F3, Ctrl+M)\nBroken line without separator\nLine = Eins\\nZwei\n"; }
  CHECK(settings_lang::launcher_choice(dir.string()) == "de");
  settings_lang::init(dir.string());
  // The Mac names its own keys, in either language; the files keep the Ctrl names.
  {
    const std::string shown = settings_lang::text("Keys (Ctrl+F3, Ctrl+M)"), plain = settings_lang::text("Not translated: Ctrl+E");
#ifdef __APPLE__
    CHECK(shown == "Tasten (Cmd+F3, Shift+Cmd+M)");
    CHECK(plain == "Not translated: Cmd+E");
    CHECK(settings_lang::text("Keys (Ctrl+F3, Ctrl+M)") == settings_lang::text("Keys (Ctrl+F3, Ctrl+M)"));   // kept, not rebuilt
    CHECK(std::string(settings_lang::widget_label("Keys (Ctrl+F3, Ctrl+M)")) == "Tasten (Cmd+F3, Shift+Cmd+M)###Keys (Ctrl+F3, Ctrl+M)");
#else
    CHECK(shown == "Tasten (Ctrl+F3, Ctrl+M)");
    CHECK(plain == "Not translated: Ctrl+E");
#endif
  }
  CHECK(settings_lang::code() == "de");
  CHECK(std::string(settings_lang::text("Video")) == "Bild");
  const char* untranslated = "Not in the file";
  CHECK(settings_lang::text(untranslated) == untranslated);   // the same pointer: nothing copied
  CHECK(std::string(settings_lang::text("Background##arcade")) == "Hintergrund##arcade");
  CHECK(std::string(settings_lang::text("Line")) == "Eins\nZwei");
  CHECK(std::string(settings_lang::widget_label("Tap jump off")) == "Tippspringen aus###Tap jump off");
  CHECK(std::string(settings_lang::widget_label("Background##arcade")) == "Hintergrund###Background##arcade");
  CHECK(settings_lang::widget_label(untranslated) == untranslated);
  static const char* const list[] = {"Video", "Other"};
  const char* const* shown = settings_lang::items(list, 2);
  CHECK(std::string(shown[0]) == "Bild" && shown[1] == list[1]);
  CHECK(settings_lang::text("##only_id")[0] == '#');
  CHECK(!settings_lang::cjk());

  // The shipped files (argv[1]: the repository's lang/pc-settings folder).
  if (argc > 1) {
    int files = 0;
    for (const char* code : settings_lang::kCodes) {
      settings_lang::Table table;
      const std::string path = std::string(argv[1]) + "/" + code + ".txt";
      CHECK(settings_lang::read_file(path, table));
      if (table.empty()) { std::printf("FAIL %s: no lines\n", path.c_str()); ++g_failures; continue; }
      ++files;
      for (const auto& [english, translated] : table) {
        for (const char* marker : {"%d", "%s", "%%", "##"})
          if (count(english, marker) != count(translated, marker)) {
            std::printf("FAIL %s: \"%s\" -> \"%s\" changes %s\n", code, english.c_str(), translated.c_str(), marker);
            ++g_failures;
          }
      }
    }
    CHECK(files == 8);
  }

  fs::remove_all(dir, ec);
  if (g_failures) { std::printf("%d failure(s)\n", g_failures); return 1; }
  std::printf("pc_settings_lang: all checks passed\n");
  return 0;
}
