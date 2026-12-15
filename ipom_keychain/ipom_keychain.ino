/*
  IPOM keychain  —  "in pursuit of motion"   (dark edition)
  ------------------------------------------------------------
  Board   : LilyGO T-Display-S3 (touch or regular), ESP32-S3, 1.9" 170x320 screen
  Library : "GFX Library for Arduino" by moononournation (Arduino_GFX)
  Arduino : Board "ESP32S3 Dev Module", USB CDC On Boot: Enabled,
            Flash Size: 16MB, PSRAM: OPI PSRAM

  Screens
    1  IPOM wordmark with motion streaks
    2  QR code -> https://ryanrana.com

  Buttons (the two small buttons next to the USB-C port)
    KEY  (GPIO14) : switch screen   |  wakes it up when the screen is off
    BOOT (GPIO0)  : brightness      |  hold 1 s = screen off now

  The screen turns itself off after AUTO_SLEEP_MS to save battery.
*/

#include <Arduino_GFX_Library.h>
#include <driver/rtc_io.h>

// ---------------- Pins (LilyGO T-Display-S3) ----------------
#define PIN_POWER_ON 15   // must be HIGH or the screen stays dark on battery
#define PIN_LCD_BL   38
#define PIN_BAT_ADC   4
#define PIN_BTN_BOOT  0
#define PIN_BTN_KEY  14

// ---------------- Settings ----------------
const uint32_t AUTO_SLEEP_MS = 45UL * 1000UL;   // idle time before screen off; 0 = never
const uint8_t  BRIGHTNESS[]  = {50, 130, 255};  // lower = longer battery
uint8_t brightIdx = 1;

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

// ---------------- Display ----------------
Arduino_DataBus *bus = new Arduino_ESP32PAR8Q(
    7 /* DC */, 6 /* CS */, 8 /* WR */, 9 /* RD */,
    39, 40, 41, 42, 45, 46, 47, 48 /* D0..D7 */);
Arduino_ST7789 *panel = new Arduino_ST7789(
    bus, 5 /* RST */, 1 /* rotation: landscape */, true /* IPS */,
    170, 320, 35, 0, 35, 0);
Arduino_Canvas *gfx = new Arduino_Canvas(320 /* w */, 170 /* h */, panel);  // draw off-screen, no flicker

// ---------------- Colours ----------------
constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
const uint16_t C_BG    = rgb(0, 0, 0);
const uint16_t C_WHITE = rgb(236, 236, 236);
const uint16_t C_GRAY  = rgb(110, 110, 110);
const uint16_t C_DIM   = rgb(45, 45, 45);
const uint16_t C_RED   = rgb(230, 30, 45);

// ---------------- Helpers ----------------
void textAt(int x, int y, uint8_t size, uint16_t c, const char *s) {
  gfx->setTextSize(size);
  gfx->setTextColor(c);
  gfx->setCursor(x, y);
  gfx->print(s);
}
int textWidth(const char *s, uint8_t size) { return strlen(s) * 6 * size - size; }

// ---------------- IPOM wordmark (italic block letters) ----------------
const float SLANT = 0.18f;   // italic lean
const int   H = 64, S = 12;  // letter height, stroke width

// Filled 4-point shape, leaned to the right relative to baseline B.
void quad(int B, float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, uint16_t c) {
  auto sx = [&](float x, float y) { return (int)lroundf(x + SLANT * (B - y)); };
  gfx->fillTriangle(sx(x0, y0), y0, sx(x1, y1), y1, sx(x2, y2), y2, c);
  gfx->fillTriangle(sx(x0, y0), y0, sx(x2, y2), y2, sx(x3, y3), y3, c);
}
void bar(int B, float x, float y, float w, float h, uint16_t c) {
  quad(B, x, y, x + w, y, x + w, y + h, x, y + h, c);
}

// x = left edge at the baseline, B = baseline. Width ~194 px including lean.
void drawIpom(int x, int B, uint16_t c) {
  const int T = B - H;
  // I
  bar(B, x, T, S, H, c);
  x += S + 10;
  // P
  bar(B, x, T, S, H, c);
  bar(B, x, T, 40, S, c);
  bar(B, x + 40 - S, T, S, 36, c);
  bar(B, x, T + 36 - S, 40, S, c);
  x += 40 + 10;
  // O
  bar(B, x, T, S, H, c);
  bar(B, x + 44 - S, T, S, H, c);
  bar(B, x, T, 44, S, c);
  bar(B, x, B - S, 44, S, c);
  x += 44 + 10;
  // M
  bar(B, x, T, S, H, c);
  bar(B, x + 56 - S, T, S, H, c);
  quad(B, x, T, x + S, T, x + 28 + S / 2, T + 40, x + 28 - S / 2, T + 40, c);
  quad(B, x + 56 - S, T, x + 56, T, x + 28 + S / 2, T + 40, x + 28 - S / 2, T + 40, c);
}

// ---------------- Motion streaks ----------------
struct Streak { float x, y, len, spd; uint16_t c; };
Streak streaks[10];

void respawn(Streak &s, bool anywhere) {
  s.x = anywhere ? random(0, 320) : 320 + random(0, 120);
  s.y = random(10, 160);
  s.len = random(20, 110);
  s.spd = random(30, 110) / 10.0f;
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
// small battery bar, top-right
void batteryIcon() {
  const int x = 294, y = 6, w = 18, h = 8;
  gfx->drawRect(x, y, w, h, C_GRAY);
  gfx->fillRect(x + w, y + 2, 2, h - 4, C_GRAY);
  int p = onUsb() ? 100 : battPercent();
  gfx->fillRect(x + 2, y + 2, (w - 4) * p / 100, h - 4, (!onUsb() && p < 20) ? C_RED : C_WHITE);
}

// ---------------- Screens ----------------
void drawIpomScreen(uint32_t now) {
  gfx->fillScreen(C_BG);
  drawStreaks();

  const int x = 63, B = 98;
  bool glitch = (now % 4200) < 140;          // brief red split every ~4 s
  if (glitch) drawIpom(x - 4, B, C_RED);
  drawIpom(x, B, C_WHITE);
  if (glitch) gfx->fillRect(0, B - 30 + (now / 20) % 12, 320, 3, C_BG);   // tear line

  gfx->fillRect(x, B + 10, 44, 3, C_RED);    // red accent under the I-P
  const char *tag = "IN PURSUIT OF MOTION";
  textAt(160 - textWidth(tag, 2) / 2, 134, 2, C_GRAY, tag);

  textAt(8, 6, 1, C_DIM, "01");
  batteryIcon();
}

void drawQrScreen() {
  gfx->fillScreen(C_BG);
  const int px = 5, quiet = 2;
  const int tile = (QR_N + 2 * quiet) * px;   // 145
  const int tx = 12, ty = (170 - tile) / 2;
  gfx->fillRect(tx, ty, tile, tile, C_WHITE);
  for (int r = 0; r < QR_N; r++)
    for (int c = 0; c < QR_N; c++)
      if (QR_ROWS[r][c] == '1')
        gfx->fillRect(tx + (quiet + c) * px, ty + (quiet + r) * px, px, px, C_BG);

  const int rx = 172;
  textAt(rx, 34, 3, C_WHITE, "SCAN");
  gfx->fillRect(rx, 64, 44, 3, C_RED);
  textAt(rx, 80, 2, C_WHITE, QR_LABEL);
  textAt(rx, 132, 1, C_GRAY, "IN PURSUIT OF MOTION");
  textAt(8, 6, 1, C_DIM, "02");
  batteryIcon();
}

// "old TV switching off" effect
void drawOff(float t) {
  gfx->fillScreen(C_BG);
  if (t < 0.5f) {
    int h = max(2, (int)(170 * (1 - t * 2)));
    gfx->fillRect(0, 85 - h / 2, 320, h, C_WHITE);
  } else {
    int w = (int)(320 * (1 - (t - 0.5f) * 2));
    gfx->fillRect(160 - w / 2, 84, w, 2, C_WHITE);
  }
}

// ---------------- Buttons ----------------
struct Btn {
  uint8_t pin;
  bool down = false;
  bool longFired = false;
  uint32_t t0 = 0;
};
Btn btnBoot{PIN_BTN_BOOT}, btnKey{PIN_BTN_KEY};

// 0 = nothing, 1 = short press (on release), 2 = long press (after 1 s held)
int pollBtn(Btn &b, uint32_t now) {
  bool pressed = digitalRead(b.pin) == LOW;
  if (pressed && !b.down) {
    b.down = true; b.longFired = false; b.t0 = now;
  } else if (pressed && b.down && !b.longFired && now - b.t0 > 1000) {
    b.longFired = true;
    return 2;
  } else if (!pressed && b.down) {
    b.down = false;
    if (!b.longFired && now - b.t0 > 30) return 1;
  }
  return 0;
}

// ---------------- Sleep ----------------
void goToSleep() {
  uint32_t start = millis();
  while (millis() - start < 350) {
    drawOff((millis() - start) / 350.0f);
    gfx->flush();
  }
  gfx->fillScreen(C_BG);
  gfx->flush();
  analogWrite(PIN_LCD_BL, 0);
  panel->displayOff();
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
bool needRedraw = true;
uint32_t lastInput = 0, lastBatt = 0;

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
  pinMode(PIN_LCD_BL, OUTPUT);
  analogWrite(PIN_LCD_BL, BRIGHTNESS[brightIdx]);

  analogReadResolution(12);
  readBattery();
  randomSeed(esp_random());
  for (auto &s : streaks) respawn(s, true);
  lastInput = lastBatt = millis();
}

void loop() {
  uint32_t now = millis();

  int a = pollBtn(btnBoot, now);
  int b = pollBtn(btnKey, now);
  if (a || b || btnBoot.down || btnKey.down) lastInput = now;

  if (a == 1) {
    brightIdx = (brightIdx + 1) % sizeof(BRIGHTNESS);
    analogWrite(PIN_LCD_BL, BRIGHTNESS[brightIdx]);
  }
  if (a == 2) goToSleep();
  if (b == 1) { screen = (screen + 1) % 2; needRedraw = true; }
  if (AUTO_SLEEP_MS && now - lastInput > AUTO_SLEEP_MS) goToSleep();

  if (now - lastBatt > 5000) { readBattery(); lastBatt = now; needRedraw = true; }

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
