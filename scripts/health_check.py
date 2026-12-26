#!/usr/bin/env python3
"""Read-only checks for an EmonESP with four CT inputs. Never writes device settings."""
import argparse
import getpass
import json
import subprocess
import sys
import time
import urllib.request


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("host", help="device IP or hostname")
    parser.add_argument("--version", help="require this exact version")
    parser.add_argument("--user", help="HTTP username, prompts for password")
    parser.add_argument("--broker", help="also check a live CT1 message via mosquitto_sub")
    parser.add_argument("--topic", help="full topic for a current measurement")
    args = parser.parse_args()
    if args.broker and not args.topic:
        parser.error("--broker requires --topic")
    base = "http://" + args.host
    auth = urllib.request.HTTPPasswordMgrWithDefaultRealm()
    if args.user:
        auth.add_password(None, base, args.user, getpass.getpass())
    client = urllib.request.build_opener(urllib.request.ProxyHandler({}),
                                         urllib.request.HTTPDigestAuthHandler(auth),
                                         urllib.request.HTTPBasicAuthHandler(auth))

    def get(path):
        with client.open(base + path, timeout=6) as response:
            return json.load(response)

    config = get("/config")
    version = config.get("version")
    print("Firmware", version, "type", config.get("node_type"),
          "image flash bytes", config.get("espflash"), flush=True)
    if args.version and version != args.version:
        sys.exit("Unexpected firmware version")
    previous = None
    for attempt in range(2):
        if attempt:
            time.sleep(15)
        status = get("/status")
        print({k: status[k] for k in (
            "mode", "srssi", "wifi_bssid", "wifi_channel", "wifi_uptime",
            "wifi_reconnects", "wifi_disconnect_reason", "reset_reason",
            "free_heap", "max_free_block", "heap_fragmentation", "flash_bytes",
            "ota_space", "input_frames", "input_age_s", "mqtt_connected"
        ) if k in status}, flush=True)
        if not status.get("wifi_client_connected") or not status.get("mqtt_connected"):
            sys.exit("Wi-Fi or MQTT is down")
        values = {k.lower(): v for k, v in get("/lastvalues").items()}
        if not all(isinstance(values.get("ct" + str(i)), (int, float)) for i in range(1, 5)):
            sys.exit("Missing CT readings")
        if previous is not None:
            if "input_frames" in previous and status.get("input_frames", 0) <= previous["input_frames"]:
                sys.exit("No new input in 15 seconds or device rebooted")
            if status.get("wifi_uptime", 0) < previous.get("wifi_uptime", 0):
                sys.exit("Detected a restart")
        previous = status
    if args.broker:
        subprocess.run(["mosquitto_sub", "-h", args.broker, "-t", args.topic,
                        "-R", "-C", "1", "-W", "25", "-v"], timeout=30, check=True)
    elif "input_frames" not in previous:
        print("Legacy firmware reports cached values only. Use --broker to verify fresh data.")
    print("Requested checks passed")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        sys.exit(f"Check failed: {error}")
