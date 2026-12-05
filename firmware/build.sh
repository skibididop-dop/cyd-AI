#!/bin/sh
# Builds firmware for ESP32-2432S024R (2.4" CYD, resistive).
# Usage: ./build.sh [ili9341 (default) | ili9341n (no inversion) | st7789]
# TFT_eSPI is configured via flags (USER_SETUP_LOADED), no library edits needed.
# Board facts: display on HSPI (MISO12 MOSI13 SCLK14 CS15 DC2), backlight GPIO27,
# XPT2046 touch on the SAME bus with CS33.
cd "$(dirname "$0")"
DRV="${1:-ili9341}"
case "$DRV" in
  st7789)   DRVFLAGS="-DST7789_DRIVER=1 -DTFT_RGB_ORDER=TFT_BGR -DTFT_INVERSION_ON=1 -DCYD_INVERT=true" ;;
  ili9341n) DRVFLAGS="-DILI9341_2_DRIVER=1 -DCYD_INVERT=false" ;;
  *)        DRVFLAGS="-DILI9341_2_DRIVER=1 -DTFT_INVERSION_ON=1 -DCYD_INVERT=true" ;;  # as in bmorcelli/Launcher CYD-2432S024R.ini
esac
FLAGS="-DUSER_SETUP_LOADED=1 $DRVFLAGS -DTFT_WIDTH=240 -DTFT_HEIGHT=320 \
-DTFT_MISO=12 -DTFT_MOSI=13 -DTFT_SCLK=14 -DTFT_CS=15 -DTFT_DC=2 -DTFT_RST=-1 -DTFT_BL=27 -DTFT_BACKLIGHT_ON=HIGH \
-DTOUCH_CS=33 -DSPI_TOUCH_FREQUENCY=2500000 \
-DLOAD_GLCD=1 -DLOAD_FONT2=1 -DLOAD_FONT4=1 -DLOAD_FONT6=1 -DLOAD_FONT7=1 -DLOAD_FONT8=1 -DLOAD_GFXFF=1 -DSMOOTH_FONT=1 \
-DSPI_FREQUENCY=40000000 -DSPI_READ_FREQUENCY=20000000 -DUSE_HSPI_PORT=1"
arduino-cli compile --fqbn esp32:esp32:esp32:PartitionScheme=huge_app \
  --build-property "build.extra_flags=$FLAGS" --build-path build \
  --output-dir out CYD-AI-Chat-ST7789
