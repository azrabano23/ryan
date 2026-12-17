# ryan

for ryan. we'll always be bullish on you.

## buttons

| button | tap | hold 1s |
|---|---|---|
| key | next screen / wake up | – |
| boot | brightness | turn off |

tapping the screen also goes to the next screen.

screens: ipom → qr code → github streak → liftoff (the game: tap to turn the rocket, dodge rocks, grab stars. press key to leave).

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
5. open `ipom_keychain/ipom_keychain.ino` (keep the folder together: it needs `qr_art.h` and `github_data.h`)
6. set these in tools:
   - board: esp32s3 dev module
   - usb cdc on boot: enabled
   - flash: 16mb
   - psram: opi psram
7. plug it in, pick the port, hit upload

built and tested with esp32 core 4.0.0 and GFX Library 1.7.0.

if the port isn't there, it's asleep: press key first. if the upload fails, just try again. still failing: hold boot, tap the reset button on the side, let go of boot, then upload.

open `preview.html` in a browser to mess with the look without the board (it loads `art/qr_art.js` and `art/github_data.js`). click or space = tap.

## how the code is laid out

everything is in `ipom_keychain/ipom_keychain.ino`, top to bottom:

- settings, pins, colours
- art helpers: the picture is drawn into an 85x160 grid of 2x2 "art pixels" (`artPx`, `drawSprite`, `drawSky`, `drawMars`), then pushed to the screen in one go
- one `drawXScreen(now)` per screen: `drawIpomScreen`, `drawQrScreen`, `drawGithubScreen`, `drawGameScreen`
- the game (`gameReset`, `gameTap`, `gameStep`)
- screen switching, buttons, touch, sleep, `setup()`, `loop()`

to add your own screen: write `void drawMyScreen(uint32_t now)`, add it to `drawScreen()`, and bump `SCREENS`. touch only says *that* it was tapped, not where.

## the qr screen

`make_art.py` draws the space screen (violet nebula, every frame of mars turning, the qr code's bits, the rocket and astronaut sprites) and writes `ipom_keychain/qr_art.h` for the board and `art/qr_art.js` for `preview.html` (keep that file next to it when publishing):

```
pip install pillow numpy
python3 make_art.py "https://ryanrana.com"
```

colours and sizes are at the top of the script. scan a new one with a phone before flashing. a bare domain is encoded in capitals (`HTTPS://RYANRANA.COM`) so the code is smaller and leaves more art showing. it points straight at the site (no redirect service, nothing to sign up for).

## github screen

a snapshot of github.com/RyanRana. to refresh it (needs the github cli, signed in):

```
python3 make_github.py RyanRana
```

then upload again.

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
