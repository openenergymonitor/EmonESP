/*
 * -------------------------------------------------------------------
 * EmonESP Serial to Emoncms gateway
 * -------------------------------------------------------------------
 * Adaptation of Chris Howells OpenEVSE ESP Wifi
 * by Trystan Lea, Glyn Hudson, OpenEnergyMonitor
 * All adaptation GNU General Public License as below.
 *
 * -------------------------------------------------------------------
 *
 * This file is part of OpenEnergyMonitor.org project.
 * EmonESP is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3, or (at your option)
 * any later version.
 * EmonESP is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * You should have received a copy of the GNU General Public License
 * along with EmonESP; see the file COPYING.  If not, write to the
 * Free Software Foundation, Inc., 59 Temple Place - Suite 330,
 * Boston, MA 02111-1307, USA.
 */

#include "emonesp.h"
#include "app_config.h"
#include "wifi.h"
#include "web_server.h"
#include "ota.h"
#include "input.h"
#include "emoncms.h"
#include "mqtt.h"
#include "http.h"
#include "autoauth.h"
#include <NTPClient.h>
#include "retry_timer.h"

WiFiUDP ntpUDP;
NTPClient timeClient(ntpUDP,"europe.pool.ntp.org",time_offset,60000);
unsigned long last_ctrl_update = 0;
static bool clockSynced = false;
static uint32_t lastSync = 0;

static uint32_t last_mem = 0;
static uint32_t start_mem = 0;
static unsigned long mem_info_update = 0;

// -------------------------------------------------------------------
// SETUP
// -------------------------------------------------------------------
void setup() {
  debug_setup();

  DEBUG.println();
  DEBUG.println();
  DEBUG.print("EmonESP ");
  DEBUG.println(ESP.getChipId());
  DEBUG.println("Firmware: " + currentfirmware);
  DEBUG.printf("Free: %d\n", ESP.getFreeHeap());

  DBUG("Node type: ");
  DBUGLN(node_type);
  
  // Read saved settings from the config
  config_load_settings();
  DBUGF("After config_load_settings: %d", ESP.getFreeHeap());

  timeClient.setTimeOffset(time_offset);
  
  DBUG("Node name: ");
  DBUGLN(node_name);

  // ---------------------------------------------------------
  // pin setup
  wifi_led_write(!WIFI_LED_ON_STATE);

  pinMode(CONTROL_PIN, OUTPUT);
  digitalWrite(CONTROL_PIN, !CONTROL_PIN_ON_STATE);

  // custom: analog output pin
  #ifdef VOLTAGE_OUT_PIN
  pinMode(4, OUTPUT);
  #endif
  // ---------------------------------------------------------
  
  // Initial LED on
  led_flash(3000, 100);

  // Initialise the WiFi
  wifi_setup();
  DBUGF("After wifi_setup: %d", ESP.getFreeHeap());
  led_flash(50, 50);

  // Bring up the web server
  web_server_setup();
  DBUGF("After web_server_setup: %d", ESP.getFreeHeap());
  led_flash(50, 50);

  // Start the OTA update systems
  ota_setup();
  DBUGF("After ota_setup: %d", ESP.getFreeHeap());

#ifndef EMONESP_4MB
  auth_setup();
#endif

  // Time
  timeClient.begin();
  DBUGF("After timeClient.begin: %d", ESP.getFreeHeap());
  
  delay(100);

  start_mem = last_mem = ESP.getFreeHeap();
} // end setup

void led_flash(int ton, int toff) {
  wifi_led_write(WIFI_LED_ON_STATE);
  delay(ton);
  wifi_led_write(!WIFI_LED_ON_STATE);
  delay(toff);
}

// -------------------------------------------------------------------
// LOOP
// -------------------------------------------------------------------
void loop()
{
  if (millis() - mem_info_update >= 2000UL) {
    mem_info_update = millis();
    uint32_t current = ESP.getFreeHeap();
    int32_t diff = (int32_t)(last_mem - current);
    if(diff != 0) {
      DEBUG.printf("Free memory %u - diff %d %d\n", current, diff, start_mem - current);
      last_mem = current;
    }
  }

  if (!web_update_busy()) ota_loop();
  web_server_loop();
  wifi_loop();
  // NTPClient only records successful updates and blocks on timeout.
  static RetryTimer ntpRetry;
  if (wifi_client_connected() && !web_update_busy() && ntpRetry.take(millis(), 30000UL)) {
    if (timeClient.update()) {
      clockSynced = true;
      lastSync = millis();
    }
    ntpRetry.last = millis();
  }

  // NTPClient uses a 32-bit elapsed clock. Expire before its first wrap.
  if (clockSynced && millis() - lastSync >= 40UL * 86400000UL) clockSynced = false;

  StaticJsonDocument<512> data;
  boolean gotInput = input_get(data);

  if (wifi_client_connected() && !web_update_busy())
  {
    mqtt_loop();
    if(gotInput) {
      event_send(data);
      emoncms_publish(data);
    }
  }

#ifndef EMONESP_4MB
  if (!web_update_busy()) auth_loop();
#endif

  // --------------------------------------------------------------
  // CONTROL UPDATE
  // --------------------------------------------------------------
  if ((millis()-last_ctrl_update)>1000 || ctrl_update) {
    last_ctrl_update = millis();
    ctrl_update = 0;
    ctrl_state = 0; // default off

    // 1. Timer
    if (clockSynced) {
      int timenow = timeClient.getHours()*100+timeClient.getMinutes();

      if (timer_stop1>=timer_start1 && (timenow>=timer_start1 && timenow<timer_stop1)) ctrl_state = 1;
      if (timer_stop2>=timer_start2 && (timenow>=timer_start2 && timenow<timer_stop2)) ctrl_state = 1;

      if (timer_stop1<timer_start1 && (timenow>=timer_start1 || timenow<timer_stop1)) ctrl_state = 1;
      if (timer_stop2<timer_start2 && (timenow>=timer_start2 || timenow<timer_stop2)) ctrl_state = 1;
    }

    // 2. On/Off
    if (ctrl_mode=="On") ctrl_state = 1;
    if (ctrl_mode=="Off") ctrl_state = 0;

    // 3. Apply
    if (ctrl_state) {
      // ON
      digitalWrite(CONTROL_PIN, CONTROL_PIN_ON_STATE);
    } else {
      digitalWrite(CONTROL_PIN, !CONTROL_PIN_ON_STATE);
    }

    #ifdef VOLTAGE_OUT_PIN
    analogWrite(VOLTAGE_OUT_PIN, voltage_output);
    #endif
  }
  // --------------------------------------------------------------
  if (wifi_take_button_press()) {
    ctrl_mode = ctrl_mode == "On" ? "Off" : "On";
    ctrl_update = 1;
    if (mqtt_server.length()) mqtt_publish("out/ctrlmode", ctrl_mode);
  }
} // end loop

String getTime() {
    return timeClient.getFormattedTime();
}

void setTimeOffset() {
    timeClient.setTimeOffset(time_offset);
}

void event_send(String &json)
{
  StaticJsonDocument<512> event;
  deserializeJson(event, json);
  event_send(event);
}

void event_send(JsonDocument &event)
{
  #ifdef ENABLE_DEBUG
  serializeJson(event, DEBUG_PORT);
  DBUGLN("");
  #endif
  mqtt_publish(event);
  web_server_event(event);
}
