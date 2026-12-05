#!/bin/sh
# Build firmware for the ILI9341 panel (ESP32-2432S024R, inversion on)
exec "$(dirname "$0")/build.sh" ili9341
