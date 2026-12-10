// Regenerates tests/fixtures. Run after an intentional change to the mesh
// format or the tessellation settings:  build/dev/tests/astra_make_fixtures <dir>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "fixture_common.h"

int main(int argc, char** argv) {
  if (argc != 2) {
    (void)std::fputs("usage: astra_make_fixtures <fixtures-directory>\n", stderr);
    return 2;
  }
  const auto bytes = astra::fixtures::cubeFixtureBytes();
  if (!bytes) {
    (void)std::fprintf(stderr, "astra_make_fixtures: %s\n", bytes.error().userMessage.c_str());
    return 1;
  }
  const std::filesystem::path path = std::filesystem::path(argv[1]) / astra::fixtures::kCubeFixtureName;
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(bytes.value().data(), static_cast<std::streamsize>(bytes.value().size()));
  if (!out) {
    (void)std::fprintf(stderr, "astra_make_fixtures: cannot write %s\n", path.string().c_str());
    return 1;
  }
  (void)std::printf("wrote %s (%zu bytes)\n", path.string().c_str(), bytes.value().size());
  return 0;
}
