#!/bin/sh
# Build firmware for ESP32-2432S024R (2.4-inch CYD, resistive).
# The touch controller shares HSPI with the display: SCLK14/MISO12/MOSI13, CS33, IRQ36.
set -eu
cd "$(dirname "$0")"

command -v arduino-cli >/dev/null 2>&1 || { echo "arduino-cli is required" >&2; exit 1; }
command -v python3 >/dev/null 2>&1 || { echo "python3 is required to stage the touch-enabled sketch" >&2; exit 1; }

DRV="${1:-ili9341}"
case "$DRV" in
  st7789)   DRVFLAGS="-DST7789_DRIVER=1 -DTFT_RGB_ORDER=TFT_BGR -DTFT_INVERSION_ON=1 -DCYD_INVERT=true" ;;
  ili9341n) DRVFLAGS="-DILI9341_2_DRIVER=1 -DCYD_INVERT=false" ;;
  ili9341)  DRVFLAGS="-DILI9341_2_DRIVER=1 -DTFT_INVERSION_ON=1 -DCYD_INVERT=true" ;;
  *) echo "Usage: $0 [ili9341|ili9341n|st7789]" >&2; exit 2 ;;
esac

arduino-cli core update-index
arduino-cli core install esp32:esp32
arduino-cli lib install TFT_eSPI XPT2046_Touchscreen "ArduinoJson@7.4.2" NTPClient

if [ ! -f CYD-AI-Chat-ST7789/secrets.h ]; then
  echo "Create firmware/CYD-AI-Chat-ST7789/secrets.h from secrets.h.example before building."
  exit 1
fi

STAGE="build-src/CYD-AI-Chat-ST7789"
rm -rf build-src
mkdir -p "$STAGE"
python3 patch_touch.py CYD-AI-Chat-ST7789/CYD-AI-Chat-ST7789.ino "$STAGE/CYD-AI-Chat-ST7789.ino"
cp CYD-AI-Chat-ST7789/secrets.h "$STAGE/secrets.h"

FLAGS="-DUSER_SETUP_LOADED=1 $DRVFLAGS -DTFT_WIDTH=240 -DTFT_HEIGHT=320 \
-DTFT_MISO=12 -DTFT_MOSI=13 -DTFT_SCLK=14 -DTFT_CS=15 -DTFT_DC=2 -DTFT_RST=-1 -DTFT_BL=27 -DTFT_BACKLIGHT_ON=HIGH \
-DLOAD_GLCD=1 -DLOAD_FONT2=1 -DLOAD_FONT4=1 -DLOAD_FONT6=1 -DLOAD_FONT7=1 -DLOAD_FONT8=1 -DLOAD_GFXFF=1 -DSMOOTH_FONT=1 \
-DSPI_FREQUENCY=40000000 -DSPI_READ_FREQUENCY=20000000 -DUSE_HSPI_PORT=1"

arduino-cli compile --fqbn esp32:esp32:esp32:PartitionScheme=huge_app \
  --build-property "build.extra_flags=$FLAGS" --build-path build --output-dir out "$STAGE"
cp out/CYD-AI-Chat-ST7789.ino.merged.bin CYD-AI-Chat-ST7789-merged.bin
echo "DONE: $PWD/CYD-AI-Chat-ST7789-merged.bin (flash at address 0x0)"
