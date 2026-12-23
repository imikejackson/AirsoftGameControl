//
// diag.cpp — Task watchdog on the loop, RTC breadcrumb, loop timing.
//
#include "diag.h"
#include "config.h"

#include <esp_system.h>
#include <esp_task_wdt.h>

namespace {

// Kept in RTC slow memory and NOT zeroed at boot, so it survives a watchdog,
// panic or software restart. After a power cut it holds garbage, which the
// magic number filters out.
struct Breadcrumb {
  uint32_t magic;
  uint8_t  stage;
  uint32_t uptimeS;
};
constexpr uint32_t kMagic = 0xA1250F7Eu;
RTC_NOINIT_ATTR Breadcrumb g_crumb;

const char *const kStageNames[DIAG_STAGE_COUNT] = {
  "none", "setup", "wifi", "ota", "mqtt", "serial", "buttons",
  "game", "publish", "leds", "lcd", "oled", "menu",
};

bool          g_armed      = false;
const char   *g_hungIn     = nullptr;
uint32_t      g_prevUptime = 0;
unsigned long g_loopStart  = 0;
uint32_t      g_loopMax    = 0;

}  // namespace

void diagSetup() {
  const esp_reset_reason_t r = esp_reset_reason();
  const bool kept = (r == ESP_RST_TASK_WDT || r == ESP_RST_INT_WDT ||
                     r == ESP_RST_WDT || r == ESP_RST_PANIC);
  if (kept && g_crumb.magic == kMagic && g_crumb.stage < DIAG_STAGE_COUNT) {
    g_hungIn     = kStageNames[g_crumb.stage];
    g_prevUptime = g_crumb.uptimeS;
    Serial.printf("[diag] previous boot froze in '%s' after %lu s\n",
                  g_hungIn, (unsigned long)g_prevUptime);
  }
  g_crumb.magic   = kMagic;
  g_crumb.stage   = DIAG_SETUP;
  g_crumb.uptimeS = 0;
}

void diagArmWatchdog() {
  // The core starts the task watchdog for the idle tasks; this re-sets its
  // timeout (IDF 4.4 allows calling init again) and adds the loop task.
  esp_task_wdt_init(DIAG_WDT_TIMEOUT_S, /*panic=*/true);
  if (esp_task_wdt_add(nullptr) == ESP_OK) {
    g_armed = true;
    Serial.printf("[diag] loop watchdog armed (%d s)\n", DIAG_WDT_TIMEOUT_S);
  }
  g_loopStart = millis();
}

void diagLoopStart() {
  const unsigned long now = millis();
  const uint32_t pass = now - g_loopStart;
  if (pass > g_loopMax) g_loopMax = pass;
  g_loopStart = now;
  g_crumb.uptimeS = now / 1000;
  if (g_armed) esp_task_wdt_reset();
}

void diagStage(DiagStage s) { g_crumb.stage = s; }

void diagFeed() {
  g_crumb.uptimeS = millis() / 1000;
  if (g_armed) esp_task_wdt_reset();
  g_loopStart = millis();  // a long menu isn't a slow loop
}

uint32_t diagTakeLoopMaxMs() {
  const uint32_t m = g_loopMax;
  g_loopMax = 0;
  return m;
}

bool        diagArmed() { return g_armed; }
const char *diagHungIn() { return g_hungIn; }
uint32_t    diagPrevUptimeS() { return g_prevUptime; }
