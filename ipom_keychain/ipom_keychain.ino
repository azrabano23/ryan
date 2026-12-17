/*
  IPOM keychain  -  "in pursuit of motion"
  ------------------------------------------------------------
  Board   : LilyGO T-Display-S3 Touch, ESP32-S3, 1.9" 170x320 screen, portrait
  Library : "GFX Library for Arduino" by moononournation (Arduino_GFX)
  Arduino : Board "ESP32S3 Dev Module", USB CDC On Boot: Enabled,
            Flash Size: 16MB, PSRAM: OPI PSRAM

  Screens
    1  IPOM wordmark over a pixel network, with motion streaks
    2  QR code -> https://ryanrana.com, built into turning pixel-art Mars (art in qr_art.h);
       a rocket lands, an astronaut walks round the planet, a moon orbits, stars twinkle

  Controls
    KEY  (GPIO14) : switch screen   |  wakes it up when the screen is off
    BOOT (GPIO0)  : brightness      |  hold 1 s = screen off now
    Tap screen    : switch screen

  The screen turns itself off after AUTO_SLEEP_MS to save battery.
*/

#include <Arduino_GFX_Library.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include "qr_art.h"   // the QR screen's pictures and sprites, made by make_art.py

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
const int NET_N = 24, NET_TOP = 26, NET_BOT = 182, NET_LINK = 46;   // LINK = how close two nodes connect
const float PULSE_SPEED = 2.5f;                                     // pixels per frame
Node nodes[NET_N];

float drift() { return (random(2) ? 1 : -1) * random(15, 50) / 100.0f; }   // slow, under a pixel a frame

void initNet() {
  for (auto &n : nodes) {
    n.x = random(0, SCREEN_W - 4);
    n.y = random(NET_TOP, NET_BOT);
    n.vx = drift();
    n.vy = drift();
  }
}

float gap(int i, int j) {
  float dx = nodes[i].x - nodes[j].x, dy = nodes[i].y - nodes[j].y;
  return sqrtf(dx * dx + dy * dy);
}

void drawNet() {
  for (auto &n : nodes) {   // bounce off the edges, so nothing ever jumps
    n.x += n.vx;
    n.y += n.vy;
    if ((n.x < 0 && n.vx < 0) || (n.x > SCREEN_W - 4 && n.vx > 0)) n.vx = -n.vx;
    if ((n.y < NET_TOP && n.vy < 0) || (n.y > NET_BOT && n.vy > 0)) n.vy = -n.vy;
  }

  // links fade in and out with distance instead of popping
  for (int i = 0; i < NET_N; i++)
    for (int j = i + 1; j < NET_N; j++) {
      float d = gap(i, j);
      if (d >= NET_LINK) continue;
      int v = 105 * min(1.0f, (NET_LINK - d) / 18);
      if (v > 12)
        gfx->drawLine((int)nodes[i].x + 1, (int)nodes[i].y + 1, (int)nodes[j].x + 1, (int)nodes[j].y + 1, rgb(v, v, v));
    }
  for (auto &n : nodes) gfx->fillRect((int)n.x, (int)n.y, 4, 4, C_NODE);

  // red signals hopping from node to node at a steady speed
  static Pulse pulses[2] = {{0, 0, 1.0f}, {0, 0, 0.5f}};
  for (auto &p : pulses) {
    p.t += PULSE_SPEED / max(1.0f, gap(p.from, p.to));
    if (p.t >= 1 || gap(p.from, p.to) >= NET_LINK) {
      p.from = (p.t >= 1 && p.to != p.from) ? p.to : random(NET_N);
      p.to = p.from;
      int first = random(NET_N);
      for (int k = 0; k < NET_N; k++) {
        int j = (first + k) % NET_N;
        if (j != p.from && gap(p.from, j) < NET_LINK) { p.to = j; break; }
      }
      p.t = 0;
    }
    const Node &a = nodes[p.from], &b = nodes[p.to];
    gfx->fillRect((int)(a.x + (b.x - a.x) * p.t), (int)(a.y + (b.y - a.y) * p.t), 4, 4, C_ACCENT);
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

void artPx(int x, int y, uint16_t c) {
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

void drawQrScreen(uint32_t now) {
  fb = gfx->getFramebuffer();
  int32_t t = now - typeStart;              // the scene starts over each time this screen opens
  for (int i = 0; i < ART_W * ART_H; i++) artPx(i % ART_W, i / ART_W, SKY_PAL[nibble(SKY_ART, i)]);
  drawStars(now);
  drawMoon(now, false);
  const uint8_t *planet = PLANET_ART[(now % TURN_MS) * PLANET_FRAMES / TURN_MS];
  for (int i = 0; i < ART_W * PLANET_H; i++) {
    uint8_t k = nibble(planet, i);
    if (k) artPx(i % ART_W, PLANET_Y + i / ART_W, PLANET_PAL[k]);
  }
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

// ---------------- Switching screens ----------------
// The camera pans up into space behind a rocket lifting off (or back down). Needs a spare frame in PSRAM.
const uint32_t PAN_MS = 700;
uint32_t panStart = 0;
uint16_t *panBuf = nullptr;
uint8_t screen = 0;

void drawScreen(uint8_t s, uint32_t now) {
  if (s == 0) drawIpomScreen(now);
  else drawQrScreen(now);
}

void drawPan(uint32_t now, float p) {
  const int W = SCREEN_W, H = SCREEN_H, BYTES = sizeof(uint16_t);
  float e = p * p * (3 - 2 * p);
  int off = (int)(H * e), keep = H - off;
  bool up = screen == 1;
  fb = gfx->getFramebuffer();
  drawScreen(screen ^ 1, now);             // the one leaving
  memcpy(panBuf, fb, W * H * BYTES);
  drawScreen(screen, now);                 // the one arriving
  if (up) {   // leaving slides down, arriving comes in from the top
    memmove(fb, fb + keep * W, off * W * BYTES);
    memcpy(fb + off * W, panBuf, keep * W * BYTES);
    float y = ART_H + 14 - (ART_H + 30) * p * p;   // the rocket climbs past the camera
    drawSprite((now / 80) & 1 ? SPR_FIRE1 : SPR_FIRE2, SPR_FIRE1_W, SPR_FIRE1_H, SPR_FIRE1_H, ART_W / 2.0f, y, 0);
    drawSprite(SPR_ROCKET, SPR_ROCKET_W, SPR_ROCKET_H, 0, ART_W / 2.0f, y, 0);
  } else {    // leaving slides up, arriving comes in from below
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

  analogReadResolution(12);
  readBattery();
  randomSeed(esp_random());
  for (auto &s : streaks) respawn(s, true);
  initNet();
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
  screen = (screen + 1) % 2;
  panStart = millis();
  typeStart = panStart + (panBuf ? PAN_MS : 0);   // start the typing and the landing over, after the pan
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
    readBattery();
    lastBatt = now;
  }

  if (panBuf && now - panStart < PAN_MS) drawPan(now, (now - panStart) / (float)PAN_MS);
  else drawScreen(screen, now);
  gfx->flush();

  uint32_t spent = millis() - now;   // ~30 fps cap
  if (spent < 33) delay(33 - spent);
}
