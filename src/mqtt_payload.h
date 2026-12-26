#pragma once
#include <stddef.h>
#include <string.h>

// PubSubClient supplies a byte span that need not have a terminating NUL.
template<size_t N>
bool copyCommand(char (&out)[N], const unsigned char *data, size_t size) {
  if (size >= N || (size && (!data || memchr(data, 0, size)))) return false;
  if (size) memcpy(out, data, size);
  out[size] = 0;
  return true;
}

// PubSubClient 2.6 serializes CONNECT before checking available buffer space.
// The header reserves five bytes, then protocol, flags, keepalive and three
// two-byte lengths. Check each subtraction before computing the next one.
inline bool connectFits(size_t capacity, size_t client, size_t user, size_t password,
                        bool legacy) {
  const size_t overhead = legacy ? 23 : 21;
  if (capacity < overhead) return false;
  capacity -= overhead;
  return client <= capacity && user <= capacity - client &&
         password <= capacity - client - user;
}

// PubSubClient 2.6 omits the final QoS byte in its SUBSCRIBE size check.
// Reserve 5 header bytes, 2 packet ID bytes, 2 length bytes and 1 QoS byte.
inline bool subscribeFits(size_t capacity, size_t topicLength) {
  return capacity >= 10 && topicLength <= capacity - 10;
}
