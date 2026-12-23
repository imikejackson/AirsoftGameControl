//
// game_controlpoint.cpp — King-of-the-Hill control point logic.
//
#include "game_controlpoint.h"
#include "config.h"
#include "buttons.h"

#include <Arduino.h>

namespace {

Team          g_owner      = TEAM_NONE;
uint32_t      g_cumMs[TEAM_COUNT] = {};    // indexed by Team (NONE/RED/BLUE/GREEN)
unsigned long g_ownerStart = 0;          // millis() when current owner took it

Team          g_capturing    = TEAM_NONE;  // team mid-capture, NONE if none
unsigned long g_captureStart  = 0;
unsigned long g_captureLostMs = 0;         // when the button dropped mid-capture (0 = held)
bool          g_stateChanged  = false;     // owner/timers/running changed -> republish
bool          g_running       = true;      // round active? paused freezes everything
bool          g_locked        = false;     // Rush: box disabled (ignores buttons)
bool          g_contractor    = false;     // King of the Hill: red+blue together = Contractor
// Contractor games only: a button still held from the capture it took part in.
// It doesn't count again until it is released, so a Contractor letting go of
// one button a moment late doesn't hand the flag to that team.
bool          g_spentRed      = false;
bool          g_spentBlue     = false;

// Game countdown clock (server-driven via airsoft/game/state).
bool          g_hasClock        = false;
uint32_t      g_setRemainingMs  = 0;       // remaining as of the last clock update
unsigned long g_clockReceiptMs  = 0;       // millis() of that update

#ifdef PIN_BTN_RESET
bool          g_resetStable   = false;
bool          g_resetReading  = false;
unsigned long g_resetChangeMs = 0;
unsigned long g_resetPressMs  = 0;      // when the reset button went down
bool          g_menuFired     = false;  // long-press already opened the menu
bool          g_menuRequested = false;  // latched request for the local game menu
#endif

// Fold the current owner's elapsed time into its banked total.
void bankOwnerTime(unsigned long now) {
  if (g_owner != TEAM_NONE) {
    g_cumMs[g_owner] += (uint32_t)(now - g_ownerStart);
    g_ownerStart = now;
  }
}

// Which non-owner team is currently attempting a capture. The owner's own
// button is ignored; if both eligible buttons are held it's a conflict and
// nobody captures.
Team attemptingTeam() {
  bool red  = buttonPressed(TEAM_RED);
  bool blue = buttonPressed(TEAM_BLUE);
  if (g_owner == TEAM_RED)  red  = false;  // own-team button does nothing
  if (g_owner == TEAM_BLUE) blue = false;
  if (red && blue) return TEAM_NONE;       // conflict
  if (red)  return TEAM_RED;
  if (blue) return TEAM_BLUE;
  return TEAM_NONE;
}

void zeroTimers() {
  for (int t = 0; t < TEAM_COUNT; t++) g_cumMs[t] = 0;
}

// Transfer ownership to `team`, banking the old owner's time.
void capture(Team team, unsigned long now) {
  bankOwnerTime(now);
  g_owner        = team;
  g_ownerStart   = now;
  g_capturing    = TEAM_NONE;
  g_stateChanged = true;
  if (g_contractor) {
    g_spentRed  = buttonPressed(TEAM_RED);
    g_spentBlue = buttonPressed(TEAM_BLUE);
  }
  Serial.printf("[game] captured by %s\n", teamName(g_owner));
}

// Captures while the Contractor is on. g_capturing holds a single press that
// is waiting CONTRACTOR_WINDOW_MS to see if the other button joins:
//   * both buttons down (together, or the second inside the window) -> the
//     Contractor captures (nothing happens if it already holds the flag);
//   * otherwise the first button's team captures when the window ends, even
//     if it was only tapped.
// A team's own button still does nothing on its own flag. Capture is instant
// apart from the window (this path assumes CAPTURE_HOLD_MS is 0).
void contractorLoop(unsigned long now) {
  const bool red  = buttonPressed(TEAM_RED)  && !g_spentRed;
  const bool blue = buttonPressed(TEAM_BLUE) && !g_spentBlue;

  const bool both = (red && blue) ||
                    (g_capturing == TEAM_RED && blue) ||
                    (g_capturing == TEAM_BLUE && red);
  if (both) {
    if (g_owner != TEAM_GREEN) {
      capture(TEAM_GREEN, now);
    } else {
      g_capturing = TEAM_NONE;          // the Contractor's own flag: no-op
      g_spentRed  = buttonPressed(TEAM_RED);
      g_spentBlue = buttonPressed(TEAM_BLUE);
    }
    return;
  }

  if (g_capturing == TEAM_NONE) {
    const Team t = red ? TEAM_RED : blue ? TEAM_BLUE : TEAM_NONE;
    if (t == TEAM_NONE || t == g_owner) return;
    g_capturing     = t;                 // wait to see if the other button joins
    g_captureStart  = now;
    g_captureLostMs = 0;
    return;
  }

  if ((now - g_captureStart) >= CONTRACTOR_WINDOW_MS) capture(g_capturing, now);
}

}  // namespace

void gameSetup() {
#ifdef PIN_BTN_RESET
  pinMode(PIN_BTN_RESET, INPUT_PULLUP);
  g_resetReading = g_resetStable = (digitalRead(PIN_BTN_RESET) == LOW);
  g_resetChangeMs = millis();
#endif
  gameReset();
}

void gameLoop() {
  const unsigned long now = millis();

#ifdef PIN_BTN_RESET
  // Debounce the optional physical reset button (safe if unwired: reads HIGH).
  // Quick TAP = reset (fires on release); long HOLD = request the local game
  // menu (fires once during the hold). Distinguishing them at release/hold keeps
  // both behaviors on a single button.
  const bool rd = (digitalRead(PIN_BTN_RESET) == LOW);
  if (rd != g_resetReading) {
    g_resetReading  = rd;
    g_resetChangeMs = now;
  }
  if ((now - g_resetChangeMs) >= BUTTON_DEBOUNCE_MS && rd != g_resetStable) {
    g_resetStable = rd;
    if (rd) {                       // pressed
      g_resetPressMs = now;
      g_menuFired    = false;
    } else if (!g_menuFired) {       // released without a long-hold -> reset
      Serial.println("[game] reset (tap)");
      gameReset();
    }
  }
  if (g_resetStable && !g_menuFired && (now - g_resetPressMs) >= RESET_HOLD_MS) {
    g_menuFired    = true;
    g_menuRequested = true;          // main picks this up and opens the menu
    Serial.println("[game] reset held -> local game menu");
  }
#endif

  // Local game-over fallback: if the countdown has run out, freeze. The server
  // normally ends the round, but this keeps it correct if the server drops.
  // Guard on g_setRemainingMs > 0 so a server-pushed "0 remaining but running"
  // (Rush sudden death) does NOT self-terminate — the server drives that.
  if (g_running && g_hasClock && g_setRemainingMs > 0 &&
      (uint32_t)(now - g_clockReceiptMs) >= g_setRemainingMs) {
    Serial.println("[game] countdown reached 0 -> game over");
    gameSetRunning(false);
  }

  // Paused / over / locked: no captures. (Locked = Rush disabled this box; the
  // reset button and displays still work.)
  if (!buttonPressed(TEAM_RED))  g_spentRed  = false;   // released: counts again
  if (!buttonPressed(TEAM_BLUE)) g_spentBlue = false;

  if (!g_running || g_locked) {
    g_capturing = TEAM_NONE;
    return;
  }

  if (g_contractor) {
    contractorLoop(now);
    return;
  }

  const Team attempt = attemptingTeam();

  if (g_capturing != TEAM_NONE) {
    // A capture is already under way.
    if (attempt == g_capturing) {
      g_captureLostMs = 0;                 // still held — clear any grace timer
    } else if (attempt == TEAM_NONE) {
      // Momentary loss (contact bounce / loose terminal). Tolerate it for the
      // grace window: keep the countdown where it is rather than restarting.
      if (g_captureLostMs == 0) g_captureLostMs = now;
      if ((now - g_captureLostMs) >= CAPTURE_GRACE_MS) g_capturing = TEAM_NONE;
    } else {
      // The other team grabbed the button — hand the capture to them.
      g_capturing     = attempt;
      g_captureStart  = now;
      g_captureLostMs = 0;
    }
  } else if (attempt != TEAM_NONE) {
    g_capturing     = attempt;             // start a fresh capture countdown
    g_captureStart  = now;
    g_captureLostMs = 0;
  }

  // Complete only while the button is actually held (not during a grace gap).
  if (g_capturing != TEAM_NONE && g_captureLostMs == 0 &&
      (now - g_captureStart) >= CAPTURE_HOLD_MS) {
    capture(g_capturing, now);            // held long enough
  }
}

Team gameOwner() { return g_owner; }

uint32_t gameCumulativeMs(Team team) {
  uint32_t ms = g_cumMs[team];
  if (g_owner == team && g_running) ms += (uint32_t)(millis() - g_ownerStart);
  return ms;
}

bool gameRunning() { return g_running; }

void gameSetCountdown(uint32_t remainingMs) {
  g_setRemainingMs = remainingMs;
  g_clockReceiptMs = millis();
  g_hasClock = true;
}

bool gameHasClock() { return g_hasClock; }

uint32_t gameRemainingMs() {
  if (!g_hasClock) return 0;
  if (!g_running) return g_setRemainingMs;  // frozen while paused / over
  const uint32_t elapsed = (uint32_t)(millis() - g_clockReceiptMs);
  return (elapsed < g_setRemainingMs) ? (g_setRemainingMs - elapsed) : 0;
}

void gameSetRunning(bool running) {
  if (running == g_running) return;
  const unsigned long now = millis();
  if (running) {
    g_ownerStart = now;       // resume: don't count the paused gap
  } else {
    bankOwnerTime(now);       // pause: bank the live accrual, then freeze
    g_capturing = TEAM_NONE;  // abort any in-progress capture
  }
  g_running = running;
  g_stateChanged = true;
  Serial.printf("[game] %s\n", running ? "START (running)" : "STOP (paused)");
}

bool gameCaptureInProgress() { return g_capturing != TEAM_NONE; }
Team gameCapturingTeam()     { return g_capturing; }

void gameSetLocked(bool locked) {
  if (locked && !g_locked) g_capturing = TEAM_NONE;  // abort any in-progress capture
  g_locked = locked;
}
bool gameLocked() { return g_locked; }

void gameSetContractor(bool on) {
  if (on == g_contractor) return;
  g_contractor = on;
  g_capturing  = TEAM_NONE;               // drop any capture started under the old rule
  g_spentRed   = g_spentBlue = false;
  Serial.printf("[game] Contractor %s\n", on ? "ON" : "off");
}
bool gameContractor() { return g_contractor; }

uint32_t gameCaptureElapsedMs() {
  return (g_capturing == TEAM_NONE) ? 0 : (uint32_t)(millis() - g_captureStart);
}

bool gameConsumeStateChanged() {
  const bool changed = g_stateChanged;
  g_stateChanged = false;
  return changed;
}

void gameReset() {
  g_owner        = TEAM_NONE;
  zeroTimers();
  g_ownerStart   = millis();
  g_capturing    = TEAM_NONE;
  g_stateChanged = true;
  Serial.println("[game] reset -> neutral, timers zeroed");
}

bool gameConsumeMenuRequest() {
#ifdef PIN_BTN_RESET
  const bool r = g_menuRequested;
  g_menuRequested = false;
  return r;
#else
  return false;
#endif
}

void gameStartLocal(uint32_t durationMs) {
  const unsigned long now = millis();
  g_owner        = TEAM_NONE;
  zeroTimers();
  g_ownerStart   = now;
  gameSetContractor(false);         // local games are Red vs Blue only
  g_capturing    = TEAM_NONE;
  if (durationMs > 0) {             // timed round: run a local countdown
    g_setRemainingMs = durationMs;
    g_clockReceiptMs = now;
    g_hasClock       = true;
  } else {                          // endless: no clock, never auto-ends
    g_hasClock = false;
  }
  g_running      = true;
  g_stateChanged = true;
  Serial.printf("[game] LOCAL start (%lus)\n",
                (unsigned long)(durationMs / 1000));
}
