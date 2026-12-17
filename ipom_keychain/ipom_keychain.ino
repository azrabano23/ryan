/*
  IPOM keychain  -  "in pursuit of motion"
  ------------------------------------------------------------
  Board   : LilyGO T-Display-S3 Touch, ESP32-S3, 1.9" 170x320 screen, portrait
  Library : "GFX Library for Arduino" by moononournation (Arduino_GFX)
  Arduino : Board "ESP32S3 Dev Module", USB CDC On Boot: Enabled,
            Flash Size: 16MB, PSRAM: OPI PSRAM

  Screens
    1  IPOM wordmark with motion streaks
    2  QR code -> https://ryanrana.com

  Controls
    KEY  (GPIO14) : switch screen   |  wakes it up when the screen is off
    BOOT (GPIO0)  : brightness      |  hold 1 s = screen off now
    Tap screen    : switch screen

  The screen turns itself off after AUTO_SLEEP_MS to save battery.
*/

#include <Arduino_GFX_Library.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>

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
const uint16_t C_ACCENT = rgb(ACCENT_RGB);

// QR code for "https://ryanrana.com" (25x25, error correction M).
// To change the link, run:  python3 make_qr.py "https://your.link"  and paste the rows here.
const uint8_t QR_N = 25;
const char *QR_ROWS[QR_N] = {
  "1111111000100000101111111",
  "1000001000110101001000001",
  "1011101010111010101011101",
  "1011101011010110001011101",
  "1011101011100100001011101",
  "1000001010111111101000001",
  "1111111010101010101111111",
  "0000000011101011000000000",
  "1011111000100111001111100",
  "0011000010000100110100010",
  "0000011001011011000011011",
  "1110100111001010111000001",
  "0101101101010000011110111",
  "1001000110101100100101010",
  "1011111000000111101111011",
  "1001110111101101011110001",
  "1010011100101011111110100",
  "0000000010100001100011000",
  "1111111001111000101010111",
  "1000001011010010100011001",
  "1011101010010001111110111",
  "1011101010101111111011111",
  "1011101010000111000001101",
  "1000001001001100110111001",
  "1111111010001010000111111",
};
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

// ---------------- IPOM wordmark (tall italic block letters) ----------------
const float SLANT = 0.18f;                      // italic lean
const int   WM_H = 88, WM_S = 12;               // letter height, stroke width
const int   WM_X = 4, WM_TOP = 88, WM_BASE = WM_TOP + WM_H;

// Filled 4-point shape, leaned to the right relative to the baseline.
void quad(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, uint16_t c) {
  auto sx = [](float x, float y) { return (int)lroundf(x + SLANT * (WM_BASE - y)); };
  gfx->fillTriangle(sx(x0, y0), y0, sx(x1, y1), y1, sx(x2, y2), y2, c);
  gfx->fillTriangle(sx(x0, y0), y0, sx(x2, y2), y2, sx(x3, y3), y3, c);
}
void bar(float x, float y, float w, float h, uint16_t c) {
  quad(x, y, x + w, y, x + w, y + h, x, y + h, c);
}

// x = left edge at the baseline. About 162 px wide including the lean.
void drawIpom(int x, uint16_t c) {
  const int T = WM_TOP, B = WM_BASE, H = WM_H, S = WM_S;
  // I
  bar(x, T, S, H, c);
  x += S + 6;
  // P
  bar(x, T, S, H, c);
  bar(x, T, 34, S, c);
  bar(x + 34 - S, T, S, 50, c);
  bar(x, T + 50 - S, 34, S, c);
  x += 34 + 6;
  // O
  bar(x, T, S, H, c);
  bar(x + 36 - S, T, S, H, c);
  bar(x, T, 36, S, c);
  bar(x, B - S, 36, S, c);
  x += 36 + 6;
  // M
  bar(x, T, S, H, c);
  bar(x + 46 - S, T, S, H, c);
  quad(x, T, x + S, T, x + 23 + S / 2, T + 50, x + 23 - S / 2, T + 50, c);
  quad(x + 46 - S, T, x + 46, T, x + 23 + S / 2, T + 50, x + 23 - S / 2, T + 50, c);
}

// ---------------- Motion streaks ----------------
Streak streaks[10];

void respawn(Streak &s, bool anywhere) {
  s.x = anywhere ? random(0, SCREEN_W) : SCREEN_W + random(0, 90);
  // two lanes, above and below the wordmark
  s.y = random(2) ? random(26, 76) : random(250, 308);
  s.len = random(16, 80);
  s.spd = random(25, 90) / 10.0f;
  int g = random(35, 95);
  s.c = rgb(g, g, g);
}

void drawStreaks() {
  for (auto &s : streaks) {
    s.x -= s.spd;
    if (s.x + s.len < 0) respawn(s, false);
    int x = (int)s.x;
    gfx->drawFastHLine(x, (int)s.y, (int)s.len, s.c);
    gfx->drawFastHLine(x, (int)s.y, 4, C_GRAY);   // brighter leading tip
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

  // every ~4 s the wordmark lunges forward: red echo plus a sliced row
  bool glitch = (now % 4200) < 130;
  int x = WM_X;
  if (glitch) {
    drawIpom(x - 3, C_ACCENT);
    x += 1;
  }
  drawIpom(x, C_WHITE);
  // two thin speed cuts through the lower third
  gfx->fillRect(0, WM_BASE - 24, SCREEN_W, 2, C_BG);
  gfx->fillRect(0, WM_BASE - 16, SCREEN_W, 3, C_BG);
  if (glitch) {
    uint16_t *fb = gfx->getFramebuffer();
    for (int y = WM_TOP + 26; y < WM_TOP + 38; y++)
      memmove(fb + y * SCREEN_W + 4, fb + y * SCREEN_W, (SCREEN_W - 4) * sizeof(uint16_t));
  }

  bar(WM_X, WM_BASE + 10, 48, 4, C_ACCENT);
  textAt(WM_X, 202, 2, C_GRAY, "IN PURSUIT");
  textAt(WM_X, 222, 2, C_GRAY, "OF MOTION");

  batteryIcon();
}

void drawQrScreen() {
  gfx->fillScreen(C_BG);
  batteryIcon();

  textCentered(32, 4, C_WHITE, "SCAN");
  gfx->fillRect(SCREEN_W / 2 - 18, 70, 36, 3, C_ACCENT);

  // white square the full width of the screen: 22 px quiet zone = 4.4 modules
  const int px = 5, top = 86;
  const int quiet = (SCREEN_W - QR_N * px) / 2;
  gfx->fillRect(0, top, SCREEN_W, SCREEN_W, C_WHITE);
  for (int r = 0; r < QR_N; r++)
    for (int c = 0; c < QR_N; c++)
      if (QR_ROWS[r][c] == '1')
        gfx->fillRect(quiet + c * px, top + quiet + r * px, px, px, C_BG);

  textCentered(276, 2, C_WHITE, QR_LABEL);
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
  } else if (needRedraw) {   // QR screen doesn't move: draw it once
    drawQrScreen();
    gfx->flush();
  }
  needRedraw = false;

  uint32_t spent = millis() - now;   // ~30 fps cap
  if (spent < 33) delay(33 - spent);
}
