@echo off
if not "%~1"=="run" ( cmd /k ""%~f0" run %~1" & exit /b )
setlocal enabledelayedexpansion
cd /d "%~dp0"

rem ---- 1. arduino-cli (use PATH copy, else download portable one) ----
where arduino-cli >nul 2>nul
if errorlevel 1 (
  if not exist "tools\arduino-cli.exe" (
    echo Downloading arduino-cli...
    mkdir tools 2>nul
    powershell -NoProfile -Command "Invoke-WebRequest https://downloads.arduino.cc/arduino-cli/arduino-cli_latest_Windows_64bit.zip -OutFile tools\cli.zip; Expand-Archive -Force tools\cli.zip tools; Remove-Item tools\cli.zip" || goto :fail
  )
  set "CLI=%~dp0tools\arduino-cli.exe"
) else (
  set "CLI=arduino-cli"
)

rem ---- 2. API key (secrets.h is gitignored) ----
if not exist "CYD-AI-Chat-ST7789\secrets.h" (
  set /p KEY=Enter OpenRouter API key, starts with sk-or-v1-: 
  > "CYD-AI-Chat-ST7789\secrets.h" (
    echo #pragma once
    echo #define OPENROUTER_API_KEY "!KEY!"
  )
)

rem ---- 3. core + libraries ----
call "%CLI%" core update-index || goto :fail
call "%CLI%" core install esp32:esp32 || goto :fail
call "%CLI%" lib install TFT_eSPI "ArduinoJson@7.4.2" NTPClient || goto :fail

rem ---- 4. build (TFT_eSPI configured by flags: ESP32-2432S024R pins, driver chosen by argument) ----
set "DRV=%~2"
set "DRVFLAGS=-DILI9341_2_DRIVER=1 -DTFT_INVERSION_ON=1 -DCYD_INVERT=true"
if /i "%DRV%"=="ili9341n" set "DRVFLAGS=-DILI9341_2_DRIVER=1 -DCYD_INVERT=false"
if /i "%DRV%"=="st7789" set "DRVFLAGS=-DST7789_DRIVER=1 -DTFT_RGB_ORDER=TFT_BGR -DTFT_INVERSION_ON=1 -DCYD_INVERT=true"
set FLAGS=-DUSER_SETUP_LOADED=1 %DRVFLAGS% -DTFT_WIDTH=240 -DTFT_HEIGHT=320 -DTFT_MISO=12 -DTFT_MOSI=13 -DTFT_SCLK=14 -DTFT_CS=15 -DTFT_DC=2 -DTFT_RST=-1 -DTFT_BL=27 -DTFT_BACKLIGHT_ON=HIGH -DTOUCH_CS=33 -DSPI_TOUCH_FREQUENCY=2500000 -DLOAD_GLCD=1 -DLOAD_FONT2=1 -DLOAD_FONT4=1 -DLOAD_FONT6=1 -DLOAD_FONT7=1 -DLOAD_FONT8=1 -DLOAD_GFXFF=1 -DSMOOTH_FONT=1 -DSPI_FREQUENCY=40000000 -DSPI_READ_FREQUENCY=20000000 -DUSE_HSPI_PORT=1

echo.
echo Compiling... first build takes 5-15 minutes and prints nothing, please wait.
call "%CLI%" compile --jobs 0 --fqbn esp32:esp32:esp32:PartitionScheme=huge_app --build-property "build.extra_flags=%FLAGS%" --build-path "%TEMP%\cyd-build" --output-dir out CYD-AI-Chat-ST7789 || goto :fail

copy /y "out\CYD-AI-Chat-ST7789.ino.merged.bin" "CYD-AI-Chat-ST7789-merged.bin" >nul
echo.
echo DONE: %~dp0CYD-AI-Chat-ST7789-merged.bin  (flash at address 0x0)
pause
exit /b 0

:fail
echo.
echo BUILD FAILED
pause
exit /b 1
