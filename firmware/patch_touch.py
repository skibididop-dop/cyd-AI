#!/usr/bin/env python3
"""Stage the CYD sketch with the XPT2046 library and verified TLS bundle."""
from pathlib import Path
import sys

if len(sys.argv) != 3:
    raise SystemExit("usage: patch_touch.py INPUT.ino OUTPUT.ino")

source = Path(sys.argv[1]).read_text(encoding="utf-8")

def replace_once(old: str, new: str, label: str) -> None:
    global source
    count = source.count(old)
    if count != 1:
        raise SystemExit(f"Expected exactly one {label}; found {count}.")
    source = source.replace(old, new, 1)

replace_once(
    "#include <TFT_eSPI.h>\n#include <SPI.h>",
    "#include <TFT_eSPI.h>\n#include <XPT2046_Touchscreen.h>\n#include <SPI.h>\n#include <esp_crt_bundle.h>",
    "include block",
)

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
new_touch = '''// 2.4-inch resistive CYD (ESP32-2432S024R): XPT2046 shares HSPI with TFT.
// TFT and touch: SCLK=14, MISO=12, MOSI=13; separate CS pins TFT=15, touch=33; IRQ=36.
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
    touchSPI.begin(TOUCH_SCLK, TOUCH_MISO, TOUCH_MOSI, XPT2046_CS);
    touchController.begin(touchSPI);
    touchController.setRotation(0); // Keep raw values; app calibration maps orientation.
  }
  bool touched() { return touchController.touched(); }
  TouchPoint getPoint() {
    ::TS_Point p = touchController.getPoint();
    return {p.x, p.y, p.z};
  }
};
XptTouch ts;'''
replace_once(old_touch, new_touch, "touch adapter")
source = source.replace("TS_Point p = ts.getPoint();", "TouchPoint p = ts.getPoint();")
source = source.replace("TS_Point d = ts.getPoint();", "TouchPoint d = ts.getPoint();")
replace_once("  client.setInsecure();", "  client.setCACertBundle(x509_crt_bundle_start);", "TLS configuration")
if "tft.getTouchRaw" in source or "struct TS_Point" in source or "setInsecure" in source:
    raise SystemExit("Unsafe/old touch or TLS code remains after staging.")

Path(sys.argv[2]).parent.mkdir(parents=True, exist_ok=True)
Path(sys.argv[2]).write_text(source, encoding="utf-8", newline="\n")
