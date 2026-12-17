# ipom

in pursuit of motion. a tiny screen on your belt loop.

two screens: the ipom logo over a pixel network, and a pixel mars qr code to ryanrana.com.

## buttons

| button | tap | hold 1s |
|---|---|---|
| key | switch screen / wake up | – |
| boot | brightness | turn off |

tapping the screen also switches screens.

it turns itself off after 45s. press key to wake it.

## settings

at the top of the sketch:

- `FLIP`: set to 1 if the screen reads upside down
- `USE_TOUCH`: set to 0 for buttons only
- `BACKLIGHT_PULSE`: set to 1 if boot doesn't visibly change brightness
- `AUTO_SLEEP_MS`, `BRIGHTNESS`, `ACCENT_RGB`

## charging

plug usb-c into the end. a red light means it's charging. takes about 30 min.

a full charge is about 1.5 hrs with the screen on nonstop, or a few days of normal use.

## changing the ui

1. install arduino ide 2
2. in settings → additional boards manager urls, add:
   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`
3. boards manager: install **esp32 by espressif**
4. library manager: install **GFX Library for Arduino** (moononournation)
5. open `ipom_keychain/ipom_keychain.ino` (keep `qr_art.h` next to it)
6. set these in tools:
   - board: esp32s3 dev module
   - usb cdc on boot: enabled
   - flash: 16mb
   - psram: opi psram
7. plug it in, pick the port, hit upload

if the upload fails: hold boot, tap the reset button on the side, let go of boot, then upload again.

open `preview.html` in a browser to mess with the look without the board.

## the qr screen

`make_art.py` pixelates a painting of mars, builds the qr code out of the same pixels, and writes `ipom_keychain/qr_art.h` for the board and `art/qr_art.js` for the preview:

```
pip install pillow
python3 make_art.py "https://ryanrana.com"
```

colours are at the top of the script. scan a new one with a phone before flashing. the code points straight at the link (no redirect service, nothing to sign up for), so it works as long as the site is up.

the painting is étienne trouvelot's *the planet mars* (observed 1877, published 1881-82), [via wikimedia commons](https://commons.wikimedia.org/wiki/File:%C3%89tienne_L%C3%A9opold_Trouvelot,_%E2%80%9CThe_Planet_Mars,_from_The_Trouvelot_Astronomical_Drawings%E2%80%9D_2006_48_8v1.jpg) (cc0).

## pushing changes

```
git clone https://github.com/azrabano23/ryan
# edit, then:
git add -A && git commit -m "what you changed" && git push
```

no write access? fork it and open a pr.

## hardware

- lilygo t-display-s3 (touch), esp32-s3, 170x320 screen
- 150mah lipo, 1.25mm plug
- tether tab + retractable reel

`ui-brief.md` has the full specs: pins, colors and power rules.
