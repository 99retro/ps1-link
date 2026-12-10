// RetroAchievements, first part: the account and what the site knows (PlayStation games, each game's set,
// what this account unlocked). Unlocking while playing needs the game's memory and is not here yet:
// see docs/retroachievements.md.
#pragma once
#include <Arduino.h>
#include <WebServer.h>

void ra_begin(WebServer &web, const char *version);   // registers /api/ra...
