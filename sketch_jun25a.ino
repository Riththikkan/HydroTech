#include <WiFi.h>
#include <WebServer.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <Preferences.h>
#include <math.h>
#include <time.h>

// WiFi credentials
const char* ssid = "Selva family "; //R A G N A R  ®️
const char* password = "Selva2009"; //12345678

// Sensor setup
const int SENSOR_PIN = 4;
float calibrationFactor = 7.5;
volatile uint16_t pulseCount = 0;
unsigned long lastMillis = 0;
const long interval = 1000;

// Pipe properties
const float pipeDiameter = 0.0127;
const float pipeArea = 3.1416 * pow(pipeDiameter / 2, 2);

// Relay pin
#define RELAY_PIN 5

// LCD
LiquidCrystal_I2C lcd(0x27, 16, 2);

// Web + EEPROM
WebServer server(80);
Preferences preferences;

// LCD switching
unsigned long lastDisplaySwitch = 0;
int displayScreen = 0;
const int displayInterval = 3000;

// Monthly reset timing
const unsigned long thirtyDaysInSeconds = 30UL * 24UL * 60UL * 60UL; // 30 days in seconds

// Struct to hold persistent water data
struct WaterData {
  float totalLiters;         // Total usage since meter installation (never auto-reset)
  float monthlyLiters;       // Usage within current month (resets every 30 days)
  float dailyLiters;         // Usage within current day
  int totalUnits;            // Monthly units (monthlyLiters / 1000)
  int lastRecordedDay;
  unsigned long lastMonthlyReset;
};

WaterData waterData;

// ISR for pulse counting
void IRAM_ATTR pulseCounter() {
  pulseCount++;
}

// Save all water data to Preferences
void saveWaterData() {
  preferences.putBytes("waterData", &waterData, sizeof(waterData));
}

// Load water data from Preferences
void loadWaterData() {
  size_t len = preferences.getBytesLength("waterData");
  if (len == sizeof(waterData)) {
    preferences.getBytes("waterData", &waterData, sizeof(waterData));
  } else {
    // Initialize default values if no valid data found
    waterData.totalLiters = 0.0;
    waterData.monthlyLiters = 0.0;
    waterData.dailyLiters = 0.0;
    waterData.totalUnits = 0;
    waterData.lastRecordedDay = -1;
    waterData.lastMonthlyReset = 0;
  }
}

// Web interface
void handleRoot() {
  server.send(200, "text/html", R"rawliteral(
    <!DOCTYPE html>
    <html>
    <head>
      <title>Water Flow Monitor</title>
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <link href="https://fonts.googleapis.com/icon?family=Material+Icons" rel="stylesheet">
      <style>
        body {
          background: #f0f4f8;
          font-family: 'Segoe UI', Arial, sans-serif;
          margin: 0; padding: 0;
        }
        .container {
          max-width: 400px;
          margin: 40px auto;
          background: #fff;
          border-radius: 16px;
          box-shadow: 0 4px 16px rgba(0,0,0,0.08);
          padding: 32px 24px;
          text-align: center;
        }
        h1 { color: #2196F3; margin-bottom: 16px; }
        .reading { font-size: 2.5em; margin: 24px 0 8px 0; font-weight: bold; }
        .label { font-size: 1.1em; color: #555; margin-bottom: 12px; }
        .icon { font-size: 2em; vertical-align: middle; margin-right: 8px; }
        .footer { margin-top: 32px; font-size: 0.95em; color: #888; }
        .live { display: inline-block; width: 10px; height: 10px; background: #4caf50; border-radius: 50%; margin-left: 10px; animation: blink 1s infinite; }
        button {
          margin-top: 12px;
          padding: 8px 14px;
          background: #f44336;
          color: white;
          border: none;
          border-radius: 8px;
          cursor: pointer;
          font-size: 0.95em;
        }
        button:hover { background: #d32f2f; }
        @keyframes blink { 0%, 100% { opacity: 1; } 50% { opacity: 0.3; } }
      </style>
      <script>
        function fetchData() {
          fetch('/data')
            .then(response => response.json())
            .then(data => {
              document.getElementById('flow').textContent = data.flowRate.toFixed(2);
              document.getElementById('total').textContent = data.totalLiters.toFixed(3);
              document.getElementById('monthly').textContent = data.monthlyLiters.toFixed(3);
              document.getElementById('units').textContent = data.totalUnits;
              document.getElementById('pressure').textContent = data.pressureBar.toFixed(3);
              document.getElementById('daily').textContent = data.dailyLiters.toFixed(3);
            });
        }

        function resetUsage() {
          if (confirm("Are you sure you want to reset the monthly usage?")) {
            fetch('/reset')
              .then(() => fetchData());
          }
        }

        function relayOn() {
          fetch('/on');
        }

        function relayOff() {
          fetch('/off');
        }

        setInterval(fetchData, 1000);
        window.onload = fetchData;
      </script>
    </head>
    <body>
      <div class="container">
        <h1>&#128167 Water Flow Monitor <span class="live"></span></h1>

        <div class="label"><span class="icon material-icons">water_drop</span>Flow Rate</div>
        <div class="reading"><span id="flow">0.00</span> <span style="font-size:0.5em;">L/min</span></div>

        <div class="label"><span class="icon material-icons">opacity</span>Total Volume (Since Installation)</div>
        <div class="reading"><span id="total">0.000</span> <span style="font-size:0.5em;">L</span></div>

        <div class="label"><span class="icon material-icons">calendar_view_month</span>Monthly Volume</div>
        <div class="reading"><span id="monthly">0.000</span> <span style="font-size:0.5em;">L</span></div>

        <div class="label"><span class="icon material-icons">countertops</span>Monthly Units</div>
        <div class="reading"><span id="units">0</span> <span style="font-size:0.5em;">unit(s)</span></div>

        <div class="label"><span class="icon material-icons">speed</span>Pressure</div>
        <div class="reading"><span id="pressure">0.000</span> <span style="font-size:0.5em;">bar</span></div>

        <div class="label"><span class="icon material-icons">calendar_today</span>Daily Volume</div>
        <div class="reading"><span id="daily">0.000</span> <span style="font-size:0.5em;">L</span></div>

        <div class="footer">
          ESP32 • YF-S201 <br>
          <button onclick="relayOn()">Relay ON</button>
          <button onclick="relayOff()">Relay OFF</button><br>
          <button onclick="resetUsage()">Reset Monthly Usage</button>
        </div>
      </div>
    </body>
    </html>
  )rawliteral");
}

void handleData() {
  // Calculate flow and pressure for current interval
  float flowRateLocal = (pulseCount / calibrationFactor);
  float flowRateM3ps = flowRateLocal / 1000.0 / 60.0;
  float velocity = flowRateM3ps / pipeArea;
  float rho = 997.0;
  float pressurePa = 0.5 * rho * velocity * velocity;
  float pressureBarLocal = pressurePa / 100000.0;

  // Build JSON response with new monthlyLiters included
  String json = "{";
  json += "\"flowRate\":" + String(flowRateLocal, 2) + ",";
  json += "\"totalLiters\":" + String(waterData.totalLiters, 3) + ",";
  json += "\"monthlyLiters\":" + String(waterData.monthlyLiters, 3) + ",";
  json += "\"totalUnits\":" + String(waterData.totalUnits) + ",";
  json += "\"pressureBar\":" + String(pressureBarLocal, 3) + ",";
  json += "\"dailyLiters\":" + String(waterData.dailyLiters, 3);
  json += "}";
  server.send(200, "application/json", json);
}

void handleReset() {
  // Reset only monthly usage and related counters
  waterData.monthlyLiters = 0;
  waterData.dailyLiters = 0;
  waterData.totalUnits = 0;

  // Keep totalLiters untouched as it is cumulative since installation

  waterData.lastMonthlyReset = 0;
  waterData.lastRecordedDay = -1;

  saveWaterData();
  server.send(200, "text/plain", "Monthly usage reset.");
}

void handleRelayOn() {
  digitalWrite(RELAY_PIN, LOW);
  server.send(200, "text/plain", "Relay turned ON");
}

void handleRelayOff() {
  digitalWrite(RELAY_PIN, HIGH);
  server.send(200, "text/plain", "Relay turned OFF");
}

void setup() {
  Serial.begin(115200);

  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, HIGH);

  WiFi.begin(ssid, password);
  Serial.print("Connecting to WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nConnected! IP: " + WiFi.localIP().toString());

  // Time (NTP)
  configTime(19800, 0, "pool.ntp.org", "time.nist.gov");  // GMT+5:30
  struct tm timeinfo;
  while (!getLocalTime(&timeinfo)) {
    Serial.println("Waiting for NTP time...");
    delay(1000);
  }

  // LCD
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print(" Water Monitor");

  // Pulse + memory
  pinMode(SENSOR_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(SENSOR_PIN), pulseCounter, FALLING);
  lastMillis = millis();

  preferences.begin("water-data", false);
  loadWaterData();

  if (waterData.lastRecordedDay == -1) {
    waterData.lastRecordedDay = timeinfo.tm_mday;
  }
  saveWaterData();

  // Web
  server.on("/", handleRoot);
  server.on("/data", handleData);
  server.on("/reset", handleReset);
  server.on("/on", handleRelayOn);
  server.on("/off", handleRelayOff);
  server.begin();
}

void loop() {
  server.handleClient();
  unsigned long currentMillis = millis();

  // Every 1 second
  if (currentMillis - lastMillis >= interval) {
    detachInterrupt(SENSOR_PIN);

    float flowRate = (pulseCount / calibrationFactor);
    float incrementLiters = (flowRate / 60.0);

    // Accumulate total usage since installation (never reset in code)
    waterData.totalLiters += incrementLiters;

    // Accumulate monthly usage (resets every 30 days)
    waterData.monthlyLiters += incrementLiters;

    // Accumulate daily usage (resets daily)
    waterData.dailyLiters += incrementLiters;

    // Calculate monthly units (per 1000 L)
    waterData.totalUnits = static_cast<int>(waterData.monthlyLiters / 1000);

    // Update time for resets
    struct tm timeinfo;
    time_t now;
    if (getLocalTime(&timeinfo)) {
      now = mktime(&timeinfo);

      // Daily reset at day change
      if (timeinfo.tm_mday != waterData.lastRecordedDay) {
        waterData.dailyLiters = 0;
        waterData.lastRecordedDay = timeinfo.tm_mday;
      }

      // Monthly reset every 30 days
      if (waterData.lastMonthlyReset == 0) {
        waterData.lastMonthlyReset = now;
      } else if ((now - waterData.lastMonthlyReset) >= thirtyDaysInSeconds) {
        waterData.monthlyLiters = 0;
        waterData.totalUnits = 0;
        waterData.dailyLiters = 0; // Optional: also reset daily on monthly reset
        waterData.lastMonthlyReset = now;
      }
    }

    saveWaterData();

    pulseCount = 0;
    lastMillis = currentMillis;
    attachInterrupt(digitalPinToInterrupt(SENSOR_PIN), pulseCounter, FALLING);
  }

  // LCD screen switch every 3 seconds
  // Added total units (cumulative) display as screen 0
  int totalUnitsCumulative = static_cast<int>(waterData.totalLiters / 1000);
  int totalUnitsMonthly = waterData.totalUnits;

  if (millis() - lastDisplaySwitch >= displayInterval) {
    lcd.clear();
    if (displayScreen == 0) {
      // Total usage units (cumulative)
      lcd.setCursor(0, 0);
      lcd.print("Total Units:");
      lcd.setCursor(0, 1);
      char buf[17];
      sprintf(buf, "%08d units", totalUnitsCumulative);
      lcd.print(buf);
    } else if (displayScreen == 1) {
      // Monthly usage units
      lcd.setCursor(0, 0);
      lcd.print("Monthly Units:");
      lcd.setCursor(0, 1);
      char buf[17];
      sprintf(buf, "%08d units", totalUnitsMonthly);
      lcd.print(buf);
    } else if (displayScreen == 2) {
      // Flow & Pressure
      float flowRateDisp = (pulseCount / calibrationFactor);
      float flowRateM3ps = flowRateDisp / 1000.0 / 60.0;
      float velocity = flowRateM3ps / pipeArea;
      float rho = 997.0;
      float pressurePa = 0.5 * rho * velocity * velocity;
      float pressureBar = pressurePa / 100000.0;

      lcd.setCursor(0, 0);
      lcd.print("Flow:");
      lcd.print(flowRateDisp, 1);
      lcd.print("L/m  ");
      lcd.setCursor(0, 1);
      lcd.print("P:");
      lcd.print(pressureBar, 2);
      lcd.print(" bar ");
    } else if (displayScreen == 3) {
      // Daily usage
      lcd.setCursor(0, 0);
      lcd.print("Today:");
      lcd.print(waterData.dailyLiters, 1);
      lcd.print(" L    ");
    }

    displayScreen = (displayScreen + 1) % 4;
    lastDisplaySwitch = millis();
  }
}
