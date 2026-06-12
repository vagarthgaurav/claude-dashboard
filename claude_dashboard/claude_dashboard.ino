#include <GxEPD2_BW.h>
#include <U8g2_for_Adafruit_GFX.h>
#include "claude_logo.h"

static const int EPD_BUSY = 8;
static const int EPD_RST  = 7;
static const int EPD_DC   = 6;
static const int EPD_CS   = 5;
static const int EPD_SCK  = 2;
static const int EPD_MOSI = 4;
static const int EPD_MISO = -1;

GxEPD2_BW<GxEPD2_213_BN, GxEPD2_213_BN::HEIGHT>
  display(GxEPD2_213_BN(EPD_CS, EPD_DC, EPD_RST, EPD_BUSY));

U8G2_FOR_ADAFRUIT_GFX u8g2;

// Display is 250 x 122 after rotation(1)
static const int W = 250;
static const int H = 122;

// Layout — Y values are baselines (U8g2 convention).
// Content centered in y=0..99 above footer line at y=100 (H-22).
// Two sections of 41px each, 4px top/bottom margin, 10px inter-gap.
//   section = label(13) + 2gap + bar(12) + 2gap + reset(12) = 41
//   4 + 41 + 10 + 41 + 4 = 100 ✓
static const int BAR_X    = 4;
static const int BAR_W    = 242;
static const int BAR_H    = 12;
static const int LABEL1_Y = 17;   // session label baseline   (top at y=4)
static const int BAR1_Y   = 19;   // session bar top          (bottom = 31)
static const int RESET1_Y = 42;   // session reset baseline   (helvR10 ascent ~9)
static const int LABEL2_Y = 68;   // weekly label baseline    (top at y=55)
static const int BAR2_Y   = 70;   // weekly bar top           (bottom = 82)
static const int RESET2_Y = 93;   // weekly reset baseline    (bottom at y=96)
static const int FOOTER_Y = 119;  // footer text baseline

int  sessionPct    = -1;
int  weeklyPct     = -1;
int  sessionResetH = 0;
int  sessionResetM = 0;
char weeklyResetDay[4]  = "???";
char weeklyResetTime[6] = "--:--";
char lastUpdate[6]      = "--:--";

bool          dataReceived  = false;
unsigned long lastHello     = 0;
int           refreshCount  = 0;

void drawBar(int x, int y, int w, int h, int pct) {
  display.drawRect(x, y, w, h, GxEPD_BLACK);
  int fill = (int)((long)(w - 2) * max(0, min(100, pct)) / 100);
  if (fill > 0) {
    display.fillRect(x + 1, y + 1, fill, h - 2, GxEPD_BLACK);
  }
}

void renderScreen() {
  bool fullRefresh = (refreshCount % 4 == 0);
  refreshCount++;
  if (fullRefresh) {
    display.setFullWindow();
  } else {
    display.setPartialWindow(0, 0, W, H);
  }
  display.firstPage();
  do {
    display.fillScreen(GxEPD_WHITE);
    u8g2.setForegroundColor(GxEPD_BLACK);
    u8g2.setBackgroundColor(GxEPD_WHITE);

    char buf[24];

    // ── Session ────────────────────────────────────────────────────────────
    u8g2.setFont(u8g2_font_helvB10_tf);
    u8g2.setCursor(BAR_X, LABEL1_Y);
    u8g2.print("SESSION");
    snprintf(buf, sizeof(buf), "%d%%", sessionPct >= 0 ? sessionPct : 0);
    u8g2.setCursor(W - 4 - u8g2.getUTF8Width(buf), LABEL1_Y);
    u8g2.print(buf);
    drawBar(BAR_X, BAR1_Y, BAR_W, BAR_H, sessionPct >= 0 ? sessionPct : 0);

    u8g2.setFont(u8g2_font_helvR10_tf);
    u8g2.setCursor(BAR_X, RESET1_Y + 2);
    if (sessionResetH > 0) {
      snprintf(buf, sizeof(buf), "resets in %dh %02dm", sessionResetH, sessionResetM);
    } else {
      snprintf(buf, sizeof(buf), "resets in %dm", sessionResetM);
    }
    u8g2.print(buf);

    // ── Weekly ─────────────────────────────────────────────────────────────
    u8g2.setFont(u8g2_font_helvB10_tf);
    u8g2.setCursor(BAR_X, LABEL2_Y);
    u8g2.print("WEEKLY");
    snprintf(buf, sizeof(buf), "%d%%", weeklyPct >= 0 ? weeklyPct : 0);
    u8g2.setCursor(W - 4 - u8g2.getUTF8Width(buf), LABEL2_Y);
    u8g2.print(buf);
    drawBar(BAR_X, BAR2_Y, BAR_W, BAR_H, weeklyPct >= 0 ? weeklyPct : 0);

    u8g2.setFont(u8g2_font_helvR10_tf);
    u8g2.setCursor(BAR_X, RESET2_Y + 2);
    snprintf(buf, sizeof(buf), "resets %s %s", weeklyResetDay, weeklyResetTime);
    u8g2.print(buf);

    // ── Footer ─────────────────────────────────────────────────────────────
    display.drawFastHLine(0, H - 18, W, GxEPD_BLACK);
    u8g2.setFont(u8g2_font_helvR10_tf);
    u8g2.setCursor(BAR_X, FOOTER_Y);
    u8g2.print("Updated ");
    u8g2.print(lastUpdate);
    display.drawBitmap(W - BAR_X - CLAUDE_LOGO_SM_W,
                       H - 18 + (18 - CLAUDE_LOGO_SM_H) / 2 + 2,
                       CLAUDE_LOGO_SM, CLAUDE_LOGO_SM_W, CLAUDE_LOGO_SM_H,
                       GxEPD_BLACK);

  } while (display.nextPage());
  display.hibernate();
}

void showWaiting() {
  display.setFullWindow();
  display.firstPage();
  do {
    display.fillScreen(GxEPD_WHITE);
    int x = (W - CLAUDE_LOGO_W) / 2;
    int y = (H - CLAUDE_LOGO_H) / 2;
    display.drawBitmap(x, y, CLAUDE_LOGO, CLAUDE_LOGO_W, CLAUDE_LOGO_H, GxEPD_BLACK);
  } while (display.nextPage());
  display.hibernate();
}

// Parse "45 23 14:23 2 34 Mon 14:30\n" sent by update_display.py
static String nextTok(const String& line, int& pos) {
  int sp = line.indexOf(' ', pos);
  if (sp < 0) {
    String t = line.substring(pos);
    t.trim();
    pos = line.length();
    return t;
  }
  String t = line.substring(pos, sp);
  pos = sp + 1;
  return t;
}

bool parseLine(const String& line) {
  int pos = 0;

  String t0 = nextTok(line, pos);  int s = t0.toInt();
  String t1 = nextTok(line, pos);  int w = t1.toInt();
  if (t0.length() == 0 || t1.length() == 0) return false;
  if (s < 0 || s > 100 || w < 0 || w > 100) return false;

  char ts[6]  = "--:--";
  int  srh    = 0, srm = 0;
  char wrd[4] = "???";
  char wrt[6] = "--:--";

  String t2 = nextTok(line, pos);
  if (t2.length() == 5) t2.toCharArray(ts, sizeof(ts));

  String t3 = nextTok(line, pos);  srh = t3.toInt();
  String t4 = nextTok(line, pos);  srm = t4.toInt();

  String t5 = nextTok(line, pos);
  if (t5.length() > 0 && t5.length() <= 3) t5.toCharArray(wrd, sizeof(wrd));

  String t6 = nextTok(line, pos);
  if (t6.length() == 5) t6.toCharArray(wrt, sizeof(wrt));

  sessionPct    = s;
  weeklyPct     = w;
  sessionResetH = srh;
  sessionResetM = srm;
  strncpy(lastUpdate,      ts,  sizeof(lastUpdate));
  strncpy(weeklyResetDay,  wrd, sizeof(weeklyResetDay));
  strncpy(weeklyResetTime, wrt, sizeof(weeklyResetTime));
  return true;
}

void setup() {
  Serial.begin(115200);
  display.init(0);
  display.setRotation(1);
  u8g2.begin(display);
  showWaiting();
  Serial.println("CLAUDE_DASHBOARD_READY");
  lastHello = millis();
}

void loop() {
  if (!dataReceived && millis() - lastHello >= 5000) {
    Serial.println("CLAUDE_DASHBOARD_READY");
    lastHello = millis();
  }

  if (Serial.available()) {
    String line = Serial.readStringUntil('\n');
    line.trim();
    if (line == "SHUTDOWN") {
      dataReceived = false;
      showWaiting();
    } else if (line.length() > 0 && parseLine(line)) {
      dataReceived = true;
      renderScreen();
    }
  }
}
