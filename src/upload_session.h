#pragma once
#include <stddef.h>
#include <stdint.h>

// Track a single HTTP firmware writer without retaining a request after disconnect.
struct UploadSession {
  const void *owner = nullptr;
  size_t received = 0;
  uint32_t lastWrite = 0;
  bool complete = false;

  bool accepts(const void *request, size_t index, size_t length, size_t capacity) const {
    // Leave room so end(false) always discards a cancelled upload on core 2.7.4.
    return owner && owner == request && !complete && index == received &&
           index < capacity && length < capacity - index;
  }

  bool canCommit(const void *request, uint32_t now) const {
    return owner && owner == request && complete && received && !expired(now);
  }

  bool expired(uint32_t now) const {
    return owner && now - lastWrite >= 30000UL;
  }
};
