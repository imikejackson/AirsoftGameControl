//
// oled.cpp — SSD1306 status screen and boot menus, 128x64 or 128x32.
//
// Text is the Adafruit GFX 5x7 font: 6 px per character at size 1 (21 per row),
// 8 px tall. Keep drawFlagScreen() in server/templates/dashboard.html in step
// with oledShowStatus() — it draws the same pixels in the browser.
//
#include "oled.h"
#include "config.h"

#include <Wire.h>
#include <Preferences.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

namespace {

Adafruit_SSD1306 *g_oled     = nullptr;
bool              g_present  = false;
bool              g_wireUp   = false;
int               g_height   = 64;
unsigned long     g_lastDraw = 0;
bool              g_dirty    = true;

// Menu redraw cache: only push a frame when something visible changed.
const char *g_menuTitle = nullptr;
int         g_menuSel   = -1;
int         g_menuSecs  = -999;
int         g_menuPhase = -1;

int readSavedHeight() {
  Preferences p;
  int h = 64;
  if (p.begin(NVS_NAMESPACE, /*readOnly=*/true)) {
    h = p.getInt("oled_h", 64);
    p.end();
  }
  return (h == 32) ? 32 : 64;
}

String fmtClock(int32_t s) {
  if (s < 0) s = 0;
  char buf[12];
  snprintf(buf, sizeof(buf), "%ld:%02ld", (long)(s / 60), (long)(s % 60));
  return String(buf);
}

const char *ownerLabel(Team owner) {
  switch (owner) {
    case TEAM_RED:  return "RED";
    case TEAM_BLUE: return "BLUE";
    case TEAM_GREEN: return "CONTRACTOR";
    default:        return "NEUTRAL";
  }
}

// Text helpers. Width of `n` characters at `size`, without the trailing gap.
int textW(size_t n, int size) { return n ? (int)n * 6 * size - size : 0; }

void drawAt(int x, int y, const String &s, int size) {
  g_oled->setTextSize(size);
  g_oled->setCursor(x, y);
  g_oled->print(s);
}
void drawRight(int y, const String &s) { drawAt(OLED_WIDTH - textW(s.length(), 1), y, s, 1); }
void drawCentered(int y, const String &s, int size) {
  int x = (OLED_WIDTH - textW(s.length(), size)) / 2;
  drawAt(x < 0 ? 0 : x, y, s, size);
}

// Point name on the left, firmware version on the right, name clipped so the
// two never overlap.
void drawHeader(const String &nodeName) {
  const String ver = "v" + String(FIRMWARE_VERSION);
  String name = nodeName;
  name.toUpperCase();
  const int maxChars = (OLED_WIDTH - textW(ver.length(), 1) - 6) / 6;
  if ((int)name.length() > maxChars) name = name.substring(0, maxChars);
  drawAt(0, 0, name, 1);
  drawRight(0, ver);
}

bool initPanel() {
  delete g_oled;
  g_oled = new Adafruit_SSD1306(OLED_WIDTH, g_height, &Wire, /*reset=*/-1);
  // begin() allocates the frame buffer and sends the init sequence for this
  // height (multiplex ratio + COM pin layout differ between 32 and 64 rows).
  if (!g_oled->begin(SSD1306_SWITCHCAPVCC, OLED_I2C_ADDR)) {
    Serial.println("[oled] begin() failed (out of memory?)");
    return false;
  }
  g_oled->clearDisplay();
  g_oled->setTextColor(SSD1306_WHITE);
  g_oled->setTextWrap(false);
  drawCentered(g_height == 64 ? 20 : 8, "Airsoft", 2);
  drawCentered(g_height == 64 ? 44 : 25, "v" + String(FIRMWARE_VERSION), 1);
  g_oled->display();
  g_dirty = true;
  g_menuSel = -1;
  return true;
}

}  // namespace

bool oledSetup() {
  if (!g_wireUp) {
    Wire.begin(PIN_OLED_SDA, PIN_OLED_SCL);
    Wire.setClock(400000);  // fast I2C for snappy refreshes
    g_wireUp = true;
  }
  g_height = readSavedHeight();

  // Real presence check: probe the bus for an ACK at the panel's address.
  // Adafruit_SSD1306::begin() returns true even with NO panel connected (it
  // only checks buffer allocation, not the I2C ACK).
  Wire.beginTransmission(OLED_I2C_ADDR);
  if (Wire.endTransmission() != 0) {
    g_present = false;
    Serial.println("[oled] no panel on I2C bus — OLED display disabled");
    return false;
  }
  g_present = initPanel();
  if (g_present)
    Serial.printf("[oled] SSD1306 128x%d detected (change with: oled 32 | oled 64)\n",
                  g_height);
  return g_present;
}

bool oledPresent() { return g_present; }
int  oledHeight()  { return g_height; }

bool oledSetHeight(int h) {
  if (h != 32 && h != 64) return false;
  Preferences p;
  if (p.begin(NVS_NAMESPACE, /*readOnly=*/false)) {
    p.putInt("oled_h", h);
    p.end();
  }
  Serial.printf("[oled] panel height set to %d (saved)\n", h);
  oledSetup();  // re-probe and re-initialize at the new size
  return true;
}

bool handleOledCommand(const String &line) {
  if (line != "oled" && !line.startsWith("oled ")) return false;
  if (line == "oled") {
    Serial.printf("[oled] %s, 128x%d\n", g_present ? "present" : "not found", g_height);
    return true;
  }
  const int h = line.substring(5).toInt();
  if (!oledSetHeight(h)) Serial.println("[oled] usage: oled 32 | oled 64");
  return true;
}

void oledForceRepaint() {
  g_dirty = true;
  g_menuSel = -1;
}

void oledShowStatus(const String &nodeName, Team owner, bool wifiUp, int rssi,
                    bool serverUp, bool running, int32_t remainingS,
                    const char *banner) {
  if (!g_present) return;
  if (!g_dirty && (millis() - g_lastDraw) < OLED_REFRESH_MS) return;
  g_lastDraw = millis();
  g_dirty = false;
  g_menuSel = -1;  // a menu shown after this must fully redraw

  const String srv  = serverUp ? "SRV OK" : "NO SRV";
  g_oled->clearDisplay();
  g_oled->setTextColor(SSD1306_WHITE);
  drawHeader(nodeName);

  if (g_height == 64) {
    // Yellow band (rows 0-15): name + version, then WiFi and server link.
    drawAt(0, 8, wifiUp ? "WiFi " + String(rssi) + " dBm" : String("WiFi --"), 1);
    drawRight(8, srv);
    // Blue area: the owner, big, then the game clock. Size 3 fits 7 letters;
    // "CONTRACTOR" drops to size 2, centered on the same band.
    const char *who = banner ? banner : ownerLabel(owner);
    if (strlen(who) <= 7) drawCentered(26, who, 3);
    else                  drawCentered(30, who, 2);
    String clock;
    if (running)              clock = remainingS >= 0 ? "TIME " + fmtClock(remainingS) : "GAME ON";
    else if (remainingS == 0) clock = "GAME OVER";
    else if (remainingS > 0)  clock = "STOPPED " + fmtClock(remainingS);
    else                      clock = "NO GAME";
    drawCentered(56, clock, 1);
  } else {
    // 128x32: header, owner, then WiFi + server link along the bottom.
    drawCentered(9, banner ? banner : ownerLabel(owner), 2);
    drawAt(0, 24, wifiUp ? "WiFi " + String(rssi) : String("WiFi --"), 1);
    drawRight(24, srv);
  }
  g_oled->display();
}

void oledShowMenu(const char *title, const char *hint,
                  const char *const labels[], int count, int sel,
                  int secondsLeft) {
  if (!g_present || count <= 0) return;
  // The 32-row panel has one header line, so it alternates title and hint.
  const int phase = (g_height == 32) ? (int)((millis() / 1500) % 2) : 0;
  if (title == g_menuTitle && sel == g_menuSel && secondsLeft == g_menuSecs &&
      phase == g_menuPhase)
    return;
  g_menuTitle = title;
  g_menuSel   = sel;
  g_menuSecs  = secondsLeft;
  g_menuPhase = phase;
  g_dirty     = true;  // the status screen must fully redraw afterwards

  g_oled->clearDisplay();
  g_oled->setTextColor(SSD1306_WHITE);
  const String secs = (secondsLeft >= 0) ? String(secondsLeft) + "s" : String("");

  int top, rowH;
  if (g_height == 64) {
    drawAt(0, 0, title, 1);
    drawAt(0, 8, hint, 1);
    top = 17; rowH = 9;   // 5 rows in the blue area
  } else {
    drawAt(0, 0, phase ? hint : title, 1);
    top = 8; rowH = 8;    // 3 rows below the header
  }
  if (secs.length()) {
    // Clear behind the countdown so a long title/hint can't run into it.
    const int w = textW(secs.length(), 1);
    g_oled->fillRect(OLED_WIDTH - w - 3, 0, w + 3, 8, SSD1306_BLACK);
    drawRight(0, secs);
  }

  const int visible = (g_height - top) / rowH;
  const int first = (sel < visible) ? 0 : sel - visible + 1;
  for (int i = first; i < count && i < first + visible; i++) {
    const int y = top + (i - first) * rowH;
    String label = labels[i];
    if (label.length() > 20) label = label.substring(0, 20);
    if (i == sel) {
      g_oled->fillRect(0, y, OLED_WIDTH, rowH, SSD1306_WHITE);
      g_oled->setTextColor(SSD1306_BLACK);
    }
    drawAt(2, y + rowH - 8, label, 1);
    g_oled->setTextColor(SSD1306_WHITE);
  }
  g_oled->display();
}

void oledSleep() {
  if (!g_present) return;
  g_oled->ssd1306_command(SSD1306_DISPLAYOFF);  // panel off (OLED burn-in guard)
}

void oledWake() {
  if (!g_present) return;
  g_oled->ssd1306_command(SSD1306_DISPLAYON);
  g_dirty = true;  // redraw on the next oledShowStatus()
}
