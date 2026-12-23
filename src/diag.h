#pragma once
//
// diag.h — Freeze detection and health readings.
//
// A box whose main loop stops (LEDs and screen frozen) used to stay frozen
// until someone power-cycled it. Now:
//   * The ESP32 task watchdog watches the loop task. If loop() doesn't come
//     back around for DIAG_WDT_TIMEOUT_S, the chip restarts itself (reset
//     reason "watchdog"), so the box recovers on its own.
//   * The loop leaves a breadcrumb — which step it is in — in RTC memory that
//     survives a watchdog/crash restart (not a power cut). After such a restart
//     the heartbeat reports "hung_in" (that step) and "prev_up" (how long the
//     previous boot ran), which says which part of the firmware froze.
//   * The heartbeat also carries free heap, the lowest free heap since boot,
//     and the longest single loop pass since the last heartbeat, so a slow
//     leak or a step that is starting to stall shows up before a freeze.
//
#include <Arduino.h>

// Steps of loop() (and the blocking menus) recorded as the breadcrumb.
enum DiagStage : uint8_t {
  DIAG_NONE = 0,
  DIAG_SETUP,
  DIAG_WIFI,
  DIAG_OTA,
  DIAG_MQTT,
  DIAG_SERIAL,
  DIAG_BUTTONS,
  DIAG_GAME,
  DIAG_PUBLISH,
  DIAG_LEDS,
  DIAG_LCD,
  DIAG_OLED,
  DIAG_MENU,
  DIAG_STAGE_COUNT
};

// Call first thing in setup(): reads the previous boot's breadcrumb (only kept
// if the last restart was a watchdog or a crash).
void diagSetup();

// Call at the end of setup(): subscribes the loop task to the task watchdog.
void diagArmWatchdog();

// Is the loop watchdog running? (Reported as "wdt" in the heartbeat.)
bool diagArmed();

// Call at the top of every loop(): feeds the watchdog and times the loop.
void diagLoopStart();

// Record which step the loop is in.
void diagStage(DiagStage s);

// Feed the watchdog from inside a long-running but healthy wait (menus, OTA).
void diagFeed();

// Longest loop pass in ms since the last call (resets it).
uint32_t diagTakeLoopMaxMs();

// The step the previous boot froze in, or nullptr if the last restart wasn't
// a watchdog/crash (or the breadcrumb was lost).
const char *diagHungIn();

// How long the previous boot ran, in seconds (valid when diagHungIn() != nullptr).
uint32_t diagPrevUptimeS();
