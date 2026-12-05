#!/usr/bin/env python3
"""Stage the current firmware with XPT2046_Touchscreen on the 2.4-inch CYD bus."""
from pathlib import Path
import sys

if len(sys.argv) != 3:
    raise SystemExit("usage: patch_touch.py INPUT.ino OUTPUT.ino")

source = Path(sys.argv[1]).read_text(encoding="utf-8")

old_includes = "#include <TFT_eSPI.h>\n#include <SPI.h>"
new_includes = "#include <TFT_eSPI.h>\n#include <XPT2046_Touchscreen.h>\n#include <SPI.h>"
if source.count(old_includes) != 1:
    raise SystemExit("Could not find expected include block; firmware source may have changed.")
source = source.replace(old_includes, new_includes, 1)

old_touch = '''// ESP32-2432S024R: the XPT2046 touch controller shares the display SPI bus (MOSI13 MISO12 SCLK14)
// and only has its own chip select (GPIO33, TOUCH_CS) -> use TFT_eSPI's built-in touch reading,
// which handles the shared bus. Raw values only; orientation is handled by calibration.
struct TS_Point { int x, y, z; };
class XptTouch {
 public:
  void begin() {}
  bool touched() { update(); return p.z >= 350; }
  TS_Point getPoint() { if (millis() - last > 4) update(); return p; }
 private:
  TS_Point p = {0, 0, 0};
  unsigned long last = 0;
  void update() {
    last = millis();
    uint16_t z = tft.getTouchRawZ();
    p.z = z;
    if (z >= 350) {
      uint16_t x, y; tft.getTouchRaw(&x, &y);
      p.x = x; p.y = y;
    } else { p.x = p.y = 0; }
  }
};
XptTouch ts;'''
new_touch = '''// ESP32-2432S024R (2.4-inch resistive CYD): touch shares the display HSPI bus.
// SPI: SCLK=14, MISO=12, MOSI=13; touch CS=33 and active-low IRQ=36.
#define XPT2046_IRQ 36
#define XPT2046_CS  33
#define TOUCH_SCLK  14
#define TOUCH_MISO  12
#define TOUCH_MOSI  13

static SPIClass touchSPI(HSPI);
static XPT2046_Touchscreen touchController(XPT2046_CS, XPT2046_IRQ);
struct TouchPoint { int x, y, z; };
class XptTouch {
 public:
  void begin() {
    // Explicitly route this SPI host to the CYD shared display/touch bus.
    touchSPI.begin(TOUCH_SCLK, TOUCH_MISO, TOUCH_MOSI, XPT2046_CS);
    touchController.begin(touchSPI);
    touchController.setRotation(0); // Keep raw axes; application calibration handles orientation.
  }
  bool touched() { return touchController.touched(); }
  TouchPoint getPoint() {
    ::TS_Point p = touchController.getPoint();
    return {p.x, p.y, p.z};
  }
};
XptTouch ts;'''
if source.count(old_touch) != 1:
    raise SystemExit("Could not find expected TFT_eSPI touch adapter; firmware source may have changed.")
source = source.replace(old_touch, new_touch, 1)
source = source.replace("TS_Point p = ts.getPoint();", "TouchPoint p = ts.getPoint();")
source = source.replace("TS_Point d = ts.getPoint();", "TouchPoint d = ts.getPoint();")
if "tft.getTouchRaw" in source or "struct TS_Point" in source:
    raise SystemExit("TFT_eSPI touch reads or conflicting point type remain in staged source.")

Path(sys.argv[2]).parent.mkdir(parents=True, exist_ok=True)
Path(sys.argv[2]).write_text(source, encoding="utf-8", newline="\n")
