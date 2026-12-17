/*
  IPOM keychain  -  "in pursuit of motion"
  ------------------------------------------------------------
  Board   : LilyGO T-Display-S3 Touch, ESP32-S3, 1.9" 170x320 screen, portrait
  Library : "GFX Library for Arduino" by moononournation (Arduino_GFX)
  Arduino : Board "ESP32S3 Dev Module", USB CDC On Boot: Enabled,
            Flash Size: 16MB, PSRAM: OPI PSRAM

  Screens
    1  IPOM wordmark over a pixel network, with motion streaks
    2  QR code -> https://ryanrana.com, painted in pixels (art in qr_art.h)

  Controls
    KEY  (GPIO14) : switch screen   |  wakes it up when the screen is off
    BOOT (GPIO0)  : brightness      |  hold 1 s = screen off now
    Tap screen    : switch screen

  The screen turns itself off after AUTO_SLEEP_MS to save battery.
*/

#include <Arduino_GFX_Library.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include "qr_art.h"   // the whole QR screen, made by make_art.py

// ---------------- Settings ----------------
#define FLIP             0   // 1 = turn the picture 180 degrees (if it reads upside down)
#define USE_TOUCH        1   // 0 = buttons only
#define BACKLIGHT_PULSE  0   // set to 1 if BOOT does not visibly change brightness

const uint32_t AUTO_SLEEP_MS = 45UL * 1000UL;   // idle time before screen off; 0 = never
const uint8_t  BRIGHTNESS[]  = {50, 130, 255};  // lower = longer battery
#define ACCENT_RGB       230, 30, 45

// ---------------- Pins (LilyGO T-Display-S3) ----------------
#define PIN_POWER_ON  15   // must be HIGH or the screen stays dark on battery
#define PIN_LCD_BL    38
#define PIN_BAT_ADC    4
#define PIN_BTN_BOOT   0
#define PIN_BTN_KEY   14
#define PIN_TOUCH_INT 16
#define PIN_TOUCH_RST 21

// ---------------- Types ----------------
// Kept above every function: Arduino adds prototypes that need them.
struct Streak { float x, y, len, spd; uint16_t c; };
struct Node { float x, y, vx, vy; };
struct Pulse { int from, to; float t; };
struct Btn {
  uint8_t pin;
  bool down;
  bool longFired;
  uint32_t t0;
};

// ---------------- Colours ----------------
constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
const uint16_t C_BG    = rgb(0, 0, 0);
const uint16_t C_WHITE = rgb(236, 236, 236);
const uint16_t C_GRAY  = rgb(110, 110, 110);
const uint16_t C_DIM   = rgb(45, 45, 45);
const uint16_t C_LINK  = rgb(112, 112, 112);
const uint16_t C_NODE  = rgb(175, 175, 175);
const uint16_t C_ACCENT = rgb(ACCENT_RGB);

// The address typed out under the QR code. To change the link itself, run make_art.py.
const char *QR_LABEL = "ryanrana.com";

// ---------------- Display (portrait) ----------------
const int SCREEN_W = 170, SCREEN_H = 320;

Arduino_DataBus *bus = new Arduino_ESP32PAR8Q(
    7 /* DC */, 6 /* CS */, 8 /* WR */, 9 /* RD */,
    39, 40, 41, 42, 45, 46, 47, 48 /* D0..D7 */);
Arduino_ST7789 *panel = new Arduino_ST7789(
    bus, 5 /* RST */, FLIP ? 2 : 0 /* rotation */, true /* IPS */,
    SCREEN_W, SCREEN_H, 35, 0, 35, 0);
Arduino_Canvas *gfx = new Arduino_Canvas(SCREEN_W, SCREEN_H, panel);  // draw off-screen, no flicker

// ---------------- Backlight ----------------
void setBacklight(uint8_t value) {   // 0..255
#if BACKLIGHT_PULSE
  // Backlight chip with 16 steps: low for 3 ms = off, each low pulse = one step down.
  static uint8_t level = 0;          // 0 = off, 16 = brightest
  uint8_t want = value ? max(1, value * 16 / 255) : 0;
  if (!want) {
    digitalWrite(PIN_LCD_BL, LOW);
    delay(3);
    level = 0;
    return;
  }
  if (!level) {
    digitalWrite(PIN_LCD_BL, HIGH);
    delayMicroseconds(30);
    level = 16;
  }
  for (int n = (level - want + 16) % 16; n > 0; n--) {
    digitalWrite(PIN_LCD_BL, LOW);
    digitalWrite(PIN_LCD_BL, HIGH);
  }
  level = want;
#else
  analogWrite(PIN_LCD_BL, value);
#endif
}

// ---------------- Text ----------------
void textCentered(int y, uint8_t size, uint16_t c, const char *s) {
  gfx->setTextSize(size);
  gfx->setTextColor(c);
  gfx->setCursor((SCREEN_W - (int)(strlen(s) * 6 * size - size)) / 2, y);
  gfx->print(s);
}
void textAt(int x, int y, uint8_t size, uint16_t c, const char *s) {
  gfx->setTextSize(size);
  gfx->setTextColor(c);
  gfx->setCursor(x, y);
  gfx->print(s);
}

// ---------------- IPOM wordmark (pixel blocks, italic) ----------------
const int CELL = 6, DOT = 5;   // grid pitch and lit square: the 1 px gap shows the pixels
const int WM_ROWS = 14, WM_X = 12, WM_TOP = 90, WM_BASE = WM_TOP + WM_ROWS * CELL;
const char *WM[WM_ROWS] = {   // I, P, O, M
  "11.1111...111..11...11",
  "11.11111.11111.111.111",
  "11.11.11.11.11.111.111",
  "11.11.11.11.11.1111111",
  "11.11.11.11.11.11.1.11",
  "11.11.11.11.11.11.1.11",
  "11.11111.11.11.11...11",
  "11.1111..11.11.11...11",
  "11.11....11.11.11...11",
  "11.11....11.11.11...11",
  "11.11....11.11.11...11",
  "11.11....11.11.11...11",
  "11.11....11111.11...11",
  "11.11.....111..11...11",
};

// x = left edge at the baseline. About 145 px wide including the lean.
// grow > 0 fattens every block: used to cut a black halo out of the network behind.
void drawIpom(int x, uint16_t c, int grow = 0) {
  for (int r = 0; r < WM_ROWS; r++) {
    int lean = WM_ROWS - 1 - r;   // 1 px per row
    for (int i = 0; WM[r][i]; i++)
      if (WM[r][i] == '1') gfx->fillRect(x + lean + i * CELL - grow, WM_TOP + r * CELL - grow, DOT + 2 * grow, DOT + 2 * grow, c);
  }
}

void pixelBar(int x, int y, int n, uint16_t c) {   // a row of n pixel blocks
  for (int i = 0; i < n; i++) gfx->fillRect(x + i * CELL, y, DOT, DOT, c);
}

// ---------------- Pixel network ----------------
const int NET_N = 30, NET_TOP = 24, NET_BOT = 182, NET_LINK = 44;   // LINK = how close two nodes connect
Node nodes[NET_N];

void initNet() {
  for (auto &n : nodes) {
    n.x = random(0, SCREEN_W);
    n.y = random(NET_TOP, NET_BOT);
    n.vx = -random(2, 9) / 10.0f;   // drifts left, like the streaks
    n.vy = random(-4, 5) / 10.0f;
  }
}

bool linked(int i, int j) {
  float dx = nodes[i].x - nodes[j].x, dy = nodes[i].y - nodes[j].y;
  return dx * dx + dy * dy < NET_LINK * NET_LINK;
}

int snap(float v) { return (int)v / 3 * 3; }   // keeps everything on a pixel grid

void drawNet() {
  for (auto &n : nodes) {
    n.x += n.vx;
    n.y += n.vy;
    if (n.x < -DOT) n.x += SCREEN_W + DOT;
    if ((n.y < NET_TOP && n.vy < 0) || (n.y > NET_BOT && n.vy > 0)) n.vy = -n.vy;
  }

  for (int i = 0; i < NET_N; i++)
    for (int j = i + 1; j < NET_N; j++) {
      if (!linked(i, j)) continue;
      float dx = nodes[j].x - nodes[i].x, dy = nodes[j].y - nodes[i].y;
      int steps = max(fabsf(dx), fabsf(dy)) / 4;
      for (int k = 1; k < steps; k++)
        gfx->fillRect(snap(nodes[i].x + dx * k / steps), snap(nodes[i].y + dy * k / steps), 2, 2, C_LINK);
    }
  for (auto &n : nodes) gfx->fillRect(snap(n.x), snap(n.y), DOT, DOT, C_NODE);

  // red signals hopping from node to node
  static Pulse pulses[3] = {{0, 0, 1.0f}, {0, 0, 0.66f}, {0, 0, 0.33f}};
  for (auto &p : pulses) {
    p.t += 0.08f;
    if (p.t >= 1 || !linked(p.from, p.to)) {
      p.from = (p.t >= 1 && p.to != p.from) ? p.to : random(NET_N);
      p.to = p.from;
      int first = random(NET_N);
      for (int k = 0; k < NET_N; k++) {
        int j = (first + k) % NET_N;
        if (j != p.from && linked(p.from, j)) { p.to = j; break; }
      }
      p.t = 0;
    }
    const Node &a = nodes[p.from], &b = nodes[p.to];
    gfx->fillRect(snap(a.x + (b.x - a.x) * p.t), snap(a.y + (b.y - a.y) * p.t), DOT, DOT, C_ACCENT);
  }
}

// ---------------- Motion streaks ----------------
Streak streaks[6];

void respawn(Streak &s, bool anywhere) {
  s.x = anywhere ? random(0, SCREEN_W) : SCREEN_W + random(0, 90);
  s.y = random(250, 308);   // below the text; the network owns the top
  s.len = random(2, 9);                 // length in blocks
  s.spd = random(25, 90) / 10.0f;
  int g = random(35, 95);
  s.c = rgb(g, g, g);
}

void drawStreaks() {   // snapped to the pixel grid, bright head, fading tail
  for (auto &s : streaks) {
    s.x -= s.spd;
    if (s.x + s.len * CELL < 0) respawn(s, false);
    int x = (int)s.x / CELL * CELL, y = (int)s.y / CELL * CELL;
    for (int i = 0; i < (int)s.len; i++)
      gfx->fillRect(x + i * CELL, y, 4, 4, i == 0 ? C_GRAY : i <= s.len / 2 ? s.c : C_DIM);
  }
}

// ---------------- Battery ----------------
uint32_t battMv = 0;

void readBattery() {
  uint32_t sum = 0;
  for (int i = 0; i < 8; i++) sum += analogReadMilliVolts(PIN_BAT_ADC);
  battMv = sum / 8 * 2;   // the board halves the battery voltage before the ADC
}
bool onUsb() { return battMv > 4350; }
int battPercent() {
  static const uint16_t mv[] = {3300, 3500, 3600, 3700, 3750, 3800, 3850, 3900, 4000, 4100, 4200};
  if (battMv <= mv[0]) return 0;
  if (battMv >= mv[10]) return 100;
  for (int i = 0; i < 10; i++)
    if (battMv < mv[i + 1]) return i * 10 + 10 * (battMv - mv[i]) / (mv[i + 1] - mv[i]);
  return 100;
}
bool battLow()  { return !onUsb() && battPercent() < 20; }
int  battFill() { return 14 * (onUsb() ? 100 : battPercent()) / 100; }   // pixels lit in the icon

// small battery, top-right
void batteryIcon() {
  const int x = 146, y = 8;
  gfx->drawRect(x, y, 18, 9, C_GRAY);
  gfx->fillRect(x + 18, y + 2, 2, 5, C_GRAY);
  gfx->fillRect(x + 2, y + 2, battFill(), 5, battLow() ? C_ACCENT : C_WHITE);
}

// ---------------- Screens ----------------
void drawIpomScreen(uint32_t now) {
  gfx->fillScreen(C_BG);
  drawStreaks();
  drawNet();
  drawIpom(WM_X, C_BG, 2);   // black halo so the letters stay readable

  // every ~4 s the wordmark lunges forward: red echo plus a sliced row
  bool glitch = (now % 4200) < 130;
  if (glitch) drawIpom(WM_X - 3, C_ACCENT);
  drawIpom(WM_X, C_WHITE);
  if (glitch) {   // knock two rows of blocks one step to the right
    uint16_t *fb = gfx->getFramebuffer();
    for (int y = WM_TOP + 4 * CELL; y < WM_TOP + 6 * CELL; y++)
      memmove(fb + y * SCREEN_W + CELL, fb + y * SCREEN_W, (SCREEN_W - CELL) * sizeof(uint16_t));
  }

  pixelBar(WM_X, WM_BASE + 10, 8, C_ACCENT);
  textAt(WM_X, 202, 2, C_GRAY, "IN PURSUIT");
  textAt(WM_X, 222, 2, C_GRAY, "OF MOTION");

  batteryIcon();
}

// ---------------- Typewriter ----------------
// Types the address, holds, deletes, repeats. The bar cursor blinks while it waits.
const uint32_t TYPE_MS = 100, ERASE_MS = 60, HOLD_MS = 2500, PAUSE_MS = 700;
uint32_t typeStart = 0;

int typedChars(uint32_t now, bool &cursorOn) {
  const int len = strlen(QR_LABEL);
  const uint32_t typing = len * TYPE_MS, erasing = len * ERASE_MS;
  uint32_t t = (now - typeStart) % (typing + HOLD_MS + erasing + PAUSE_MS);
  cursorOn = true;
  if (t < typing) return t / TYPE_MS;
  t -= typing;
  if (t < HOLD_MS) { cursorOn = (t / 500) % 2 == 0; return len; }
  t -= HOLD_MS;
  if (t < erasing) return len - 1 - t / ERASE_MS;
  cursorOn = ((t - erasing) / 500) % 2 == 0;
  return 0;
}

void drawQrScreen(int chars, bool cursorOn) {
  // the cast picks the fast copy; the data is only read
  gfx->draw16bitRGBBitmap(0, 0, const_cast<uint16_t *>(QR_ART), SCREEN_W, SCREEN_H);
  gfx->fillRect(142, 4, 26, 17, C_BG);   // so the battery reads over the sky
  batteryIcon();

  const int x = (SCREEN_W - ((int)strlen(QR_LABEL) * 12 - 2)) / 2, y = 282;
  gfx->setTextSize(2);
  for (int i = 0; i < chars; i++) {   // black drop shadow, then the letter
    gfx->drawChar(x + i * 12 + 2, y + 2, QR_LABEL[i], C_BG, C_BG);
    gfx->drawChar(x + i * 12, y, QR_LABEL[i], C_WHITE, C_WHITE);
  }
  if (cursorOn) gfx->fillRect(x + chars * 12 + 1, y - 1, 3, 17, C_ACCENT);
}

// "old TV switching off" effect
void drawOff(float t) {
  gfx->fillScreen(C_BG);
  if (t < 0.5f) {
    int h = max(2, (int)(SCREEN_H * (1 - t * 2)));
    gfx->fillRect(0, (SCREEN_H - h) / 2, SCREEN_W, h, C_WHITE);
  } else {
    int w = (int)(SCREEN_W * (1 - (t - 0.5f) * 2));
    gfx->fillRect((SCREEN_W - w) / 2, SCREEN_H / 2 - 1, w, 2, C_WHITE);
  }
}

// ---------------- Buttons ----------------
Btn btnBoot = {PIN_BTN_BOOT, false, false, 0};
Btn btnKey  = {PIN_BTN_KEY,  false, false, 0};
uint32_t lastInput = 0;

// 0 = nothing, 1 = short press (on release), 2 = long press (after 1 s held)
int pollBtn(Btn &b, uint32_t now) {
  bool pressed = digitalRead(b.pin) == LOW;
  if (pressed && !b.down) {
    b.down = true; b.longFired = false; b.t0 = now;
    lastInput = now;   // only the press counts, so a button stuck against you still sleeps
  } else if (pressed && b.down && !b.longFired && now - b.t0 > 1000) {
    b.longFired = true;
    return 2;
  } else if (!pressed && b.down) {
    b.down = false;
    if (!b.longFired && now - b.t0 > 30) return 1;
  }
  return 0;
}

// ---------------- Touch ----------------
// Only the touch chip's interrupt pin is used (no I2C), so it works with any chip revision.
// A burst of pulses is one touch. Only quick taps count, so leaning on it does nothing.
#if USE_TOUCH
volatile uint32_t touchFirst = 0, touchLast = 0;

void IRAM_ATTR onTouch() {
  uint32_t t = millis();
  if (!touchFirst) touchFirst = t | 1;
  touchLast = t;
}

bool pollTap() {
  noInterrupts();
  uint32_t first = touchFirst, last = touchLast;
  bool over = first && millis() - last > 80;
  if (over) touchFirst = 0;
  interrupts();
  return over && (int32_t)(last - first) < 350;
}

void touchBegin() {
  gpio_hold_dis((gpio_num_t)PIN_TOUCH_RST);
  pinMode(PIN_TOUCH_RST, OUTPUT);
  digitalWrite(PIN_TOUCH_RST, LOW);
  delay(10);
  digitalWrite(PIN_TOUCH_RST, HIGH);
  delay(50);
  pinMode(PIN_TOUCH_INT, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_TOUCH_INT), onTouch, FALLING);
}

void touchSleep() {   // hold the chip in reset through deep sleep
  detachInterrupt(digitalPinToInterrupt(PIN_TOUCH_INT));
  digitalWrite(PIN_TOUCH_RST, LOW);
  gpio_hold_en((gpio_num_t)PIN_TOUCH_RST);
}
#endif

// ---------------- Sleep ----------------
void goToSleep() {
  uint32_t start = millis();
  while (millis() - start < 350) {
    drawOff((millis() - start) / 350.0f);
    gfx->flush();
  }
  gfx->fillScreen(C_BG);
  gfx->flush();
  setBacklight(0);
  panel->displayOff();
#if USE_TOUCH
  touchSleep();
#endif
  digitalWrite(PIN_POWER_ON, LOW);

  // wait until both buttons are let go, or it wakes right back up
  while (digitalRead(PIN_BTN_BOOT) == LOW || digitalRead(PIN_BTN_KEY) == LOW) delay(10);
  delay(50);

  rtc_gpio_pullup_en((gpio_num_t)PIN_BTN_KEY);
  rtc_gpio_pulldown_dis((gpio_num_t)PIN_BTN_KEY);
  esp_sleep_enable_ext0_wakeup((gpio_num_t)PIN_BTN_KEY, 0);   // KEY wakes it
  esp_deep_sleep_start();
}

// ---------------- Main ----------------
uint8_t screen = 0;
uint8_t brightIdx = 1;
bool needRedraw = true;
uint32_t lastBatt = 0, startedAt = 0;

void setup() {
  setCpuFrequencyMhz(80);   // plenty for this, and easier on the battery

  pinMode(PIN_POWER_ON, OUTPUT);
  digitalWrite(PIN_POWER_ON, HIGH);

  rtc_gpio_deinit((gpio_num_t)PIN_BTN_KEY);   // release the pin after waking from sleep
  pinMode(PIN_BTN_BOOT, INPUT_PULLUP);
  pinMode(PIN_BTN_KEY, INPUT_PULLUP);

  // the KEY press that woke it shouldn't also switch the screen
  if (digitalRead(PIN_BTN_KEY) == LOW) { btnKey.down = true; btnKey.longFired = true; }

  if (!gfx->begin()) {
    while (true) delay(1000);
  }

  analogReadResolution(12);
  readBattery();
  randomSeed(esp_random());
  for (auto &s : streaks) respawn(s, true);
  initNet();
#if USE_TOUCH
  touchBegin();
#endif

  // draw the first frame before the backlight comes on, so no garbage flashes
  drawIpomScreen(millis());
  gfx->flush();
  pinMode(PIN_LCD_BL, OUTPUT);
  setBacklight(BRIGHTNESS[brightIdx]);

  lastInput = lastBatt = startedAt = millis();
}

void nextScreen() {
  screen = (screen + 1) % 2;
  typeStart = millis();   // start typing from the first letter
  needRedraw = true;
}

void loop() {
  uint32_t now = millis();

  int a = pollBtn(btnBoot, now);
  int b = pollBtn(btnKey, now);
  if (a || b) lastInput = now;

  if (a == 1) {
    brightIdx = (brightIdx + 1) % sizeof(BRIGHTNESS);
    setBacklight(BRIGHTNESS[brightIdx]);
  }
  if (a == 2) goToSleep();
  if (b == 1) nextScreen();
#if USE_TOUCH
  // the chip can pulse once while starting up, so ignore the first half second
  if (pollTap() && now - startedAt > 500) {
    lastInput = now;
    nextScreen();
  }
#endif
  if (AUTO_SLEEP_MS && now - lastInput > AUTO_SLEEP_MS) goToSleep();

  if (now - lastBatt > 5000) {
    int fill = battFill();
    bool low = battLow();
    readBattery();
    lastBatt = now;
    if (fill != battFill() || low != battLow()) needRedraw = true;
  }

  if (screen == 0) {
    drawIpomScreen(now);
    gfx->flush();
  } else {   // QR screen: redraw only when the typed text or cursor changes
    static int shownChars = -1;
    static bool shownCursor = false;
    bool cursorOn;
    int chars = typedChars(millis(), cursorOn);
    if (needRedraw || chars != shownChars || cursorOn != shownCursor) {
      drawQrScreen(chars, cursorOn);
      gfx->flush();
      shownChars = chars;
      shownCursor = cursorOn;
    }
  }
  needRedraw = false;

  uint32_t spent = millis() - now;   // ~30 fps cap
  if (spent < 33) delay(33 - spent);
}
