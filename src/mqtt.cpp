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
#include "wifi.h"
#include "mqtt.h"
#include "retry_timer.h"
#include "mqtt_payload.h"
#include "app_config.h"

#include "espal.h"

#include <Arduino.h>
#include <PubSubClient.h>             // MQTT https://github.com/knolleary/pubsubclient PlatformIO lib: 89
#include <WiFiClient.h>
#include <ESP8266WiFi.h>

WiFiClient espClient;                 // Create client for MQTT
PubSubClient mqttclient(espClient);   // Create client for MQTT

static RetryTimer mqttRetry;
static bool restartRequested = false;

int clientTimeout = 0;
int i = 0;

#ifndef MQTT_CONNECT_TIMEOUT
#define MQTT_CONNECT_TIMEOUT (5 * 1000)
#endif // !MQTT_CONNECT_TIMEOUT

// -------------------------------------------------------------------
// MQTT Control callback for WIFI Relay and Sonoff smartplug
// -------------------------------------------------------------------
static void mqtt_msg_callback(char *topic, byte *payload, unsigned int length) {
  
  char command[MQTT_MAX_PACKET_SIZE + 1];
  if (!copyCommand(command, payload, length)) return;
  String topicstr(topic);
  String payloadstr(command);
  DBUGF("Message arrived topic:[%s] bytes: %u", topic, length);

  // --------------------------------------------------------------------------
  // State 
  // --------------------------------------------------------------------------
  if (topicstr.compareTo(mqtt_topic+"/"+node_name+"/in/ctrlmode")==0) {
    DEBUG.print(F("Status: "));
    if (payloadstr.compareTo("2")==0) {
      ctrl_mode = "Timer";
    } else if (payloadstr.compareTo("1")==0) {
      ctrl_mode = "On";
    } else if (payloadstr.compareTo("0")==0) {
      ctrl_mode = "Off";
    } else if (payloadstr.compareTo("Timer")==0) {
      ctrl_mode = "Timer";
    } else if (payloadstr.compareTo("On")==0) {
      ctrl_mode = "On";
    } else if (payloadstr.compareTo("Off")==0) {
      ctrl_mode = "Off";
    } else {
      ctrl_mode = "Off";
    }
    DEBUG.println(ctrl_mode);
  // --------------------------------------------------------------------------
  // Timer  
  // --------------------------------------------------------------------------
  } else if (topicstr.compareTo(mqtt_topic+"/"+node_name+"/in/timer")==0) {
    DEBUG.print(F("Timer: "));
    if (payloadstr.length()==9) {
      String tstart = payloadstr.substring(0,4);
      String tstop = payloadstr.substring(5,9);
      timer_start1 = tstart.toInt();
      timer_stop1 = tstop.toInt();
      DEBUG.println(tstart+" "+tstop);
    }
    if (payloadstr.length()==19) {
      String tstart1 = payloadstr.substring(0,4);
      String tstop1 = payloadstr.substring(5,9);
      timer_start1 = tstart1.toInt();
      timer_stop1 = tstop1.toInt();
      String tstart2 = payloadstr.substring(10,14);
      String tstop2 = payloadstr.substring(15,19);
      timer_start2 = tstart2.toInt();
      timer_stop2 = tstop2.toInt();
      DEBUG.println(tstart1+":"+tstop1+" "+tstart2+":"+tstop2);
    }
  // --------------------------------------------------------------------------
  // Vout  
  // --------------------------------------------------------------------------
  } else if (topicstr.compareTo(mqtt_topic+"/"+node_name+"/in/vout")==0) {
    DEBUG.print(F("Vout: "));
    voltage_output = payloadstr.toInt();
    DEBUG.println(voltage_output);
  // --------------------------------------------------------------------------
  // FlowT  
  // --------------------------------------------------------------------------
  } else if (topicstr.compareTo(mqtt_topic+"/"+node_name+"/in/flowT")==0) {
    DEBUG.print(F("FlowT: "));
    float flow = payloadstr.toFloat();
    voltage_output = (int) (flow - 7.14)/0.0371;
    DEBUG.println(String(flow)+" vout:"+String(voltage_output));
  // --------------------------------------------------------------------------
  // Return device state
  // --------------------------------------------------------------------------
  } else if (topicstr.compareTo(mqtt_topic+"/"+node_name+"/in/state")==0) {
    DEBUG.println(F("State: "));

    String s = "{";
    s += "\"ip\":\""+ipaddress+"\",";
    // s += "\"time\":\"" + String(getTime()) + "\",";
    s += "\"ctrlmode\":\"" + String(ctrl_mode) + "\",";
    s += "\"timer\":\"" + String(timer_start1)+" "+String(timer_stop1)+" "+String(timer_start2)+" "+String(timer_stop2) + "\",";
    s += "\"vout\":\"" + String(voltage_output) + "\"";
    s += "}";
    mqtt_publish("out/state",s);
  }
}

// -------------------------------------------------------------------
// MQTT Connect
// -------------------------------------------------------------------
bool mqtt_connect()
{
  mqttclient.setServer(mqtt_server.c_str(), mqtt_port);
  mqttclient.setCallback(mqtt_msg_callback); //function to be called when mqtt msg is received on subscribed topic
  
  DEBUG.print(F("MQTT Connecting to..."));
  DEBUG.println(mqtt_server.c_str());
  
  String strID = String(ESP.getChipId());
  if (!connectFits(MQTT_MAX_PACKET_SIZE, strID.length(), mqtt_user.length(),
                   mqtt_pass.length(), MQTT_VERSION == MQTT_VERSION_3_1)) {
    DEBUG.println(F("MQTT CONNECT exceeds packet capacity"));
    return false;
  }
  if (mqttclient.connect(strID.c_str(), mqtt_user.c_str(), mqtt_pass.c_str())) {  // Attempt to connect
    DEBUG.println(F("MQTT connected"));
    mqtt_publish("describe", node_type);
    
    char topic[MQTT_MAX_PACKET_SIZE];
    int length = snprintf_P(topic, sizeof(topic), PSTR("%s/%s/in/#"),
                            mqtt_topic.c_str(), node_name.c_str());
    if (length <= 0 || !subscribeFits(sizeof(topic), length)) {
      DEBUG.println(F("MQTT SUBSCRIBE exceeds packet capacity"));
    } else if (!mqttclient.subscribe(topic)) {
      DEBUG.println(F("MQTT SUBSCRIBE failed"));
    }
    
  } else {
    DEBUG.print(F("MQTT failed: "));
    DEBUG.println(mqttclient.state());
    return(0);
  }
  return (1);
}

// -------------------------------------------------------------------
// Publish to MQTT
// -------------------------------------------------------------------
void mqtt_publish(String topic_p2, String data)
{
  if(!config_mqtt_enabled() || !mqttclient.connected()) {
    return;
  }

  String topic = mqtt_topic + "/" + node_name + "/" + topic_p2;
  mqttclient.publish(topic.c_str(), data.c_str());
}

// -------------------------------------------------------------------
// Publish to MQTT
// Split up data string into sub topics: e.g
// data = CT1:3935,CT2:325,T1:12.5,T2:16.9,T3:11.2,T4:34.7
// base topic = emon/emonesp
// MQTT Publish: emon/emonesp/CT1 > 3935 etc..
// -------------------------------------------------------------------
void mqtt_publish(JsonDocument &data)
{
  Profile_Start(mqtt_publish);

  if(!config_mqtt_enabled() || !mqttclient.connected()) {
    return;
  }

  JsonObject root = data.as<JsonObject>();
  for (JsonPair kv : root) {
    String topic = mqtt_topic + "/";
    topic += kv.key().c_str();
    String val = kv.value().as<String>();
    mqttclient.publish(topic.c_str(), val.c_str());
  }

  String ram_topic = mqtt_topic + "/" + node_name + "/" + mqtt_feed_prefix + "freeram";
  String free_ram = String(ESP.getFreeHeap());
  mqttclient.publish(ram_topic.c_str(), free_ram.c_str());

  Profile_End(mqtt_publish, 5);
}

// -------------------------------------------------------------------
// MQTT state management
//
// One reading per loop pass during a report, no heap-built topic strings.
static void wifiReport() {
  static uint32_t last = 0;
  static uint8_t field = 0;
  const uint32_t now = millis();
  if (!field && now - last < 60000UL) return;
  if (!field) last = now;
  char topic[96], value[18];
  PGM_P key;
  switch (field) {
    case 0:
      key = PSTR("rssi");
      ltoa(WiFi.RSSI(), value, 10);
      break;
    case 1:
      key = PSTR("bssid");
      wifi_bssid(value);
      break;
    case 2:
      key = PSTR("channel");
      ultoa(WiFi.channel(), value, 10);
      break;
    case 3:
      key = PSTR("reconnects");
      ultoa(wifi_reconnects, value, 10);
      break;
    case 4:
      key = PSTR("uptime");
      ultoa(wifi_uptime, value, 10);
      break;
    default:
      key = PSTR("disconnect_reason");
      ultoa(wifi_last_reason, value, 10);
      break;
  }
  field = (field + 1) % 6;
  size_t prefix = mqtt_topic.length();
  if (prefix + 6 + strlen_P(key) >= sizeof(topic)) return;
  memcpy(topic, mqtt_topic.c_str(), prefix);
  strcpy_P(topic + prefix, PSTR("/wifi/"));
  strcpy_P(topic + prefix + 6, key);
  mqttclient.publish(topic, value);
}

// Call every time around loop() if connected to the WiFi
// -------------------------------------------------------------------
void mqtt_loop()
{
  Profile_Start(mqtt_loop);

  // Do we need to restart MQTT?
  if (restartRequested)
  {
    restartRequested = false;
    if (mqttclient.connected()) {
      DBUGF("Disconnecting MQTT");
      mqttclient.disconnect();
    }
    mqttRetry.armed = false;
  }

  if(config_mqtt_enabled())
  {
    if (!mqttclient.connected()) {
      if (!Update.isRunning() && mqttRetry.take(millis(), MQTT_CONNECT_TIMEOUT)) {
        mqtt_connect();
        mqttRetry.last = millis(); // Even slow failures get a full retry interval.
      }
    } else {
      // if MQTT connected
      if (mqttclient.loop() && !Update.isRunning()) wifiReport();
    }
  }

  Profile_End(mqtt_loop, 5);
}

void mqtt_restart()
{
  // If connected disconnect MQTT to trigger re-connect with new details
  restartRequested = true;
}

bool mqtt_connected()
{
  return mqttclient.connected();
}
