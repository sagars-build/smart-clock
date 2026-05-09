/*
 * ============================================================
 *   SMART CLOCK SYSTEM — NodeMCU ESP8266
 *   Hardware: OLED 0.96" I2C | DHT22 | Buzzer | 2x Buttons
 *   Timezone: Nepal UTC+5:45
 *   6 Screens: Clock · Timer · Stopwatch · Temp · Humidity · Date
 * ============================================================
 */

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <DHT.h>
#include <ESP8266WiFi.h>
#include <NTPClient.h>
#include <WiFiUDP.h>
#include <time.h>

// ─── WiFi Credentials ───────────────────────────────────────
const char* WIFI_SSID     = "B-LINK_4797"; 
const char* WIFI_PASSWORD = "Home1234";

// ─── Pin Definitions ────────────────────────────────────────
#define PIN_SDA      D2
#define PIN_SCL      D1
#define PIN_DHT      D4
#define PIN_BUZZER   D8
#define PIN_B1       D5      // Cycle screens
#define PIN_B2       D6      // Context action

// ─── OLED Config ────────────────────────────────────────────
#define SCREEN_W     128
#define SCREEN_H     64
#define OLED_ADDR    0x3C
#define YELLOW_END   15      // rows 0–15  → yellow zone
#define BLUE_START   16      // rows 16–63 → blue zone

// ─── DHT Config ─────────────────────────────────────────────
#define DHT_TYPE     DHT22

// ─── NTP / Time ─────────────────────────────────────────────
#define NEPAL_OFFSET_SEC  20700   // UTC+5:45 = 5*3600 + 45*60

// ─── Timing Constants ───────────────────────────────────────
#define LONG_PRESS_MS     800
#define DEBOUNCE_MS       40
#define SENSOR_INTERVAL   3000
#define DISPLAY_REFRESH   100

// ─── Screen IDs ─────────────────────────────────────────────
enum Screen { SCR_CLOCK=0, SCR_TIMER, SCR_STOPWATCH, SCR_TEMP, SCR_HUMID, SCR_DATE, SCR_COUNT };

// ─── Timer States ───────────────────────────────────────────
enum TimerState { TM_SET=0, TM_RUNNING, TM_PAUSED, TM_ALARM };

// ─── Stopwatch States ───────────────────────────────────────
enum SwState { SW_IDLE=0, SW_RUNNING, SW_STOPPED };

// ════════════════════════════════════════════════════════════
//   GLOBALS
// ════════════════════════════════════════════════════════════
Adafruit_SSD1306 display(SCREEN_W, SCREEN_H, &Wire, -1);
DHT dht(PIN_DHT, DHT_TYPE);
WiFiUDP ntpUDP;
NTPClient timeClient(ntpUDP, "pool.ntp.org", NEPAL_OFFSET_SEC, 60000);

// ── Screen ──
Screen currentScreen = SCR_CLOCK;

// ── Clock ──
uint8_t  clk_h=0, clk_m=0, clk_s=0;
uint8_t  clk_day=1, clk_month=1;
uint16_t clk_year=2025;
uint8_t  clk_wday=0;
int      lastHour = -1;

// ── Timer ──
TimerState timerState = TM_SET;
uint8_t  tm_digits[3] = {0,1,0}; // [hundreds][tens][units] → default 010 = 10min
uint8_t  tm_curDigit  = 2;       // active digit (starts at units)
uint32_t tm_startMs   = 0;
uint32_t tm_totalMs   = 0;
uint32_t tm_remainMs  = 0;
uint32_t tm_pauseMs   = 0;

// ── Stopwatch ──
SwState  swState    = SW_IDLE;
uint32_t sw_startMs = 0;
uint32_t sw_elapsed = 0;
uint32_t sw_lap     = 0;
bool     sw_showLap = false;
uint32_t sw_lapShowMs = 0;

// ── Sensor ──
float    sensorTemp  = 0;
float    sensorHumid = 0;
uint32_t lastSensorMs = 0;

// ── Buttons ──
struct Button {
  uint8_t  pin;
  bool     state, lastState;
  uint32_t pressTime;
  bool     longFired;
};
Button b1 = {PIN_B1, HIGH, HIGH, 0, false};
Button b2 = {PIN_B2, HIGH, HIGH, 0, false};

// ── Buzzer ──
bool     buzzerActive = false;
uint32_t buzzerStopMs = 0;
uint8_t  alarmPhase   = 0;
uint32_t alarmNextMs  = 0;

// ── Display ──
uint32_t lastDisplayMs = 0;
uint32_t lastNTPSyncMs = 0;

// ─── Day/Month Names ────────────────────────────────────────
const char* dayNames[]   = {"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
const char* monthNames[] = {"Jan","Feb","Mar","Apr","May","Jun",
                             "Jul","Aug","Sep","Oct","Nov","Dec"};

// ════════════════════════════════════════════════════════════
//   SETUP
// ════════════════════════════════════════════════════════════
void setup() {
  Serial.begin(115200);

  // Pins
  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, LOW);
  pinMode(PIN_B1, INPUT_PULLUP);
  pinMode(PIN_B2, INPUT_PULLUP);

  // I2C + OLED
  Wire.begin(PIN_SDA, PIN_SCL);
  if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR)) {
    Serial.println(F("OLED init failed"));
    while (1);
  }
  display.clearDisplay();
  display.display();

  // DHT
  dht.begin();

  // Splash screen
  showSplash();

  // WiFi
  connectWiFi();

  // NTP
  timeClient.begin();
  syncNTP();

  // Boot chime
  playBootChime();
}

// ════════════════════════════════════════════════════════════
//   LOOP
// ════════════════════════════════════════════════════════════
void loop() {
  uint32_t now = millis();

  // NTP resync every 10 minutes
  if (now - lastNTPSyncMs > 600000UL) {
    syncNTP();
    lastNTPSyncMs = now;
  }

  readButtons(now);
  updateTimer(now);
  updateStopwatch(now);
  updateSensor(now);
  handleAlarm(now);

  if (now - lastDisplayMs >= DISPLAY_REFRESH) {
    lastDisplayMs = now;
    renderScreen();
  }
}

// ════════════════════════════════════════════════════════════
//   WIFI + NTP
// ════════════════════════════════════════════════════════════
void connectWiFi() {
  display.clearDisplay();
  drawLabel("CONNECTING");
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 24);
  display.print(F("WiFi: "));
  display.println(WIFI_SSID);
  display.display();

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  uint8_t attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 40) {
    delay(500);
    attempts++;
    display.print('.');
    display.display();
  }

  display.clearDisplay();
  drawLabel(WiFi.status() == WL_CONNECTED ? "WIFI OK" : "NO WIFI");
  display.display();
  delay(800);
}

void syncNTP() {
  if (WiFi.status() != WL_CONNECTED) return;
  timeClient.update();

  time_t epochTime = timeClient.getEpochTime();
  struct tm* tInfo = gmtime(&epochTime);

  clk_h     = tInfo->tm_hour;
  clk_m     = tInfo->tm_min;
  clk_s     = tInfo->tm_sec;
  clk_day   = tInfo->tm_mday;
  clk_month = tInfo->tm_mon + 1;
  clk_year  = tInfo->tm_year + 1900;
  clk_wday  = tInfo->tm_wday;

  lastNTPSyncMs = millis();
}

// ════════════════════════════════════════════════════════════
//   BUTTON HANDLING (non-blocking, debounced)
// ════════════════════════════════════════════════════════════
void readButtons(uint32_t now) {
  handleButton(b1, now, onB1Short, onB1Long);
  handleButton(b2, now, onB2Short, onB2Long);
}

void handleButton(Button& btn, uint32_t now,
                  void(*shortCb)(), void(*longCb)()) {
  bool raw = digitalRead(btn.pin);

  // Debounce
  if (raw == btn.lastState) {
    btn.state = raw;
  }
  btn.lastState = raw;

  if (btn.state == LOW && raw == LOW) {
    // Just pressed
    if (btn.pressTime == 0) {
      btn.pressTime  = now ? now : 1;
      btn.longFired  = false;
    }
    // Long press threshold
    if (!btn.longFired && (now - btn.pressTime >= LONG_PRESS_MS)) {
      btn.longFired = true;
      longCb();
    }
  } else if (btn.state == HIGH && btn.pressTime != 0) {
    // Released
    if (!btn.longFired) {
      shortCb();
    }
    btn.pressTime = 0;
    btn.longFired = false;
  }
}

// ── B1: Cycle screens forward ────────────────────────────────
void onB1Short() {
  playClick();
  currentScreen = (Screen)((currentScreen + 1) % SCR_COUNT);
}
void onB1Long() {
  // Long B1: No action in most screens (reserved)
  playClick();
}

// ── B2: Context action ───────────────────────────────────────
void onB2Short() {
  playClick();
  switch (currentScreen) {
    case SCR_TIMER:     timerB2Short();     break;
    case SCR_STOPWATCH: stopwatchB2Short(); break;
    default: break;
  }
}
void onB2Long() {
  playClick();
  switch (currentScreen) {
    case SCR_TIMER:     timerB2Long();     break;
    case SCR_STOPWATCH: stopwatchB2Long(); break;
    default: break;
  }
}

// ════════════════════════════════════════════════════════════
//   CLOCK (runs off millis between NTP syncs)
// ════════════════════════════════════════════════════════════
// Called each second via display refresh guard
static uint32_t lastSecMs = 0;
void tickClock(uint32_t now) {
  if (now - lastSecMs < 1000) return;
  lastSecMs = now;

  clk_s++;
  if (clk_s >= 60) { clk_s = 0; clk_m++; }
  if (clk_m >= 60) { clk_m = 0; clk_h++; }
  if (clk_h >= 24) {
    clk_h = 0;
    advanceDate();
  }

  // Hourly chime
  if (clk_m == 0 && clk_s == 0 && clk_h != lastHour) {
    lastHour = clk_h;
    playHourlyChime();
  }
}

void advanceDate() {
  static const uint8_t dpm[] = {31,28,31,30,31,30,31,31,30,31,30,31};
  uint8_t days = dpm[clk_month-1];
  if (clk_month == 2 && ((clk_year%4==0 && clk_year%100!=0) || clk_year%400==0))
    days = 29;
  clk_day++;
  if (clk_day > days) { clk_day = 1; clk_month++; }
  if (clk_month > 12) { clk_month = 1; clk_year++; }
  clk_wday = (clk_wday + 1) % 7;
}

// ════════════════════════════════════════════════════════════
//   TIMER
// ════════════════════════════════════════════════════════════
void timerB2Short() {
  if (timerState == TM_SET) {
    // Increment current digit
    tm_digits[tm_curDigit]++;
    uint8_t maxVal = (tm_curDigit == 0) ? 9 : 9;
    if (tm_digits[tm_curDigit] > maxVal) tm_digits[tm_curDigit] = 0;
  } else if (timerState == TM_RUNNING) {
    // Pause
    tm_pauseMs  = millis();
    timerState  = TM_PAUSED;
  } else if (timerState == TM_PAUSED) {
    // Resume
    tm_startMs += (millis() - tm_pauseMs);
    timerState  = TM_RUNNING;
  } else if (timerState == TM_ALARM) {
    // Stop alarm
    stopAlarm();
    timerState = TM_SET;
    memset(tm_digits, 0, sizeof(tm_digits));
    tm_digits[1] = 1; // reset to 01 min
    tm_curDigit  = 2;
  }
}

void timerB2Long() {
  if (timerState == TM_SET) {
    // Move digit place: units(2) → tens(1) → hundreds(0) → start timer
    if (tm_curDigit > 0) {
      tm_curDigit--;
    } else {
      // Start timer
      uint16_t totalMin = tm_digits[0]*100 + tm_digits[1]*10 + tm_digits[2];
      if (totalMin == 0) totalMin = 1;
      tm_totalMs  = (uint32_t)totalMin * 60000UL;
      tm_startMs  = millis();
      tm_remainMs = tm_totalMs;
      timerState  = TM_RUNNING;
      playTimerStart();
    }
  } else if (timerState == TM_RUNNING || timerState == TM_PAUSED) {
    // Reset
    stopAlarm();
    timerState  = TM_SET;
    memset(tm_digits, 0, sizeof(tm_digits));
    tm_digits[1] = 1;
    tm_curDigit  = 2;
  }
}

void updateTimer(uint32_t now) {
  if (timerState != TM_RUNNING) return;
  uint32_t elapsed = now - tm_startMs;
  if (elapsed >= tm_totalMs) {
    tm_remainMs = 0;
    timerState  = TM_ALARM;
    startAlarm();
  } else {
    tm_remainMs = tm_totalMs - elapsed;
  }
}

// ════════════════════════════════════════════════════════════
//   STOPWATCH
// ════════════════════════════════════════════════════════════
void stopwatchB2Short() {
  uint32_t now = millis();
  if (swState == SW_IDLE || swState == SW_STOPPED) {
    sw_startMs = now - sw_elapsed;
    swState    = SW_RUNNING;
  } else {
    sw_elapsed = now - sw_startMs;
    swState    = SW_STOPPED;
    sw_lap     = sw_elapsed;
    sw_showLap    = true;
    sw_lapShowMs  = now;
    playLapChime();
  }
}

void stopwatchB2Long() {
  sw_elapsed = 0;
  sw_lap     = 0;
  swState    = SW_IDLE;
  sw_showLap = false;
}

void updateStopwatch(uint32_t now) {
  if (swState == SW_RUNNING) {
    sw_elapsed = now - sw_startMs;
  }
  if (sw_showLap && (now - sw_lapShowMs > 2000)) {
    sw_showLap = false;
  }
}

// ════════════════════════════════════════════════════════════
//   SENSOR
// ════════════════════════════════════════════════════════════
void updateSensor(uint32_t now) {
  if (now - lastSensorMs < SENSOR_INTERVAL) return;
  lastSensorMs = now;
  float t = dht.readTemperature();
  float h = dht.readHumidity();
  if (!isnan(t)) sensorTemp  = t;
  if (!isnan(h)) sensorHumid = h;
}

// ════════════════════════════════════════════════════════════
//   ALARM / BUZZER
// ════════════════════════════════════════════════════════════
void startAlarm() {
  buzzerActive = true;
  alarmPhase   = 0;
  alarmNextMs  = millis();
}
void stopAlarm() {
  buzzerActive = false;
  noTone(PIN_BUZZER);
}
void handleAlarm(uint32_t now) {
  if (!buzzerActive) return;
  if (now < alarmNextMs) return;

  // SOS-style: ... --- ... pattern (tones)
  static const uint16_t SOS_FREQ[]  = {1000,1000,1000, 800,800,800, 1000,1000,1000};
  static const uint16_t SOS_DUR[]   = { 80,  80,  80, 200,200,200,   80,  80,  80};
  static const uint16_t SOS_GAP[]   = { 80, 100,200,  200,200,500,   80,100, 600};

  uint8_t idx = alarmPhase % 9;
  tone(PIN_BUZZER, SOS_FREQ[idx], SOS_DUR[idx]);
  alarmNextMs = now + SOS_DUR[idx] + SOS_GAP[idx];
  alarmPhase++;
}

// ── Button click ─────────────────────────────────────────────
void playClick() {
  tone(PIN_BUZZER, 1200, 20);
}

// ── Boot chime: ascending arpeggio ───────────────────────────
void playBootChime() {
  uint16_t notes[] = {523, 659, 784, 1047};
  for (uint8_t i=0; i<4; i++) {
    tone(PIN_BUZZER, notes[i], 120);
    delay(140);
  }
  noTone(PIN_BUZZER);
}

// ── Hourly chime: Westminster-style 4 tones ───────────────────
void playHourlyChime() {
  // Non-blocking version: schedule tones (simplified single beep for safety)
  uint16_t notes[] = {784, 659, 523, 659};
  for (uint8_t i=0; i<4; i++) {
    tone(PIN_BUZZER, notes[i], 150);
    delay(200);
  }
  noTone(PIN_BUZZER);
}

// ── Timer start: rising chirp ─────────────────────────────────
void playTimerStart() {
  tone(PIN_BUZZER, 600, 60);
  delay(80);
  tone(PIN_BUZZER, 900, 60);
  delay(80);
  noTone(PIN_BUZZER);
}

// ── Lap / Stop chime: victory jingle ─────────────────────────
void playLapChime() {
  uint16_t notes[] = {784, 784, 784, 1047};
  uint16_t durs[]  = {80,  80,  80,  300};
  for (uint8_t i=0; i<4; i++) {
    tone(PIN_BUZZER, notes[i], durs[i]);
    delay(durs[i] + 30);
  }
  noTone(PIN_BUZZER);
}

// ════════════════════════════════════════════════════════════
//   DISPLAY RENDERING
// ════════════════════════════════════════════════════════════
void renderScreen() {
  uint32_t now = millis();
  tickClock(now);

  display.clearDisplay();

  switch (currentScreen) {
    case SCR_CLOCK:     drawClock();     break;
    case SCR_TIMER:     drawTimer();     break;
    case SCR_STOPWATCH: drawStopwatch(); break;
    case SCR_TEMP:      drawTemp();      break;
    case SCR_HUMID:     drawHumid();     break;
    case SCR_DATE:      drawDate();      break;
  }

  display.display();
}

// ─── Helper: draw yellow-zone label ─────────────────────────
void drawLabel(const char* text) {
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  uint8_t len = strlen(text);
  uint8_t x   = (SCREEN_W - len*6) / 2;
  display.setCursor(x, 4);
  display.print(text);
}

// ─── Helper: zero-padded 2-digit ────────────────────────────
void printPad2(uint8_t v) {
  if (v < 10) display.print('0');
  display.print(v);
}

// ─── Screen 1: Clock ────────────────────────────────────────
void drawClock() {
  // Yellow zone: label
  drawLabel("CLOCK");

  // Separator line
  display.drawFastHLine(0, 14, SCREEN_W, SSD1306_WHITE);

  // Blue zone: Big HH:MM
  uint8_t h12 = clk_h % 12;
  if (h12 == 0) h12 = 12;
  bool pm = (clk_h >= 12);

  display.setTextSize(3);
  display.setTextColor(SSD1306_WHITE);

  // Center HH:MM
  char buf[6];
  snprintf(buf, sizeof(buf), "%02d:%02d", h12, clk_m);
  uint8_t x = (SCREEN_W - 5*18) / 2; // textSize3 = ~18px/char
  display.setCursor(x, 20);
  display.print(buf);

  // AM/PM + seconds on bottom row
  display.setTextSize(1);
  display.setCursor(2, 55);
  display.print(pm ? "PM" : "AM");

  display.setCursor(50, 55);
  display.print(':');
  printPad2(clk_s);

  // Colon blink every second
  if (clk_s % 2 == 0) {
    display.fillRect(x + 36, 20, 4, 22, SSD1306_BLACK);
  }
}

// ─── Screen 2: Timer ────────────────────────────────────────
void drawTimer() {
  drawLabel("TIMER");
  display.drawFastHLine(0, 14, SCREEN_W, SSD1306_WHITE);

  if (timerState == TM_SET) {
    // Show digit entry: [H][T][U] with cursor under active digit
    display.setTextSize(3);
    // Positions: digit 0=hundreds, 1=tens, 2=units
    // Layout: "_ _ _" mins
    uint8_t startX = 14;
    uint8_t spacing = 36;
    for (uint8_t i=0; i<3; i++) {
      uint8_t dx = startX + i*spacing;
      display.setCursor(dx, 20);
      display.print(tm_digits[i]);
      if (i == tm_curDigit) {
        display.fillRect(dx, 44, 14, 2, SSD1306_WHITE);
      }
    }
    // Min label
    display.setTextSize(1);
    display.setCursor(115, 26);
    display.print('m');
    // Instruction
    display.setCursor(2, 55);
    display.print(F("B2:+  LB2:MOVE>START"));

  } else if (timerState == TM_RUNNING || timerState == TM_PAUSED) {
    // Big countdown MM:SS
    uint32_t rem = tm_remainMs;
    uint16_t m   = rem / 60000;
    uint8_t  s   = (rem % 60000) / 1000;

    display.setTextSize(3);
    char buf[6];
    snprintf(buf, sizeof(buf), "%02d:%02d", m, s);
    uint8_t x = (SCREEN_W - 5*18) / 2;
    display.setCursor(x, 20);
    display.print(buf);

    display.setTextSize(1);
    display.setCursor(2, 55);
    display.print(timerState == TM_RUNNING ? "RUN " : "PAUSED");
    display.setCursor(70, 55);
    display.print(F("LB2:RST"));

  } else if (timerState == TM_ALARM) {
    // Flashing DONE
    if ((millis()/400) % 2) {
      display.setTextSize(3);
      uint8_t x = (SCREEN_W - 4*18) / 2;
      display.setCursor(x, 22);
      display.print(F("DONE"));
    }
    display.setTextSize(1);
    display.setCursor(20, 55);
    display.print(F("B2: STOP ALARM"));
  }
}

// ─── Screen 3: Stopwatch ────────────────────────────────────
void drawStopwatch() {
  drawLabel("STOPWATCH");
  display.drawFastHLine(0, 14, SCREEN_W, SSD1306_WHITE);

  uint32_t t   = sw_showLap ? sw_lap : sw_elapsed;
  uint8_t  h   = t / 3600000UL;
  uint8_t  m   = (t % 3600000UL) / 60000;
  uint8_t  s   = (t % 60000) / 1000;
  uint8_t  ms  = (t % 1000) / 10;

  if (h > 0) {
    // HH:MM:SS
    display.setTextSize(2);
    char buf[9];
    snprintf(buf, sizeof(buf), "%02d:%02d:%02d", h, m, s);
    display.setCursor(4, 22);
    display.print(buf);
  } else {
    // MM:SS.ms — large
    display.setTextSize(3);
    char buf[6];
    snprintf(buf, sizeof(buf), "%02d:%02d", m, s);
    uint8_t x = (SCREEN_W - 5*18) / 2;
    display.setCursor(x, 18);
    display.print(buf);
    // millis small
    display.setTextSize(1);
    display.setCursor(98, 42);
    char ms2[3]; snprintf(ms2, 3, "%02d", ms);
    display.print('.');
    display.print(ms2);
  }

  // Status + instruction
  display.setTextSize(1);
  display.setCursor(2, 55);
  const char* stat = (swState==SW_RUNNING) ? "RUN"
                   : (swState==SW_STOPPED)  ? (sw_showLap ? "LAP" : "STP")
                   :                          "IDL";
  display.print(stat);
  display.setCursor(50, 55);
  display.print(F("B2:GO LB2:RST"));
}

// ─── Screen 4: Temperature ───────────────────────────────────
void drawTemp() {
  drawLabel("TEMPERATURE");
  display.drawFastHLine(0, 14, SCREEN_W, SSD1306_WHITE);

  display.setTextSize(3);
  char buf[7];
  dtostrf(sensorTemp, 4, 1, buf);
  uint8_t x = (SCREEN_W - strlen(buf)*18) / 2;
  display.setCursor(x < 0 ? 0 : x, 20);
  display.print(buf);

  // Degree C
  display.setTextSize(2);
  display.print(F("\xF7""C"));

  // Comfort indicator
  display.setTextSize(1);
  display.setCursor(30, 55);
  if (sensorTemp < 18)      display.print(F("COLD"));
  else if (sensorTemp < 26) display.print(F("COMFORTABLE"));
  else if (sensorTemp < 35) display.print(F("WARM"));
  else                      display.print(F("HOT!"));
}

// ─── Screen 5: Humidity ─────────────────────────────────────
void drawHumid() {
  drawLabel("HUMIDITY");
  display.drawFastHLine(0, 14, SCREEN_W, SSD1306_WHITE);

  display.setTextSize(3);
  char buf[6];
  dtostrf(sensorHumid, 3, 0, buf);
  uint8_t x = (SCREEN_W - (strlen(buf)+1)*18) / 2;
  display.setCursor(x < 0 ? 0 : x, 20);
  display.print(buf);
  display.print('%');

  // Humidity bar
  uint8_t barW = (uint8_t)(sensorHumid * 1.24f); // 0–124px
  display.drawRect(2, 52, 124, 8, SSD1306_WHITE);
  display.fillRect(2, 52, barW, 8, SSD1306_WHITE);

  display.setTextSize(1);
  display.setCursor(2, 56);
  if (sensorHumid < 30)      { display.setTextColor(SSD1306_BLACK); display.print(F("DRY")); }
  else if (sensorHumid < 60) { display.setTextColor(SSD1306_BLACK); display.print(F("OK")); }
  else                       { display.setTextColor(SSD1306_BLACK); display.print(F("HUMID")); }
  display.setTextColor(SSD1306_WHITE);
}

// ─── Screen 6: Date ─────────────────────────────────────────
void drawDate() {
  drawLabel("DATE");
  display.drawFastHLine(0, 14, SCREEN_W, SSD1306_WHITE);

  // Day of week
  display.setTextSize(1);
  display.setCursor(44, 18);
  display.print(dayNames[clk_wday]);

  // DD Mon YYYY
  display.setTextSize(2);
  char buf[12];
  snprintf(buf, sizeof(buf), "%02d %s", clk_day, monthNames[clk_month-1]);
  uint8_t x = (SCREEN_W - strlen(buf)*12) / 2;
  display.setCursor(x < 0 ? 0 : x, 28);
  display.print(buf);

  display.setTextSize(2);
  char yr[5]; snprintf(yr, 5, "%04d", clk_year);
  x = (SCREEN_W - 4*12) / 2;
  display.setCursor(x, 46);
  display.print(yr);
}

// ─── Splash Screen ──────────────────────────────────────────
void showSplash() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  display.setTextSize(1);
  display.setCursor(22, 2);
  display.print(F("SMART CLOCK v1.0"));

  display.drawFastHLine(0, 14, SCREEN_W, SSD1306_WHITE);

  display.setTextSize(2);
  display.setCursor(10, 20);
  display.print(F("NodeMCU"));

  display.setTextSize(1);
  display.setCursor(14, 40);
  display.print(F("Nepal UTC+5:45"));

  display.setCursor(22, 52);
  display.print(F("Connecting..."));

  display.display();
}
