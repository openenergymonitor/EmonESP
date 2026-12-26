#pragma once
#include <stdint.h>

class Print;

bool web_scan_running();
void web_scan_expire(uint32_t now);
void web_scan_respond(Print &out);
