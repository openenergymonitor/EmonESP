// Run via scripts/image_check.sh. Use the same validator as the HTTP uploader.
#include "../src/firmware_image.h"
#include <cstdio>

static bool check(const char *path) {
  FILE *file = std::fopen(path, "rb");
  if (!file) {
    std::perror(path);
    return false;
  }
  FirmwareImage image;
  uint8_t buffer[1460];
  size_t total = 0;
  while (size_t n = std::fread(buffer, 1, sizeof(buffer), file)) {
    total += n;
    if (!image.write(buffer, n)) break;
  }
  const bool valid = !std::ferror(file) && image.valid();
  std::fclose(file);
  if (valid) {
    std::printf("%s OK (%zu bytes, ESP8266 DOUT 4 MB 40 MHz, length and CRC match)\n", path, total);
  } else {
    std::fprintf(stderr, "%s FAILED (read error, incompatible header, length or CRC mismatch)\n", path);
  }
  return valid;
}

int main(int argc, char **argv) {
  if (argc < 2) {
    std::fprintf(stderr, "Usage: scripts/image_check.sh firmware.bin [more.bin ...]\n");
    return 2;
  }
  bool ok = true;
  for (int i = 1; i < argc; ++i) if (!check(argv[i])) ok = false;
  return ok ? 0 : 1;
}
