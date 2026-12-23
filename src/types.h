#pragma once
//
// types.h — Small shared types used across modules (buttons, LEDs, game logic,
// MQTT state). Kept dependency-free so any module can include it.
//
#include <Arduino.h>

// Which team owns/triggered something. TEAM_NONE = neutral/unheld.
// TEAM_GREEN is the Contractor: a third side in King of the Hill games where
// the referee turns it on. It has no button of its own; pressing red and blue
// together captures for it (see game_controlpoint.cpp).
enum Team { TEAM_NONE = 0, TEAM_RED, TEAM_BLUE, TEAM_GREEN };
constexpr int TEAM_COUNT = 4;  // array size for per-team tables

inline const char *teamName(Team t) {
  switch (t) {
    case TEAM_RED:  return "red";
    case TEAM_BLUE: return "blue";
    case TEAM_GREEN: return "green";
    default:        return "none";
  }
}
