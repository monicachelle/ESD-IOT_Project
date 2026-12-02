/*
============================================================
                    VALERIA
             SMART IRRIGATION SYSTEM
                  EXPO VERSION
Board: ESP32 Dev Module

Rain sensor is DISPLAY ONLY; it does not affect pump decisions.
============================================================
*/

#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <Wire.h>
#include <DHT.h>
#include <BH1750.h>
#include <LiquidCrystal_I2C.h>
#include <time.h>
#include <ESPmDNS.h>

// ======================== WIFI ==============================
const char *WIFI_SSID = "Asritha";
const char *WIFI_PASSWORD = "asritha@123";

WebServer server(80);
Preferences preferences;

// ======================== PINS =============================
#define DHT_PIN 4
#define DHT_TYPE DHT22
#define LDR_PIN 34
#define TANK_PIN 35
#define RAIN_PIN 36
#define FLOW_PIN 27
#define RELAY_PIN 26
#define BUZZER_PIN 25
#define GREEN_LED 18
#define RED_LED 19
#define I2C_SDA 21
#define I2C_SCL 22

// ======================== DEVICES ===========================
DHT dht(DHT_PIN, DHT_TYPE);
BH1750 lightMeter;
LiquidCrystal_I2C lcd(0x27, 16, 2);

// ======================== SETTINGS ==========================
const bool RELAY_ACTIVE_LOW = true;
const bool EXPO_MODE = true;

const float REAL_HIGH_TEMP = 30.0;
const float REAL_LOW_HUMIDITY = 50.0;
const float REAL_BRIGHT_LUX = 15000.0;

const float EXPO_HIGH_TEMP = 27.0;
const float EXPO_LOW_HUMIDITY = 75.0;
const float EXPO_BRIGHT_LUX = 500.0;

// Pump runs until target volume OR 5-minute safety limit, whichever comes first.
const float TARGET_ML = 2000.0; // Adjust after calibrating your flow sensor
const unsigned long MAX_PUMP_TIME = 300000UL; // 5 minutes
const unsigned long PUMP_STARTUP_GRACE = 3000UL;
const unsigned long NO_FLOW_TIMEOUT = 10000UL;
const unsigned long EXPO_COOLDOWN = 120000UL;
const unsigned long REAL_COOLDOWN = 21600000UL;

const int TANK_RAW_EMPTY = 500;
const int TANK_RAW_FULL = 2600;
const int MIN_TANK_PERCENT = 20;
const bool EXPO_IGNORE_TANK_SAFETY = false; // Tank safety enabled

const float PULSES_PER_LITER = 450.0;

// Rain calibration:
// Read rainfallRaw in Serial Monitor with the sensor DRY and WET.
// Set these to your measured values. This supports either sensor polarity.
const int RAIN_DRY_RAW = 3200; // CHANGE to your actual dry reading
const int RAIN_WET_RAW = 1800; // CHANGE to your actual wet reading
const int RAIN_DEADBAND = 150; // helps avoid flickering around the threshold

// ======================== FLOW ==============================
volatile unsigned long flowPulses = 0;
portMUX_TYPE flowMux = portMUX_INITIALIZER_UNLOCKED;

unsigned long cycleStartPulses = 0;
unsigned long lastObservedFlowPulses = 0;
unsigned long lastFlowPulseTime = 0;

void IRAM_ATTR countFlow() {
  portENTER_CRITICAL_ISR(&flowMux);
  flowPulses++;
  portEXIT_CRITICAL_ISR(&flowMux);
}

unsigned long snapshotFlowPulses() {
  unsigned long value;
  portENTER_CRITICAL(&flowMux);
  value = flowPulses;
  portEXIT_CRITICAL(&flowMux);
  return value;
}

// ======================== SENSOR VALUES =====================
float temperatureC = 0;
float humidity = 0;
float lux = 0;
int tankPercent = 0;
int tankRaw = 0;

int rainfallRaw = 0;
bool rainDetected = false;

float flowRateLMin = 0;
float deliveredML = 0;

bool dhtOK = false;
bool lightOK = false;
bool tankOK = false;

// ======================== PUMP ==============================
bool pumpOn = false;
bool automaticMode = false;
bool pumpStartedAutomatically = false;
bool pumpFault = false;
bool lowTankAlarm = false;

unsigned long pumpStartTime = 0;
unsigned long lastAutomaticStop = 0;

unsigned long lastSensorRead = 0;
unsigned long lastLCDUpdate = 0;
unsigned long lastDateCheck = 0;
unsigned long lastWiFiReconnect = 0;
bool networkServicesStarted = false;

int lcdPage = 0;

float todayML = 0;
String todayDate = "";

struct WateringEvent {
  String timestamp;
  float amountML;
  String mode;
};

const int MAX_EVENTS = 30;
WateringEvent events[MAX_EVENTS];
int eventCount = 0;

// ======================== RELAY / TANK ALARM =================
void writeRelay(bool on) {
  if (RELAY_ACTIVE_LOW) {
    digitalWrite(RELAY_PIN, on ? LOW : HIGH);
  } else {
    digitalWrite(RELAY_PIN, on ? HIGH : LOW);
  }
}

bool tankAllowsPump() {
  if (EXPO_MODE && EXPO_IGNORE_TANK_SAFETY) return true;
  return tankOK && tankPercent > MIN_TANK_PERCENT;
}

void updateTankAlarm() {
  // Alarm is active at or below the low-tank threshold, including sensor failure.
  lowTankAlarm = (!tankOK || tankPercent <= MIN_TANK_PERCENT);
  digitalWrite(BUZZER_PIN, lowTankAlarm ? HIGH : LOW);
  if (lowTankAlarm) digitalWrite(RED_LED, HIGH);
  else if (!pumpFault) digitalWrite(RED_LED, LOW);
}

// ======================== TIME ==============================
String getTimestamp() {
  struct tm ti;
  if (!getLocalTime(&ti, 100)) return "Time not synced";
  char buffer[30];
  strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", &ti);
  return String(buffer);
}

String getCurrentDate() {
  struct tm ti;
  if (!getLocalTime(&ti, 100)) return "";
  char buffer[11];
  strftime(buffer, sizeof(buffer), "%Y-%m-%d", &ti);
  return String(buffer);
}

// ======================== STORAGE ===========================
void saveEvents() {
  if (!preferences.begin("valeria", false)) {
    Serial.println("WARNING: Cannot open Preferences for writing");
    return;
  }
  preferences.putInt("count", eventCount);
  preferences.putFloat("todayMl", todayML);
  preferences.putString("todayDate", todayDate);

  for (int i = 0; i < eventCount; i++) {
    String ts = "ts" + String(i);
    String ml = "ml" + String(i);
    String md = "mode" + String(i);
    preferences.putString(ts.c_str(), events[i].timestamp);
    preferences.putFloat(ml.c_str(), events[i].amountML);
    preferences.putString(md.c_str(), events[i].mode);
  }
  preferences.end();
}

void loadEvents() {
  if (!preferences.begin("valeria", true)) {
    Serial.println("WARNING: Cannot open Preferences for reading");
    return;
  }
  eventCount = constrain(preferences.getInt("count", 0), 0, MAX_EVENTS);
  todayML = preferences.getFloat("todayMl", 0);
  todayDate = preferences.getString("todayDate", "");

  for (int i = 0; i < eventCount; i++) {
    String ts = "ts" + String(i);
    String ml = "ml" + String(i);
    String md = "mode" + String(i);
    events[i].timestamp = preferences.getString(ts.c_str(), "Unknown");
    events[i].amountML = preferences.getFloat(ml.c_str(), 0);
    events[i].mode = preferences.getString(md.c_str(), "MANUAL");
  }
  preferences.end();
}

void updateDailyTotalDate() {
  String date = getCurrentDate();
  if (date.length() == 0) return;
  if (todayDate.length() == 0) {
    todayDate = date;
    saveEvents();
  } else if (todayDate != date) {
    todayDate = date;
    todayML = 0;
    saveEvents();
  }
}

// ======================== EVENT LOG =========================
void recordEvent(float amount, const String &mode) {
  int index;
  if (eventCount < MAX_EVENTS) {
    index = eventCount++;
  } else {
    for (int i = 1; i < MAX_EVENTS; i++) events[i - 1] = events[i];
    index = MAX_EVENTS - 1;
  }
  events[index].timestamp = getTimestamp();
  events[index].amountML = amount;
  events[index].mode = mode;
  todayML += amount;
  saveEvents();
}

// ======================== START PUMP ========================
bool startPump() {
  if (pumpOn) return false;

  if (pumpFault && !automaticMode) {
    Serial.println("Manual retry: clearing previous fault");
    pumpFault = false;
  }
  if (pumpFault) {
    if (EXPO_MODE) pumpFault = false;
    else {
      Serial.println("PUMP BLOCKED: clear fault first");
      return false;
    }
  }

  if (!tankAllowsPump()) {
    Serial.println("PUMP BLOCKED: low tank or tank sensor unavailable");
    updateTankAlarm();
    return false;
  }

  cycleStartPulses = snapshotFlowPulses();
  lastObservedFlowPulses = cycleStartPulses;
  pumpStartTime = millis();
  lastFlowPulseTime = pumpStartTime;
  deliveredML = 0;
  flowRateLMin = 0;
  pumpStartedAutomatically = automaticMode;
  pumpOn = true;

  writeRelay(true);
  digitalWrite(GREEN_LED, HIGH);
  if (!lowTankAlarm && !pumpFault) digitalWrite(RED_LED, LOW);

  Serial.println("VALERIA: PUMP ON");
  Serial.println(automaticMode ? "Mode: AUTO" : "Mode: MANUAL");
  return true;
}

// ======================== STOP PUMP =========================
void stopPump(String reason) {
  if (!pumpOn) return;

  pumpOn = false;
  writeRelay(false);
  digitalWrite(GREEN_LED, LOW);

  if (reason == "FAULT") {
    pumpFault = true;
    digitalWrite(RED_LED, HIGH);
    // Audible fault pulse only if low-tank alarm is not already sounding.
    if (!lowTankAlarm) {
      digitalWrite(BUZZER_PIN, HIGH);
      delay(300);
      digitalWrite(BUZZER_PIN, LOW);
    }
  } else {
    updateTankAlarm();
  }

  unsigned long pulses = snapshotFlowPulses() - cycleStartPulses;
  deliveredML = (pulses / PULSES_PER_LITER) * 1000.0f;
  flowRateLMin = 0;
  recordEvent(deliveredML, pumpStartedAutomatically ? "AUTO" : "MANUAL");

  Serial.println("VALERIA: PUMP OFF");
  Serial.print("Reason: ");
  Serial.println(reason);
  Serial.print("Delivered: ");
  Serial.print(deliveredML, 1);
  Serial.println(" mL");

  if (pumpStartedAutomatically) lastAutomaticStop = millis();
}

// ======================== READ SENSORS ======================
void readSensors() {
  float t = dht.readTemperature();
  float h = dht.readHumidity();

  if (!isnan(t) && !isnan(h)) {
    temperatureC = t;
    humidity = h;
    dhtOK = true;
  } else {
    dhtOK = false;
    Serial.println("DHT22 read error");
  }

  float newLux = lightMeter.readLightLevel();
  if (newLux >= 0) {
    lux = newLux;
    lightOK = true;
  } else {
    lightOK = false;
  }

  tankRaw = analogRead(TANK_PIN);
  int span = TANK_RAW_FULL - TANK_RAW_EMPTY;
  if (span != 0) {
    long percent = ((long)tankRaw - TANK_RAW_EMPTY) * 100L / span;
    tankPercent = constrain((int)percent, 0, 100);
    tankOK = true;
  } else {
    tankPercent = 0;
    tankOK = false;
  }
  updateTankAlarm();

  rainfallRaw = analogRead(RAIN_PIN);
  // Hysteresis avoids rapid rain/no-rain flickering near the threshold.
  if (RAIN_DRY_RAW > RAIN_WET_RAW) {
    if (!rainDetected && rainfallRaw < (RAIN_DRY_RAW + RAIN_WET_RAW) / 2 - RAIN_DEADBAND)
      rainDetected = true;
    else if (rainDetected && rainfallRaw > (RAIN_DRY_RAW + RAIN_WET_RAW) / 2 + RAIN_DEADBAND)
      rainDetected = false;
  } else {
    if (!rainDetected && rainfallRaw > (RAIN_DRY_RAW + RAIN_WET_RAW) / 2 + RAIN_DEADBAND)
      rainDetected = true;
    else if (rainDetected && rainfallRaw < (RAIN_DRY_RAW + RAIN_WET_RAW) / 2 - RAIN_DEADBAND)
      rainDetected = false;
  }

  if (!pumpOn) flowRateLMin = 0;

  Serial.println();
  Serial.println("========== VALERIA ==========");
  Serial.printf("Temperature : %.1f C\n", temperatureC);
  Serial.printf("Humidity    : %.1f %%\n", humidity);
  Serial.printf("Light       : %.0f lux\n", lux);
  Serial.printf("Tank raw    : %d\n", tankRaw);
  Serial.printf("Tank        : %d %%\n", tankPercent);
  Serial.printf("Rain ADC    : %d\n", rainfallRaw);
  Serial.printf("Rain Status : %s\n", rainDetected ? "RAIN DETECTED" : "NO RAIN");
  Serial.printf("Flow        : %.2f L/min\n", flowRateLMin);
  Serial.printf("Delivered   : %.1f mL\n", deliveredML);
  Serial.printf("Pump        : %s\n", pumpOn ? "ON" : "OFF");
  Serial.println("=============================");
}

// ======================== DEMAND SCORE ======================
int calculateDemandScore() {
  if (!dhtOK || !lightOK) return 0;
  float tempLimit = EXPO_MODE ? EXPO_HIGH_TEMP : REAL_HIGH_TEMP;
  float humLimit = EXPO_MODE ? EXPO_LOW_HUMIDITY : REAL_LOW_HUMIDITY;
  float lightLimit = EXPO_MODE ? EXPO_BRIGHT_LUX : REAL_BRIGHT_LUX;

  int score = 0;
  if (temperatureC >= tempLimit) score++;
  if (humidity <= humLimit) score++;
  if (lux >= lightLimit) score++;
  return score;
}

bool irrigationRequired() {
  if (!automaticMode || pumpOn) return false;
  if (pumpFault && !EXPO_MODE) return false;
  if (!tankAllowsPump()) return false;
  if (calculateDemandScore() < 2) return false;

  unsigned long cooldown = EXPO_MODE ? EXPO_COOLDOWN : REAL_COOLDOWN;
  if (lastAutomaticStop != 0 && millis() - lastAutomaticStop < cooldown) return false;
  return true;
}

// ======================== PUMP SAFETY =======================
void checkPumpSafety() {
  if (!pumpOn) return;

  unsigned long now = millis();
  unsigned long pulses = snapshotFlowPulses();
  unsigned long cyclePulses = pulses - cycleStartPulses;
  unsigned long runtime = now - pumpStartTime;
  deliveredML = (cyclePulses / PULSES_PER_LITER) * 1000.0f;

  if (runtime > 0) {
    float liters = cyclePulses / PULSES_PER_LITER;
    flowRateLMin = liters * 60000.0f / runtime;
  }

  if (pulses != lastObservedFlowPulses) {
    lastObservedFlowPulses = pulses;
    lastFlowPulseTime = now;
  }

  if (!tankAllowsPump()) {
    stopPump("LOW_TANK");
    return;
  }
  if (deliveredML >= TARGET_ML) {
    stopPump("TARGET_REACHED");
    return;
  }
  if (runtime >= MAX_PUMP_TIME) {
    stopPump("MAX_TIME_5_MIN");
    return;
  }

  if (now - pumpStartTime >= PUMP_STARTUP_GRACE &&
      now - lastFlowPulseTime >= NO_FLOW_TIMEOUT) {
    if (EXPO_MODE) {
      static unsigned long lastWarning = 0;
      if (now - lastWarning >= 5000) {
        lastWarning = now;
        Serial.println("WARNING: Pump ON but no flow pulses detected.");
      }
    } else {
      Serial.println("FAULT: No water flow detected");
      stopPump("FAULT");
    }
  }
}

// ======================== LCD ===============================
void updateLCD() {
  if (millis() - lastLCDUpdate < 3000) return;
  lastLCDUpdate = millis();
  lcd.clear();

  if (lcdPage == 0) {
    lcd.setCursor(0, 0); lcd.print("VALERIA");
    lcd.setCursor(0, 1); lcd.print(pumpOn ? "PUMP: ON" : "PUMP: OFF");
  } else if (lcdPage == 1) {
    lcd.setCursor(0, 0); lcd.print("TEMP:"); lcd.print(temperatureC, 1); lcd.print("C");
    lcd.setCursor(0, 1); lcd.print("HUM:"); lcd.print(humidity, 0); lcd.print("%");
  } else if (lcdPage == 2) {
    lcd.setCursor(0, 0); lcd.print("LIGHT:");
    lcd.setCursor(0, 1); lcd.print(lux, 0); lcd.print(" lux");
  } else if (lcdPage == 3) {
    lcd.setCursor(0, 0); lcd.print("TANK:"); lcd.print(tankPercent); lcd.print("%");
    lcd.setCursor(0, 1); lcd.print(lowTankAlarm ? "LOW TANK! BUZZER" : "TANK SAFE");
  } else if (lcdPage == 4) {
    lcd.setCursor(0, 0); lcd.print("WATER:");
    lcd.setCursor(0, 1); lcd.print(deliveredML, 0); lcd.print(" mL");
  } else if (lcdPage == 5) {
    lcd.setCursor(0, 0); lcd.print("MODE:");
    lcd.setCursor(0, 1); lcd.print(automaticMode ? "AUTO" : "MANUAL");
  } else if (lcdPage == 6) {
    lcd.setCursor(0, 0); lcd.print("RAIN ADC:"); lcd.print(rainfallRaw);
    lcd.setCursor(0, 1); lcd.print(rainDetected ? "RAIN DETECTED" : "NO RAIN");
  }
  lcdPage++;
  if (lcdPage > 6) lcdPage = 0;
}

// ======================== JSON STATUS =======================
void handleStatus() {
  int score = calculateDemandScore();
  String json = "{";
  json += "\"project\":\"Valeria\",";
  json += "\"temperature\":" + String(temperatureC, 1) + ",";
  json += "\"humidity\":" + String(humidity, 1) + ",";
  json += "\"lux\":" + String(lux, 0) + ",";
  json += "\"tank\":" + String(tankPercent) + ",";
  json += "\"tankRaw\":" + String(tankRaw) + ",";
  json += "\"tankOK\":" + String(tankOK ? "true" : "false") + ",";
  json += "\"lowTankAlarm\":" + String(lowTankAlarm ? "true" : "false") + ",";
  json += "\"flow\":" + String(flowRateLMin, 2) + ",";
  json += "\"water\":" + String(deliveredML, 1) + ",";
  json += "\"today\":" + String(todayML, 1) + ",";
  json += "\"rainfallRaw\":" + String(rainfallRaw) + ",";
  json += "\"rainDetected\":" + String(rainDetected ? "true" : "false") + ",";
  json += "\"pump\":" + String(pumpOn ? "true" : "false") + ",";
  json += "\"relay\":" + String(pumpOn ? "true" : "false") + ",";
  json += "\"auto\":" + String(automaticMode ? "true" : "false") + ",";
  json += "\"fault\":" + String(pumpFault ? "true" : "false") + ",";
  json += "\"dhtOK\":" + String(dhtOK ? "true" : "false") + ",";
  json += "\"lightOK\":" + String(lightOK ? "true" : "false") + ",";
  json += "\"score\":" + String(score) + ",";
  json += "\"required\":" + String(irrigationRequired() ? "true" : "false") + ",";
  json += "\"temperatureCondition\":";
  json += (dhtOK && temperatureC >= (EXPO_MODE ? EXPO_HIGH_TEMP : REAL_HIGH_TEMP)) ? "true," : "false,";
  json += "\"humidityCondition\":";
  json += (dhtOK && humidity <= (EXPO_MODE ? EXPO_LOW_HUMIDITY : REAL_LOW_HUMIDITY)) ? "true," : "false,";
  json += "\"lightCondition\":";
  json += (lightOK && lux >= (EXPO_MODE ? EXPO_BRIGHT_LUX : REAL_BRIGHT_LUX)) ? "true," : "false,";
  json += "\"timestamp\":\"" + getTimestamp() + "\"}";
  server.send(200, "application/json", json);
}

// ======================== API ROUTES ========================
void handleMode() {
  if (!server.hasArg("value")) {
    server.send(400, "text/plain", "Missing mode"); return;
  }
  String mode = server.arg("value");
  if (mode == "auto") {
    automaticMode = true; Serial.println("MODE: AUTOMATIC");
  } else if (mode == "manual") {
    automaticMode = false; Serial.println("MODE: MANUAL");
  } else {
    server.send(400, "text/plain", "Invalid mode"); return;
  }
  server.send(200, "text/plain", "OK");
}

void handlePump() {
  if (!server.hasArg("value")) {
    server.send(400, "text/plain", "Missing value"); return;
  }
  String value = server.arg("value");
  if (value == "on") {
    if (automaticMode) {
      server.send(409, "text/plain", "Switch to MANUAL mode first"); return;
    }
    if (!startPump()) {
      server.send(409, "text/plain", "Pump blocked: check tank/fault/state"); return;
    }
  } else if (value == "off") {
    if (pumpOn) stopPump("MANUAL_STOP");
  } else {
    server.send(400, "text/plain", "Invalid command"); return;
  }
  server.send(200, "text/plain", "OK");
}

void handleClearFault() {
  if (pumpOn) {
    server.send(409, "text/plain", "Stop pump first"); return;
  }
  pumpFault = false;
  digitalWrite(RED_LED, lowTankAlarm ? HIGH : LOW);
  updateTankAlarm();
  server.send(200, "text/plain", "Fault cleared");
}

String escapeJSON(const String &value) {
  String out;
  for (unsigned int i = 0; i < value.length(); i++) {
    char c = value[i];
    if (c == '"' || c == '\\') out += '\\';
    if ((unsigned char)c >= 0x20) out += c;
  }
  return out;
}

void handleEvents() {
  String json = "[";
  for (int i = 0; i < eventCount; i++) {
    if (i) json += ",";
    json += "{\"timestamp\":\"" + escapeJSON(events[i].timestamp) + "\",";
    json += "\"amountML\":" + String(events[i].amountML, 1) + ",";
    json += "\"mode\":\"" + escapeJSON(events[i].mode) + "\"}";
  }
  json += "]";
  server.send(200, "application/json", json);
}

void handleCSV() {
  String csv = "Timestamp,Water Delivered (mL),Mode\n";
  for (int i = 0; i < eventCount; i++) {
    csv += events[i].timestamp + ",";
    csv += String(events[i].amountML, 1) + ",";
    csv += events[i].mode + "\n";
  }
  server.sendHeader("Content-Disposition", "attachment; filename=valeria_history.csv");
  server.send(200, "text/csv", csv);
}

// ======================== WEB DASHBOARD =====================
const char DASHBOARD[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head>
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Valeria</title>
<style>
*{box-sizing:border-box}
body{margin:0;background:#fff;color:#333;font-family:Arial,sans-serif}
.header{background:#8E79A8;color:white;padding:25px}
.header-inner,.container{max-width:1050px;margin:auto}
.container{padding:20px}
.topbar,.card,.status-box{border:1px solid #eee;border-radius:10px;padding:16px;margin-bottom:14px}
.topbar{display:flex;justify-content:space-between;flex-wrap:wrap;gap:10px}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(180px,1fr));gap:12px}
.card h3{font-size:15px;color:#555;font-weight:500}
.value{font-size:25px;font-weight:600;overflow-wrap:anywhere}
.unit{font-size:12px;color:#777}
.section{margin-top:20px}
.section-title{font-size:18px;margin-bottom:10px}
.status-main{font-size:18px;color:#8E79A8;font-weight:bold}
.condition{padding:12px 0;border-bottom:1px solid #eee;display:flex;justify-content:space-between;gap:10px}
button{padding:10px 14px;margin:4px;border:1px solid #8E79A8;border-radius:7px;background:white;color:#8E79A8;cursor:pointer}
.primary{background:#8E79A8;color:white}
.table-wrap{overflow-x:auto}
table{width:100%;border-collapse:collapse;font-size:13px}
td,th{text-align:left;padding:10px;border-bottom:1px solid #eee}
@media(max-width:600px){.container{padding:12px}}
</style></head><body>
<div class="header"><div class="header-inner"><h1>Valeria</h1>Smart Irrigation System</div></div>
<div class="container">
<div class="topbar"><div><b>Mode:</b> <span id="mode">Loading...</span></div><div><b>Updated:</b> <span id="time">--</span></div></div>
<div class="section"><div class="section-title">Sensor Readings</div><div class="grid">
<div class="card"><h3>Temperature</h3><div class="value"><span id="temp">--</span> <span class="unit">°C</span></div></div>
<div class="card"><h3>Humidity</h3><div class="value"><span id="humidity">--</span> <span class="unit">%</span></div></div>
<div class="card"><h3>Light</h3><div class="value"><span id="lux">--</span> <span class="unit">lux</span></div></div>
<div class="card"><h3>Tank Level</h3><div class="value"><span id="tank">--</span> <span class="unit">%</span></div><div class="unit">ADC: <span id="tankRaw">--</span></div></div>
<div class="card"><h3>Rainfall Sensor</h3><div class="value" id="rain">--</div><div class="unit">ADC: <span id="rainRaw">--</span></div></div>
<div class="card"><h3>Water Flow</h3><div class="value"><span id="flow">--</span> <span class="unit">L/min</span></div></div>
<div class="card"><h3>Water Delivered</h3><div class="value"><span id="water">--</span> <span class="unit">mL</span></div></div>
</div></div>
<div class="section"><div class="section-title">Irrigation Status</div><div class="status-box"><div id="decision" class="status-main">Checking...</div><p>Demand score: <b><span id="score">0</span> / 3</b></p></div></div>
<div class="section"><div class="section-title">Environmental Conditions</div><div class="card">
<div class="condition"><span>Temperature</span><b id="tc">--</b></div>
<div class="condition"><span>Humidity</span><b id="hc">--</b></div>
<div class="condition"><span>Light</span><b id="lc">--</b></div>
</div></div>
<div class="section"><div class="section-title">Pump Control</div><div class="card">
<div class="value" id="pump">PUMP OFF</div><p>Today's watering: <b><span id="today">0</span> mL</b></p>
<p id="tankAlarm" style="font-weight:bold"></p>
<button class="primary" onclick="setMode('auto')">AUTO</button><button onclick="setMode('manual')">MANUAL</button><br>
<button onclick="pump('on')">START PUMP</button><button onclick="pump('off')">STOP PUMP</button><button onclick="clearFault()">CLEAR FAULT</button><p id="message"></p>
</div></div>
<div class="section"><div class="section-title">Watering Journal</div><div class="card"><div class="table-wrap"><table>
<thead><tr><th>Timestamp</th><th>Water (mL)</th><th>Mode</th></tr></thead><tbody id="journal"><tr><td colspan="3">Loading...</td></tr></tbody>
</table></div><br><button class="primary" onclick="location.href='/api/events.csv'">Download CSV</button></div></div>
</div>
<script>
async function request(url){const r=await fetch(url);const t=await r.text();if(!r.ok)throw new Error(t);return t;}
async function updateDashboard(){try{
const r=await fetch('/api/status');if(!r.ok)throw new Error('Status request failed');const d=await r.json();
document.getElementById('temp').textContent=Number(d.temperature).toFixed(1);
document.getElementById('humidity').textContent=Number(d.humidity).toFixed(1);
document.getElementById('lux').textContent=Math.round(d.lux);
document.getElementById('tank').textContent=d.tank;
document.getElementById('tankRaw').textContent=d.tankRaw;
document.getElementById('rain').textContent=d.rainDetected?'RAIN DETECTED':'NO RAIN';
document.getElementById('rainRaw').textContent=d.rainfallRaw;
document.getElementById('flow').textContent=Number(d.flow).toFixed(2);
document.getElementById('water').textContent=Math.round(d.water);
document.getElementById('today').textContent=Math.round(d.today);
document.getElementById('mode').textContent=d.auto?'AUTOMATIC':'MANUAL';
document.getElementById('time').textContent=d.timestamp;
document.getElementById('score').textContent=d.score;
document.getElementById('pump').textContent=d.pump?'PUMP ON':'PUMP OFF';
document.getElementById('tankAlarm').textContent=d.lowTankAlarm?'LOW TANK — BUZZER ON':'Tank level safe';
const decision=document.getElementById('decision');
if(d.fault)decision.textContent='PUMP FAULT';
else if(d.lowTankAlarm)decision.textContent='LOW TANK — PUMP BLOCKED';
else if(d.required)decision.textContent='IRRIGATION REQUIRED';
else decision.textContent='IRRIGATION NOT REQUIRED';
document.getElementById('tc').textContent=d.dhtOK?(d.temperatureCondition?'Satisfied':'Not satisfied'):'Sensor unavailable';
document.getElementById('hc').textContent=d.dhtOK?(d.humidityCondition?'Satisfied':'Not satisfied'):'Sensor unavailable';
document.getElementById('lc').textContent=d.lightOK?(d.lightCondition?'Satisfied':'Not satisfied'):'Sensor unavailable';
}catch(e){document.getElementById('decision').textContent='DEVICE OFFLINE';}}
async function refreshHistory(){try{
const r=await fetch('/api/events');if(!r.ok)return;const a=await r.json();const body=document.getElementById('journal');body.textContent='';
if(!a.length){const tr=document.createElement('tr'),td=document.createElement('td');td.colSpan=3;td.textContent='No watering records yet.';tr.appendChild(td);body.appendChild(tr);return;}
a.slice().reverse().forEach(e=>{const tr=document.createElement('tr');[e.timestamp,Number(e.amountML).toFixed(1),e.mode].forEach(v=>{const td=document.createElement('td');td.textContent=v;tr.appendChild(td);});body.appendChild(tr);});
}catch(e){}}
async function setMode(v){try{document.getElementById('message').textContent=await request('/api/mode?value='+v);updateDashboard();}catch(e){alert(e.message);}}
async function pump(v){try{document.getElementById('message').textContent=await request('/api/pump?value='+v);updateDashboard();}catch(e){alert(e.message);}}
async function clearFault(){try{document.getElementById('message').textContent=await request('/api/clearfault');updateDashboard();}catch(e){alert(e.message);}}
setInterval(updateDashboard,1000);setInterval(refreshHistory,10000);updateDashboard();refreshHistory();
</script></body></html>
)rawliteral";

// ======================== WEB SERVER ========================
void handleRoot() {
  server.send_P(200, "text/html", DASHBOARD);
}

void initializeNetworkServices() {
  if (WiFi.status() != WL_CONNECTED || networkServicesStarted) return;
  configTzTime("IST-5:30", "pool.ntp.org", "time.google.com");
  if (MDNS.begin("valeria")) {
    MDNS.addService("http", "tcp", 80);
    Serial.println("mDNS: http://valeria.local");
  }
  networkServicesStarted = true;
}

// ======================== SETUP =============================
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n===== VALERIA EXPO FIRMWARE =====");

  digitalWrite(RELAY_PIN, RELAY_ACTIVE_LOW ? HIGH : LOW);
  pinMode(RELAY_PIN, OUTPUT);
  writeRelay(false);

  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(GREEN_LED, OUTPUT);
  pinMode(RED_LED, OUTPUT);
  pinMode(FLOW_PIN, INPUT_PULLUP);
  digitalWrite(BUZZER_PIN, LOW);
  digitalWrite(GREEN_LED, LOW);
  digitalWrite(RED_LED, LOW);

  analogReadResolution(12);
  dht.begin();
  Wire.begin(I2C_SDA, I2C_SCL);
  lcd.init();
  lcd.backlight();
  lcd.clear();
  lcd.print("VALERIA");
  lcd.setCursor(0, 1);
  lcd.print("Starting...");

  if (lightMeter.begin(BH1750::CONTINUOUS_HIGH_RES_MODE)) {
    lightOK = true; Serial.println("BH1750: OK");
  } else {
    lightOK = false; Serial.println("BH1750: ERROR");
  }

  attachInterrupt(digitalPinToInterrupt(FLOW_PIN), countFlow, FALLING);
  loadEvents();

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Connecting to Wi-Fi");
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000UL) {
    delay(500); Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("Dashboard IP: http://");
    Serial.println(WiFi.localIP());
    initializeNetworkServices();
  } else {
    Serial.println("Wi-Fi not connected. Will retry.");
  }

  server.on("/", handleRoot);
  server.on("/api/status", handleStatus);
  server.on("/api/mode", handleMode);
  server.on("/api/pump", handlePump);
  server.on("/api/clearfault", handleClearFault);
  server.on("/api/events.csv", handleCSV);
  server.on("/api/events", handleEvents);
  server.begin();
  Serial.println("Web server started.");

  readSensors();
  updateDailyTotalDate();
  lcd.clear();
  lcd.print("VALERIA READY");
  lcd.setCursor(0, 1);
  lcd.print("EXPO MODE");
}

// ======================== LOOP ==============================
void loop() {
  server.handleClient();

  if (WiFi.status() == WL_CONNECTED) {
    if (!networkServicesStarted) {
      Serial.print("Dashboard IP: http://");
      Serial.println(WiFi.localIP());
      initializeNetworkServices();
    }
  } else if (millis() - lastWiFiReconnect >= 10000UL) {
    lastWiFiReconnect = millis();
    WiFi.reconnect();
  }

  if (millis() - lastDateCheck >= 60000UL) {
    lastDateCheck = millis();
    updateDailyTotalDate();
  }

  if (millis() - lastSensorRead >= 2500UL) {
    lastSensorRead = millis();
    readSensors();
  }

  checkPumpSafety();

  if (automaticMode && !pumpOn && !pumpFault && irrigationRequired()) {
    Serial.println("IRRIGATION REQUIRED");
    Serial.print("Demand score: ");
    Serial.print(calculateDemandScore());
    Serial.println("/3");
    startPump();
  }

  updateLCD();
  delay(10);
}
