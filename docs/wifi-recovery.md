# ESP8266 Wi-Fi recovery (3.1.4-wifi)

The primary build target is `emonesp`
(HUZZAH, 4 MB, 80 MHz). No SSID, credentials, AP addresses or channel
list are built into the firmware. Existing CT topics and stored settings
keep the 3.1.4 format.

## Before OTA

**The first update uses the old uploader. There is no automatic firmware rollback.**
Do not rely on remote recovery after a failed boot. Keep physical access, a
known-working serial recovery path and the original settings available. The
`/config` response masks passwords and cannot restore them on its own.

1. Confirm the target. The `emonesp` build assumes HUZZAH, 4 MB, DOUT at 40 MHz,
   115200 baud UART, GPIO5 active-low control and GPIO0 LED/button. A reported
   node type of `espwifi` and 4 MB image header alone do not prove this.
2. Keep the [official 3.1.4 HUZZAH firmware](https://github.com/openenergymonitor/EmonESP/releases/download/3.1.4/firmware.bin)
   available. It is an upstream image, not a backup of an individual unit.
   Keep the exact new ELF and map alongside the BIN for decoding crashes.
3. Check both raw binaries locally with `scripts/image_check.sh candidate.bin recovery.bin`.
   Confirm their SHA-256 values against trusted copies. The checker verifies the two
   headers, flash parameters, embedded length and CRC. It cannot prove the GPIO
   profile, the publisher, the running flash layout or successful boot.
4. Test on a spare unit first. Keep power stable and use a reliable local connection.
   Use the existing firmware page for a single raw BIN. Never upload an ELF, ZIP,
   filesystem image or compressed file. Avoid parallel uploads, scans or settings
   changes. If a browser loses contact, check the installed version before retrying.
5. Check the sensor before and after the update. From the repository root run
   `python3 scripts/health_check.py DEVICE --version 3.1.4-wifi --broker BROKER --topic TOPIC`.
   Substitute your IPs, use `--user USER` if needed, and omit `--version` for the
   baseline. Optional broker verification requires `mosquitto_sub` and a readable
   topic (`--topic`). The check expects four CTs, working MQTT and new input within
   15 seconds. It sends no device changes. A shared topic cannot identify the sender.
6. If the device boots but monitoring fails, check `/status` and compare
   `input_frames`, `input_age_s`, `mqtt_connected`, `reset_reason`, `free_heap`,
   `max_free_block` and `heap_fragmentation`. A reachable web uploader can accept
   the checked original image. If no firmware boots, recovery requires local access.

## Station behaviour

* Use `/savenetwork` with both `ssid` and `pass` (empty for open Wi-Fi).
  The device tests credentials in RAM, then commits them after a matching
  association and IP acquisition within 60 seconds. Otherwise it restores the
  previous network or resumes first-time setup. This confirms local association,
  not broker reachability. Bulk `/config` POSTs must omit Wi-Fi fields.
* Start with the SDK's normal SSID association. On loss, allow the SDK
  to recover, then retry without a BSSID after 5, 10, 20 and subsequently
  30 seconds between attempts. Configured stations keep retrying
  indefinitely. An outage never opens the setup AP. Setup remains available
  at first boot or by releasing the physical button after five seconds and
  before ten seconds. Ten seconds triggers factory reset. The setup AP is
  open by default. Check button access before changing credentials.
  On boards sharing GPIO0 between the LED and button, only the input sample
  counts as a press. Short presses toggle the output on release. Setup and
  reset holds do not toggle the output first. Uploads suppress button actions.
* Sample RSSI every 30 seconds. Two consecutive samples below −75 dBm
  allow an asynchronous scan across all supported channels for the configured
  SSID. Only a different WPA2 or WPA/WPA2 mixed PSK radio at least 8 dB
  stronger can trigger a move. A weak link alone never forces a disconnect.
  A selected BSSID is held in RAM only. Ordinary recovery clears it.
* Wait ten minutes between automatic scans, even when there is no better
  candidate. Skip automatic scans during OTA, web scanning and when the
  free heap is below 16,000 bytes or the largest free block below 4,096 bytes.
  The SDK allocates its own scan results. The application walks them once
  in the callback and saves only the strongest candidate. A scan can still
  briefly interrupt packet reception while the radio visits other channels.
* The browser scan lists up to 12 strongest entries and may return fewer
  under memory pressure. This limit does not affect automatic roaming.
  The web scan keeps a temporary fixed-size list of results. Offline recovery
  waits at most 15 seconds for an in-progress browser scan.
* The existing MQTT loop reconnects independently. Broker outages alone
  never cause roaming. MQTT waits five seconds after each attempt. The
  PubSubClient socket timeout is two seconds. An oversized CONNECT is
  rejected before writing to its packet buffer. Failed time
  server updates are throttled to one attempt per 30 seconds and skipped
  offline. Individual DNS and network calls can still block. This firmware
  does not buffer measurements offline. In Timer mode the output stays
  off until the first successful time sync after boot. Manual On and Off
  are independent of clock sync. Timer mode expires after 40 days without
  a time update. Emoncms failures back off for 30 seconds. MQTT is queued first.
* HTTP firmware uploads use the configured web login if set. An incomplete
  upload is discarded on disconnect or after 30 seconds with no writes.
  The new HTTP uploader checks the streamed image before committing it and
  rejects insufficient heap, competing uploads, and incomplete or damaged files.
  The build patches the pinned web library's partial-file cleanup in the build
  directory. CRC detects accidental damage only.
* The 4 MB gateway profile uses HTTP for OTA. ArduinoOTA, legacy UDP credential
  provisioning, and WebSocket/serial consoles are disabled in this profile.
  Existing CT readings, web status, MQTT and credential-based setup remain.
  Restrict the web interface to a trusted LAN. HTTP has no transport encryption.

## Diagnostics

GET `/status` adds `wifi_bssid` and `wifi_channel` while associated, plus
`wifi_uptime` (seconds since boot), `wifi_reconnects` (IP acquisitions after
the first) and `wifi_disconnect_reason` (last SDK reason code, initially 0).
`srssi` remains in dBm. The response includes the running version, sketch size, physical flash size and free sketch space. The latter is not the maximum accepted upload size.

When MQTT is enabled and connected, a report runs once per minute, one
field per loop pass. Under the configured MQTT base topic the suffixes are
`wifi/rssi`, `wifi/bssid`, `wifi/channel`, `wifi/uptime`, `wifi/reconnects`
and `wifi/disconnect_reason`. Do not share a base topic between sensors.
Topics that cannot fit the 96-byte topic buffer are skipped.

## Build and verification

With Python 3.12 and PlatformIO Core 6.2.0, from the project root:

```sh
python3.12 -m venv .venv
.venv/bin/python -m pip install platformio==6.2.0
.venv/bin/pio run -e emonesp
for test in tests/*_test.cpp; do
  c++ -std=c++11 -Wall -Wextra -Werror "$test" -o /tmp/emon-wifi-test &&
    /tmp/emon-wifi-test || exit 1
done
```

The output is `.pio/build/emonesp/firmware.bin`. The PlatformIO configuration pins legacy dependencies.
Host tests cover button handling, scan ranking, MQTT packet bounds, reconnect and
deferred timers, credential rollback, HTTP upload session state and the streamed image validator. Hardware and transport
behaviour still need bench testing.

Before installing, confirm the board, flash layout and GPIO assignments,
save settings privately and have a known-working recovery image available.
On a bench unit, check CT publications, RSSI, free heap during a scan,
MQTT recovery after AP loss, and continued retries after prolonged loss. Verify that a cancelled HTTP
upload releases the updater and that a valid upload boots successfully. Test
two radios advertising the same SSID on different channels, including
an unavailable candidate. Check both the 8 dB margin and ten-minute
cooldown before deploying to a remote installation.
