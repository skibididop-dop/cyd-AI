/* =====================================================================
   CYD AI Chat  v2.0  --  ESP32-2432S028R (Cheap Yellow Display)
   ---------------------------------------------------------------------
   Yatay yapay zeka sohbet uygulamasi.
     * OpenRouter API (anahtar kodda) + kod-ici otomatik model yedekleme
     * Acilis -> WiFi tarama -> sifre (klavye) -> SOHBET
     * Telefon benzeri ekran klavyesi + Turkce karakterler
     * Yeni arayuz: avatarlar, baloncuklar, cizilmis ikonlar
     * SOHBET HAFIZASI: konusma NVS'e kaydolur, acilista devam eder
     * KISILIK (persona) secimi, PARLAKLIK ayari, RGB LED durum isigi.
   ---------------------------------------------------------------------
   ILK KURULUM: 1) Asagidaki API_KEY satirina kendi anahtarini yapistir.
                2) TFT_eSPI icindeki User_Setup.h'yi proje dosyasiyla degistir.
   KUTUPHANELER: TFT_eSPI, ArduinoJson v7
   KART: "ESP32 Dev Module"
   ===================================================================== */

#include <TFT_eSPI.h>
#include <SPI.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <time.h>
#include <vector>
#include <algorithm>

#define APP_VERSION "v2.0"


// =====================================================================
//  >>>>>  BURAYA KENDI OPENROUTER ANAHTARINI YAZ  <<<<<
// =====================================================================
#include "secrets.h"   // defines OPENROUTER_API_KEY (gitignored)
static const char* API_KEY = OPENROUTER_API_KEY;

// =====================================================================
//  MODELLER  (hepsi su an ucretsiz; biri 429 verirse kod sonrakini dener)
// =====================================================================
struct ModelOpt { const char* name; const char* slug; };
ModelOpt MODELS[] = {
  { "Gemma 4 31B",  "google/gemma-4-31b-it:free"     },
  { "Gemma 4 26B",  "google/gemma-4-26b-a4b-it:free" },
  { "GPT-OSS 120B", "openai/gpt-oss-120b:free"       },
  { "GPT-OSS 20B",  "openai/gpt-oss-20b:free"        },
  { "Kimi K2.6",    "moonshotai/kimi-k2.6:free"      },
  { "Qwen3 Coder",  "qwen/qwen3-coder:free"          },
};
const int MODEL_COUNT = sizeof(MODELS) / sizeof(MODELS[0]);

// =====================================================================
//  KISILIKLER (persona) - sistem promptu
// =====================================================================
struct Persona { const char* name; const char* prompt; };
Persona PERSONAS[] = {
  { "General",  "You are a helpful assistant. Answer clearly, correctly and concisely." },
  { "Brief", "Answer very briefly and directly. No unnecessary explanation." },
  { "Teacher", "Explain patiently and clearly like a teacher, with simple examples." },
  { "Coder",    "You are a software assistant. Give short code examples and technical explanations." },
  { "Buddy",    "Talk like a warm, witty and friendly chat buddy." },
};
const int PERSONA_COUNT = sizeof(PERSONAS) / sizeof(PERSONAS[0]);

// =====================================================================
//  DILLER  - AI bu dilde cevap verir
// =====================================================================
struct Lang { const char* name; const char* directive; };
// Index 0 = Auto (default): UI in English, AI answers in the language the user writes in.
// Index 1 = Vietnamese UI (AI also follows the user's language, Vietnamese if unclear).
// Others force the AI's reply language.
Lang LANGS[] = {
  { "Auto",       "Always reply in the same language as the user's latest message. If it is unclear, reply in English." },
  { "Tieng Viet", "Always reply in the same language as the user's latest message. If it is unclear, reply in Vietnamese." },
  { "Turkce",     "Always respond ONLY in Turkish, regardless of the user's language." },
  { "Russian",    "Always respond ONLY in Russian using Cyrillic script, regardless of the user's language." },
  { "English",    "Always respond ONLY in English, regardless of the user's language." },
};
const int LANG_COUNT = sizeof(LANGS) / sizeof(LANGS[0]);

// =====================================================================
//  GENEL AYARLAR
// =====================================================================
static const char* OPENROUTER_URL = "https://openrouter.ai/api/v1/chat/completions";
static const int   MAX_TOKENS      = 400;
static const int   API_HISTORY     = 6;
static const int   HTTP_TIMEOUT_MS = 30000;

#define TFT_INVERT_COLORS true
#define SCREEN_ROTATION   1     // ekran dikey/yarim gorunuyorsa 3, sonra 0, sonra 2 dene

// Dokunmatik kalibrasyon (yatay)
#define TOUCH_DEBUG   0
#define TOUCH_MIN_X 200
#define TOUCH_MAX_X 3900
#define TOUCH_MIN_Y 200
#define TOUCH_MAX_Y 3900

// Dokunmatik SPI (CYD sabit)
#define XPT2046_IRQ  36
#define XPT2046_MOSI 32
#define XPT2046_MISO 39
#define XPT2046_CLK  25
#define XPT2046_CS   33

// RGB LED (CYD sabit, aktif LOW)
#define LED_R 4
#define LED_G 16
#define LED_B 17

#define SCR_W 320
#define SCR_H 240

// =====================================================================
//  RENKLER (RGB565) - modern koyu tema
// =====================================================================
#define C_BG       0x0861
#define C_HEADER   0x18E3
#define C_ACCENT   0x051F
#define C_ACCENT2  0x05E8
#define C_USER_BUB 0x021F
#define C_AI_BUB   0x31A6
#define C_ERR_BUB  0x9000
#define C_TEXT     0xFFFF
#define C_DIM      0x8410
#define C_KEY      0x2945
#define C_KEY_HI   0x051F
#define C_KEY_SP   0x4208
#define C_FIELD    0x0000
#define C_SEL      0x03E0
#define C_GREEN    0x07E0
#define C_RED      0xF800

// =====================================================================
//  NESNELER
// =====================================================================
TFT_eSPI tft = TFT_eSPI();
// XPT2046 touch controller read with software ("bit-bang") SPI on its own pins (CLK25 MOSI32
// MISO39 CS33). No SPI peripheral and no IRQ pin are used, so it cannot clash with the display
// (HSPI) and does not depend on ESP32 core / library SPI quirks. Recommended by the CYD docs.
struct TS_Point { int x, y, z; };
class XptTouch {
 public:
  void begin() {
    pinMode(XPT2046_CS, OUTPUT);   digitalWrite(XPT2046_CS, HIGH);
    pinMode(XPT2046_CLK, OUTPUT);  digitalWrite(XPT2046_CLK, LOW);
    pinMode(XPT2046_MOSI, OUTPUT); digitalWrite(XPT2046_MOSI, LOW);
    pinMode(XPT2046_MISO, INPUT);
  }
  bool touched() { update(); return p.z >= 300; }
  TS_Point getPoint() { if (millis() - last > 4) update(); return p; }
 private:
  TS_Point p = {0, 0, 0};
  unsigned long last = 0;
  // one 24-clock conversion: 8 command bits out, then 16 bits in (null bit, 12 data bits, 3 zeros)
  uint16_t convert(uint8_t cmd) {
    for (int i = 7; i >= 0; i--) {
      digitalWrite(XPT2046_MOSI, (cmd >> i) & 1);
      delayMicroseconds(1); digitalWrite(XPT2046_CLK, HIGH);
      delayMicroseconds(1); digitalWrite(XPT2046_CLK, LOW);
    }
    uint16_t v = 0;
    for (int i = 0; i < 16; i++) {
      delayMicroseconds(1); digitalWrite(XPT2046_CLK, HIGH);
      v = (v << 1) | (digitalRead(XPT2046_MISO) ? 1 : 0);
      delayMicroseconds(1); digitalWrite(XPT2046_CLK, LOW);
    }
    return (v >> 3) & 0x0FFF;
  }
  static int med3(int a, int b, int c) { return max(min(a, b), min(max(a, b), c)); }
  void update() {
    last = millis();
    digitalWrite(XPT2046_CS, LOW);
    int z1 = convert(0xB1), z2 = convert(0xC1);
    int z = z1 + 4095 - z2;
    if (z < 300) { digitalWrite(XPT2046_CS, HIGH); p.x = p.y = 0; p.z = (z < 0) ? 0 : z; return; }
    convert(0x91);   // first X after Z is noisy
    int x[3], y[3];
    for (int i = 0; i < 3; i++) { x[i] = convert(0x91); y[i] = convert(0xD1); }
    convert(0x90);   // power down
    digitalWrite(XPT2046_CS, HIGH);
    p.x = med3(x[0], x[1], x[2]); p.y = med3(y[0], y[1], y[2]); p.z = z;
  }
};
XptTouch ts;
Preferences prefs;

// =====================================================================
//  DURUMLAR
// =====================================================================
enum AppState { ST_WIFI_LIST, ST_KEYBOARD, ST_CONNECTING, ST_CHAT, ST_SETTINGS, ST_MODEL };
AppState state = ST_WIFI_LIST;
bool needRedraw = true;

enum KbTarget { KT_WIFI_PASS, KT_CHAT };
KbTarget kbTarget = KT_CHAT;
enum KbLayer { L_LOWER, L_UPPER, L_SYM, L_TR };
KbLayer kbLayer = L_LOWER;
bool viUpper = false;   // Vietnamese layer: upper/lower case

// =====================================================================
//  GLOBAL VERILER
// =====================================================================
String inputText = "";
String wifiSSID  = "";
String wifiPass  = "";
int    selModel  = 0;
int    selPersona = 0;
int    brightness = 210;     // 25..255
String lastUsed  = "";

enum Role { R_USER, R_AI, R_ERR };
struct Msg { Role role; String text; };
std::vector<Msg> messages;
const size_t MAX_MESSAGES = 30;

struct Net { String ssid; int rssi; bool secure; };
std::vector<Net> nets;
int wifiPage = 0;
const int NETS_PER_PAGE = 5;
int modelPage = 0;
const int MODELS_PER_PAGE = 5;

int chatScroll = 0;
int chatContentH = 0;

bool   sendPending = false;
String pendingSend = "";

struct Touch { bool down; int x; int y; };
struct KeyBox { int x, y, w, h; String label; String value; int special; };
std::vector<KeyBox> keys;

const int KB_TOP = 42;
const int ROW_H  = 49;
const int KGAP   = 2;
const char* rowsLower[3] = { "qwertyuiop", "asdfghjkl", "zxcvbnm" };
const char* rowsUpper[3] = { "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM" };
const char* rowsSym[3]   = { "1234567890", "-_./:;,@#", "()&%+=?"  };

const int CHAT_HEADER_H = 28;
const int CHAT_INPUT_H  = 36;
const int QUICK_H       = 26;                                  // hizli komut cubugu
const int QUICK_Y       = SCR_H - CHAT_INPUT_H - QUICK_H;
const int CHAT_AREA_Y   = CHAT_HEADER_H;
const int CHAT_AREA_H   = SCR_H - CHAT_HEADER_H - CHAT_INPUT_H - QUICK_H;

int selLang = 0;   // 0 Auto (default), 1 Vietnamese UI, 2 Turkish, 3 Russian, 4 English
// UI text: English by default, Vietnamese when selLang == 1
static inline String tr(const char* en, const char* vi) { return String(selLang == 1 ? vi : en); }

// Quick commands (label + ready prompt)
String quickLbl(int i) {
  static const char* en[4] = { "Translate", "Summary", "Fix", "Shorten" };
  static const char* vi[4] = { "Dich", "Tom tat", "Sua loi", "Rut gon" };
  return (selLang == 1) ? vi[i] : en[i];
}
String quickPre(int i) {
  static const char* en[4] = { "Translate this to English: ", "Summarize this briefly: ",
    "Fix the spelling and grammar of this text: ", "Rewrite this shorter and more concise: " };
  static const char* vi[4] = { "D\u1ECBch \u0111o\u1EA1n n\u00E0y sang ti\u1EBFng Anh: ",
    "T\u00F3m t\u1EAFt ng\u1EAFn g\u1ECDn \u0111o\u1EA1n n\u00E0y: ",
    "S\u1EEDa l\u1ED7i ch\u00EDnh t\u1EA3 v\u00E0 ng\u1EEF ph\u00E1p c\u1EE7a \u0111o\u1EA1n n\u00E0y: ",
    "Vi\u1EBFt l\u1EA1i \u0111o\u1EA1n n\u00E0y ng\u1EAFn g\u1ECDn h\u01A1n: " };
  return (selLang == 1) ? vi[i] : en[i];
}

// =====================================================================
//  RGB LED + PARLAKLIK
// =====================================================================
void led(bool r, bool g, bool b) {
  digitalWrite(LED_R, r ? LOW : HIGH);
  digitalWrite(LED_G, g ? LOW : HIGH);
  digitalWrite(LED_B, b ? LOW : HIGH);
}
void applyBrightness() { analogWrite(TFT_BL, brightness); }

// =====================================================================
//  SAAT / TARIH (NTP, Turkiye UTC+3)
// =====================================================================
const char* EN_MON[12] = {"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};
const char* EN_DOW[7]  = {"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
const char* VI_DOW[7]  = {"CN","T2","T3","T4","T5","T6","T7"};
unsigned long lastClock = 0;

// UTC+7 for Vietnamese, UTC+3 otherwise (previous behaviour)
void syncTime() { configTime((selLang == 1 ? 7 : 3) * 3600, 0, "pool.ntp.org", "time.google.com"); }

String clockStr() {
  struct tm ti;
  if (!getLocalTime(&ti, 50)) return "--:--";
  char b[6]; snprintf(b, sizeof(b), "%02d:%02d", ti.tm_hour, ti.tm_min);
  return String(b);
}
String dateStr() {
  struct tm ti;
  if (!getLocalTime(&ti, 50)) return "";
  if (selLang == 1) return String(VI_DOW[ti.tm_wday]) + " " + String(ti.tm_mday) + "/" + String(ti.tm_mon + 1);
  return String(EN_DOW[ti.tm_wday]) + " " + String(ti.tm_mday) + " " + String(EN_MON[ti.tm_mon]);
}

String greetingMsg() {
  if (selLang == 0 || selLang == 4) return "Hello! How can I help you today?";
  if (selLang == 1) return "Xin ch\u00E0o! T\u00F4i c\u00F3 th\u1EC3 gi\u00FAp g\u00EC cho b\u1EA1n?";
  if (selLang == 3) return "\u041F\u0440\u0438\u0432\u0435\u0442! \u0427\u0435\u043C \u043C\u043E\u0433\u0443 \u043F\u043E\u043C\u043E\u0447\u044C?";
  return "Merhaba! Sana nasil yardimci olabilirim?";
}

// =====================================================================
//  EKRAN SADELESTIRME (Turkce + Kiril/Rusca -> Latin)
//  Gomulu font sadece ASCII cizebildigi icin Turkce ve Rusca harfler
//  EKRANDA Latin'e cevrilir. AI'ya giden/gelen metin gercek UTF-8 kalir.
// =====================================================================
const char* CYR_UP[32] = {"A","B","V","G","D","E","Zh","Z","I","Y","K","L","M","N","O","P",
                          "R","S","T","U","F","H","Ts","Ch","Sh","Sch","","Y","","E","Yu","Ya"};
const char* CYR_LO[32] = {"a","b","v","g","d","e","zh","z","i","y","k","l","m","n","o","p",
                          "r","s","t","u","f","h","ts","ch","sh","sch","","y","","e","yu","ya"};

const char* cpToLatin(int cp) {
  switch (cp) {
    case 0x00E7: return "c"; case 0x00C7: return "C";
    case 0x00F6: return "o"; case 0x00D6: return "O";
    case 0x00FC: return "u"; case 0x00DC: return "U";
    case 0x011F: return "g"; case 0x011E: return "G";
    case 0x0131: return "i"; case 0x0130: return "I";
    case 0x015F: return "s"; case 0x015E: return "S";
    case 0x00E2: return "a"; case 0x00EE: return "i"; case 0x00FB: return "u"; case 0x00E9: return "e";
    case 0x0401: return "Yo"; case 0x0451: return "yo";
  }
  if (cp >= 0x410 && cp <= 0x42F) return CYR_UP[cp - 0x410];
  if (cp >= 0x430 && cp <= 0x44F) return CYR_LO[cp - 0x430];
  return "?";
}

// Vietnamese: 12 vowels x 6 tones (none, grave, acute, hook, tilde, dot), lower + upper
const char16_t* const VI_ROWS[24] = {
  u"aàáảãạ",
  u"ăằắẳẵặ",
  u"âầấẩẫậ",
  u"eèéẻẽẹ",
  u"êềếểễệ",
  u"iìíỉĩị",
  u"oòóỏõọ",
  u"ôồốổỗộ",
  u"ơờớởỡợ",
  u"uùúủũụ",
  u"ưừứửữự",
  u"yỳýỷỹỵ",
  u"AÀÁẢÃẠ",
  u"ĂẰẮẲẴẶ",
  u"ÂẦẤẨẪẬ",
  u"EÈÉẺẼẸ",
  u"ÊỀẾỂỄỆ",
  u"IÌÍỈĨỊ",
  u"OÒÓỎÕỌ",
  u"ÔỒỐỔỖỘ",
  u"ƠỜỚỞỠỢ",
  u"UÙÚỦŨỤ",
  u"ƯỪỨỬỮỰ",
  u"YỲÝỶỸỴ",
};
const char* VI_BASE = "aaaeeiooouuyAAAEEIOOOUUY";

char viBase(int cp) {
  if (cp == 0x0111) return 'd';
  if (cp == 0x0110) return 'D';
  for (int r = 0; r < 24; r++)
    for (int c = 0; c < 6; c++) if ((int)VI_ROWS[r][c] == cp) return VI_BASE[r];
  return 0;
}

int decodeUtf8(const String& in, int i, int& len) {
  uint8_t c = (uint8_t)in[i]; int n = in.length();
  if (c < 0x80) { len = 1; return c; }
  if (c >= 0xE0 && c < 0xF0 && i + 2 < n) { len = 3; return ((c & 0x0F) << 12) | (((uint8_t)in[i+1] & 0x3F) << 6) | ((uint8_t)in[i+2] & 0x3F); }
  if (c >= 0xC2 && c < 0xE0 && i + 1 < n) { len = 2; return ((c & 0x1F) << 6) | ((uint8_t)in[i+1] & 0x3F); }
  len = (c >= 0xF0) ? 4 : 1; return 0xFFFD;
}
String encodeUtf8(int cp) {
  String o;
  if (cp < 0x80) o += (char)cp;
  else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
  else { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
  return o;
}

// Display font is ASCII only: Vietnamese/Turkish/Cyrillic are shown as Latin letters.
// Text sent to / received from the AI stays real UTF-8.
String foldTR(const String& in) {
  String out; out.reserve(in.length() + 8);
  int i = 0, n = in.length();
  while (i < n) {
    int len; int cp = decodeUtf8(in, i, len);
    i += len;
    if (cp < 0x80) { out += (char)cp; continue; }
    char b = viBase(cp);
    if (b) { out += b; continue; }
    out += (cp == 0xFFFD) ? "?" : cpToLatin(cp);
  }
  return out;
}

// Vietnamese tone key: apply tone (1..5) to the last typed vowel; same tone again removes it.
void applyTone(int tone) {
  int n = inputText.length(); if (!n) return;
  int i = n - 1;
  while (i > 0 && ((uint8_t)inputText[i] & 0xC0) == 0x80) i--;
  int len; int cp = decodeUtf8(inputText, i, len);
  for (int r = 0; r < 24; r++)
    for (int c = 0; c < 6; c++)
      if ((int)VI_ROWS[r][c] == cp) {
        int ncp = (c == tone) ? VI_ROWS[r][0] : VI_ROWS[r][tone];
        inputText.remove(i); inputText += encodeUtf8(ncp);
        return;
      }
}

void delLastChar() {
  int n = inputText.length();
  if (n == 0) return;
  int i = n - 1;
  while (i > 0 && ((uint8_t)inputText[i] & 0xC0) == 0x80) i--;
  inputText.remove(i);
}

bool apiKeyOk() {
  String k = API_KEY; k.trim();
  return k.startsWith("sk-or-v1-") && k.length() > 20;
}

// =====================================================================
//  TOUCH (+ calibration)
// =====================================================================
// Raw XPT2046 values (library rotation 0). Calibration stores the raw values measured at
// screen x = CAL_M / SCR_W-CAL_M and y = CAL_M / SCR_H-CAL_M, plus whether raw x/y are swapped.
#define CAL_M 20
bool tcSwap = true;
int  tcL = TOUCH_MIN_X, tcR = TOUCH_MAX_X, tcT = TOUCH_MIN_Y, tcB = TOUCH_MAX_Y;

Touch readTouch() {
  Touch t = {false, 0, 0};
  if (ts.touched()) {
    TS_Point p = ts.getPoint();
    int rh = tcSwap ? p.y : p.x, rv = tcSwap ? p.x : p.y;
    int x = constrain(CAL_M + (long)(rh - tcL) * (SCR_W - 2 * CAL_M) / ((tcR == tcL) ? 1 : (tcR - tcL)), 0, SCR_W - 1);
    int y = constrain(CAL_M + (long)(rv - tcT) * (SCR_H - 2 * CAL_M) / ((tcB == tcT) ? 1 : (tcB - tcT)), 0, SCR_H - 1);
    t.down = true; t.x = x; t.y = y;
#if TOUCH_DEBUG
    Serial.printf("RAW x=%d y=%d -> SCREEN x=%d y=%d\n", p.x, p.y, x, y);
#endif
  }
  return t;
}

// =====================================================================
//  CIZIM YARDIMCILARI
// =====================================================================

// ---- Touch calibration: touch 4 crosshairs, works even if touch is completely off ----
void drawCross(int cx, int cy, uint16_t col) {
  tft.drawFastHLine(cx - 14, cy, 29, col);
  tft.drawFastVLine(cx, cy - 14, 29, col);
  tft.drawCircle(cx, cy, 7, col);
}

bool sampleRawTouch(int& rx, int& ry) {      // wait for a touch, average it, wait for release
  while (ts.touched()) delay(10);
  unsigned long lastDbg = 0;
  while (!ts.touched()) {
    delay(10);
    if (millis() - lastDbg > 400) {            // live raw readout: if it never changes, touch hardware/pins are off
      lastDbg = millis();
      TS_Point d = ts.getPoint();
      tft.setTextDatum(BC_DATUM); tft.setTextColor(C_DIM, C_BG);
      tft.fillRect(0, SCR_H - 18, SCR_W, 18, C_BG);
      tft.drawString("raw z=" + String(d.z), SCR_W / 2, SCR_H - 2, 2);
    }
  }
  long sx = 0, sy = 0; int n = 0;
  unsigned long t0 = millis();
  while (ts.touched() && millis() - t0 < 700) {
    TS_Point p = ts.getPoint();
    if (millis() - t0 > 120) { sx += p.x; sy += p.y; n++; }   // skip the first noisy samples
    delay(8);
  }
  while (ts.touched()) delay(10);
  if (n < 3) return false;
  rx = sx / n; ry = sy / n;
  return true;
}

void drawCalPrompt(int idx, const String& msg) {
  const int px[4] = { CAL_M, SCR_W - CAL_M, CAL_M, SCR_W - CAL_M };
  const int py[4] = { CAL_M, CAL_M, SCR_H - CAL_M, SCR_H - CAL_M };
  tft.fillScreen(C_BG);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_TEXT, C_BG);
  tft.drawString(tr("Touch Calibration", "Chinh cam ung"), SCR_W / 2, 90, 4);
  tft.setTextColor(C_DIM, C_BG);
  tft.drawString(msg, SCR_W / 2, 125, 2);
  tft.drawString(String(idx + 1) + " / 4", SCR_W / 2, 150, 2);
  drawCross(px[idx], py[idx], C_ACCENT2);
}

void runCalibration() {
  const int NSTEP = 4;
  int rx[NSTEP], ry[NSTEP];
  String hint = tr("Tap the center of the crosshair", "Cham vao tam dau + tren man hinh");
  for (;;) {
    bool ok = true;
    for (int i = 0; i < NSTEP; i++) {
      drawCalPrompt(i, hint);
      if (!sampleRawTouch(rx[i], ry[i])) { ok = false; break; }
    }
    if (ok) {
      // corners: 0=TL 1=TR 2=BL 3=BR. Which raw axis changes along the screen's horizontal?
      int dxH = abs((rx[1] + rx[3]) - (rx[0] + rx[2]));
      int dyH = abs((ry[1] + ry[3]) - (ry[0] + ry[2]));
      bool swp = dyH > dxH;
      int* h = swp ? ry : rx; int* v = swp ? rx : ry;
      int L = (h[0] + h[2]) / 2, R = (h[1] + h[3]) / 2, T = (v[0] + v[1]) / 2, B = (v[2] + v[3]) / 2;
      if (abs(R - L) > 800 && abs(B - T) > 800) {
        tcSwap = swp; tcL = L; tcR = R; tcT = T; tcB = B;
        prefs.putBool("tcs", tcSwap); prefs.putInt("tcl", tcL); prefs.putInt("tcr", tcR);
        prefs.putInt("tct", tcT); prefs.putInt("tcb", tcB); prefs.putBool("tcal", true);
        tft.fillScreen(C_BG);
        tft.setTextDatum(MC_DATUM); tft.setTextColor(C_ACCENT2, C_BG);
        tft.drawString(tr("Calibration saved", "Da luu hieu chinh"), SCR_W / 2, SCR_H / 2, 4);
        Serial.printf("CAL swap=%d L=%d R=%d T=%d B=%d\n", swp, L, R, T, B);
        delay(900);
        return;
      }
    }
    hint = tr("Failed - tap each crosshair firmly", "That bai - an chac vao tung dau +");
  }
}

void drawButton(int x, int y, int w, int h, const String& label,
                uint16_t bg, uint16_t fg, uint8_t font = 2) {
  tft.fillRoundRect(x, y, w, h, 6, bg);
  tft.setTextColor(fg, bg);
  tft.setTextDatum(MC_DATUM);
  tft.drawString(label, x + w / 2, y + h / 2, font);
}

std::vector<String> wrapText(const String& raw, int maxW) {
  String text = foldTR(raw);
  std::vector<String> lines;
  String cur = "", word = "";
  tft.setTextFont(2);
  auto pushWord = [&](const String& w) {
    if (w.length() == 0) return;
    if (cur.length() == 0) cur = w;
    else {
      String trial = cur + " " + w;
      if (tft.textWidth(trial) <= maxW) cur = trial;
      else { lines.push_back(cur); cur = w; }
    }
    while (tft.textWidth(cur) > maxW && cur.length() > 1) {
      int k = cur.length();
      while (k > 1 && tft.textWidth(cur.substring(0, k)) > maxW) k--;
      lines.push_back(cur.substring(0, k));
      cur = cur.substring(k);
    }
  };
  for (int i = 0; i < (int)text.length(); i++) {
    char c = text[i];
    if (c == '\n') { pushWord(word); word = ""; lines.push_back(cur); cur = ""; }
    else if (c == ' ') { pushWord(word); word = ""; }
    else word += c;
  }
  pushWord(word);
  if (cur.length()) lines.push_back(cur);
  if (lines.empty()) lines.push_back("");
  return lines;
}

void addMessage(Role r, const String& txt) {
  messages.push_back({r, txt});
  if (messages.size() > MAX_MESSAGES) messages.erase(messages.begin());
}

int rssiBars(int rssi) {
  if (rssi >= -55) return 4;
  if (rssi >= -65) return 3;
  if (rssi >= -75) return 2;
  if (rssi >= -85) return 1;
  return 0;
}
void drawWifiIcon(int x, int y, int bars) {
  for (int i = 0; i < 4; i++) {
    int bh = 3 + i * 3;
    tft.fillRect(x + i * 5, y + 12 - bh, 3, bh, (i < bars) ? C_ACCENT2 : C_DIM);
  }
}

// Cizilmis ikonlar
void iconNewChat(int cx, int cy, uint16_t col) {     // arti
  tft.fillRoundRect(cx - 7, cy - 2, 14, 4, 2, col);
  tft.fillRoundRect(cx - 2, cy - 7, 4, 14, 2, col);
}
void iconMenu(int cx, int cy, uint16_t col) {        // ayarlar (3 cizgi)
  for (int i = -1; i <= 1; i++) tft.fillRoundRect(cx - 8, cy + i * 5 - 1, 16, 3, 1, col);
}

// =====================================================================
//  SOHBET HAFIZASI (NVS)
// =====================================================================
void saveChat() {
  JsonDocument d;
  JsonArray arr = d.to<JsonArray>();
  int start = max(0, (int)messages.size() - 10);
  for (int i = start; i < (int)messages.size(); i++) {
    if (messages[i].role == R_ERR) continue;
    JsonObject o = arr.add<JsonObject>();
    o["r"] = (messages[i].role == R_USER) ? 0 : 1;
    o["t"] = messages[i].text;
  }
  String s; serializeJson(d, s);
  if (s.length() > 3500) {                 // cok uzunsa son 5 mesaj
    JsonDocument d2; JsonArray a2 = d2.to<JsonArray>();
    int st2 = max(0, (int)messages.size() - 5);
    for (int i = st2; i < (int)messages.size(); i++) {
      if (messages[i].role == R_ERR) continue;
      JsonObject o = a2.add<JsonObject>();
      o["r"] = (messages[i].role == R_USER) ? 0 : 1;
      o["t"] = messages[i].text;
    }
    s = ""; serializeJson(d2, s);
  }
  if (s.length() <= 3900) prefs.putString("chatlog", s);
}

void loadChat() {
  String s = prefs.getString("chatlog", "");
  if (s.length() < 2) return;
  JsonDocument d;
  if (deserializeJson(d, s)) return;
  for (JsonObject o : d.as<JsonArray>()) {
    Role r = (o["r"].as<int>() == 0) ? R_USER : R_AI;
    messages.push_back({r, o["t"].as<String>()});
  }
}

// =====================================================================
//  SPLASH
// =====================================================================
void drawSplash(const String& sub) {
  tft.fillScreen(C_BG);
  // basit logo: konusma baloncugu
  tft.fillRoundRect(SCR_W/2 - 46, 64, 92, 60, 12, C_ACCENT);
  tft.fillTriangle(SCR_W/2 - 24, 124, SCR_W/2 - 4, 124, SCR_W/2 - 24, 140, C_ACCENT);
  tft.setTextColor(C_TEXT, C_ACCENT);
  tft.setTextDatum(MC_DATUM);
  tft.drawString("AI", SCR_W/2, 94, 4);
  tft.setTextColor(C_TEXT, C_BG);
  tft.drawString("CYD AI Chat", SCR_W/2, 158, 4);
  tft.setTextColor(C_DIM, C_BG);
  tft.drawString(String(APP_VERSION) + "  -  " + sub, SCR_W/2, 186, 2);
}

// =====================================================================
//  WiFi TARAMA + LISTE
// =====================================================================
void scanWifi() {
  drawSplash(tr("Scanning WiFi...", "Dang quet WiFi..."));
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);
  int n = WiFi.scanNetworks();
  nets.clear();
  for (int i = 0; i < n; i++) {
    if (WiFi.SSID(i).length() == 0) continue;
    Net net; net.ssid = WiFi.SSID(i); net.rssi = WiFi.RSSI(i);
    net.secure = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);
    nets.push_back(net);
  }
  std::sort(nets.begin(), nets.end(), [](const Net& a, const Net& b) { return a.rssi > b.rssi; });
  wifiPage = 0;
}

void drawWifiList() {
  tft.fillScreen(C_BG);
  tft.fillRect(0, 0, SCR_W, 28, C_HEADER);
  tft.setTextColor(C_TEXT, C_HEADER);
  tft.setTextDatum(ML_DATUM);
  tft.drawString(tr("Select WiFi", "Chon WiFi"), 10, 14, 4);
  drawButton(SCR_W - 80, 3, 76, 22, tr("Refresh", "Lam moi"), C_ACCENT, C_TEXT, 2);

  if (nets.empty()) {
    tft.setTextColor(C_DIM, C_BG);
    tft.setTextDatum(MC_DATUM);
    tft.drawString(tr("No networks found", "Khong tim thay mang"), SCR_W / 2, 120, 4);
    return;
  }
  int totalPages = (nets.size() + NETS_PER_PAGE - 1) / NETS_PER_PAGE;
  int start = wifiPage * NETS_PER_PAGE, rowH = 34, y = 32;
  for (int i = start; i < (int)nets.size() && i < start + NETS_PER_PAGE; i++) {
    tft.fillRoundRect(6, y, SCR_W - 12, rowH - 4, 6, C_KEY);
    tft.setTextColor(C_TEXT, C_KEY);
    tft.setTextDatum(ML_DATUM);
    String name = foldTR(nets[i].ssid);
    if (name.length() > 22) name = name.substring(0, 21) + "~";
    tft.drawString(name, 14, y + (rowH - 4) / 2, 2);
    drawWifiIcon(SCR_W - 62, y + 4, rssiBars(nets[i].rssi));
    if (nets[i].secure) {
      tft.setTextColor(C_DIM, C_KEY);
      tft.drawString(tr("locked", "khoa"), SCR_W - 40, y + (rowH - 4) / 2, 1);
    }
    y += rowH;
  }
  tft.setTextColor(C_DIM, C_BG);
  tft.setTextDatum(MC_DATUM);
  tft.drawString(tr("Page ", "Trang ") + String(wifiPage + 1) + "/" + String(totalPages), SCR_W / 2, 224, 2);
  if (wifiPage > 0)              drawButton(6, 214, 64, 22, tr("< Prev", "< Truoc"), C_KEY_SP, C_TEXT, 1);
  if (wifiPage < totalPages - 1) drawButton(SCR_W - 76, 214, 72, 22, tr("Next >", "Sau >"), C_KEY_SP, C_TEXT, 1);
}

void handleWifiListTouch(int x, int y) {
  if (y < 28 && x > SCR_W - 80) { scanWifi(); needRedraw = true; return; }
  int totalPages = nets.empty() ? 1 : (nets.size() + NETS_PER_PAGE - 1) / NETS_PER_PAGE;
  if (y >= 214) {
    if (x < 72 && wifiPage > 0) { wifiPage--; needRedraw = true; return; }
    if (x > SCR_W - 82 && wifiPage < totalPages - 1) { wifiPage++; needRedraw = true; return; }
  }
  int rowH = 34, start = wifiPage * NETS_PER_PAGE;
  for (int i = start; i < (int)nets.size() && i < start + NETS_PER_PAGE; i++) {
    int ry = 32 + (i - start) * rowH;
    if (y >= ry && y < ry + rowH - 4 && x >= 6 && x <= SCR_W - 6) {
      wifiSSID = nets[i].ssid; inputText = "";
      if (!nets[i].secure) { wifiPass = ""; state = ST_CONNECTING; }
      else { kbTarget = KT_WIFI_PASS; kbLayer = L_LOWER; state = ST_KEYBOARD; }
      needRedraw = true; return;
    }
  }
}

// =====================================================================
//  BAGLANIYOR
// =====================================================================
bool connectWifi() {
  led(0, 0, 1);
  drawSplash(tr("Connecting: ", "Dang ket noi: ") + foldTR(wifiSSID));
  WiFi.mode(WIFI_STA);
  WiFi.begin(wifiSSID.c_str(), wifiPass.c_str());
  unsigned long t0 = millis();
  int dots = 0;
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) {
    delay(300);
    dots = (dots + 1) % 4;
    tft.fillRect(0, 204, SCR_W, 24, C_BG);
    String d = ""; for (int i = 0; i < dots; i++) d += " .";
    tft.setTextColor(C_ACCENT, C_BG);
    tft.setTextDatum(MC_DATUM);
    tft.drawString(d, SCR_W / 2, 212, 4);
  }
  led(0, 0, 0);
  if (WiFi.status() == WL_CONNECTED) {
    prefs.putString("ssid", wifiSSID);
    prefs.putString("pass", wifiPass);
    return true;
  }
  return false;
}

// =====================================================================
//  SOHBET EKRANI
// =====================================================================
const int AV = 24;            // avatar capi
int bubbleMaxW() { return SCR_W - (AV + 8) - 16; }

int computeChatHeight() {
  int total = 8;
  for (auto& m : messages) {
    std::vector<String> lines = wrapText(m.text, bubbleMaxW() - 14);
    total += (int)lines.size() * 18 + 14 + 8;
  }
  return total;
}

void drawChatHeader() {
  tft.fillRect(0, 0, SCR_W, CHAT_HEADER_H, C_HEADER);
  tft.setTextColor(C_TEXT, C_HEADER);
  tft.setTextDatum(ML_DATUM);
  String mn = foldTR(MODELS[selModel].name);
  if (mn.length() > 8) mn = mn.substring(0, 7) + "~";
  tft.drawString(mn, 8, CHAT_HEADER_H / 2, 2);

  // Saat (buyuk) + tarih (kucuk)
  String ck = clockStr();
  tft.setTextColor(C_TEXT, C_HEADER);
  tft.setTextDatum(ML_DATUM);
  tft.drawString(ck, 96, CHAT_HEADER_H / 2, 2);
  int cw = tft.textWidth(ck);
  tft.setTextColor(C_DIM, C_HEADER);
  tft.drawString(foldTR(dateStr()), 96 + cw + 8, CHAT_HEADER_H / 2 + 1, 1);

  if (WiFi.status() == WL_CONNECTED) drawWifiIcon(SCR_W - 92, 7, rssiBars(WiFi.RSSI()));
  tft.fillRoundRect(SCR_W - 64, 3, 28, 22, 6, C_ACCENT2);  iconNewChat(SCR_W - 50, 14, C_BG);
  tft.fillRoundRect(SCR_W - 32, 3, 28, 22, 6, C_KEY_SP);   iconMenu(SCR_W - 18, 14, C_TEXT);
}

void drawAvatar(int x, int y, bool user) {
  uint16_t c = user ? C_ACCENT : C_AI_BUB;
  tft.fillCircle(x + AV / 2, y + AV / 2, AV / 2, c);
  tft.setTextColor(C_TEXT, c);
  tft.setTextDatum(MC_DATUM);
  tft.drawString(user ? "Me" : "AI", x + AV / 2, y + AV / 2, 2);
}

void drawChatArea() {
  chatContentH = computeChatHeight();
  int maxScroll = max(0, chatContentH - CHAT_AREA_H);
  chatScroll = constrain(chatScroll, 0, maxScroll);

  tft.setViewport(0, CHAT_AREA_Y, SCR_W, CHAT_AREA_H);
  tft.fillScreen(C_BG);

  int y = 8 - chatScroll;
  for (auto& m : messages) {
    std::vector<String> lines = wrapText(m.text, bubbleMaxW() - 14);
    int bw = 0;
    for (auto& ln : lines) bw = max(bw, (int)tft.textWidth(ln));
    bw += 14; if (bw > bubbleMaxW()) bw = bubbleMaxW();
    int bh = (int)lines.size() * 18 + 14;

    if (y + bh > -4 && y < CHAT_AREA_H + 4) {
      bool user = (m.role == R_USER);
      uint16_t bub = user ? C_USER_BUB : (m.role == R_AI) ? C_AI_BUB : C_ERR_BUB;
      int bx, ax;
      if (user) { bx = SCR_W - (AV + 6) - bw; ax = SCR_W - AV - 4; }
      else      { bx = AV + 8;                ax = 4; }
      if (m.role == R_ERR) { bx = AV + 8; ax = 4; }
      drawAvatar(ax, y, user);
      tft.fillRoundRect(bx, y, bw, bh, 8, bub);
      tft.setTextColor(C_TEXT, bub);
      tft.setTextDatum(TL_DATUM);
      int ty = y + 7;
      for (auto& ln : lines) { tft.drawString(ln, bx + 7, ty, 2); ty += 18; }
    }
    y += bh + 8;
  }
  tft.resetViewport();

  if (maxScroll > 0) {
    int barH = max(14, CHAT_AREA_H * CHAT_AREA_H / chatContentH);
    int barY = CHAT_AREA_Y + (CHAT_AREA_H - barH) * chatScroll / maxScroll;
    tft.fillRoundRect(SCR_W - 4, barY, 3, barH, 1, C_ACCENT);
  }
}

void drawChatInput() {
  int y = SCR_H - CHAT_INPUT_H;
  tft.fillRect(0, y, SCR_W, CHAT_INPUT_H, C_HEADER);
  tft.fillRoundRect(8, y + 5, SCR_W - 90, CHAT_INPUT_H - 10, 8, C_FIELD);
  tft.setTextColor(C_DIM, C_FIELD);
  tft.setTextDatum(ML_DATUM);
  tft.drawString(tr("Type a message...", "Nhap tin nhan..."), 16, y + CHAT_INPUT_H / 2, 2);
  drawButton(SCR_W - 76, y + 5, 68, CHAT_INPUT_H - 10, tr("Type", "Nhap"), C_ACCENT, C_TEXT, 2);
}

void drawQuickBar() {
  tft.fillRect(0, QUICK_Y, SCR_W, QUICK_H, C_BG);
  int gap = 4, bw = (SCR_W - gap * 5) / 4;
  for (int i = 0; i < 4; i++) {
    int bx = gap + i * (bw + gap);
    drawButton(bx, QUICK_Y + 2, bw, QUICK_H - 4, quickLbl(i), C_KEY, C_ACCENT2, 2);
  }
}

void drawChat() {
  tft.fillScreen(C_BG);
  drawChatHeader();
  drawChatArea();
  drawQuickBar();
  drawChatInput();
}

// =====================================================================
//  MODEL SECIM
// =====================================================================
void drawModelList() {
  tft.fillScreen(C_BG);
  tft.fillRect(0, 0, SCR_W, 28, C_HEADER);
  tft.setTextColor(C_TEXT, C_HEADER);
  tft.setTextDatum(ML_DATUM);
  tft.drawString(tr("Select Model", "Chon Model"), 10, 14, 4);
  drawButton(SCR_W - 72, 3, 68, 22, tr("< Back", "< Tro ve"), C_ACCENT, C_TEXT, 2);

  int totalPages = (MODEL_COUNT + MODELS_PER_PAGE - 1) / MODELS_PER_PAGE;
  int start = modelPage * MODELS_PER_PAGE, rowH = 34, y = 32;
  for (int i = start; i < MODEL_COUNT && i < start + MODELS_PER_PAGE; i++) {
    uint16_t bg = (i == selModel) ? C_SEL : C_KEY;
    tft.fillRoundRect(6, y, SCR_W - 12, rowH - 4, 6, bg);
    tft.setTextColor(C_TEXT, bg);
    tft.setTextDatum(ML_DATUM);
    tft.drawString(foldTR(MODELS[i].name), 14, y + (rowH - 4) / 2, 2);
    tft.setTextColor(C_ACCENT2, bg);
    tft.setTextDatum(MR_DATUM);
    tft.drawString(tr("free", "mien phi"), SCR_W - 16, y + (rowH - 4) / 2, 1);
    y += rowH;
  }
  tft.setTextColor(C_DIM, C_BG);
  tft.setTextDatum(MC_DATUM);
  tft.drawString(tr("Page ", "Trang ") + String(modelPage + 1) + "/" + String(totalPages), SCR_W / 2, 224, 2);
  if (modelPage > 0)              drawButton(6, 214, 64, 22, tr("< Prev", "< Truoc"), C_KEY_SP, C_TEXT, 1);
  if (modelPage < totalPages - 1) drawButton(SCR_W - 76, 214, 72, 22, tr("Next >", "Sau >"), C_KEY_SP, C_TEXT, 1);
}

void handleModelTouch(int x, int y) {
  if (y < 28 && x > SCR_W - 72) { state = ST_CHAT; needRedraw = true; return; }
  int totalPages = (MODEL_COUNT + MODELS_PER_PAGE - 1) / MODELS_PER_PAGE;
  if (y >= 214) {
    if (x < 72 && modelPage > 0) { modelPage--; needRedraw = true; return; }
    if (x > SCR_W - 82 && modelPage < totalPages - 1) { modelPage++; needRedraw = true; return; }
  }
  int rowH = 34, start = modelPage * MODELS_PER_PAGE;
  for (int i = start; i < MODEL_COUNT && i < start + MODELS_PER_PAGE; i++) {
    int ry = 32 + (i - start) * rowH;
    if (y >= ry && y < ry + rowH - 4 && x >= 6 && x <= SCR_W - 6) {
      selModel = i; prefs.putInt("model", selModel);
      state = ST_CHAT; needRedraw = true; return;
    }
  }
}

// =====================================================================
//  AYARLAR
// =====================================================================
void drawSettings() {
  tft.fillScreen(C_BG);
  tft.fillRect(0, 0, SCR_W, 28, C_HEADER);
  tft.setTextColor(C_TEXT, C_HEADER);
  tft.setTextDatum(ML_DATUM);
  tft.drawString(tr("Settings", "Cai dat"), 10, 14, 4);
  drawButton(SCR_W - 72, 3, 68, 22, tr("< Back", "< Tro ve"), C_ACCENT, C_TEXT, 2);

  tft.setTextColor(C_DIM, C_BG);
  tft.setTextDatum(TL_DATUM);
  tft.drawString("WiFi: " + foldTR(wifiSSID.length() ? wifiSSID : tr("none", "khong")) +
                 (apiKeyOk() ? "   API: OK" : tr("   API: MISSING", "   API: THIEU")), 10, 34, 2);

  drawButton(10, 56,  146, 30, tr("Change WiFi", "Doi WiFi"), C_KEY, C_TEXT, 2);
  drawButton(164, 56, 146, 30, tr("Select Model", "Chon Model"),     C_KEY, C_TEXT, 2);
  drawButton(10, 92,  146, 30, tr("Persona: ", "Vai: ") + foldTR(PERSONAS[selPersona].name), C_KEY, C_TEXT, 2);
  drawButton(164, 92, 146, 30, tr("Lang: ", "Ngu: ") + foldTR(LANGS[selLang].name), C_KEY, C_ACCENT2, 2);

  // Parlaklik
  tft.setTextColor(C_TEXT, C_BG);
  tft.setTextDatum(ML_DATUM);
  tft.drawString(tr("Brightness", "Do sang"), 14, 143, 2);
  drawButton(150, 128, 40, 30, "-", C_KEY_SP, C_TEXT, 4);
  tft.setTextColor(C_TEXT, C_BG);
  tft.setTextDatum(MC_DATUM);
  tft.drawString(String(map(brightness, 25, 255, 0, 100)) + "%", 215, 143, 2);
  drawButton(240, 128, 40, 30, "+", C_KEY_SP, C_TEXT, 4);

  drawButton(10, 166, 146, 30, tr("Clear Chat", "Xoa chat"), C_KEY, C_TEXT, 2);
  drawButton(164, 166, 146, 30, tr("Calibrate", "Chinh cam ung"), C_KEY, C_ACCENT2, 2);
  drawButton(10, 202, 300, 30, tr("Reset WiFi", "Dat lai WiFi"), C_ERR_BUB, C_TEXT, 2);
}

void handleSettingsTouch(int x, int y) {
  if (y < 28 && x > SCR_W - 72) { state = ST_CHAT; needRedraw = true; return; }
  if (y >= 56 && y <= 86) {
    if (x < 160) { scanWifi(); state = ST_WIFI_LIST; needRedraw = true; return; }
    else { modelPage = 0; state = ST_MODEL; needRedraw = true; return; }
  }
  if (y >= 92 && y <= 122) {                 // kisilik (sol) / dil (sag)
    if (x < 160) { selPersona = (selPersona + 1) % PERSONA_COUNT; prefs.putInt("persona", selPersona); }
    else         { selLang    = (selLang + 1) % LANG_COUNT;       prefs.putInt("lang2", selLang); syncTime(); }
    needRedraw = true; return;
  }
  if (y >= 128 && y <= 158) {                // parlaklik
    if (x >= 150 && x <= 190) brightness = max(25, brightness - 30);
    if (x >= 240 && x <= 280) brightness = min(255, brightness + 30);
    applyBrightness();
    prefs.putInt("bright", brightness);
    needRedraw = true; return;
  }
  if (y >= 166 && y <= 196 && x >= 160) {    // touch calibration
    runCalibration(); needRedraw = true; return;
  }
  if (y >= 166 && y <= 196) {                // clear chat
    messages.clear(); lastUsed = ""; chatScroll = 0;
    prefs.remove("chatlog");
    state = ST_CHAT; needRedraw = true; return;
  }
  if (y >= 202 && y <= 232) {                // wifi sifirla
    prefs.remove("ssid"); prefs.remove("pass");
    wifiSSID = ""; WiFi.disconnect(true, true); delay(200);
    scanWifi(); state = ST_WIFI_LIST; needRedraw = true; return;
  }
}

// =====================================================================
//  KLAVYE
// =====================================================================
void pushKey(int x, int y, int w, int h, String label, String value, int special) {
  KeyBox k; k.x = x; k.y = y; k.w = w; k.h = h;
  k.label = label; k.value = value; k.special = special;
  keys.push_back(k);
}

void buildKeyboard() {
  keys.clear();
  int h = ROW_H - KGAP;
  if (kbLayer == L_TR && selLang == 1) {          // Vietnamese letters + tone keys
    const char* lo_l[7] = { "a(", "a^", "d-", "e^", "o^", "o+", "u+" };
    const char* up_l[7] = { "A(", "A^", "D-", "E^", "O^", "O+", "U+" };
    const char* lo_v[7] = { "\u0103", "\u00E2", "\u0111", "\u00EA", "\u00F4", "\u01A1", "\u01B0" };
    const char* up_v[7] = { "\u0102", "\u00C2", "\u0110", "\u00CA", "\u00D4", "\u01A0", "\u01AF" };
    int kw = 38, n = 7, x0 = (SCR_W - n * kw) / 2;
    for (int i = 0; i < n; i++)
      pushKey(x0 + i * kw + KGAP, KB_TOP, kw - 2 * KGAP, h, viUpper ? up_l[i] : lo_l[i], viUpper ? up_v[i] : lo_v[i], 0);
    const char* tl[5] = { "`", "'", "?", "~", "." };           // grave, acute, hook, tilde, dot
    int kw2 = 40, m = 5, bw = 50, tot = m * kw2 + bw, x2 = (SCR_W - tot) / 2, y2 = KB_TOP + ROW_H;
    for (int i = 0; i < m; i++) pushKey(x2 + i * kw2 + KGAP, y2, kw2 - 2 * KGAP, h, tl[i], String(i + 1), 7);
    pushKey(x2 + m * kw2 + KGAP, y2, bw - 2 * KGAP, h, "<-", "", 2);
    int y3 = KB_TOP + 2 * ROW_H;
    pushKey(10, y3, 100, h, viUpper ? "ABC>abc" : "abc>ABC", "", 8);
    pushKey(120, y3, SCR_W - 130, h, tr("ABC letters", "ABC chu"), "", 6);
  } else if (kbLayer == L_TR) {
    const char* lo_v[7] = { "\u00E7", "\u011F", "\u0131", "\u0130", "\u00F6", "\u015F", "\u00FC" };
    const char* lo_l[7] = { "c", "g", "i", "I", "o", "s", "u" };
    int kw = 38, n = 7, x0 = (SCR_W - n * kw) / 2;
    for (int i = 0; i < n; i++) pushKey(x0 + i * kw + KGAP, KB_TOP, kw - 2 * KGAP, h, lo_l[i], lo_v[i], 0);
    const char* up_v[5] = { "\u00C7", "\u011E", "\u00D6", "\u015E", "\u00DC" };
    const char* up_l[5] = { "C", "G", "O", "S", "U" };
    int kw2 = 40, m = 5, bw = 50, tot = m * kw2 + bw, x2 = (SCR_W - tot) / 2, y2 = KB_TOP + ROW_H;
    for (int i = 0; i < m; i++) pushKey(x2 + i * kw2 + KGAP, y2, kw2 - 2 * KGAP, h, up_l[i], up_v[i], 0);
    pushKey(x2 + m * kw2 + KGAP, y2, bw - 2 * KGAP, h, "<-", "", 2);
    int y3 = KB_TOP + 2 * ROW_H;
    pushKey(60, y3, SCR_W - 120, h, tr("ABC letters", "ABC chu"), "", 6);
  } else {
    const char** rows = (kbLayer == L_LOWER) ? rowsLower : (kbLayer == L_UPPER) ? rowsUpper : rowsSym;
    { int n = strlen(rows[0]); int kw = SCR_W / n;
      for (int i = 0; i < n; i++) { String c = String(rows[0][i]); pushKey(i * kw + KGAP, KB_TOP, kw - 2 * KGAP, h, c, c, 0); } }
    { int n = strlen(rows[1]); int kw = 32; int x0 = (SCR_W - n * kw) / 2; int y = KB_TOP + ROW_H;
      for (int i = 0; i < n; i++) { String c = String(rows[1][i]); pushKey(x0 + i * kw + KGAP, y, kw - 2 * KGAP, h, c, c, 0); } }
    { int n = strlen(rows[2]); int y = KB_TOP + 2 * ROW_H; int side = 46, kw = 32;
      int x0 = (SCR_W - (2 * side + n * kw)) / 2;
      if (kbLayer == L_SYM) pushKey(x0 + KGAP, y, side - 2 * KGAP, h, "sym", "", 0);
      else pushKey(x0 + KGAP, y, side - 2 * KGAP, h, (kbLayer == L_UPPER) ? "SHFT" : "shft", "", 1);
      int xx = x0 + side;
      for (int i = 0; i < n; i++) { String c = String(rows[2][i]); pushKey(xx + i * kw + KGAP, y, kw - 2 * KGAP, h, c, c, 0); }
      pushKey(xx + n * kw + KGAP, y, side - 2 * KGAP, h, "<-", "", 2);
    }
  }
  { int y = KB_TOP + 3 * ROW_H, layW = 50, trW = 44, entW = 64;
    pushKey(KGAP, y, layW - 2 * KGAP, h, (kbLayer == L_SYM) ? "ABC" : "123", "", 5);
    pushKey(layW + KGAP, y, trW - 2 * KGAP, h, (selLang == 1) ? "VI" : "TR", "", 6);
    int spX = layW + trW, spW = SCR_W - spX - entW;
    pushKey(spX + KGAP, y, spW - 2 * KGAP, h, tr("space", "cach"), " ", 3);
    pushKey(SCR_W - entW + KGAP, y, entW - 2 * KGAP, h, (kbTarget == KT_CHAT) ? tr("Send", "Gui") : tr("OK", "Xong"), "", 4);
  }
}

void drawInputField() {
  tft.fillRect(0, 0, SCR_W, KB_TOP - 2, C_HEADER);
  drawButton(2, 4, 44, KB_TOP - 10, "X", C_ERR_BUB, C_TEXT, 4);
  int fx = 50, fw = SCR_W - 54;
  tft.fillRoundRect(fx, 4, fw, KB_TOP - 10, 6, C_FIELD);
  tft.setTextDatum(ML_DATUM);
  String shown = foldTR(inputText);
  tft.setTextFont(2);
  while (tft.textWidth(shown) > fw - 16 && shown.length() > 0) shown = shown.substring(1);
  tft.setTextColor(C_TEXT, C_FIELD);
  tft.drawString(shown, fx + 6, (KB_TOP - 2) / 2, 2);
  int cx = fx + 6 + tft.textWidth(shown);
  if (cx < SCR_W - 6) tft.fillRect(cx + 1, 8, 2, KB_TOP - 18, C_ACCENT);
}

void drawKeyboard() {
  tft.fillScreen(C_BG);
  drawInputField();
  buildKeyboard();
  for (auto& k : keys) {
    uint16_t bg = (k.special == 1 && kbLayer == L_UPPER) ? C_KEY_HI
                : (k.special == 6 && kbLayer == L_TR)    ? C_KEY_HI
                : (k.special != 0) ? C_KEY_SP : C_KEY;
    if (k.special == 4) bg = C_ACCENT;
    tft.fillRoundRect(k.x, k.y, k.w, k.h, 5, bg);
    tft.setTextColor(C_TEXT, bg);
    tft.setTextDatum(MC_DATUM);
    uint8_t f = (k.label.length() <= 1) ? 4 : 2;
    tft.drawString(k.label, k.x + k.w / 2, k.y + k.h / 2, f);
  }
}

void flashKey(const KeyBox& k) {
  tft.fillRoundRect(k.x, k.y, k.w, k.h, 5, C_KEY_HI);
  tft.setTextColor(C_TEXT, C_KEY_HI);
  tft.setTextDatum(MC_DATUM);
  uint8_t f = (k.label.length() <= 1) ? 4 : 2;
  tft.drawString(k.label, k.x + k.w / 2, k.y + k.h / 2, f);
}

void keyboardConfirm() {
  if (kbTarget == KT_WIFI_PASS) {
    wifiPass = inputText;
    state = ST_CONNECTING;
  } else {
    String msg = inputText; msg.trim();
    if (msg.length() > 0) { addMessage(R_USER, msg); pendingSend = msg; sendPending = true; }
    state = ST_CHAT;
  }
  inputText = ""; needRedraw = true;
}

int findKey(int x, int y) {
  for (int i = 0; i < (int)keys.size(); i++)
    if (x >= keys[i].x && x <= keys[i].x + keys[i].w && y >= keys[i].y && y <= keys[i].y + keys[i].h)
      return i;
  return -1;
}

// =====================================================================
//  OPENROUTER (kod-ici yedekleme)
// =====================================================================
void callOpenRouter() {
  if (WiFi.status() != WL_CONNECTED) { addMessage(R_ERR, tr("No WiFi connection.", "Khong co ket noi WiFi.")); return; }
  if (!apiKeyOk()) { addMessage(R_ERR, tr("API key missing. Edit secrets.h and rebuild.", "Thieu API key. Sua secrets.h roi build lai.")); return; }

  led(0, 0, 1);   // dusunuyor: mavi

  int order[MODEL_COUNT]; int n = 0;
  order[n++] = selModel;
  for (int i = 0; i < MODEL_COUNT; i++) if (i != selModel) order[n++] = i;

  WiFiClientSecure client;
  client.setInsecure();
  int lastCode = 0; String lastDetail = "";

  for (int a = 0; a < n; a++) {
    int mi = order[a];
    int yb = SCR_H - CHAT_INPUT_H;
    tft.fillRect(0, yb, SCR_W, CHAT_INPUT_H, C_HEADER);
    tft.setTextColor(C_ACCENT, C_HEADER);
    tft.setTextDatum(MC_DATUM);
    tft.drawString(foldTR(MODELS[mi].name) + tr(" is thinking...", " dang nghi..."), SCR_W / 2, yb + CHAT_INPUT_H / 2, 2);

    JsonDocument req;
    req["model"] = MODELS[mi].slug;
    req["max_tokens"] = MAX_TOKENS;
    JsonArray msgs = req["messages"].to<JsonArray>();
    { JsonObject s = msgs.add<JsonObject>();
      s["role"] = "system";
      s["content"] = String(PERSONAS[selPersona].prompt) + " " + LANGS[selLang].directive; }
    std::vector<const Msg*> hist;
    for (auto it = messages.rbegin(); it != messages.rend() && (int)hist.size() < API_HISTORY; ++it) {
      if (it->role == R_ERR) continue;
      hist.push_back(&(*it));
    }
    for (auto it = hist.rbegin(); it != hist.rend(); ++it) {
      JsonObject m = msgs.add<JsonObject>();
      m["role"] = ((*it)->role == R_USER) ? "user" : "assistant";
      m["content"] = (*it)->text;
    }
    String payload; serializeJson(req, payload);

    HTTPClient https; https.setTimeout(HTTP_TIMEOUT_MS);
    if (!https.begin(client, OPENROUTER_URL)) { lastDetail = "connection failed"; continue; }
    https.addHeader("Content-Type", "application/json");
    https.addHeader("Authorization", String("Bearer ") + API_KEY);
    https.addHeader("HTTP-Referer", "https://cyd.local");
    https.addHeader("X-Title", "CYD AI Chat");

    int code = https.POST(payload);
    if (code <= 0) { lastCode = code; lastDetail = https.errorToString(code); https.end(); continue; }
    String body = https.getString();
    https.end();

    if (code == 200) {
      JsonDocument doc;
      if (deserializeJson(doc, body)) { lastCode = 200; lastDetail = "parse error"; continue; }
      const char* content = doc["choices"][0]["message"]["content"];
      if (content != nullptr && strlen(content) > 0) {
        lastUsed = foldTR(MODELS[mi].name);
        addMessage(R_AI, String(content));
        led(0, 1, 0);   // basari: yesil
        return;
      }
      lastCode = 200; lastDetail = "empty reply"; continue;
    }
    lastCode = code;
    JsonDocument ed;
    if (deserializeJson(ed, body) == DeserializationError::Ok && !ed["error"]["message"].isNull())
      lastDetail = ed["error"]["message"].as<String>();
    else lastDetail = body.substring(0, 100);
    if (code == 401) break;
  }

  led(1, 0, 0);   // hata: kirmizi
  if (lastCode == 401)
    addMessage(R_ERR, tr("Invalid API key (401). Check secrets.h.", "API key khong hop le (401). Kiem tra secrets.h."));
  else if (lastCode == 429)
    addMessage(R_ERR, tr("All free models are rate limited (429). Wait a few minutes. Adding $10 credit on OpenRouter raises the limits a lot.",
                         "Tat ca model mien phi dang bi gioi han (429). Doi vai phut. Nap 10$ vao OpenRouter se tang gioi han nhieu."));
  else
    addMessage(R_ERR, tr("No reply (", "Khong co phan hoi (") + String(lastCode) + "): " + lastDetail);
}

// =====================================================================
//  DOKUNMA DURUM TAKIBI
// =====================================================================
bool wasDown = false;
int  pressKey = -1;
unsigned long pressTime = 0, lastRepeat = 0, lastScrollDraw = 0;
bool chatDragging = false;
int  dragStartY = 0, dragStartScroll = 0;
bool dragMoved = false;

void handleChatTouch_press(int x, int y) {
  if (y < CHAT_HEADER_H) {
    if (x >= SCR_W - 64 && x < SCR_W - 34) { messages.clear(); lastUsed = ""; chatScroll = 0; prefs.remove("chatlog"); needRedraw = true; return; }
    if (x >= SCR_W - 34) { state = ST_SETTINGS; needRedraw = true; return; }
    if (x < SCR_W - 96)  { modelPage = 0; state = ST_MODEL; needRedraw = true; return; }
    return;
  }
  // Hizli komut cubugu
  if (y >= QUICK_Y && y < QUICK_Y + QUICK_H) {
    int gap = 4, bw = (SCR_W - gap * 5) / 4;
    for (int i = 0; i < 4; i++) {
      int bx = gap + i * (bw + gap);
      if (x >= bx && x <= bx + bw) {
        inputText = quickPre(i);
        kbTarget = KT_CHAT; kbLayer = L_LOWER;
        state = ST_KEYBOARD; needRedraw = true;
        return;
      }
    }
    return;
  }
  if (y >= SCR_H - CHAT_INPUT_H) {
    inputText = ""; kbTarget = KT_CHAT; kbLayer = L_LOWER;
    state = ST_KEYBOARD; needRedraw = true; return;
  }
  chatDragging = true; dragStartY = y; dragStartScroll = chatScroll; dragMoved = false;
}

void handleChatTouch_move(int x, int y) {
  if (!chatDragging) return;
  int dy = dragStartY - y;
  if (abs(dy) > 5) dragMoved = true;
  chatScroll = constrain(dragStartScroll + dy, 0, max(0, chatContentH - CHAT_AREA_H));
  if (millis() - lastScrollDraw > 40) { drawChatArea(); lastScrollDraw = millis(); }
}

void handleKeyboardPress(int tx, int ty) {
  if (ty < KB_TOP - 2 && tx < 48) {
    if (kbTarget == KT_WIFI_PASS) { scanWifi(); state = ST_WIFI_LIST; }
    else state = ST_CHAT;
    inputText = ""; needRedraw = true; return;
  }
  int ki = findKey(tx, ty);
  if (ki < 0) return;
  KeyBox k = keys[ki];
  pressKey = ki; pressTime = millis(); lastRepeat = millis();
  flashKey(k);
  switch (k.special) {
    case 0: case 3:
      if (k.value.length() && inputText.length() < 512) inputText += k.value;
      drawInputField(); break;
    case 1: kbLayer = (kbLayer == L_LOWER) ? L_UPPER : L_LOWER; drawKeyboard(); break;
    case 2: delLastChar(); drawInputField(); break;
    case 4: keyboardConfirm(); break;
    case 5: kbLayer = (kbLayer == L_SYM) ? L_LOWER : L_SYM; drawKeyboard(); break;
    case 6: kbLayer = (kbLayer == L_TR)  ? L_LOWER : L_TR;  drawKeyboard(); break;
    case 7: applyTone(k.value.toInt()); drawInputField(); break;
    case 8: viUpper = !viUpper; drawKeyboard(); break;
  }
}

// =====================================================================
//  SETUP
// =====================================================================
void setup() {
  Serial.begin(115200);
  delay(100);

  pinMode(LED_R, OUTPUT); pinMode(LED_G, OUTPUT); pinMode(LED_B, OUTPUT);
  led(0, 0, 0);

  tft.init();
  tft.setRotation(SCREEN_ROTATION);
  tft.invertDisplay(TFT_INVERT_COLORS);

  prefs.begin("cydai", false);
  wifiSSID   = prefs.getString("ssid", "");
  selModel   = prefs.getInt("model", 0);
  selPersona = prefs.getInt("persona", 0);
  selLang    = prefs.getInt("lang2", 0);
  brightness = prefs.getInt("bright", 210);
  if (selModel < 0 || selModel >= MODEL_COUNT) selModel = 0;
  if (selPersona < 0 || selPersona >= PERSONA_COUNT) selPersona = 0;
  if (selLang < 0 || selLang >= LANG_COUNT) selLang = 0;
  brightness = constrain(brightness, 25, 255);

  applyBrightness();
  ts.begin();   // raw coordinates; orientation is handled by calibration
  if (prefs.getBool("tcal", false)) {
    tcSwap = prefs.getBool("tcs", true); tcL = prefs.getInt("tcl", tcL); tcR = prefs.getInt("tcr", tcR);
    tcT = prefs.getInt("tct", tcT); tcB = prefs.getInt("tcb", tcB);
  }
  drawSplash(tr("starting... (touch to calibrate)", "dang khoi dong... (cham de chinh)"));
  Serial.printf("Ekran: %d x %d (rot %d)\n", tft.width(), tft.height(), SCREEN_ROTATION);
  // Calibrate on first boot, or when the screen is touched during the splash
  bool wantCal = !prefs.getBool("tcal", false);
  for (unsigned long t0 = millis(); millis() - t0 < 1500; delay(20)) if (ts.touched()) wantCal = true;
  if (wantCal) runCalibration();

  loadChat();

  if (wifiSSID.length() > 0) {
    String savedPass = prefs.getString("pass", "");
    wifiPass = savedPass;
    led(0, 0, 1);
    drawSplash(tr("Connecting to saved WiFi...", "Dang ket noi WiFi da luu..."));
    WiFi.mode(WIFI_STA);
    WiFi.begin(wifiSSID.c_str(), savedPass.c_str());
    unsigned long t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 12000) delay(200);
    led(0, 0, 0);
  }

  if (WiFi.status() == WL_CONNECTED) {
    syncTime();
    if (messages.empty()) {
      addMessage(R_AI, greetingMsg());
      if (!apiKeyOk()) addMessage(R_ERR, tr("Warning: API key not set. Edit secrets.h and rebuild.", "Canh bao: chua dat API key. Sua secrets.h roi build lai."));
    }
    state = ST_CHAT;
  } else {
    scanWifi();
    state = ST_WIFI_LIST;
  }
  needRedraw = true;
}

// =====================================================================
//  LOOP
// =====================================================================
void loop() {
  if (needRedraw) {
    switch (state) {
      case ST_WIFI_LIST: drawWifiList();  break;
      case ST_KEYBOARD:  drawKeyboard();  break;
      case ST_CHAT:      drawChat();      break;
      case ST_SETTINGS:  drawSettings();  break;
      case ST_MODEL:     drawModelList(); break;
      default: break;
    }
    needRedraw = false;
  }

  if (state == ST_CONNECTING) {
    if (connectWifi()) {
      syncTime();
      if (messages.empty()) addMessage(R_AI, greetingMsg());
      if (!apiKeyOk()) addMessage(R_ERR, tr("Warning: API key not set. Edit secrets.h and rebuild.", "Canh bao: chua dat API key. Sua secrets.h roi build lai."));
      state = ST_CHAT;
    } else {
      led(1, 0, 0);
      drawSplash(tr("Connection failed - wrong password?", "Ket noi that bai - sai mat khau?"));
      delay(1800); led(0, 0, 0);
      scanWifi(); state = ST_WIFI_LIST;
    }
    needRedraw = true;
    return;
  }

  if (state == ST_CHAT && sendPending) {
    sendPending = false;
    drawChat();
    callOpenRouter();
    saveChat();
    pendingSend = "";
    chatScroll = 1000000;
    needRedraw = true;
    return;
  }

  // Saat canli ilersin diye ust bari periyodik tazele
  if (state == ST_CHAT && !sendPending && !wasDown && millis() - lastClock > 15000) {
    lastClock = millis();
    drawChatHeader();
  }

  Touch t = readTouch();
  if (t.down && !wasDown) {
    wasDown = true;
    switch (state) {
      case ST_WIFI_LIST: handleWifiListTouch(t.x, t.y); break;
      case ST_SETTINGS:  handleSettingsTouch(t.x, t.y); break;
      case ST_MODEL:     handleModelTouch(t.x, t.y);    break;
      case ST_CHAT:      handleChatTouch_press(t.x, t.y); break;
      case ST_KEYBOARD:  handleKeyboardPress(t.x, t.y);   break;
      default: break;
    }
  } else if (t.down && wasDown) {
    if (state == ST_CHAT) handleChatTouch_move(t.x, t.y);
    else if (state == ST_KEYBOARD && pressKey >= 0 && pressKey < (int)keys.size() && keys[pressKey].special == 2) {
      unsigned long now = millis();
      if (now - pressTime > 450 && now - lastRepeat > 120) { delLastChar(); drawInputField(); lastRepeat = now; }
    }
  } else if (!t.down && wasDown) {
    wasDown = false;
    if (state == ST_CHAT) chatDragging = false;
    pressKey = -1;
  }
  delay(12);
}
