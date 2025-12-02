/*
  ESP32 Telemetry with Config Portal
  - Normal mode: telemetry
  - Config mode: hold BOOT (GPIO0) while pressing EN to reset → captive portal
*/

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiUdp.h>
#include <PubSubClient.h>
#include <Wire.h>
#include <Adafruit_Si7021.h>
#include <Adafruit_VEML6075.h>
#include <ClosedCube_HDC1080.h>
#include <veml6040.h>
#include <Preferences.h>
#include <WiFiManager.h>
#include <Ticker.h>

// Double-reset detector (RTC memory)
RTC_DATA_ATTR uint32_t DRD_MAGIC_RAM = 0;
RTC_DATA_ATTR uint8_t DRD_PENDING = 0;
static const uint32_t DRD_MAGIC = 0xA5A55A5A;
Ticker drdClearTicker;
static void clearDrdPending() { DRD_PENDING = 0; }
// Track WiFi failures across reboots (auto-portal after N failures)
RTC_DATA_ATTR uint8_t WIFI_FAILS = 0;

// -------- Defaults (can be overridden by portal) --------
static String CFG_WIFI_SSID = "PrediccioNet";
static String CFG_WIFI_PASS = "emulsify.impearl.tress";
static String CFG_MQTT_HOST = "192.168.88.205";
static uint16_t CFG_MQTT_PORT = 1883;
static String CFG_MQTT_USER = "esp32";
static String CFG_MQTT_PASS = "o4JpyaWGTZ";
static String CFG_DOG_HOST = "192.168.88.205";
static uint16_t CFG_DOG_PORT = 8125;

Preferences prefs;

// dynamic device name computed at runtime: esp32_<last6 mac>
static String DEVICE_NAME;

// WiFi LED pins
static const uint8_t LED_PINS[] = {2, 5};
static const size_t NUM_LED_PINS = sizeof(LED_PINS) / sizeof(LED_PINS[0]);
static const bool LED_ACTIVE_LOW = false;     // active-high for your board

// Dedicated CONFIG pin (safe GPIO, internal pull-up). Short to GND to request portal
static const uint8_t CONFIG_PIN = 27; // avoid boot-strap pins (0,2,12,15)

static inline void setWifiLed(bool on) {
  for (size_t i = 0; i < NUM_LED_PINS; ++i) {
    pinMode(LED_PINS[i], OUTPUT);
    digitalWrite(LED_PINS[i], (LED_ACTIVE_LOW ? !on : on));
  }
}

static inline void toggleWifiLed() {
  for (size_t i = 0; i < NUM_LED_PINS; ++i) {
    digitalWrite(LED_PINS[i], !digitalRead(LED_PINS[i]));
  }
}

// -------- Globals --------
WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);
WiFiUDP statsdUdp;
Ticker ledTicker;

Adafruit_Si7021 si7021;           // optional
Adafruit_VEML6075 uv6075 = Adafruit_VEML6075();
ClosedCube_HDC1080 hdc1080;
VEML6040 veml6040;

bool si7021_ok = false;
bool hdc1080_ok = false;
bool uv6075_ok = false;
bool veml6040_ok = false;

unsigned long lastSendMs = 0;
const unsigned long SEND_INTERVAL_MS = 15000; // 15 seconds
unsigned long lastPublishOkMs = 0;           // timestamp of last successful MQTT publish
const unsigned long REBOOT_NO_TELEMETRY_MS = 5UL * 60UL * 1000UL; // 5 minutes

// I2C pins
uint8_t I2C_SDA = 21;
uint8_t I2C_SCL = 22;

// -------- Pulse (OpenEnergy) input --------
#ifndef PULSE_PIN
#define PULSE_PIN 25            // safe ADC-capable GPIO; wire sensor TTL Data here
#endif
#ifndef PULSES_PER_KWH
#define PULSES_PER_KWH 1000UL   // meter constant; change to your meter
#endif
#ifndef PULSE_DEBOUNCE_MS
#define PULSE_DEBOUNCE_MS 30UL  // ignore pulses closer than this
#endif

// Keep cumulative pulses across reboots
RTC_DATA_ATTR uint64_t TOTAL_PULSES = 0;
volatile uint32_t sessionPulseCount = 0;
volatile unsigned long lastPulseMs = 0;
volatile unsigned long lastIntervalMs = 0;   // ms between last two pulses

void IRAM_ATTR onPulse() {
  unsigned long now = millis();
  if (now - lastPulseMs >= PULSE_DEBOUNCE_MS) {
    if (lastPulseMs != 0) {
      lastIntervalMs = now - lastPulseMs;
    }
    lastPulseMs = now;
    sessionPulseCount++;
    TOTAL_PULSES++;
  }
}

static void printDivider() { Serial.println("----------------------------------------"); }

static bool i2cAddressResponds(uint8_t addr) {
  Wire.beginTransmission(addr);
  uint8_t err = Wire.endTransmission();
  return (err == 0);
}

static void sweepI2C() {
  printDivider();
  Serial.print("I2C sweep on SDA="); Serial.print(I2C_SDA); Serial.print(" SCL="); Serial.println(I2C_SCL);
  uint8_t count = 0;
  for (uint8_t addr = 1; addr < 127; addr++) {
    Wire.beginTransmission(addr);
    uint8_t err = Wire.endTransmission();
    if (err == 0) {
      Serial.print(" - Found 0x"); if (addr < 16) Serial.print('0'); Serial.println(addr, HEX);
      count++;
    }
  }
  if (count == 0) Serial.println("No devices found.");
}

// ---------- Config storage ----------
static void loadConfig() {
  if (!prefs.begin("telemetry", true)) return;
  CFG_WIFI_SSID = prefs.getString("w_ssid", CFG_WIFI_SSID);
  CFG_WIFI_PASS = prefs.getString("w_pass", CFG_WIFI_PASS);
  CFG_MQTT_HOST = prefs.getString("m_host", CFG_MQTT_HOST);
  CFG_MQTT_PORT = prefs.getUShort("m_port", CFG_MQTT_PORT);
  CFG_MQTT_USER = prefs.getString("m_user", CFG_MQTT_USER);
  CFG_MQTT_PASS = prefs.getString("m_pass", CFG_MQTT_PASS);
  CFG_DOG_HOST  = prefs.getString("d_host", CFG_DOG_HOST);
  CFG_DOG_PORT  = prefs.getUShort("d_port", CFG_DOG_PORT);
  prefs.end();
}

static void saveConfig() {
  if (!prefs.begin("telemetry", false)) return;
  prefs.putString("w_ssid", CFG_WIFI_SSID);
  prefs.putString("w_pass", CFG_WIFI_PASS);
  prefs.putString("m_host", CFG_MQTT_HOST);
  prefs.putUShort("m_port", CFG_MQTT_PORT);
  prefs.putString("m_user", CFG_MQTT_USER);
  prefs.putString("m_pass", CFG_MQTT_PASS);
  prefs.putString("d_host", CFG_DOG_HOST);
  prefs.putUShort("d_port", CFG_DOG_PORT);
  prefs.end();
}

// ---------- Config Portal ----------
bool runConfigPortalIfRequested() {
  pinMode(CONFIG_PIN, INPUT_PULLUP);
  // one-shot flag from NVS
  bool flag = false;
  if (prefs.begin("telemetry", true)) { flag = prefs.getBool("cfg_flag", false); prefs.end(); }

  // Double-reset detection: if previous boot set pending and we reset again before it clears, enter
  bool doubleReset = (DRD_MAGIC_RAM == DRD_MAGIC && DRD_PENDING == 1);
  // Arm for next boot and schedule auto-clear
  DRD_MAGIC_RAM = DRD_MAGIC; DRD_PENDING = 1; drdClearTicker.once_ms(3000, clearDrdPending);

  // Post-boot window (3s): if BOOT is held LOW for >1.2s, enter config mode
  bool want = flag || doubleReset;
  unsigned long start = millis();
  bool pressed = false; unsigned long pressStart = 0;
  ledTicker.attach_ms(300, toggleWifiLed); // indicate waiting window
  while (!want && (millis() - start < 3000)) {
    bool low = (digitalRead(CONFIG_PIN) == LOW);
    if (low) {
      if (!pressed) { pressed = true; pressStart = millis(); }
      if (millis() - pressStart > 1200) { want = true; }
    } else {
      pressed = false;
    }
    delay(20);
  }
  ledTicker.detach();
  setWifiLed(false);

  if (!want) return false;

  // clear flag
  if (flag && prefs.begin("telemetry", false)) { prefs.putBool("cfg_flag", false); prefs.end(); }
  // clear DRD so subsequent boots are normal
  DRD_PENDING = 0;

  Serial.println("Entering CONFIG MODE (captive portal)...");
  setWifiLed(true);
  ledTicker.attach_ms(300, toggleWifiLed);

  WiFiManager wm;
  wm.setDebugOutput(true);
  wm.setConfigPortalTimeout(60); // safety net
  wm.setConfigPortalBlocking(false); // we'll drive the loop with a timeout

  // Extra params
  WiFiManagerParameter p_mhost("mhost", "MQTT Host", CFG_MQTT_HOST.c_str(), 64);
  WiFiManagerParameter p_mport("mport", "MQTT Port", String(CFG_MQTT_PORT).c_str(), 6);
  WiFiManagerParameter p_muser("muser", "MQTT User", CFG_MQTT_USER.c_str(), 32);
  WiFiManagerParameter p_mpass("mpass", "MQTT Pass", CFG_MQTT_PASS.c_str(), 64);
  WiFiManagerParameter p_dhost("dhost", "DogStatsD Host", CFG_DOG_HOST.c_str(), 64);
  WiFiManagerParameter p_dport("dport", "DogStatsD Port", String(CFG_DOG_PORT).c_str(), 6);

  wm.addParameter(&p_mhost);
  wm.addParameter(&p_mport);
  wm.addParameter(&p_muser);
  wm.addParameter(&p_mpass);
  wm.addParameter(&p_dhost);
  wm.addParameter(&p_dport);

  wm.setAPCallback([](WiFiManager *w){ Serial.println("AP portal started, connect to configure..."); });
  wm.setSaveConfigCallback([](){ Serial.println("Config saved."); });

  // Start portal with its own AP name
  String apName = String("ESP32-CFG-") + String((uint32_t)ESP.getEfuseMac(), HEX);
  bool saved = wm.startConfigPortal(apName.c_str());
  if (!saved) {
    Serial.println("Portal timeout or not saved; exiting config mode.");
  } else {
    Serial.println("Portal saved; exiting config mode.");
  }

  // Pull out saved values
  if (WiFi.SSID().length()) CFG_WIFI_SSID = WiFi.SSID();
  if (WiFi.psk().length())  CFG_WIFI_PASS = WiFi.psk();
  CFG_MQTT_HOST = String(p_mhost.getValue());
  CFG_MQTT_PORT = String(p_mport.getValue()).toInt();
  CFG_MQTT_USER = String(p_muser.getValue());
  CFG_MQTT_PASS = String(p_mpass.getValue());
  CFG_DOG_HOST  = String(p_dhost.getValue());
  CFG_DOG_PORT  = String(p_dport.getValue()).toInt();

  saveConfig();
  ledTicker.detach();
  setWifiLed(false);

  Serial.println("Config saved. Rebooting to normal mode...");
  delay(500);
  ESP.restart();
  return true; // not reached
}

// Immediate entry into config portal (callable anytime)
void enterConfigPortalNow() {
  Serial.println("Immediate CONFIG MODE requested...");
  setWifiLed(true);
  ledTicker.attach_ms(300, toggleWifiLed);

  WiFiManager wm;
  wm.setDebugOutput(true);
  wm.setConfigPortalTimeout(60);

  WiFiManagerParameter p_mhost("mhost", "MQTT Host", CFG_MQTT_HOST.c_str(), 64);
  WiFiManagerParameter p_mport("mport", "MQTT Port", String(CFG_MQTT_PORT).c_str(), 6);
  WiFiManagerParameter p_muser("muser", "MQTT User", CFG_MQTT_USER.c_str(), 32);
  WiFiManagerParameter p_mpass("mpass", "MQTT Pass", CFG_MQTT_PASS.c_str(), 64);
  WiFiManagerParameter p_dhost("dhost", "DogStatsD Host", CFG_DOG_HOST.c_str(), 64);
  WiFiManagerParameter p_dport("dport", "DogStatsD Port", String(CFG_DOG_PORT).c_str(), 6);
  wm.addParameter(&p_mhost); wm.addParameter(&p_mport);
  wm.addParameter(&p_muser); wm.addParameter(&p_mpass);
  wm.addParameter(&p_dhost); wm.addParameter(&p_dport);

  String apName = String("ESP32-CFG-") + String((uint32_t)ESP.getEfuseMac(), HEX);
  bool saved = wm.startConfigPortal(apName.c_str());
  if (!saved) Serial.println("Immediate portal timeout/not saved.");

  if (WiFi.SSID().length()) CFG_WIFI_SSID = WiFi.SSID();
  if (WiFi.psk().length())  CFG_WIFI_PASS = WiFi.psk();
  CFG_MQTT_HOST = String(p_mhost.getValue());
  CFG_MQTT_PORT = String(p_mport.getValue()).toInt();
  CFG_MQTT_USER = String(p_muser.getValue());
  CFG_MQTT_PASS = String(p_mpass.getValue());
  CFG_DOG_HOST  = String(p_dhost.getValue());
  CFG_DOG_PORT  = String(p_dport.getValue()).toInt();
  saveConfig();

  ledTicker.detach();
  setWifiLed(false);
  Serial.println("Exiting portal; rebooting to apply settings...");
  delay(300);
  ESP.restart();
}

// ---------- Connectivity ----------
void connectWiFi() {
  printDivider();
  Serial.print("Connecting to WiFi: "); Serial.println(CFG_WIFI_SSID);

  // If no SSID configured, go straight to portal
  if (CFG_WIFI_SSID.length() == 0) {
    Serial.println("No SSID configured; entering config portal...");
    enterConfigPortalNow();
    return; // reboot will happen inside
  }
  WiFi.mode(WIFI_STA);
  WiFi.begin(CFG_WIFI_SSID.c_str(), CFG_WIFI_PASS.c_str());
  unsigned long start = millis();
  setWifiLed(false);
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
    if (millis() - start > 100 && ((millis()/300)%2==0)) toggleWifiLed();
    delay(50);
  }
  if (WiFi.status() == WL_CONNECTED) {
    WIFI_FAILS = 0;
    setWifiLed(true);
    Serial.print("WiFi IP: "); Serial.println(WiFi.localIP());
  } else {
    setWifiLed(false);
    Serial.println("WiFi connect timeout.");
    WIFI_FAILS++;
    if (WIFI_FAILS >= 3) {
      Serial.println("WiFi failed 3 times; entering config portal...");
      enterConfigPortalNow(); // reboots after save/timeout
    }
  }
}

void ensureMqttConnected() {
  if (mqttClient.connected()) return;
  mqttClient.setServer(CFG_MQTT_HOST.c_str(), CFG_MQTT_PORT);
  String clientId = String("esp32-") + String((uint32_t)ESP.getEfuseMac(), HEX);
  unsigned long start = millis();
  while (!mqttClient.connected() && millis() - start < 10000) {
    if (mqttClient.connect(clientId.c_str(), CFG_MQTT_USER.c_str(), CFG_MQTT_PASS.c_str())) break;
    delay(500);
  }
}

// Reintroduce initSensors implementation
bool initSensors() {
  printDivider();
  Serial.println("Initializing I2C sensors...");

  auto tryPins = [&](uint8_t sda, uint8_t scl) -> bool {
    Wire.end();
    Wire.begin(sda, scl);
    Wire.setClock(100000);
    delay(200);

    bool seen10 = i2cAddressResponds(0x10); // VEML6040/6075
    bool seen40 = i2cAddressResponds(0x40); // HDC1080/Si70xx family

    Serial.print("I2C pins attempt SDA="); Serial.print(sda);
    Serial.print(" SCL="); Serial.print(scl);
    Serial.print("  seen 0x10="); Serial.print(seen10);
    Serial.print("  seen 0x40="); Serial.println(seen40);

    si7021_ok = false;
    hdc1080_ok = false;
    uv6075_ok = false;
    veml6040_ok = false;

    if (seen40) {
      delay(50);
      hdc1080.begin(0x40);
      float t = hdc1080.readTemperature();
      float h = hdc1080.readHumidity();
      if (!isnan(t) && !isnan(h)) hdc1080_ok = true;
      if (!hdc1080_ok) {
        si7021_ok = si7021.begin();
      }
    }

    if (seen10) {
      delay(50);
      uv6075_ok = uv6075.begin(VEML6075_100MS, true, false, &Wire);
      if (!uv6075_ok) {
        if (veml6040.begin()) {
          veml6040.setConfiguration(VEML6040_IT_160MS | VEML6040_TRIG_DISABLE | VEML6040_AF_AUTO | VEML6040_SD_ENABLE);
          uint16_t r = veml6040.getRed();
          uint16_t g = veml6040.getGreen();
          uint16_t b = veml6040.getBlue();
          uint16_t w = veml6040.getWhite();
          veml6040_ok = (r | g | b | w) != 0;
        }
      }
    }

    if (hdc1080_ok) Serial.println("HDC1080 OK.");
    if (si7021_ok) Serial.println("Si7021 OK.");
    if (uv6075_ok) Serial.println("VEML6075 OK.");
    if (veml6040_ok) Serial.println("VEML6040 OK.");

    if (hdc1080_ok || si7021_ok || uv6075_ok || veml6040_ok) {
      I2C_SDA = sda;
      I2C_SCL = scl;
      Serial.print("Using I2C SDA="); Serial.print(I2C_SDA);
      Serial.print(" SCL="); Serial.println(I2C_SCL);
      return true;
    }
    return false;
  };

  if (tryPins(21, 22)) { sweepI2C(); return true; }
  Serial.println("Retrying with swapped I2C pins in case of wiring inversion...");
  if (tryPins(22, 21)) { sweepI2C(); return true; }

  Serial.println("Sensors not detected on either pin configuration.");
  sweepI2C();
  return false;
}

// Compose DogStatsD tags per requirement
// service should be "ambient" for I2C sensors and "energy" for pulse
String buildTags(const char* sensorName, const char* unit, const char* service = "ambient") {
  String tags = String("env:prod,location:outside,sensor:") + sensorName + ",service:" + service + ",source:" + DEVICE_NAME + ",system:environmental,unit:" + unit + ",version:1.0";
  return tags;
}

void sendDogStatsDGauge(const char* metric, float value, const char* tags = nullptr) {
  char buf[384];
  if (tags && tags[0] != '\0') {
    snprintf(buf, sizeof(buf), "%s:%0.4f|g|#%s", metric, value, tags);
  } else {
    String fallback = buildTags("unknown", "unknown");
    snprintf(buf, sizeof(buf), "%s:%0.4f|g|#%s", metric, value, fallback.c_str());
  }
  statsdUdp.beginPacket(CFG_DOG_HOST.c_str(), CFG_DOG_PORT);
  statsdUdp.write((const uint8_t*)buf, strlen(buf));
  statsdUdp.endPacket();
}

void publishTelemetry() {
  // Read sensors
  float temperatureC = NAN, humidity = NAN, lux = NAN;

  if (hdc1080_ok) {
    temperatureC = hdc1080.readTemperature();
    humidity = hdc1080.readHumidity();
  } else if (si7021_ok) {
    humidity = si7021.readHumidity();
    temperatureC = si7021.readTemperature();
  }

  if (veml6040_ok) {
    lux = veml6040.getAmbientLight();
  }

  // Convert temperature to Fahrenheit as requested
  float temperatureF = NAN;
  if (!isnan(temperatureC)) {
    temperatureF = (temperatureC * 9.0f / 5.0f) + 32.0f;
  }

  // MQTT publishes to '/<device>/<metric>' with payload = value
  char buf[32];
  bool anyMqttOk = false;
  if (!isnan(temperatureF)) {
    dtostrf(temperatureF, 0, 2, buf);
    char topic[128];
    snprintf(topic, sizeof(topic), "/%s/temperature_f", DEVICE_NAME.c_str());
    Serial.print("MQTT topic: "); Serial.println(topic);
    anyMqttOk |= mqttClient.publish(topic, buf, true);
  }
  if (!isnan(humidity)) {
    dtostrf(humidity, 0, 2, buf);
    char topic[128];
    snprintf(topic, sizeof(topic), "/%s/humidity_rh", DEVICE_NAME.c_str());
    Serial.print("MQTT topic: "); Serial.println(topic);
    anyMqttOk |= mqttClient.publish(topic, buf, true);
  }
  if (!isnan(lux)) {
    dtostrf(lux, 0, 2, buf);
    char topic[128];
    snprintf(topic, sizeof(topic), "/%s/lux", DEVICE_NAME.c_str());
    Serial.print("MQTT topic: "); Serial.println(topic);
    anyMqttOk |= mqttClient.publish(topic, buf, true);
  }

  // Pulse metrics (if configured)
  {
    // instantaneous power estimate from last interval (W) and cumulative kWh
    float instW = NAN;
    if (lastIntervalMs > 0) {
      // pulses per hour = 3600000 / lastIntervalMs; kWh/h = pulses/hour / PULSES_PER_KWH → kW
      instW = (3600000.0f / (float)lastIntervalMs) * (1000.0f / (float)PULSES_PER_KWH);
    }
    double kwh = (double)TOTAL_PULSES / (double)PULSES_PER_KWH;

    // MQTT
    char topic[128];
    snprintf(topic, sizeof(topic), "/%s/pulses_total", DEVICE_NAME.c_str());
    dtostrf((double)TOTAL_PULSES, 0, 0, buf); anyMqttOk |= mqttClient.publish(topic, buf, true);
    snprintf(topic, sizeof(topic), "/%s/energy_kwh", DEVICE_NAME.c_str());
    dtostrf(kwh, 0, 3, buf); anyMqttOk |= mqttClient.publish(topic, buf, true);
    if (!isnan(instW)) {
      snprintf(topic, sizeof(topic), "/%s/power_w", DEVICE_NAME.c_str());
      dtostrf(instW, 0, 1, buf); anyMqttOk |= mqttClient.publish(topic, buf, true);
    }

    // DogStatsD (service: energy)
    sendDogStatsDGauge("iot.pulses_total", (float)TOTAL_PULSES, buildTags("pulse", "count", "energy").c_str());
    sendDogStatsDGauge("iot.energy_kwh", (float)kwh, buildTags("pulse", "kwh", "energy").c_str());
    if (!isnan(instW)) sendDogStatsDGauge("iot.power_w", instW, buildTags("pulse", "W", "energy").c_str());
  }

  // DogStatsD metrics with iot.* namespace and required tags
  if (!isnan(temperatureF)) {
    String tags = buildTags(hdc1080_ok ? "hdc1080" : (si7021_ok ? "si7021" : "unknown"), "degrees", "ambient");
    sendDogStatsDGauge("iot.temperature", temperatureF, tags.c_str());
  }
  if (!isnan(humidity)) {
    String tags = buildTags(hdc1080_ok ? "hdc1080" : (si7021_ok ? "si7021" : "unknown"), "%", "ambient");
    sendDogStatsDGauge("iot.humidity", humidity, tags.c_str());
  }
  if (!isnan(lux)) {
    String tags = buildTags(veml6040_ok ? "veml6040" : (uv6075_ok ? "veml6075" : "unknown"), "lumens", "ambient");
    sendDogStatsDGauge("iot.lux", lux, tags.c_str());
  }

  // Heartbeats to DogStatsD
  sendDogStatsDGauge("iot.uptime_s", millis() / 1000.0f, buildTags("system", "seconds", "ambient").c_str());
  // Update last publish success timestamp
  if (anyMqttOk) {
    lastPublishOkMs = millis();
  }
  sweepI2C();
}

// ---------- Setup & Loop ----------
void setup() {
  Serial.begin(115200);
  unsigned long t0 = millis();
  while (!Serial && (millis() - t0 < 1500)) { delay(10); }

  // Compute dynamic device name
  uint64_t mac = ESP.getEfuseMac();
  uint32_t last3 = (uint32_t)(mac & 0xFFFFFFULL);
  char devbuf[32];
  snprintf(devbuf, sizeof(devbuf), "esp32_%06X", last3);
  DEVICE_NAME = String(devbuf);

  setWifiLed(false);

  loadConfig();
  if (runConfigPortalIfRequested()) return; // will reboot

  connectWiFi();
  statsdUdp.begin(0);
  initSensors();

  // Pulse input setup
  pinMode(PULSE_PIN, INPUT_PULLUP);           // use internal pull-up; external pull-up to 3.3V also OK
  attachInterrupt(digitalPinToInterrupt(PULSE_PIN), onPulse, FALLING);
}

void loop() {
  if (WiFi.status() != WL_CONNECTED) { setWifiLed(false); connectWiFi(); } else { setWifiLed(true); }
  ensureMqttConnected();
  mqttClient.loop();

  // In-field trigger: hold BOOT (GPIO0) >= 2000 ms while connected to request config mode on next boot
  static bool bootPressed = false; static unsigned long bootPressStart = 0;
  int bootState = digitalRead(CONFIG_PIN);
  if (bootState == LOW) {
    if (!bootPressed) { bootPressed = true; bootPressStart = millis(); }
    if (millis() - bootPressStart > 2000) {
      enterConfigPortalNow();
    }
  } else {
    bootPressed = false;
  }

  unsigned long now = millis();
  if (now - lastSendMs >= SEND_INTERVAL_MS) {
    lastSendMs = now;
    printDivider();
    Serial.println("Sending telemetry...");
    publishTelemetry();
  }

  // Watchdog: reboot if no telemetry published for > 5 minutes
  if (lastPublishOkMs != 0 && (millis() - lastPublishOkMs > REBOOT_NO_TELEMETRY_MS)) {
    Serial.println("No telemetry published for >5 minutes. Rebooting...");
    delay(200);
    ESP.restart();
  }

  delay(25);
}
