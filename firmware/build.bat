@echo off
setlocal EnableExtensions EnableDelayedExpansion
cd /d "%~dp0"

rem Build for ESP32-2432S024R (2.4-inch resistive CYD).
rem Shared HSPI: SCLK14/MISO12/MOSI13; touch CS33, active-low IRQ36.
where arduino-cli >nul 2>nul || (echo arduino-cli is required. Install it and add it to PATH.& exit /b 1)
where py >nul 2>nul || (echo Python 3 is required.& exit /b 1)

set "DRV=%~1"
if not defined DRV set "DRV=ili9341"
set "DRVFLAGS=-DILI9341_2_DRIVER=1 -DTFT_INVERSION_ON=1 -DCYD_INVERT=true"
if /i "!DRV!"=="ili9341n" set "DRVFLAGS=-DILI9341_2_DRIVER=1 -DCYD_INVERT=false"
if /i "!DRV!"=="st7789" set "DRVFLAGS=-DST7789_DRIVER=1 -DTFT_RGB_ORDER=TFT_BGR -DTFT_INVERSION_ON=1 -DCYD_INVERT=true"
if /i not "!DRV!"=="ili9341" if /i not "!DRV!"=="ili9341n" if /i not "!DRV!"=="st7789" (
  echo Usage: build.bat [ili9341^|ili9341n^|st7789]
  exit /b 2
)

if not exist "CYD-AI-Chat-ST7789\secrets.h" (
  copy /y "CYD-AI-Chat-ST7789\secrets.h.example" "CYD-AI-Chat-ST7789\secrets.h" >nul
  set /p "KEY=Enter OpenRouter API key, starts with sk-or-v1-: "
  if not defined KEY (echo API key cannot be empty.& del "CYD-AI-Chat-ST7789\secrets.h"& exit /b 1)
  > "CYD-AI-Chat-ST7789\secrets.h" echo #pragma once
  >> "CYD-AI-Chat-ST7789\secrets.h" echo #define OPENROUTER_API_KEY "!KEY!"
)

call arduino-cli core update-index || goto :fail
call arduino-cli core install esp32:esp32 || goto :fail
call arduino-cli lib install TFT_eSPI XPT2046_Touchscreen "ArduinoJson@7.4.2" NTPClient || goto :fail

if exist build-src rmdir /s /q build-src
mkdir "build-src\CYD-AI-Chat-ST7789"
py -3 patch_touch.py "CYD-AI-Chat-ST7789\CYD-AI-Chat-ST7789.ino" "build-src\CYD-AI-Chat-ST7789\CYD-AI-Chat-ST7789.ino" || goto :fail
copy /y "CYD-AI-Chat-ST7789\secrets.h" "build-src\CYD-AI-Chat-ST7789\secrets.h" >nul

set "FLAGS=-DUSER_SETUP_LOADED=1 !DRVFLAGS! -DTFT_WIDTH=240 -DTFT_HEIGHT=320 -DTFT_MISO=12 -DTFT_MOSI=13 -DTFT_SCLK=14 -DTFT_CS=15 -DTFT_DC=2 -DTFT_RST=-1 -DTFT_BL=27 -DTFT_BACKLIGHT_ON=HIGH -DLOAD_GLCD=1 -DLOAD_FONT2=1 -DLOAD_FONT4=1 -DLOAD_FONT6=1 -DLOAD_FONT7=1 -DLOAD_FONT8=1 -DLOAD_GFXFF=1 -DSMOOTH_FONT=1 -DSPI_FREQUENCY=40000000 -DSPI_READ_FREQUENCY=20000000 -DUSE_HSPI_PORT=1"
call arduino-cli compile --jobs 0 --fqbn esp32:esp32:esp32:PartitionScheme=huge_app --build-property "build.extra_flags=!FLAGS!" --build-path "%TEMP%\cyd-build" --output-dir out "build-src\CYD-AI-Chat-ST7789" || goto :fail
copy /y "out\CYD-AI-Chat-ST7789.ino.merged.bin" "CYD-AI-Chat-ST7789-merged.bin" >nul
echo DONE: %~dp0CYD-AI-Chat-ST7789-merged.bin (flash at address 0x0)
exit /b 0

:fail
echo BUILD FAILED
exit /b 1
