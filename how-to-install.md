# C++-based Arduino sketch; the production firmware is built by `firmware/build.sh` or `firmware/build.bat`.
# Do not upload the raw firmware .ino directly: the build scripts stage the XPT2046 driver and apply board pins.
## Required libraries
- TFT_eSPI
- XPT2046_Touchscreen
- ArduinoJson 7.4.2
- ESP32 Arduino core

## Build (2.4-inch resistive CYD / ESP32-2432S024R)

Install Arduino CLI and Python 3, then set the key in `firmware/CYD-AI-Chat-ST7789/secrets.h` (copy `secrets.h.example` first). Run one of:

```sh
cd firmware
./build.sh ili9341
```

On Windows:

```bat
cd firmware
build.bat ili9341
```

Use `ili9341n` or `st7789` instead if that matches the display controller. The scripts build the XPT2046 implementation on shared HSPI: SCLK 14, MISO 12, MOSI 13, touch CS 33, IRQ 36. They produce `firmware/CYD-AI-Chat-ST7789-merged.bin`, to flash at address `0x0`.

## TLS

The staged firmware uses ESP-IDF's certificate bundle through `WiFiClientSecure::setCACertBundle`; it does not disable certificate verification. Use an ESP32 Arduino core with certificate bundle support enabled.
