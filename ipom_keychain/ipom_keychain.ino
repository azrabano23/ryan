/*
  IPOM keychain  -  "in pursuit of motion"
  ------------------------------------------------------------
  Board   : LilyGO T-Display-S3 Touch, ESP32-S3, 1.9" 170x320 screen, portrait
  Library : "GFX Library for Arduino" by moononournation (Arduino_GFX)
  Arduino : Board "ESP32S3 Dev Module", USB CDC On Boot: Enabled,
            Flash Size: 16MB, PSRAM: OPI PSRAM

  Screens
    1  IPOM wordmark in the same pixel space: Mars on the horizon, a rocket on the pad,
       an astronaut walking by. Switching screens launches the rocket.
    2  QR code -> https://ryanrana.com, built into turning pixel-art Mars (art in qr_art.h);
       a rocket lands, an astronaut walks round the planet, a moon orbits, stars twinkle
    3  github.com/RyanRana: contributions this year, the graph and the streak (snapshot in github_data.h)
    4  LIFTOFF: one-tap rocket game, best score kept through sleep

  Controls
    KEY  (GPIO14) : next screen     |  wakes it up when the screen is off
    BOOT (GPIO0)  : brightness      |  hold 1 s = screen off now
    Tap screen    : next screen; in the game, turn the rocket

  The screen turns itself off after AUTO_SLEEP_MS to save battery.
*/

#include <Arduino_GFX_Library.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <Preferences.h>
#include "qr_art.h"        // the space pictures and sprites, made by make_art.py
#include "github_data.h"   // contribution graph snapshot, made by make_github.py

// ---------------- Settings ----------------
#define FLIP             1   // 1 = turn the picture 180 degrees (if it reads upside down)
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
struct Rock { float x, y, r; uint8_t crater; bool live, passed; };
struct Bit { float x, y, vx, vy; int life, full; uint8_t kind; };   // exhaust, sparks, debris
struct Gem { float x, y; bool live; };
struct Dust { float x, y, k; };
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
const uint16_t C_HALO  = rgb(14, 8, 24);     // the sky's darkest violet
const uint16_t C_LILAC = rgb(168, 160, 224);  // the stars' middle colour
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
void textAt(int x, int y, uint8_t size, uint16_t c, const char *s) {
  gfx->setTextSize(size);
  gfx->setTextColor(c);
  gfx->setCursor(x, y);
  gfx->print(s);
}
void shadowText(int x, int y, uint16_t c, const char *s) {   // size 2, with a dark drop shadow
  textAt(x + 2, y + 2, 2, C_HALO, s);
  textAt(x, y, 2, c, s);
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

// ---------------- Typewriter ----------------
// Types the address once and leaves it there. The cursor blinks briefly, then goes.
const uint32_t TYPE_MS = 100, SETTLE_MS = 2000;
uint32_t typeStart = 0;

int typedChars(uint32_t now, bool &cursorOn) {
  const int len = strlen(QR_LABEL);
  if ((int32_t)(now - typeStart) < 0) { cursorOn = false; return 0; }   // still panning in
  uint32_t t = now - typeStart;
  if (t < len * TYPE_MS) { cursorOn = true; return t / TYPE_MS; }
  t -= len * TYPE_MS;
  cursorOn = t < SETTLE_MS && (t / 500) % 2 == 0;
  return len;
}

// ---------------- Space scene (QR screen) ----------------
// Drawn in art pixels: one art pixel is a 2x2 block of screen pixels. Art comes from qr_art.h.
const uint32_t TURN_MS = 24000;             // one full turn of Mars
const float LAND_ANGLE = -0.21f;            // where the rocket sets down, radians from the top
const uint32_t DESCENT_MS = 2400, HOP_AT = 3200, HOP_MS = 800;
const float WALK_SPEED = 0.08f;             // radians a second, about 4 art pixels
const float HIDDEN = 0.5f;                  // radians spent round the far side on each lap
const uint32_t MOON_MS = 16000, SHOOT_MS = 9000;
uint16_t *fb;

int artOX = 0, artOY = 0;   // screen shake, in art pixels

void artPx(int x, int y, uint16_t c) {
  x += artOX;
  y += artOY;
  if (x < 0 || y < 0 || x >= ART_W || y >= ART_H) return;
  uint16_t *p = fb + y * 2 * SCREEN_W + x * 2;
  p[0] = p[1] = p[SCREEN_W] = p[SCREEN_W + 1] = c;
}

uint8_t nibble(const uint8_t *a, int i) { return i & 1 ? a[i >> 1] >> 4 : a[i >> 1] & 15; }

// A sprite standing on (cx, fy), turned by ang radians (0 = upright). `below` rows hang under its feet.
void drawSprite(const char *const *rows, int w, int h, int below, float cx, float fy, float ang) {
  float c = cosf(ang), s = sinf(ang);
  int ax = lroundf(cx - 0.5f), ay = lroundf(fy), rb = h + 2;
  for (int Y = ay - rb; Y <= ay + rb; Y++)
    for (int X = ax - rb; X <= ax + rb; X++) {
      float dx = X - ax, dy = Y + 0.5f - ay;
      int col = (int)floorf(c * dx + s * dy + w / 2.0f);
      int row = (int)floorf(-s * dx + c * dy + h - below);
      if (col < 0 || row < 0 || col >= w || row >= h) continue;
      uint16_t ink = SPRITE_INK[(uint8_t)rows[row][col]];
      if (ink) artPx(X, Y, ink);
    }
}

void surfacePoint(float ang, float lift, float &x, float &y) {
  x = MARS_X + (MARS_R + lift) * sinf(ang);
  y = MARS_Y - (MARS_R + lift) * cosf(ang);
}

void sparkle(int x, int y, int len) {
  for (int d = 1; d <= len; d++) {
    uint16_t c = d < len * 0.4f ? rgb(236, 248, 255) : d < len * 0.75f ? rgb(150, 196, 244) : rgb(110, 120, 210);
    artPx(x, y - d, c); artPx(x, y + d, c); artPx(x - d, y, c); artPx(x + d, y, c);
  }
  if (len > 6) {
    uint16_t c = rgb(168, 190, 244);
    artPx(x - 1, y - 1, c); artPx(x + 1, y - 1, c); artPx(x - 1, y + 1, c); artPx(x + 1, y + 1, c);
  }
  artPx(x, y, rgb(255, 255, 255));
}

void drawStars(uint32_t now) {
  for (int i = 0; i < SPARKLE_N; i++) {   // big stars breathe
    float s = 0.5f + 0.5f * sinf(now * (0.0021f + 0.0007f * (i % 4)) + i * 1.7f);
    sparkle(SPARKLES[i][0], SPARKLES[i][1], max(1, (int)lroundf(SPARKLES[i][2] * (0.45f + 0.55f * s))));
  }
  for (int i = 0; i < TWINKLE_N; i++) {   // small ones blink
    int p = (now / 180 + i * 7) % 23;
    if (p < 16) artPx(TWINKLES[i][0], TWINKLES[i][1], p < 2 ? rgb(236, 244, 255) : p < 5 ? rgb(168, 160, 224) : rgb(120, 104, 190));
  }
  float p = (now % SHOOT_MS) / 700.0f;    // and now and then one falls
  if (p < 1) {
    const float *sh = SHOOTERS[(now / SHOOT_MS) % SHOOTER_N];
    for (int i = 0; i < 8; i++) {
      float d = p * 46 - i;
      if (d >= 0) artPx(lroundf(sh[0] + sh[2] * d), lroundf(sh[1] + sh[3] * d),
                        i < 2 ? rgb(255, 255, 255) : i < 5 ? rgb(150, 196, 244) : rgb(90, 90, 180));
    }
  }
}

void drawMoon(uint32_t now, bool front) {   // a little moon on a tilted orbit, behind Mars half the time
  float a = 2 * PI * (now % MOON_MS) / MOON_MS;
  if ((sinf(a) > 0) == front) drawSprite(SPR_MOON, SPR_MOON_W, SPR_MOON_H, 1, MARS_X + 62 * cosf(a), MARS_Y + 48 * sinf(a), 0);
}

void drawRocket(uint32_t t) {
  float x, y;
  if (t < DESCENT_MS) {                     // falls in along the planet's radius, braking near the ground
    float p = 1 - (float)t / DESCENT_MS;
    surfacePoint(LAND_ANGLE, 70 * p * p, x, y);
    drawSprite((millis() / 80) & 1 ? SPR_FIRE1 : SPR_FIRE2, SPR_FIRE1_W, SPR_FIRE1_H, SPR_FIRE1_H, x, y, LAND_ANGLE);
  } else {
    surfacePoint(LAND_ANGLE, 0, x, y);
    uint32_t d = t - DESCENT_MS;
    for (int side = -1; d < 600 && side <= 1; side += 2)   // a puff of dust either side
      for (int k = 0; k < 2; k++) {
        float px, py;
        surfacePoint(LAND_ANGLE + side * (3 + d / 120 + k * 2) / MARS_R, 1 + k, px, py);
        artPx((int)px, (int)py, SPRITE_INK['d']);
      }
  }
  drawSprite(SPR_ROCKET, SPR_ROCKET_W, SPR_ROCKET_H, 0, x, y, LAND_ANGLE);
}

void drawAstronaut(uint32_t t) {
  if (t < HOP_AT) return;
  float ang, lift = 0;
  bool stride = (t / 260) & 1;
  if (t < HOP_AT + HOP_MS) {                // hops out of the hatch, slowly in the low gravity
    float p = (float)(t - HOP_AT) / HOP_MS;
    ang = LAND_ANGLE + (3 + 7 * p) / MARS_R;
    lift = 3 * (1 - p) + 6 * sinf(PI * p);
    stride = true;
  } else {                                  // then walks round Mars for good
    const float edge = asinf((ART_W + 3 - MARS_X) / MARS_R);   // where he leaves the screen
    ang = LAND_ANGLE + 10 / MARS_R + WALK_SPEED * (t - HOP_AT - HOP_MS) / 1000.0f;
    if (ang > edge) {
      ang = fmodf(ang - edge, 2 * edge + HIDDEN);
      if (ang < HIDDEN) return;             // round the far side
      ang -= HIDDEN + edge;
    }
  }
  float x, y;
  surfacePoint(ang, lift, x, y);
  drawSprite(stride ? SPR_ASTRO2 : SPR_ASTRO1, SPR_ASTRO1_W, SPR_ASTRO1_H, 0, x, y, ang);
}

void drawSky() {
  for (int i = 0; i < ART_W * ART_H; i++) artPx(i % ART_W, i / ART_W, SKY_PAL[nibble(SKY_ART, i)]);
}

// Turning Mars: its top `rows` rows, with the top of the planet at art row y0.
void drawMars(uint32_t now, int y0, int rows) {
  const uint8_t *planet = PLANET_ART[(now % TURN_MS) * PLANET_FRAMES / TURN_MS];
  for (int i = 0; i < ART_W * rows; i++) {
    uint8_t k = nibble(planet, i);
    if (k) artPx(i % ART_W, y0 + i / ART_W, PLANET_PAL[k]);
  }
}

void drawQrScreen(uint32_t now) {
  fb = gfx->getFramebuffer();
  int32_t t = now - typeStart;              // the scene starts over each time this screen opens
  drawSky();
  drawStars(now);
  drawMoon(now, false);
  drawMars(now, PLANET_Y, PLANET_H);
  for (int r = 0; r < QR_N; r++)            // the code, in finer blocks than the art
    for (int c = 0; c < QR_N; c++)
      if (QR_ROWS[r] >> c & 1) gfx->fillRect(QR_SX + c * QR_PX, QR_SY + r * QR_PX, QR_PX, QR_PX, QR_INK);
  drawMoon(now, true);
  if (t >= 0) { drawRocket(t); drawAstronaut(t); }
  batteryIcon();

  bool cursorOn;
  int chars = typedChars(now, cursorOn);
  const int x = (SCREEN_W - ((int)strlen(QR_LABEL) * 12 - 2)) / 2, y = 282;
  gfx->setTextSize(2);
  for (int i = 0; i < chars; i++) {   // black drop shadow, then the letter
    gfx->drawChar(x + i * 12 + 2, y + 2, QR_LABEL[i], C_BG, C_BG);
    gfx->drawChar(x + i * 12, y, QR_LABEL[i], C_WHITE, C_WHITE);
  }
  if (cursorOn) gfx->fillRect(x + chars * 12 + 1, y - 1, 3, 17, C_ACCENT);
}

// ---------------- IPOM screen ----------------
// The same sky. Mars rises at the bottom, a rocket waits on the pad, an astronaut walks the horizon.
const int HORIZON_ROWS = 28;                  // rows of Mars showing; lower ones hold the QR's light ground
const int HORIZON_Y = ART_H - HORIZON_ROWS;   // art row of the top of the planet
const float STROLL_SPEED = 0.12f;             // radians a second
bool padEmpty = false;                        // true while that rocket is the one lifting off

void drawStroll(uint32_t now) {   // left to right over the horizon, then round the back
  const float edge = asinf((ART_W + 3 - MARS_X) / MARS_R);
  const uint32_t lapMs = (2 * edge + HIDDEN) / STROLL_SPEED * 1000;
  float ang = (now % lapMs) * STROLL_SPEED / 1000.0f - edge;
  if (ang > edge) return;
  float x = MARS_X + MARS_R * sinf(ang), y = HORIZON_Y + MARS_R * (1 - cosf(ang));
  drawSprite((now / 260) & 1 ? SPR_ASTRO2 : SPR_ASTRO1, SPR_ASTRO1_W, SPR_ASTRO1_H, 0, x, y, ang);
}

void drawIpomScreen(uint32_t now) {
  fb = gfx->getFramebuffer();
  drawSky();
  drawStars(now);
  drawMars(now, HORIZON_Y, HORIZON_ROWS);
  if (!padEmpty) drawSprite(SPR_ROCKET, SPR_ROCKET_W, SPR_ROCKET_H, 0, MARS_X, HORIZON_Y, 0);
  drawStroll(now);

  drawIpom(WM_X, C_HALO, 2);   // dark outline so the letters read over the stars

  // every ~4 s the wordmark lunges forward: red echo plus a sliced row
  bool glitch = (now % 4200) < 130;
  if (glitch) drawIpom(WM_X - 3, C_ACCENT);
  drawIpom(WM_X, C_WHITE);
  if (glitch)   // knock two rows of blocks one step to the right
    for (int y = WM_TOP + 4 * CELL; y < WM_TOP + 6 * CELL; y++)
      memmove(fb + y * SCREEN_W + CELL, fb + y * SCREEN_W, (SCREEN_W - CELL) * sizeof(uint16_t));

  pixelBar(WM_X, WM_BASE + 10, 8, C_ACCENT);
  shadowText(WM_X, 202, C_LILAC, "IN PURSUIT");
  shadowText(WM_X, 222, C_LILAC, "OF MOTION");

  batteryIcon();
}

// ---------------- GitHub screen ----------------
// A snapshot of the profile (run make_github.py to refresh). The streak counts up and the graph
// fills in week by week when the screen opens; today's square blinks.
const uint8_t DIGITS[10][5] = {   // the board font's 5x7 digits, one byte per column
  {0x3E, 0x51, 0x49, 0x45, 0x3E}, {0x00, 0x42, 0x7F, 0x40, 0x00}, {0x72, 0x49, 0x49, 0x49, 0x46},
  {0x21, 0x41, 0x49, 0x4D, 0x33}, {0x18, 0x14, 0x12, 0x7F, 0x10}, {0x27, 0x45, 0x45, 0x45, 0x39},
  {0x3C, 0x4A, 0x49, 0x49, 0x31}, {0x41, 0x21, 0x11, 0x09, 0x07}, {0x36, 0x49, 0x49, 0x49, 0x36},
  {0x46, 0x49, 0x49, 0x29, 0x1E}};
const uint16_t GH_INK[5] = {rgb(40, 26, 66), rgb(14, 68, 41), rgb(0, 109, 50), rgb(38, 166, 65), rgb(57, 211, 83)};
uint32_t ghStart = 0;

void centeredShadow(int y, uint8_t size, uint16_t c, const char *s) {
  int x = (SCREEN_W - (int)(strlen(s) * 6 * size - size)) / 2;
  textAt(x + size, y + size, size, C_HALO, s);
  textAt(x, y, size, c, s);
}

// digits and commas in the wordmark's leaning blocks, centred
void blockText(const char *s, int y, uint16_t c, int grow) {
  int cols = -1;
  for (const char *p = s; *p; p++) cols += *p == ',' ? 2 : 6;
  int x = (SCREEN_W - cols * CELL - 6) / 2;
  for (const char *p = s; *p; p++) {
    const uint8_t comma[1] = {0x60};
    const uint8_t *glyph = *p == ',' ? comma : DIGITS[*p - '0'];
    int w = *p == ',' ? 1 : 5;
    for (int col = 0; col < w; col++)
      for (int row = 0; row < 7; row++)
        if (glyph[col] >> row & 1)
          gfx->fillRect(x + col * CELL + (6 - row) - grow, y + row * CELL - grow, DOT + 2 * grow, DOT + 2 * grow, c);
    x += (w + 1) * CELL;
  }
}

void withCommas(int n, char *out) {   // 4259 -> "4,259"
  char d[12];
  int len = snprintf(d, sizeof d, "%d", n), j = 0;
  for (int i = 0; i < len; i++) {
    if (i && (len - i) % 3 == 0) out[j++] = ',';
    out[j++] = d[i];
  }
  out[j] = 0;
}

void drawGithubScreen(uint32_t now) {
  fb = gfx->getFramebuffer();
  drawSky();
  drawStars(now);
  int32_t t = max((int32_t)0, (int32_t)(now - ghStart));
  char buf[40];

  snprintf(buf, sizeof buf, "@%s", GH_USER);
  centeredShadow(30, 2, C_LILAC, buf);

  float p = min(1.0f, t / 1400.0f);   // the total counts up, easing in
  withCommas((int)lroundf(GH_TOTAL * (1 - (1 - p) * (1 - p) * (1 - p))), buf);
  blockText(buf, 62, C_HALO, 2);
  blockText(buf, 62, C_WHITE, 0);
  centeredShadow(116, 2, C_WHITE, "CONTRIBUTIONS");
  centeredShadow(136, 1, C_LILAC, "IN THE LAST YEAR");
  pixelBar((SCREEN_W - 8 * CELL + 1) / 2, 150, 8, C_ACCENT);

  // the graph: one column a week, Sunday on top, this week on the right
  const int P = 6, gx = (SCREEN_W - GH_WEEKS * P + 1) / 2, gy = 170;
  gfx->fillRect(gx - 4, gy - 4, GH_WEEKS * P + 7, 7 * P + 7, C_HALO);
  for (int w = 0; w < GH_WEEKS && t >= w * 28; w++)
    for (int d = 0; d < 7; d++) {
      uint8_t lv = GH_GRID[w][d];
      if (lv > 4) continue;
      bool today = w == GH_WEEKS - 1 && (d == 6 || GH_GRID[w][d + 1] > 4);
      gfx->fillRect(gx + w * P, gy + d * P, P - 1, P - 1, today && (now / 450) % 2 ? C_WHITE : GH_INK[lv]);
    }

  snprintf(buf, sizeof buf, "%d DAY STREAK", GH_STREAK);
  centeredShadow(228, 2, C_WHITE, buf);
  snprintf(buf, sizeof buf, "LONGEST STREAK: %d DAYS", GH_LONGEST);
  centeredShadow(252, 1, C_LILAC, buf);
  snprintf(buf, sizeof buf, "UPDATED %s", GH_ASOF);
  centeredShadow(300, 1, C_GRAY, buf);
  batteryIcon();
}

// ---------------- LIFTOFF (the game) ----------------
// The rocket climbs by itself and zigzags across the screen; every tap turns it.
// Dodge the rocks, grab the stars. It speeds up as the score climbs. All in art pixels.
const int ROCKS = 8, BITS = 70, GEMS = 3, DUSTS = 30;
const float SHIP_Y = 128, SHIP_R = 2.2f;
const uint32_t RETRY_MS = 900;
enum { G_READY, G_PLAY, G_DEAD };
const uint16_t ROCK_INK[4] = {rgb(44, 26, 40), rgb(96, 64, 78), rgb(150, 112, 116), rgb(204, 170, 160)};
const uint16_t FIRE_INK[5] = {rgb(90, 40, 80), rgb(200, 50, 40), rgb(245, 130, 40), rgb(255, 214, 90), rgb(255, 250, 240)};
const uint16_t SPARK_INK[3] = {rgb(110, 120, 210), rgb(150, 196, 244), rgb(236, 248, 255)};

Rock rocks[ROCKS];
Bit bits[BITS];
Gem gems[GEMS];
Dust dust[DUSTS];
int gState = G_READY, gScore = 0, gBest = 0, gShake = 0;
bool gNewBest = false;
float shipX, shipDir, shipAng, gSpeed, gToNext;
uint32_t gLast = 0, gDeadAt = 0;
Preferences prefs;

float frand(float a, float b) { return a + (b - a) * (esp_random() % 10001) / 10000.0f; }

void addBit(float x, float y, float vx, float vy, int life, uint8_t kind) {
  for (auto &b : bits)
    if (b.life <= 0) { b = {x, y, vx, vy, life, life, kind}; return; }
}

void gameReset(uint32_t now) {
  gState = G_READY;
  gScore = gShake = 0;
  gNewBest = false;
  shipX = ART_W / 2.0f; shipDir = 1; shipAng = 0;
  gSpeed = 1.15f; gToNext = 8;
  gLast = now;
  for (auto &k : rocks) k.live = false;
  for (auto &g : gems) g.live = false;
  for (auto &b : bits) b.life = 0;
  for (auto &d : dust) d = {frand(0, ART_W), frand(0, ART_H), frand(0.2f, 1)};
}

void gameTap(uint32_t now) {
  if (gState == G_PLAY) shipDir = -shipDir;
  else if (gState == G_READY) gState = G_PLAY;
  else if (now - gDeadAt > RETRY_MS) { gameReset(now); gState = G_PLAY; }
}

void spawnRock() {
  float r = frand(3, 7.5f), x = frand(r, ART_W - r);
  for (auto &k : rocks)
    if (!k.live) { k = {x, -r - 2, r, (uint8_t)(esp_random() & 3), true, false}; break; }
  if (esp_random() % 3) return;   // now and then a star, away from that rock
  float gx = x < ART_W / 2 ? frand(x + r + 8, ART_W - 6) : frand(6, x - r - 8);
  for (auto &g : gems)
    if (!g.live) { g = {gx, -r - 2, true}; break; }
}

void crash(uint32_t now, float cx, float cy) {
  gState = G_DEAD;
  gDeadAt = now;
  gShake = 12;
  for (int i = 0; i < 46; i++) {
    float a = frand(0, 2 * PI), v = frand(0.4f, 2.4f);
    addBit(cx, cy, cosf(a) * v, sinf(a) * v, (int)frand(18, 42), 0);
  }
  if (gScore > gBest) {
    gBest = gScore;
    gNewBest = true;
    prefs.putUShort("best", gBest);
  }
}

void gameStep(uint32_t now) {
  float dt = min(3.0f, (now - gLast) / 33.0f);
  gLast = now;
  bool play = gState == G_PLAY;
  float scroll = play ? gSpeed * dt : 0;

  for (auto &d : dust) {   // star field, nearer specks faster
    d.y += (play ? scroll : 0.15f * dt) * d.k * 1.6f;
    if (d.y > ART_H) d = {frand(0, ART_W), -1, frand(0.2f, 1)};
  }

  float cx = shipX + sinf(shipAng) * 5, cy = SHIP_Y - cosf(shipAng) * 5;   // middle of the rocket
  if (play) {
    gSpeed = min(2.5f, 1.15f + gScore * 0.03f);
    shipX += shipDir * gSpeed * 0.85f * dt;
    if (shipX < 4) { shipX = 4; shipDir = 1; }
    if (shipX > ART_W - 4) { shipX = ART_W - 4; shipDir = -1; }
    gToNext -= scroll;
    if (gToNext <= 0) { spawnRock(); gToNext = max(15.0f, 32 - gScore * 0.5f) + frand(0, 8); }
  }
  float lean = gState == G_READY ? 0 : shipDir * 0.5f;
  shipAng += (lean - shipAng) * min(1.0f, 0.3f * dt);

  for (auto &k : rocks) {
    if (!k.live) continue;
    k.y += scroll;
    if (play) {
      float dx = k.x - cx, dy = k.y - cy, reach = k.r + SHIP_R - 0.6f;
      if (dx * dx + dy * dy < reach * reach) { crash(now, cx, cy); play = false; }
    }
    if (!k.passed && k.y - k.r > SHIP_Y + 4) { k.passed = true; if (play) gScore++; }
    if (k.y - k.r > ART_H) k.live = false;
  }
  for (auto &g : gems) {
    if (!g.live) continue;
    g.y += scroll;
    float dx = g.x - cx, dy = g.y - cy;
    if (play && dx * dx + dy * dy < 30) {
      g.live = false;
      gScore += 3;
      for (int i = 0; i < 14; i++) {
        float a = frand(0, 2 * PI), v = frand(0.3f, 1.3f);
        addBit(g.x, g.y, cosf(a) * v, sinf(a) * v, (int)frand(10, 20), 1);
      }
    }
    if (g.y > ART_H + 4) g.live = false;
  }

  if (gState != G_DEAD)   // exhaust out of the nozzle
    for (int i = 0; i < 2; i++) {
      float s = sinf(shipAng), c = cosf(shipAng);
      addBit(shipX - s * 4 + frand(-0.8f, 0.8f), SHIP_Y + c * 4, -s * 0.7f + frand(-0.25f, 0.25f),
             c * 0.7f + scroll / max(dt, 0.01f) + frand(0, 0.4f), (int)frand(8, 15), 0);
    }
  for (auto &b : bits) {
    if (b.life <= 0) continue;
    b.x += b.vx * dt;
    b.y += b.vy * dt;
    b.vx *= 0.97f;
    b.vy *= 0.97f;
    b.life -= max(1, (int)lroundf(dt));
  }
  if (gShake > 0) gShake--;
}

void drawRock(const Rock &k) {
  int R = (int)ceilf(k.r);
  float ox = k.r * (k.crater & 1 ? 0.3f : -0.35f), oy = k.r * (k.crater & 2 ? 0.25f : -0.2f), cr = k.r * 0.34f;
  for (int dy = -R; dy <= R; dy++)
    for (int dx = -R; dx <= R; dx++) {
      float d2 = dx * dx + dy * dy;
      if (d2 > k.r * k.r) continue;
      float lit = (-dx * 0.6f - dy * 0.75f) / k.r;   // light from the top left
      int lv = lit > 0.45f ? 3 : lit > 0 ? 2 : lit > -0.5f ? 1 : 0;
      if (d2 > (k.r - 1) * (k.r - 1)) lv = min(lv, 1);   // dark rim
      float ex = dx - ox, ey = dy - oy;
      if (ex * ex + ey * ey < cr * cr) lv = max(0, lv - 1);   // a crater
      artPx((int)lroundf(k.x) + dx, (int)lroundf(k.y) + dy, ROCK_INK[lv]);
    }
}

void drawGameScreen(uint32_t now) {
  gameStep(now);
  fb = gfx->getFramebuffer();
  artOX = gShake ? (int)frand(-2, 2.99f) : 0;
  artOY = gShake ? (int)frand(-2, 2.99f) : 0;

  drawSky();
  for (auto &d : dust) artPx((int)d.x, (int)d.y, d.k > 0.7f ? SPARK_INK[2] : d.k > 0.45f ? rgb(168, 160, 224) : rgb(120, 104, 190));
  for (auto &g : gems) if (g.live) sparkle((int)g.x, (int)g.y, 2 + (now / 150) % 2);
  for (auto &k : rocks) if (k.live) drawRock(k);
  for (auto &b : bits) {
    if (b.life <= 0) continue;
    int lv = 4 * b.life / b.full;   // fades as it cools
    artPx((int)lroundf(b.x), (int)lroundf(b.y), b.kind ? SPARK_INK[min(2, lv)] : FIRE_INK[lv]);
  }
  if (gState != G_DEAD) {
    drawSprite((now / 70) & 1 ? SPR_FIRE1 : SPR_FIRE2, SPR_FIRE1_W, SPR_FIRE1_H, SPR_FIRE1_H, shipX, SHIP_Y, shipAng);
    drawSprite(SPR_ROCKET, SPR_ROCKET_W, SPR_ROCKET_H, 0, shipX, SHIP_Y, shipAng);
  }
  artOX = artOY = 0;

  char buf[24];
  bool blink = (now / 450) % 2;
  if (gState == G_READY) {
    centeredShadow(58, 3, C_WHITE, "LIFTOFF");
    pixelBar((SCREEN_W - 8 * CELL + 1) / 2, 88, 8, C_ACCENT);
    if (blink) centeredShadow(104, 2, C_WHITE, "TAP TO LAUNCH");
    centeredShadow(130, 1, C_LILAC, "TAP TO TURN THE ROCKET");
    centeredShadow(142, 1, C_LILAC, "DODGE ROCKS. GRAB STARS.");
    snprintf(buf, sizeof buf, "BEST %d", gBest);
    centeredShadow(164, 1, C_GRAY, buf);
  } else {
    snprintf(buf, sizeof buf, "%d", gScore);
    if (gState == G_PLAY || now - gDeadAt < 600) centeredShadow(20, 3, C_WHITE, buf);
  }
  if (gState == G_DEAD && now - gDeadAt >= 600) {
    centeredShadow(92, 3, C_WHITE, "GAME OVER");
    snprintf(buf, sizeof buf, "SCORE %d", gScore);
    centeredShadow(130, 2, C_WHITE, buf);
    if (gNewBest) { if (blink) centeredShadow(154, 2, C_ACCENT, "NEW BEST!"); }
    else { snprintf(buf, sizeof buf, "BEST %d", gBest); centeredShadow(154, 2, C_LILAC, buf); }
    if (now - gDeadAt > RETRY_MS && blink) centeredShadow(186, 1, C_LILAC, "TAP TO RETRY");
  }
  batteryIcon();
}

// ---------------- Switching screens ----------------
// The camera pans up into space behind a rocket lifting off (or back down). Needs a spare frame in PSRAM.
const uint32_t PAN_MS = 700;
uint32_t panStart = 0;
uint16_t *panBuf = nullptr;
const uint8_t SCREENS = 4;
uint8_t screen = 0, prevScreen = 0;

void drawScreen(uint8_t s, uint32_t now) {
  if (s == 0) drawIpomScreen(now);
  else if (s == 1) drawQrScreen(now);
  else if (s == 2) drawGithubScreen(now);
  else drawGameScreen(now);
}

void drawPan(uint32_t now, float p) {
  const int W = SCREEN_W, H = SCREEN_H, BYTES = sizeof(uint16_t);
  float e = p * p * (3 - 2 * p);
  int off = (int)(H * e), keep = H - off;
  bool up = screen != 0;                   // onwards climbs into space, back to the start comes down
  bool launch = prevScreen == 0 && screen == 1;
  fb = gfx->getFramebuffer();
  padEmpty = launch;                       // the IPOM screen's rocket is the one taking off
  drawScreen(prevScreen, now);             // the one leaving
  memcpy(panBuf, fb, W * H * BYTES);
  drawScreen(screen, now);                 // the one arriving
  padEmpty = false;
  if (up) {   // leaving slides down, arriving comes in from the top
    memmove(fb, fb + keep * W, off * W * BYTES);
    memcpy(fb + off * W, panBuf, keep * W * BYTES);
  }
  if (launch) {
    float y = ART_H + 14 - (ART_H + 30) * p * p;   // the rocket climbs past the camera
    drawSprite((now / 80) & 1 ? SPR_FIRE1 : SPR_FIRE2, SPR_FIRE1_W, SPR_FIRE1_H, SPR_FIRE1_H, ART_W / 2.0f, y, 0);
    drawSprite(SPR_ROCKET, SPR_ROCKET_W, SPR_ROCKET_H, 0, ART_W / 2.0f, y, 0);
  }
  if (!up) {  // leaving slides up, arriving comes in from below
    memmove(fb + keep * W, fb, off * W * BYTES);
    memcpy(fb, panBuf + off * W, keep * W * BYTES);
  }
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
volatile bool touchDown = false;   // set the moment a touch starts: the game can't wait for the lift

void IRAM_ATTR onTouch() {
  uint32_t t = millis();
  if (!touchFirst) { touchFirst = t | 1; touchDown = true; }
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
uint8_t brightIdx = 1;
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

  prefs.begin("ipom", false);
  gBest = prefs.getUShort("best", 0);

  analogReadResolution(12);
  readBattery();
  randomSeed(esp_random());
  panBuf = (uint16_t *)ps_malloc(SCREEN_W * SCREEN_H * sizeof(uint16_t));   // no PSRAM: switch without the pan
#if USE_TOUCH
  touchBegin();
#endif

  // draw the first frame before the backlight comes on, so no garbage flashes
  drawIpomScreen(millis());
  gfx->flush();
  pinMode(PIN_LCD_BL, OUTPUT);
  setBacklight(BRIGHTNESS[brightIdx]);

  lastInput = lastBatt = startedAt = millis();
  panStart = startedAt - PAN_MS;   // no pan on the first screen
}

void nextScreen() {
  prevScreen = screen;
  screen = (screen + 1) % SCREENS;
  panStart = millis();
  typeStart = panStart + (panBuf ? PAN_MS : 0);   // start the typing and the landing over, after the pan
  ghStart = typeStart;
  if (screen == 3) gameReset(panStart);
#if USE_TOUCH
  touchDown = false;
#endif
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
  if (b == 1) {
    // Pressing KEY can knock the screen's controller into a garbled state (the button sits
    // right by the display's ribbon), so set the panel up again before moving on (about a tenth of a second).
    panel->begin(GFX_SKIP_DATABUS_BEGIN);
    nextScreen();
  }
#if USE_TOUCH
  // the chip can pulse once while starting up, so ignore the first half second
  if (screen == 3) {   // in the game a touch steers, the moment it lands
    if (touchDown) {
      touchDown = false;
      lastInput = now;
      if (now - startedAt > 500) gameTap(now);
    }
    pollTap();
  } else if (pollTap() && now - startedAt > 500) {
    lastInput = now;
    nextScreen();
  }
#endif
  if (AUTO_SLEEP_MS && now - lastInput > AUTO_SLEEP_MS) goToSleep();

  if (now - lastBatt > 5000) {
    readBattery();
    lastBatt = now;
  }

  if (panBuf && now - panStart < PAN_MS) drawPan(now, (now - panStart) / (float)PAN_MS);
  else drawScreen(screen, now);
  gfx->flush();

  uint32_t spent = millis() - now;   // ~30 fps cap
  if (spent < 33) delay(33 - spent);
}
