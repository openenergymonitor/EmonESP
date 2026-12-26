#pragma once
#include <stddef.h>
#include <stdint.h>

// Validate raw ESP8266 Arduino 2.7.4 elf2bin images without buffering the file.
// CRC detects accidental damage. It cannot authenticate the publisher.
class FirmwareImage {
public:
  void reset() { *this = FirmwareImage(); }

  bool write(const uint8_t *data, size_t length) {
    if (failed_ || (!data && length)) return reject();
    while (length--) {
      uint8_t byte = *data++;
      if (offset_ < 4) {
        if ((offset_ == 0 && byte != 0xe9) || (offset_ == 1 && byte != 1))
          return reject();
        if (offset_ == 2) mode_ = byte;
        if (offset_ == 3) {
          flash_ = byte;
#if defined(EMONESP_4MB) || !defined(ARDUINO)
          // DOUT, 4 MB, 40 MHz. Other board profiles use different flash sizes.
          if (mode_ != 3 || flash_ != 0x40) return reject();
#else
          if (mode_ > 3) return reject();
#endif
        }
      } else if (offset_ >= 4088 && offset_ < 4096) {
        // elf2bin.py inserts little-endian length and CRC after computing
        // the CRC of the complete image with these eight bytes set to zero.
        uint32_t &word = offset_ < 4092 ? declared_ : expected_;
        word |= uint32_t(byte) << (8 * (offset_ & 3));
        byte = 0;
      } else if (offset_ >= 4096) {
        if (offset_ >= declared_) return reject();
        if (offset_ == 4096) {
          // App header, five segment headers and checksum, padded to 16 bytes.
          if (byte != 0xe9 || declared_ < 4160 || (declared_ & 15)) return reject();
        }
        if ((offset_ == 4097 && byte != 5) ||
            (offset_ == 4098 && byte != mode_) ||
            (offset_ == 4099 && byte != flash_)) return reject();
      }
      crc_ = updateCrc(crc_, byte);
      ++offset_;
    }
    return true;
  }

  bool valid() const {
    return !failed_ && offset_ >= 4160 && offset_ == declared_ && crc_ == expected_;
  }

private:
  uint32_t offset_ = 0, declared_ = 0, expected_ = 0, crc_ = UINT32_MAX;
  uint8_t mode_ = 0, flash_ = 0;
  bool failed_ = false;

  bool reject() { failed_ = true; return false; }

  // Non-reflected CRC-32 (0x04c11db7), four bits at a time with a 64-byte table.
  static uint32_t updateCrc(uint32_t crc, uint8_t byte) {
    static const uint32_t table[16] = {
      0x00000000, 0x04c11db7, 0x09823b6e, 0x0d4326d9,
      0x130476dc, 0x17c56b6b, 0x1a864db2, 0x1e475005,
      0x2608edb8, 0x22c9f00f, 0x2f8ad6d6, 0x2b4bcb61,
      0x350c9b64, 0x31cd86d3, 0x3c8ea00a, 0x384fbdbd
    };
    crc ^= uint32_t(byte) << 24;
    crc = (crc << 4) ^ table[crc >> 28];
    return (crc << 4) ^ table[crc >> 28];
  }
};
