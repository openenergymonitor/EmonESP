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

#if defined(ENABLE_DEBUG) && !defined(ENABLE_DEBUG_WEB)
#undef ENABLE_DEBUG
#endif

#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <string>

#include "emonesp.h"
#include "web_server.h"
#include "web_server_static.h"
#include "app_config.h"
#include "wifi.h"
#include "upload_session.h"
#include "web_scan.h"
#include "firmware_image.h"
#include "retry_timer.h"
#include "mqtt.h"
#include "input.h"
#include "emoncms.h"
#include "ota.h"
#include "debug.h"
#include <NTPClient.h>
#include "espal.h"

AsyncWebServer server(80);          // Create class for Web server
#ifndef EMONESP_4MB
AsyncWebSocket ws("/ws");
AsyncWebSocket wsDebug("/debug/console");
AsyncWebSocket wsEmonTx("/emontx/console");
#endif
StaticFileWebHandler staticFile;

#ifndef EMONESP_4MB
StreamSpyReader emonTxBuffer;
StreamSpyReader debugBuffer;
#endif
bool enableCors = true;

// Event timeouts
unsigned long wifiRestartTime = 0;
unsigned long mqttRestartTime = 0;
unsigned long systemRestartTime = 0;
unsigned long systemRebootTime = 0;
unsigned long apOffTime = 0;

// Content Types
const char _CONTENT_TYPE_HTML[] PROGMEM = "text/html";
const char _CONTENT_TYPE_TEXT[] PROGMEM = "text/text";
const char _CONTENT_TYPE_CSS[] PROGMEM = "text/css";
const char _CONTENT_TYPE_JSON[] PROGMEM = "application/json";
const char _CONTENT_TYPE_JS[] PROGMEM = "application/javascript";
const char _CONTENT_TYPE_JPEG[] PROGMEM = "image/jpeg";
const char _CONTENT_TYPE_PNG[] PROGMEM = "image/png";
const char _CONTENT_TYPE_SVG[] PROGMEM = "image/svg+xml";

// Get running firmware version from build tag environment variable
#define TEXTIFY(A) #A
#define ESCAPEQUOTE(A) TEXTIFY(A)
String currentfirmware = ESCAPEQUOTE(BUILD_TAG);

void dumpRequest(AsyncWebServerRequest *request) {
  // Headers, query strings and form values can contain credentials.
  DBUGF("HTTP method %u", unsigned(request->method()));
}

// -------------------------------------------------------------------
// Helper function to perform the standard operations on a request
// -------------------------------------------------------------------
bool requestPreProcess(AsyncWebServerRequest *request, AsyncResponseStream *&response, const __FlashStringHelper *contentType = CONTENT_TYPE_JSON)
{
  dumpRequest(request);

  if (wifi_mode_is_sta() && www_username != "" &&
      false == request->authenticate(www_username.c_str(), www_password.c_str()))
  {
    request->requestAuthentication(node_name.c_str());
    return false;
  }

  response = request->beginResponseStream(String(contentType));
  if (enableCors)
  {
    response->addHeader(F("Access-Control-Allow-Origin"), F("*"));
  }

  response->addHeader(F("Cache-Control"), F("no-cache, private, no-store, must-revalidate, max-stale=0, post-check=0, pre-check=0"));

  return true;
}

// -------------------------------------------------------------------
// Helper function to detect positive string
// -------------------------------------------------------------------
bool isPositive(const String &str)
{
  return str == "1" || str == "true";
}

bool isPositive(AsyncWebServerRequest *request, const char *param)
{
  bool paramFound = request->hasArg(param);
  String arg = request->arg(param);
  return paramFound && (0 == arg.length() || isPositive(arg));
}

// -------------------------------------------------------------------
// The browser polls this route. Never keep a request alive during a scan.
void handleScan(AsyncWebServerRequest *request) {
  AsyncResponseStream *response;
  if (!requestPreProcess(request, response, CONTENT_TYPE_JSON)) return;
  if (wifi_web_scan_allowed()) web_scan_respond(*response);
  else response->print(F("[]"));
  request->send(response);
}

// -------------------------------------------------------------------
// Handle turning Access point off
// url: /apoff
// -------------------------------------------------------------------
void handleAPOff(AsyncWebServerRequest *request)
{
  AsyncResponseStream *response;
  if (false == requestPreProcess(request, response, CONTENT_TYPE_TEXT))
  {
    return;
  }

  response->setCode(200);
  response->print(F("Turning AP Off"));
  request->send(response);

  DBUGLN(F("Turning AP Off"));
  apOffTime = scheduleAfter(millis(), 1000);
}

// -------------------------------------------------------------------
// Trial network settings before saving to EEPROM
// url: /savenetwork
// -------------------------------------------------------------------
void handleSaveNetwork(AsyncWebServerRequest *request)
{
  AsyncResponseStream *response;
  if (false == requestPreProcess(request, response, CONTENT_TYPE_TEXT))
  {
    return;
  }

  String qsid = request->arg(F("ssid"));
  String qpass = request->arg(F("pass"));

  if (request->hasArg(F("pass")) && wifi_stage_credentials(qsid, qpass)) {

    response->setCode(200);
    response->print(F("Trying network"));
    wifiRestartTime = scheduleAfter(millis(), 2000);
  } else {
    response->setCode(400);
    response->print(F("Invalid network settings or busy"));
  }

  request->send(response);
}

// -------------------------------------------------------------------
// Save Emoncms
// url: /saveemoncms
// -------------------------------------------------------------------
void handleSaveEmoncms(AsyncWebServerRequest *request)
{
  AsyncResponseStream *response;
  if (false == requestPreProcess(request, response, CONTENT_TYPE_TEXT))
  {
    return;
  }

  config_save_emoncms(isPositive(request->arg(F("enable"))),
                      request->arg(F("server")),
                      request->arg(F("path")),
                      request->arg(F("node")),
                      request->arg(F("apikey")),
                      request->arg(F("fingerprint")));

  response->setCode(200);
  response->print(F("saved"));
  request->send(response);
}

// -------------------------------------------------------------------
// Save MQTT Config
// url: /savemqtt
// -------------------------------------------------------------------
void handleSaveMqtt(AsyncWebServerRequest *request)
{
  AsyncResponseStream *response;
  if (false == requestPreProcess(request, response, CONTENT_TYPE_TEXT))
  {
    return;
  }

  int port = 1883;
  AsyncWebParameter *portParm = request->getParam(F("port"), true);
  DBUGVAR((uint32_t)portParm);
  if (nullptr != portParm)
  {
    port = portParm->value().toInt();
  }

  config_save_mqtt(isPositive(request->arg(F("enable"))),
                   request->arg(F("server")),
                   port,
                   request->arg(F("topic")),
                   request->arg(F("prefix")),
                   request->arg(F("user")),
                   request->arg(F("pass")));

  response->setCode(200);
  response->print(F("saved"));
  request->send(response);

  // If connected disconnect MQTT to trigger re-connect with new details
  mqtt_restart();
}

// -------------------------------------------------------------------
// Save the web site user/pass
// url: /saveadmin
// -------------------------------------------------------------------
void handleSaveAdmin(AsyncWebServerRequest *request)
{
  AsyncResponseStream *response;
  if (false == requestPreProcess(request, response, CONTENT_TYPE_TEXT))
  {
    return;
  }

  String quser = request->arg(F("user"));
  String qpass = request->arg(F("pass"));

  config_save_admin(quser, qpass);

  response->setCode(200);
  response->print(F("saved"));
  request->send(response);
}

// -------------------------------------------------------------------
// Save timer
// url: /savetimer
// -------------------------------------------------------------------
void handleSaveTimer(AsyncWebServerRequest *request)
{
  AsyncResponseStream *response;
  if (false == requestPreProcess(request, response, CONTENT_TYPE_TEXT))
  {
    return;
  }

  String tmp = request->arg(F("timer_start1"));
  int qtimer_start1 = tmp.toInt();
  tmp = request->arg(F("timer_stop1"));
  int qtimer_stop1 = tmp.toInt();
  tmp = request->arg(F("timer_start2"));
  int qtimer_start2 = tmp.toInt();
  tmp = request->arg(F("timer_stop2"));
  int qtimer_stop2 = tmp.toInt();
  tmp = request->arg(F("voltage_output"));
  int qvoltage_output = tmp.toInt();
  tmp = request->arg(F("time_offset"));
  int qtime_offset = tmp.toInt();

  config_save_timer(qtimer_start1, qtimer_stop1, qtimer_start2, qtimer_stop2, qvoltage_output, qtime_offset);

  mqtt_publish("out/timer", String(qtimer_start1) + " " + String(qtimer_stop1) + " " + String(qtimer_start2) + " " + String(qtimer_stop2) + " " + String(qvoltage_output));

  response->setCode(200);
  response->print(F("saved"));
  request->send(response);
}

void handleSetVout(AsyncWebServerRequest *request)
{
  AsyncResponseStream *response;
  if (false == requestPreProcess(request, response, CONTENT_TYPE_TEXT))
  {
    return;
  }
  String tmp = request->arg(F("val"));
  int vout = tmp.toInt();

  tmp = request->arg(F("save"));
  int qsave = tmp.toInt();

  int save = 0;
  if (qsave == 1)
    save = 1;

  config_save_voltage_output(vout, save);
  mqtt_publish("out/vout", String(vout));

  response->setCode(200);
  if (save)
    response->print(F("saved"));
  else
    response->print(F("ok"));
  request->send(response);
}

void handleSetFlowT(AsyncWebServerRequest *request)
{
  AsyncResponseStream *response;
  if (false == requestPreProcess(request, response, CONTENT_TYPE_TEXT))
  {
    return;
  }
  String tmp = request->arg(F("val"));
  float flow = tmp.toFloat();
  int vout = (int)(flow - 7.14) / 0.0371;

  tmp = request->arg(F("save"));
  int qsave = tmp.toInt();

  int save = 0;
  if (qsave == 1)
    save = 1;

  config_save_voltage_output(vout, save);
  if (!mqtt_server.isEmpty())
    mqtt_publish("out/vout", String(vout));

  response->setCode(200);
  if (save)
    response->print(F("saved"));
  else
    response->print(F("ok"));
  request->send(response);
}

// -------------------------------------------------------------------
// Last values on atmega serial
// url: /lastvalues
// -------------------------------------------------------------------
void handleLastValues(AsyncWebServerRequest *request)
{
  AsyncResponseStream *response;
  if (false == requestPreProcess(request, response, CONTENT_TYPE_TEXT))
  {
    return;
  }

  response->setCode(200);
  response->print(last_datastr);
  request->send(response);
}

// -------------------------------------------------------------------
// Returns status json
// url: /status
// -------------------------------------------------------------------
void handleStatus(AsyncWebServerRequest *request)
{
  AsyncResponseStream *response;
  if (false == requestPreProcess(request, response))
  {
    return;
  }

  const size_t capacity = JSON_OBJECT_SIZE(40) + 1024;
  DynamicJsonDocument doc(capacity);

  if (wifi_mode_is_sta_only())
  {
    doc[F("mode")] = "STA";
  }
  else if (wifi_mode_is_ap_only())
  {
    doc[F("mode")] = "AP";
  }
  else if (wifi_mode_is_ap() && wifi_mode_is_sta())
  {
    doc[F("mode")] = "STA+AP";
  }

  //  s += "\"networks\":["+st+"],";
  //  s += "\"rssi\":["+rssi+"],";

  doc[F("wifi_client_connected")] = (int)wifi_client_connected();
  doc[F("net_connected")] = (int)wifi_client_connected();
  doc[F("srssi")] = WiFi.RSSI();
  doc[F("wifi_uptime")] = wifi_uptime;
  doc[F("wifi_reconnects")] = wifi_reconnects;
  doc[F("wifi_disconnect_reason")] = wifi_last_reason;
  if (WiFi.isConnected()) {
    char bssid[18];
    wifi_bssid(bssid);
    doc[F("wifi_bssid")] = bssid;
    doc[F("wifi_channel")] = WiFi.channel();
  }
  doc[F("ipaddress")] = ipaddress;

  doc[F("emoncms_connected")] = (int)emoncms_connected;
  doc[F("packets_sent")] = packets_sent;
  doc[F("packets_success")] = packets_success;

  doc[F("mqtt_connected")] = (int)mqtt_connected();

  doc[F("free_heap")] = ESPAL.getFreeHeap();
  doc[F("max_free_block")] = ESP.getMaxFreeBlockSize();
  doc[F("heap_fragmentation")] = ESP.getHeapFragmentation();
  doc[F("input_frames")] = input_frames;
  if (input_frames) doc[F("input_age_s")] = (millis() - last_input_ms) / 1000UL;
  doc[F("reset_reason")] = ESP.getResetReason();
  doc[F("version")] = currentfirmware;
  static const uint32_t sketchSize = ESP.getSketchSize();
  doc[F("sketch_bytes")] = sketchSize;
  static const uint32_t freeSpace = ESP.getFreeSketchSpace();
  doc[F("ota_space")] = freeSpace;
  doc[F("flash_bytes")] = ESP.getFlashChipRealSize();
  doc[F("time")] = getTime();
  doc[F("ctrl_mode")] = ctrl_mode;
  doc[F("ctrl_state")] = ctrl_state;
  doc[F("ota_update")] = (int)Update.isRunning();

  response->setCode(200);
  serializeJson(doc, *response);
  request->send(response);
}

// -------------------------------------------------------------------
// Returns OpenEVSE Config json
// url: /config
// -------------------------------------------------------------------
void handleConfigGet(AsyncWebServerRequest *request)
{
  AsyncResponseStream *response;
  if (false == requestPreProcess(request, response))
  {
    return;
  }

  const size_t capacity = JSON_OBJECT_SIZE(40) + 1024;
  DynamicJsonDocument doc(capacity);

  // EmonESP Config
  doc[F("espflash")] = ESPAL.getFlashChipSize();
  doc[F("version")] = currentfirmware;
  doc[F("node_description")] = node_description;
  doc[F("node_type")] = node_type;

  config_serialize(doc, true, false, true);

  response->setCode(200);
  serializeJson(doc, *response);
  request->send(response);
}

void handleConfigPost(AsyncWebServerRequest *request)
{
  AsyncResponseStream *response;
  if (false == requestPreProcess(request, response))
  {
    return;
  }

  char *body = static_cast<char *>(request->_tempObject);
  DynamicJsonDocument doc(JSON_OBJECT_SIZE(32) + 1024);
  if (!body || deserializeJson(doc, body) || !doc.is<JsonObject>()) {
    response->setCode(400);
    response->print(F("{\"msg\":\"Invalid config JSON\"}"));
  } else if (doc.containsKey("ssid") || doc.containsKey("pass") ||
             doc.containsKey("ws") || doc.containsKey("wp")) {
    response->setCode(400);
    response->print(F("{\"msg\":\"Use /savenetwork for Wi-Fi credentials\"}"));
  } else {
    config_deserialize(doc);
    config_commit();
    response->setCode(200);
    response->print(F("{\"msg\":\"done\"}"));
  }
  request->send(response);
}

// -------------------------------------------------------------------
// Reset config and reboot
// url: /reset
// -------------------------------------------------------------------
void handleRst(AsyncWebServerRequest *request)
{
  AsyncResponseStream *response;
  if (false == requestPreProcess(request, response, CONTENT_TYPE_TEXT))
  {
    return;
  }

  config_reset();
  ESPAL.eraseConfig();

  response->setCode(200);
  response->print(F("1"));
  request->send(response);

  systemRebootTime = scheduleAfter(millis(), 1000);
}

// -------------------------------------------------------------------
// Restart (Reboot)
// url: /restart
// -------------------------------------------------------------------
void handleRestart(AsyncWebServerRequest *request)
{
  AsyncResponseStream *response;
  if (false == requestPreProcess(request, response, CONTENT_TYPE_TEXT))
  {
    return;
  }

  response->setCode(200);
  response->print(F("1"));
  request->send(response);

  systemRestartTime = scheduleAfter(millis(), 1000);
}

// -------------------------------------------------------------------
// Handle test input API
// url /input
// e.g http://192.168.0.75/input?string=CT1:3935,CT2:325,T1:12.5,T2:16.9,T3:11.2,T4:34.7
// -------------------------------------------------------------------
void handleInput(AsyncWebServerRequest *request)
{
  AsyncResponseStream *response;
  if (false == requestPreProcess(request, response, CONTENT_TYPE_TEXT))
  {
    return;
  }

  input_string = request->arg(F("string"));

  response->setCode(200);
  response->print(input_string);
  request->send(response);

  DBUGLN(input_string);
}

// -------------------------------------------------------------------
// Check for updates and display current version
// url: /firmware
// -------------------------------------------------------------------
void handleUpdateCheck(AsyncWebServerRequest *request)
{
  AsyncResponseStream *response;
  if (false == requestPreProcess(request, response))
  {
    return;
  }

  DBUGLN("Running: " + currentfirmware);
  // Get latest firmware version number
  // BUG/HACK/TODO: This will block, should be done in the loop call
  String latestfirmware = ota_get_latest_version();
  DBUGLN("Latest: " + latestfirmware);
  // Update web interface with firmware version(s)
  String s = "{";
  s += "\"current\":\"" + currentfirmware + "\",";
  s += "\"latest\":\"" + latestfirmware + "\"";
  s += "}";

  response->setCode(200);
  response->print(s);
  request->send(response);
}

// -------------------------------------------------------------------
// Update firmware
// url: /update
// -------------------------------------------------------------------
void handleUpdate(AsyncWebServerRequest *request)
{
  // BUG/HACK/TODO: This will block, should be done in the loop call

  AsyncResponseStream *response;
  if (false == requestPreProcess(request, response, CONTENT_TYPE_TEXT))
  {
    return;
  }

  DBUGLN(F("UPDATING..."));
  delay(500);

  t_httpUpdate_return ret = ota_http_update();

  int retCode = 400;
  String str = "Error";
  switch (ret)
  {
  case HTTP_UPDATE_FAILED:
    str = F("Update failed error (");
    str += ESPhttpUpdate.getLastError();
    str += F("): ");
    str += ESPhttpUpdate.getLastErrorString();
    break;
  case HTTP_UPDATE_NO_UPDATES:
    str = F("No update, running latest firmware");
    break;
  case HTTP_UPDATE_OK:
    retCode = 200;
    str = F("Update done!");
    break;
  }
  response->setCode(retCode);
  response->print(str);
  request->send(response);

  DBUGLN(str);
}

// -------------------------------------------------------------------
// Update firmware
// url: /update
// -------------------------------------------------------------------
void handleUpdateGet(AsyncWebServerRequest *request)
{
  AsyncResponseStream *response;
  if (false == requestPreProcess(request, response, CONTENT_TYPE_HTML))
  {
    return;
  }

  response->setCode(200);
  response->print(
    F("<html><form method='POST' action='/upload' enctype='multipart/form-data'>"
        "<input type='file' name='firmware'> "
        "<input type='submit' value='Update'>"
        "</form></html>"));
  request->send(response);
}

static UploadSession upload;
static FirmwareImage image;
static WiFiSleepType_t previousSleep;

bool web_update_busy() {
  return upload.owner || Update.isRunning() || systemRestartTime || systemRebootTime;
}

// The parser adds each completed file to params before the next file starts.
// This survives session cancellation, including the idle timeout.
static unsigned uploadedFiles(AsyncWebServerRequest *request) {
  unsigned files = 0;
  for (size_t i = 0; i < request->params(); ++i)
    if (request->getParam(i)->isFile()) ++files;
  return files;
}

static void restoreUpdater() {
  Update.runAsync(false);
  WiFi.setSleepMode(previousSleep);
}

static bool uploadAuthorized(AsyncWebServerRequest *request) {
  return !www_username.length() ||
         request->authenticate(www_username.c_str(), www_password.c_str());
}

static void cancelUpload() {
  upload = UploadSession();
  if (Update.isRunning()) Update.end(false);
  restoreUpdater();
}

void handleUpdatePost(AsyncWebServerRequest *request) {
  if (!uploadAuthorized(request)) {
    if (upload.owner == request) cancelUpload();
    request->requestAuthentication(node_name.c_str());
    return;
  }
  bool success = false;
  if (upload.owner == request) {
    if (image.valid() && uploadedFiles(request) == 1 && upload.canCommit(request, millis()) && Update.isRunning() && !Update.hasError()) {
      // Only commit after the multipart request itself has finished.
      upload = UploadSession();
      success = Update.end(true);
      if (!success) restoreUpdater();
    } else {
      cancelUpload();
    }
  }
  auto *response = request->beginResponse(success ? 200 : 400, CONTENT_TYPE_TEXT,
                                          success ? "OK" : "FAIL");
  response->addHeader("Connection", "close");
  request->send(response);
  if (success) systemRestartTime = scheduleAfter(millis(), 1000);
}

void handleUpdateUpload(AsyncWebServerRequest *request, String filename, size_t index,
                        uint8_t *data, size_t len, bool final) {
  if (!index && !upload.owner) {
    if (!len || web_update_busy() || uploadedFiles(request) || !uploadAuthorized(request)) return;
    if (wifiRestartTime || web_scan_running() || wifi_busy_for_upload() ||
        ESP.getFreeHeap() < 14000 || ESP.getMaxFreeBlockSize() < 6144) return;
    size_t space = ESP.getFreeSketchSpace();
    if (space <= 0x1000) return;
    previousSleep = WiFi.getSleepMode();
    Update.runAsync(true);
    if (!Update.begin((space - 0x1000) & 0xFFFFF000, U_FLASH)) {
      restoreUpdater();
      return;
    }
    image.reset();
    upload.owner = request;
    upload.lastWrite = millis();
    request->onDisconnect([request]() {
      if (upload.owner == request) cancelUpload();
    });
  }
  if (upload.owner != request) return;
  if (upload.expired(millis()) || !upload.accepts(request, index, len, Update.size()) ||
      !image.write(data, len) || (len && Update.write(data, len) != len) || Update.hasError()) {
    cancelUpload();
    return;
  }
  upload.received += len;
  upload.lastWrite = millis();
  upload.complete = final;
}

void handleDescribe(AsyncWebServerRequest *request)
{
  AsyncWebServerResponse *response = request->beginResponse(200, CONTENT_TYPE_TEXT, "smartplug");
  response->addHeader(F("Access-Control-Allow-Origin"), F("*"));
  request->send(response);
}

void handleTime(AsyncWebServerRequest *request)
{
  AsyncWebServerResponse *response = request->beginResponse(200, CONTENT_TYPE_TEXT, getTime());
  request->send(response);
}

void handleCtrlMode(AsyncWebServerRequest *request)
{
  AsyncResponseStream *response;
  if (false == requestPreProcess(request, response, CONTENT_TYPE_TEXT))
  {
    return;
  }
  String qmode = request->arg(F("mode"));
  if (qmode != "On" && qmode != "Off" && qmode != "Timer")
    return;

  config_save_ctrl(qmode);

  if (!mqtt_server.isEmpty())
    mqtt_publish("out/ctrlmode", ctrl_mode);

  response->setCode(200);
  response->print(qmode);
  request->send(response);
}

void handleDebug(AsyncWebServerRequest *request, StreamSpy &spy)
{
  AsyncResponseStream *response;
  if (false == requestPreProcess(request, response, CONTENT_TYPE_TEXT))
  {
    return;
  }

  response->setCode(200);
  spy.printBuffer(*response);
  request->send(response);
}

void handleNotFound(AsyncWebServerRequest *request)
{
  DBUG(F("NOT_FOUND: "));
  dumpRequest(request);

  if (wifi_mode_is_ap_only())
  {
    // Redirect to the home page in AP mode (for the captive portal)
    AsyncResponseStream *response = request->beginResponseStream(String(CONTENT_TYPE_HTML));

    String url = F("http://");
    url += ipaddress;

    String s = F("<html><body><a href=\"");
    s += url;
    s += F("\">EmonESP</a></body></html>");

    response->setCode(301);
    response->addHeader(F("Location"), url);
    response->print(s);
    request->send(response);
  }
  else
  {
    request->send(404);
  }
}

void handleBody(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total)
{
  // ESPAsyncWebServer owns _tempObject and frees it even on disconnect.
  if (!total || total > 4096 || index > total || len > total - index) return;
  if (!index && !request->_tempObject) request->_tempObject = calloc(total + 1, 1);
  if (request->_tempObject)
    memcpy(static_cast<char *>(request->_tempObject) + index, data, len);
}

#ifndef EMONESP_4MB
void onWsEvent(AsyncWebSocket * server, AsyncWebSocketClient *client, AwsEventType type, void *arg, uint8_t *data, size_t len) {
  if(type == WS_EVT_CONNECT) {
    DBUGF("ws[%s][%u] connect", server->url(), client->id());
    client->ping();
  }
  else if (type == WS_EVT_DISCONNECT)
  {
    DBUGF("ws[%s][%u] disconnect: %u", server->url(), client->id());
  }
  else if (type == WS_EVT_ERROR)
  {
    DBUGF("ws[%s][%u] error(%u): %s", server->url(), client->id(), *((uint16_t *)arg), (char *)data);
  }
  else if (type == WS_EVT_PONG)
  {
    DBUGF("ws[%s][%u] pong[%u]: %s", server->url(), client->id(), len, (len) ? (char *)data : "");
  }
  else if (type == WS_EVT_DATA)
  {
    AwsFrameInfo *info = (AwsFrameInfo *)arg;
    String msg = "";
    if (info->final && info->index == 0 && info->len == len)
    {
      // the whole message is in a single frame and we got all of it's data
      DBUGF("ws[%s][%u] %s-message[%u]: ", server->url(), client->id(), (info->opcode == WS_TEXT) ? "text" : "binary", len);
    }
    else
    {
      // TODO: handle messages that are comprised of multiple frames or the frame is split into multiple packets
    }
  }
}

void onEmonTxEvent(AsyncWebSocket *server, AsyncWebSocketClient *client, AwsEventType type, void *arg, uint8_t *data, size_t len)
{
  if (type == WS_EVT_DATA)
  {
    EMONTX_PORT.write(data, len);
  }
}

void streamBuffer(StreamSpyReader &buffer, AsyncWebSocket &client)
{
  if (buffer.available() > 0 && client.availableForWriteAll())
  {
    uint8_t *buf;
    size_t len;

    buffer.getBuffer(buf, len);
    client.textAll(buf, len);
    buffer.readBuffer(len);
  }
}
#endif
void
web_server_setup()
{
#ifndef EMONESP_4MB
  // Add the Web Socket server
  ws.onEvent(onWsEvent);
  wsEmonTx.onEvent(onEmonTxEvent);

  server.addHandler(&ws);
  server.addHandler(&wsDebug);
  server.addHandler(&wsEmonTx);
#endif
  server.addHandler(&staticFile);

  // Handle status updates
  server.on("/status", handleStatus);
  server.on("/config", HTTP_GET, handleConfigGet);
  server.on("/config", HTTP_POST, handleConfigPost, NULL, handleBody);

  // Handle HTTP web interface button presses
  server.on("/savenetwork", handleSaveNetwork);
  server.on("/saveemoncms", handleSaveEmoncms);
  server.on("/savemqtt", handleSaveMqtt);
  server.on("/saveadmin", handleSaveAdmin);
  server.on("/savetimer", handleSaveTimer);

  server.on("/reset", handleRst);
  server.on("/restart", handleRestart);

  server.on("/scan", handleScan);
  server.on("/apoff", handleAPOff);
  server.on("/input", handleInput);
  server.on("/lastvalues", handleLastValues);

  server.on("/emoncms/describe", handleDescribe);
  server.on("/time", handleTime);
  server.on("/ctrlmode", handleCtrlMode);
  server.on("/vout", handleSetVout);
  server.on("/flow", handleSetFlowT);

  // Simple Firmware Update Form
  server.on("/upload", HTTP_GET, handleUpdateGet);
  server.on("/upload", HTTP_POST, handleUpdatePost, handleUpdateUpload);

  server.on("/firmware", handleUpdateCheck);
  server.on("/update", handleUpdate);

#ifndef EMONESP_4MB
  // Remote debug consoles
  server.on("/debug", [](AsyncWebServerRequest *request)
            { handleDebug(request, SerialDebug); });
  debugBuffer.attach(SerialDebug);

  server.on("/emontx", [](AsyncWebServerRequest *request)
            { handleDebug(request, SerialEmonTx); });
  emonTxBuffer.attach(SerialEmonTx);
#endif
  server.onNotFound(handleNotFound);


  server.begin();

  DEBUG.println(F("Server started"));
}

void web_server_loop()
{
  Profile_Start(web_server_loop);
  if (upload.expired(millis())) cancelUpload();
  if (Update.isRunning()) {
    Profile_End(web_server_loop, 5);
    return;
  }

  // Do we need to restart the WiFi?
  if (timerDue(millis(), wifiRestartTime)) {
    wifiRestartTime = 0;
    wifi_restart();
  }

  // Do we need to restart MQTT?
  if (timerDue(millis(), mqttRestartTime)) {
    mqttRestartTime = 0;
    mqtt_restart();
  }

  // Do we need to turn off the access point?
  if (timerDue(millis(), apOffTime)) {
    apOffTime = 0;
    wifi_turn_off_ap();
  }

  // Do we need to restart the system?
  if (timerDue(millis(), systemRestartTime)) {
    systemRestartTime = 0;
    wifi_disconnect();
    ESP.restart();
  }

  // Do we need to reboot the system?
  if (timerDue(millis(), systemRebootTime)) {
    systemRebootTime = 0;
    wifi_disconnect();
    ESP.reset();
  }

#ifndef EMONESP_4MB
  streamBuffer(debugBuffer, wsDebug);
  streamBuffer(emonTxBuffer, wsEmonTx);
#endif
  Profile_End(web_server_loop, 5);
}

void web_server_event(JsonDocument &event)
{
#ifndef EMONESP_4MB
  String json;
  serializeJson(event, json);
  ws.textAll(json);
#endif

}
