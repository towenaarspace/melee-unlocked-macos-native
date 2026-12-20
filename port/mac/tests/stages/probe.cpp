// SPDX-License-Identifier: GPL-2.0-or-later
// Include the production loader so the test checks the actual guest import table.
#include "elf_loader.cpp"
#include <CommonCrypto/CommonDigest.h>
#include <filesystem>

extern "C" int check_join(const unsigned char*, unsigned, const unsigned char*, unsigned,
                          const char*, unsigned char*);

#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "Stage check failed at line %d\n", __LINE__); return 1; } } while (0)
namespace fs = std::filesystem;

int main(int argc, char** argv) {
  CHECK(argc == 2 && std::getenv("HOME") && std::getenv("TMPDIR"));
  CHECK(fs::equivalent(fs::current_path(), std::getenv("HOME")));
  CHECK(fs::equivalent(fs::current_path(), std::getenv("TMPDIR")));
  CHECK(fs::is_regular_file(".stage-test"));
  const bool missing = std::string(argv[1]) == "missing";
  CHECK(missing || std::string(argv[1]) == "merge");
  auto open = reinterpret_cast<decltype(&std::fopen)>(mac_elf::import("fopen"));

  for (const char* path : {"Mods/StageBuilder/base/status.txt", "Mods/StageBuilder/exports/試し.sbstage",
                            "Mods/StageBuilder/imports/local.sbstage", "Mods/StageBuilder/downloads/sample.sbstage",
                            "StageBuilder/base_custom.overlay.dat"}) {
    FILE* out = open(path, "wb");
    CHECK(out && std::fputc(42, out) == 42 && std::fclose(out) == 0);
    CHECK(fs::file_size(path) == 1);
    FILE* in = open(path, "rb");
    CHECK(in && std::fgetc(in) == 42 && std::fclose(in) == 0);
  }

  for (const char* name : {"battlefield", "finaldestination"}) {
    const std::string path = "StageBuilder/base_" + std::string(name) + ".overlay.dat";
    if (missing) {
      // No release files are attached for this phase. A local file must not
      // substitute for a missing bundled overlay.
      FILE* out = open(path.c_str(), "wb");
      CHECK(out && std::fputc(7, out) == 7 && std::fclose(out) == 0);
      CHECK(fs::file_size(path) == 1);
      CHECK(!open(path.c_str(), "rb") && errno == ENOENT);
      continue;
    }
    FILE* shadow = open(path.c_str(), "r");
    CHECK(shadow && std::fgetc(shadow) == 7 && std::fclose(shadow) == 0);
    FILE* direct = open(fs::absolute(path).c_str(), "rb");
    CHECK(direct && std::fgetc(direct) == 7 && std::fclose(direct) == 0);
    FILE* overlay = open(path.c_str(), "rb");
    CHECK(overlay);
    constexpr unsigned limit = 8u * 1024u * 1024u; // sb_base.c SB_BASE_MAX
    std::vector<unsigned char> kit(limit);
    const auto bytes = std::fread(kit.data(), 1, kit.size(), overlay);
    CHECK(bytes > 0 && bytes < limit && std::feof(overlay) && std::fclose(overlay) == 0);
    unsigned size = 0;
    CHECK(std::fread(&size, sizeof size, 1, stdin) == 1 && size && size < limit);
    std::vector<unsigned char> disc(size);
    CHECK(std::fread(disc.data(), 1, size, stdin) == size);
    unsigned char digest[CC_SHA256_DIGEST_LENGTH];
    const auto marker = "sb_stage_" + std::string(name);
    CHECK(check_join(disc.data(), size, kit.data(), unsigned(bytes), marker.c_str(), digest));
    // The parent compares these in memory across architectures.
    CHECK(std::fwrite(digest, 1, sizeof digest, stdout) == sizeof digest);
  }
  return 0;
}
