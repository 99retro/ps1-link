// RetroAchievements while playing: rcheevos' rc_client fed with the console's memory as the agent
// reports it (see link_core.h and docs/retroachievements.md).
#pragma once
#include <Arduino.h>
#include <WebServer.h>

void live_begin(WebServer &web, const char *version);   // registers /api/live
String live_json();                                     // game, progress, last unlock, link counters
String live_brief_json();                               // what goes to MQTT: playing, game, unlocked, total, last
uint32_t live_unlock_count();                           // unlocks since boot, for whoever announces them
const char *live_lang();                               // "pt", "en" or "" (not chosen yet): the page and the popup
void live_account_changed();                            // the saved login changed (ra.cpp)
