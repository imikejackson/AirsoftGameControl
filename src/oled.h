#pragma once
//
// oled.h — Optional SSD1306 I2C OLED: the flag's only screen (and an optional
// extra on a control point).
//
// Two panel sizes are supported, chosen by a saved setting because both answer
// identically on the bus and can't be told apart:
//   * 128x64 (0.96" two-color: rows 0-15 yellow, the rest blue) — the default
//   * 128x32 (0.91" white)
// Set it with the serial command `oled 32` / `oled 64` (or the same text sent to
// the node's MQTT command topic); it's stored in NVS and applied at once.
//
// The live screen is a status screen — point name, firmware version, owner,
// WiFi signal and server link — not per-team timers. The boot WiFi/mode menus
// are drawn here too, so a node with no LCD can still be configured.
//
#include "types.h"

// Initialize I2C and probe for the panel. Returns true if an SSD1306 answered.
// Call early in setup(): the boot menus draw on it.
bool oledSetup();

// Was a panel detected?
bool oledPresent();

// Panel height in use (32 or 64), from NVS.
int oledHeight();

// Save a new panel height (32 or 64) and re-initialize the panel with it.
// Returns false for any other value.
bool oledSetHeight(int h);

// Handle the `oled` serial/MQTT command ("oled", "oled 32", "oled 64").
// Returns true if the line was an oled command.
bool handleOledCommand(const String &line);

// Live status screen. Cheap to call every loop: no-ops without a panel and
// throttles itself to OLED_REFRESH_MS. `rssi` is only shown when `wifiUp`.
// `remainingS` < 0 means no game clock (shown on the 128x64 panel only).
// `banner`, when set, replaces the owner word (e.g. "STANDBY", "NEXT UP",
// "RED WON" for a King of the Hill Hardpoint flag that isn't live).
void oledShowStatus(const String &nodeName, Team owner, bool wifiUp, int rssi,
                    bool serverUp, bool running, int32_t remainingS,
                    const char *banner = nullptr);

// Boot / config menu: `title`, a one-line `hint` (e.g. "Red=next Blue=OK"),
// the rows in `labels` with `sel` highlighted (inverted), and an auto-select
// countdown in the corner when `secondsLeft` >= 0. Only redraws when something
// changed, so it's cheap to call in a menu loop.
void oledShowMenu(const char *title, const char *hint,
                  const char *const labels[], int count, int sel,
                  int secondsLeft);

// Force the next oledShowStatus()/oledShowMenu() to redraw (after a menu).
void oledForceRepaint();

// Sleep/wake the panel (real display-off command — saves the panel from burn-in
// and cuts power). No-ops if no panel is present.
void oledSleep();
void oledWake();
