# Brief: UI for the "IPOM" keychain (2 screens, ESP32-S3)

You can paste this whole brief into an AI coding assistant or work from it yourself. Attach `ipom_keychain.ino` and `preview.html` with it. They are a working first draft you can start from or replace.

---

## What this is

This is a gift: a small screen worn on the belt loop. It hangs from a retractable reel clipped to the pants. **IPOM** stands for **"in pursuit of motion"**. It's the owner's personal brand, and his site is **ryanrana.com**.

He has a **dark, minimal, slightly edgy style**: think streetwear or motion-graphics, not cute. No cartoons, mascots or pastel colors. Don't use any copyrighted characters or logos.

**Deadline:** it needs to be flashed onto 2 boards by **Wednesday Dec 16, evening**. Please send the final code by **Wednesday afternoon**. Make it simple and reliable rather than ambitious. It has to compile on the first try.

## Hardware (exact)

- **Board:** LilyGO **T-Display-S3, Touch version**. ESP32-S3R8, 16MB flash, 8MB OPI PSRAM.
- **Screen:** 1.9" IPS, **170 × 320**, ST7789V driver, on an **8-bit parallel (i8080) bus** (not SPI).
- **Battery:** 150mAh LiPo plugged into the board. **Battery life matters a lot**, so keep power use low.
- **Two physical buttons** next to the USB-C port:
  - **BOOT** = GPIO0
  - **KEY** = GPIO14
  - Both are active LOW, so use `INPUT_PULLUP`.
- **Mounting:** the back is covered in black tape. Only the screen and the two buttons are reachable. The USB-C port is at one end and the tether loop at the other. **It hangs vertically**, USB-C end up or down.

### Pins

| Function | GPIO |
|---|---|
| POWER_ON (**must be HIGH** or the screen stays dark on battery) | 15 |
| Backlight (PWM, use `analogWrite`) | 38 |
| LCD RST | 5 |
| LCD CS | 6 |
| LCD DC | 7 |
| LCD WR | 8 |
| LCD RD | 9 |
| LCD D0–D7 | 39, 40, 41, 42, 45, 46, 47, 48 |
| Battery ADC (board halves the voltage, so multiply by 2) | 4 |
| BOOT button | 0 |
| KEY button | 14 |
| Touch I2C SDA / SCL (optional, CST816 chip, check against LilyGO's pin_config.h) | 18 / 17 |
| Touch INT / RST (optional) | 16 / 21 |

## Software setup that already works

- **Arduino IDE.** Board package: "esp32 by Espressif".
- **Board settings:**
  - Board: **ESP32S3 Dev Module**
  - USB CDC On Boot: **Enabled**
  - Flash Size: **16MB**
  - PSRAM: **OPI PSRAM**
- **Library:** **"GFX Library for Arduino"** by moononournation (Arduino_GFX).
- **Display init known to work:**

```cpp
Arduino_DataBus *bus = new Arduino_ESP32PAR8Q(
    7 /*DC*/, 6 /*CS*/, 8 /*WR*/, 9 /*RD*/,
    39, 40, 41, 42, 45, 46, 47, 48 /*D0..D7*/);
Arduino_ST7789 *panel = new Arduino_ST7789(
    bus, 5 /*RST*/, 1 /*rotation: landscape*/, true /*IPS*/,
    170, 320, 35, 0, 35, 0);
Arduino_Canvas *gfx = new Arduino_Canvas(320, 170, panel); // off-screen buffer, call gfx->flush()
```

For portrait, use rotation `0` and `Arduino_Canvas(170, 320, panel)`.

- **Avoid the `qrcode.h` Arduino library.** It clashes with the ESP32 core. The QR is already pre-generated as a 25×25 grid of `'1'`/`'0'` strings in the draft sketch, and it has been tested to scan to `https://ryanrana.com`. Draw it as filled squares. To regenerate it, run `python3 make_qr.py "https://ryanrana.com"`.

## Screens (required)

There are exactly **two screens**. The **KEY** button switches between them.

### Screen 1: IPOM

- Big, bold **"IPOM"** wordmark. It should feel fast, like it's moving forward: italic, leaning, heavy.
- Tagline: **"IN PURSUIT OF MOTION"**, small, all caps, gray.
- Subtle animation that suggests motion. For example:
  - speed lines or streaks sliding past
  - an occasional quick glitch
  - a scanline

  Keep it subtle and classy, not busy.
- Small battery indicator in a corner.

### Screen 2: QR code

- A QR code to **https://ryanrana.com**, **big enough to scan from a phone at arm's length**.
- Draw it on a **white square with at least a 2-module quiet zone**. Dark modules go on light, never inverted, or many phones won't scan it.
- At 25 modules, use 5px per module (125px plus the quiet zone). Use 6px if it fits in portrait.
- A small label: "SCAN" and/or "ryanrana.com".
- This screen can be static. Draw it once and don't redraw every frame, to save battery.

## Visual style

- **Palette:**
  - pure black background
  - off-white `#ECECEC`
  - mid gray `#6E6E6E`
  - dim gray `#2D2D2D`
  - **one** accent: red `#E61E2D`, used sparingly
- Built-in fonts are fine. Custom shapes (like slanted bars for the letters) look more premium than the default 5×7 font scaled up.
- **Orientation decision:** the draft is **landscape**, so the text reads sideways while it hangs. A **portrait** layout (170 wide × 320 tall) reads upright on the belt and might look better. **Pick one and say which.** Portrait is preferred if it still looks good.
  - If portrait: the tether loop is at the end *opposite* USB-C and clips to the reel, so it hangs with the **USB-C end pointing down**. Text must read upright that way. Rotation 0 or 2 depends on the board, so test it and make it flippable with one `#define`.

## Buttons and power behavior (required)

| Input | Action |
|---|---|
| KEY short press | switch screen |
| KEY while asleep | wake up (deep-sleep wake on GPIO14) |
| BOOT short press | cycle brightness (e.g. 50 / 130 / 255) |
| BOOT hold 1 s | screen off now (go to deep sleep) |
| no input for **45 s** | auto screen off (deep sleep) |

Power requirements:

- `setCpuFrequencyMhz(80)`
- Cap the frame rate at about 30 fps
- Read the battery only every few seconds

**Deep sleep must:**

1. turn the backlight off
2. call `panel->displayOff()`
3. set **GPIO15 LOW**
4. wait for both buttons to be released
5. enable `esp_sleep_enable_ext0_wakeup(GPIO14, 0)` with `rtc_gpio_pullup_en`
6. on boot, call `rtc_gpio_deinit(GPIO14)`

The KEY press that wakes it must **not** also switch the screen.

A short "switch off" animation before sleeping is a nice touch. The draft has an old-TV collapse.

Touch is **optional**. Buttons are required. If you add tap or swipe to switch screens, it must not break the buttons or battery life. If you're unsure, skip touch.

## Battery reading

```cpp
mv = analogReadMilliVolts(4) * 2;   // average ~8 samples
```

Treat **> 4350 mV as "on USB / charging"**. Map 3300–4200 mV to 0–100% using a LiPo curve. Show the battery icon in red under 20%.

## Deliverables

1. **One `.ino` file** that compiles with only the library above. No other dependencies.
2. All settings at the top as constants:
   - orientation
   - auto-sleep time
   - brightness levels
   - accent color
3. *(Nice to have)* an updated `preview.html` that mirrors the design in a browser, so the look can be checked without the board.
4. A short note on what changed versus the draft, and whether you picked portrait or landscape.

## Testing checklist

- [ ] Compiles in Arduino IDE with the settings above
- [ ] Both screens show; KEY switches between them
- [ ] QR scans to ryanrana.com from a phone camera on the real screen
- [ ] BOOT changes brightness; holding BOOT turns it off; KEY wakes it
- [ ] Auto-off after 45 s works **on battery** (USB unplugged)
- [ ] Screen lights up on battery (GPIO15 HIGH)

If upload fails, hold **BOOT**, tap the side **RST** button, release BOOT, then upload again.
