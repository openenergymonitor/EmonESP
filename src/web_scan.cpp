#include "web_scan.h"
#include "scan_list.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <ESP8266WiFi.h>
#include <memory>
#include <new>
#include <string.h>
#include <utility>
extern "C" {
#include <user_interface.h>
}

namespace {
struct Network {
  char ssid[33];
  uint8_t bssid[6];
  uint8_t channel, secure, hidden;
};

struct Results {
  ScanList top;
  Network networks[ScanList::Capacity];
};

// No SDK pointers or HTTP requests survive the callback.
std::unique_ptr<Results> results;
uint32_t started;
bool pending = false;

// Keep the ESP8266WiFi encryptionType() values used by the browser.
uint8_t encryption(AUTH_MODE mode) {
  switch (mode) {
    case AUTH_OPEN: return ENC_TYPE_NONE;
    case AUTH_WEP: return ENC_TYPE_WEP;
    case AUTH_WPA_PSK: return ENC_TYPE_TKIP;
    case AUTH_WPA2_PSK: return ENC_TYPE_CCMP;
    case AUTH_WPA_WPA2_PSK: return ENC_TYPE_AUTO;
    default: return 255;
  }
}

void scanDone(void *data, STATUS status) {
  if (!pending) return;
  pending = false;
  if (status != OK) {
    results.reset();
    return;
  }

  ScanList &top = results->top;
  for (auto *ap = static_cast<bss_info *>(data); ap; ap = STAILQ_NEXT(ap, next)) {
    if (ap->ssid_len > 32) continue;
    // Keep indexes local to the twelve slots even for very dense scans.
    uint8_t slot = top.count;
    if (top.count == ScanList::Capacity) {
      if (ap->rssi <= top.level[top.count - 1]) continue;
      slot = top.index[top.count - 1];
    }
    top.insert(slot, ap->rssi);
    Network &net = results->networks[slot];
    memcpy(net.ssid, ap->ssid, ap->ssid_len);
    net.ssid[ap->ssid_len] = 0;
    memcpy(net.bssid, ap->bssid, sizeof(net.bssid));
    net.channel = ap->channel;
    net.secure = encryption(ap->authmode);
    net.hidden = ap->is_hidden;
  }
}

void startScan(uint32_t now) {
  if (ESP.getFreeHeap() < 16000 || ESP.getMaxFreeBlockSize() < 4096) return;
  results.reset(new (std::nothrow) Results);
  if (!results) return;
  started = now;
  pending = true;
  scan_config config = {}; // All channels, visible networks only.
  // Setup starts in AP mode. Enable the station interface without closing the AP.
  if (!WiFi.enableSTA(true) || !wifi_station_scan(&config, scanDone)) {
    pending = false;
    results.reset();
  }
}

void writeResults(Print &out, const Results &batch) {
  StaticJsonDocument<JSON_OBJECT_SIZE(6) + 80> row;
  for (unsigned i = 0; i < batch.top.count && ESP.getFreeHeap() >= 8192; ++i) {
    const Network &net = batch.networks[batch.top.index[i]];
    const auto *id = net.bssid;
    char bssid[18];
    snprintf_P(bssid, sizeof(bssid), PSTR("%02X:%02X:%02X:%02X:%02X:%02X"),
               id[0], id[1], id[2], id[3], id[4], id[5]);
    row.clear();
    row["rssi"] = batch.top.level[i];
    row["ssid"] = net.ssid;
    row["bssid"] = bssid;
    row["channel"] = net.channel;
    row["secure"] = net.secure;
    row["hidden"] = net.hidden ? "true" : "false";
    if (i) out.print(',');
    serializeJson(row, out);
  }
}
} // namespace

bool web_scan_running() {
  return pending;
}

void web_scan_expire(uint32_t now) {
  if (results && now - started >= 15000UL) {
    pending = false;
    results.reset();
  }
}

void web_scan_respond(Print &out) {
  const uint32_t now = millis();
  web_scan_expire(now);
  out.print('[');
  if (!results) {
    startScan(now);
  } else if (!pending) {
    auto batch = std::move(results);
    writeResults(out, *batch);
  }
  out.print(']');
}
