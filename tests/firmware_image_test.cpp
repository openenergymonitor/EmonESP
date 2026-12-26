#include "../src/firmware_image.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <vector>

using Bytes = std::vector<uint8_t>;

static void put32(Bytes &bytes, size_t offset, uint32_t word) {
  for (size_t i = 0; i < 4; ++i) bytes[offset + i] = uint8_t(word >> (8 * i));
}

// Independent bitwise reference following Arduino 2.7.4 tools/elf2bin.py.
static void seal(Bytes &bytes) {
  uint32_t crc = UINT32_MAX;
  put32(bytes, 4088, 0);
  put32(bytes, 4092, 0);
  for (uint8_t byte : bytes) {
    crc ^= uint32_t(byte) << 24;
    for (unsigned bit = 0; bit < 8; ++bit)
      crc = (crc << 1) ^ ((crc & 0x80000000U) ? 0x04c11db7U : 0U);
  }
  put32(bytes, 4088, bytes.size());
  put32(bytes, 4092, crc);
}

int main() {
  static_assert(sizeof(FirmwareImage) <= 24, "OTA validator should stay small");
  Bytes bytes(8192);
  for (size_t i = 0; i < bytes.size(); ++i) bytes[i] = uint8_t(i * 19);
  put32(bytes, 0, 0x400301e9);
  put32(bytes, 4096, 0x400305e9);
  seal(bytes);

  FirmwareImage image;
  assert(!image.valid());
  for (size_t chunk : {1, 3, 1460, 4089, 4092, 4095, 4096, 4097, 8192}) {
    image.reset();
    for (size_t i = 0; i < bytes.size(); i += chunk) {
      assert(!image.valid());
      assert(image.write(bytes.data() + i, std::min(chunk, bytes.size() - i)));
    }
    assert(image.write(nullptr, 0));
    assert(image.valid());
    assert(!image.write(bytes.data(), 1));
    assert(!image.valid());
  }

  for (size_t length : {0, 4, 4088, 4095, 4096, 4100, 8191}) {
    image.reset();
    assert(image.write(bytes.data(), length));
    assert(!image.valid());
  }

  for (size_t index : {100, 4088, 4092, 4095, 8191}) {
    Bytes damaged = bytes;
    damaged[index] ^= 1;
    image.reset();
    image.write(damaged.data(), damaged.size());
    assert(!image.valid());
  }
  // Even a recomputed CRC must not mask a bad boot/app header.
  for (size_t index : {0, 1, 2, 3, 4096, 4097, 4098, 4099}) {
    Bytes incompatible = bytes;
    incompatible[index] ^= 1;
    seal(incompatible);
    image.reset();
    assert(!image.write(incompatible.data(), incompatible.size()));
    assert(!image.valid());
  }
  for (uint32_t header : {0x400201e9U, 0x200301e9U, 0x4f0301e9U}) {
    Bytes incompatible = bytes;
    put32(incompatible, 0, header);
    put32(incompatible, 4096, header + 0x400);
    seal(incompatible);
    image.reset();
    assert(!image.write(incompatible.data(), incompatible.size()));
    assert(!image.valid());
  }

  image.reset();
  assert(!image.write(nullptr, 1));
  assert(!image.write(bytes.data(), bytes.size()));
  image.reset();
  assert(image.write(bytes.data(), bytes.size()) && image.valid());
  std::puts("Firmware image tests passed");
}
