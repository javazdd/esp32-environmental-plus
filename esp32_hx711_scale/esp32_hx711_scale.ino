/*
  ESP32 HX711 Scale + Environmental Telemetry
  - Board: NodeMCU-32S (ESP-WROOM-32)
  - Features: WiFi config portal, MQTT (Home Assistant Discovery), DogStatsD, HX711 load cell, optional I2C sensors, watchdog
  - Config mode: captive portal using WiFiManager
  - Device name: esp32_<last6 MAC>

  Notes for HX711 wiring (defaults below):
    - DOUT (DT) -> GPIO32
    - SCK       -> GPIO33
    - VCC       -> 3.3V (recommended so logic levels match ESP32)
    - GND       -> GND

  HX711 RATE (hardware strap on the module):
    - 10 Hz (less noise): RATE pin to GND (most boards ship like this)
    - 80 Hz (faster, noisier): RATE pin to VCC
*/

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiUdp.h>
#include <PubSubClient.h>
#include <Wire.h>
#include <Preferences.h>
#include <WiFiManager.h>
#include <Ticker.h>
#include <HX711_ADC.h>

// Optional environmental sensors (same set as esp32_telemetry)
#include <Adafruit_Si7021.h>
#include <Adafruit_VEML6075.h>
#include <ClosedCube_HDC1080.h>
#include <veml6040.h>

// -------- Double-reset detector (RTC memory) --------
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

// Calibration params persisted in NVS
static float CFG_CAL_FACTOR = 1.0f;   // scale units per gram (raw-per-gram); see calibration flow below
static long  CFG_TARE_OFFSET = 0;     // raw tare offset from HX711

Preferences prefs;

// dynamic device name computed at runtime: esp32_<last6 mac>
static String DEVICE_NAME;

// WiFi LED pins (status)
static const uint8_t LED_PINS[] = {2, 5};
static const size_t NUM_LED_PINS = sizeof(LED_PINS) / sizeof(LED_PINS[0]);
static const bool LED_ACTIVE_LOW = false;

// Dedicated CONFIG pin (safe GPIO, internal pull-up). Short to GND to request portal during boot window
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

// HX711 pins (safe choices for NodeMCU-32S)
static const uint8_t HX711_DOUT_PIN = 32;
static const uint8_t HX711_SCK_PIN  = 33;
HX711_ADC scale(HX711_DOUT_PIN, HX711_SCK_PIN);
bool scaleReady = false;

// I2C pins and sensors
uint8_t I2C_SDA = 21;
uint8_t I2C_SCL = 22;
Adafruit_Si7021 si7021;
Adafruit_VEML6075 uv6075 = Adafruit_VEML6075();
ClosedCube_HDC1080 hdc1080;
VEML6040 veml6040;
bool si7021_ok = false;
bool hdc1080_ok = false;
bool uv6075_ok = false;
bool veml6040_ok = false;

// Timing
unsigned long lastSendMs = 0;
const unsigned long SEND_INTERVAL_MS = 15000; // 15 seconds per requirement
unsigned long lastPublishOkMs = 0;
const unsigned long REBOOT_NO_TELEMETRY_MS = 5UL * 60UL * 1000UL; // 5 minutes

// Recent HX711 values for stability estimation
static const int STABILITY_WINDOW = 25;
float recentValues[STABILITY_WINDOW];
int recentIndex = 0;
int recentCount = 0;

// MQTT base topics
String topicBaseState;     // e.g. "home/esp32_ABCDEF/"
String topicAvail;         // e.g. "home/esp32_ABCDEF/status"
String topicCmdTare;       // e.g. "home/esp32_ABCDEF/cmd/tare"
String topicStateTare;     // e.g. "home/esp32_ABCDEF/tare"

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
  if (!prefs.begin("hx711", true)) return;
  CFG_WIFI_SSID = prefs.getString("w_ssid", CFG_WIFI_SSID);
  CFG_WIFI_PASS = prefs.getString("w_pass", CFG_WIFI_PASS);
  CFG_MQTT_HOST = prefs.getString("m_host", CFG_MQTT_HOST);
  CFG_MQTT_PORT = prefs.getUShort("m_port", CFG_MQTT_PORT);
  CFG_MQTT_USER = prefs.getString("m_user", CFG_MQTT_USER);
  CFG_MQTT_PASS = prefs.getString("m_pass", CFG_MQTT_PASS);
  CFG_DOG_HOST  = prefs.getString("d_host",  CFG_DOG_HOST);
  CFG_DOG_PORT  = prefs.getUShort("d_port",  CFG_DOG_PORT);
  CFG_CAL_FACTOR = prefs.getFloat("cal", CFG_CAL_FACTOR);
  CFG_TARE_OFFSET = (long)prefs.getLong64("tare", (int64_t)CFG_TARE_OFFSET);
  prefs.end();
}

static void saveConfig() {
  if (!prefs.begin("hx711", false)) return;
  prefs.putString("w_ssid", CFG_WIFI_SSID);
  prefs.putString("w_pass", CFG_WIFI_PASS);
  prefs.putString("m_host", CFG_MQTT_HOST);
  prefs.putUShort("m_port", CFG_MQTT_PORT);
  prefs.putString("m_user", CFG_MQTT_USER);
  prefs.putString("m_pass", CFG_MQTT_PASS);
  prefs.putString("d_host", CFG_DOG_HOST);
  prefs.putUShort("d_port", CFG_DOG_PORT);
  prefs.putFloat("cal", CFG_CAL_FACTOR);
  prefs.putLong64("tare", (int64_t)CFG_TARE_OFFSET);
  prefs.end();
}

// ---------- Config Portal ----------
bool runConfigPortalIfRequested() {
  pinMode(CONFIG_PIN, INPUT_PULLUP);

  bool flag = false;
  if (prefs.begin("hx711", true)) { flag = prefs.getBool("cfg_flag", false); prefs.end(); }

  bool doubleReset = (DRD_MAGIC_RAM == DRD_MAGIC && DRD_PENDING == 1);
  DRD_MAGIC_RAM = DRD_MAGIC; DRD_PENDING = 1; drdClearTicker.once_ms(3000, clearDrdPending);

  bool want = flag || doubleReset;
  unsigned long start = millis();
  bool pressed = false; unsigned long pressStart = 0;
  ledTicker.attach_ms(300, toggleWifiLed);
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

  if (flag && prefs.begin("hx711", false)) { prefs.putBool("cfg_flag", false); prefs.end(); }
  DRD_PENDING = 0;

  Serial.println("Entering CONFIG MODE (captive portal)...");
  setWifiLed(true);
  ledTicker.attach_ms(300, toggleWifiLed);

  WiFiManager wm;
  wm.setDebugOutput(true);
  wm.setConfigPortalTimeout(60);
  wm.setConfigPortalBlocking(false);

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

  String apName = String("ESP32-CFG-") + String((uint32_t)ESP.getEfuseMac(), HEX);
  bool saved = wm.startConfigPortal(apName.c_str());
  if (!saved) {
    Serial.println("Portal timeout or not saved; exiting config mode.");
  } else {
    Serial.println("Portal saved; exiting config mode.");
  }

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
  return true;
}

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

// ---------- DogStatsD ----------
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

// ---------- Sensors ----------
bool initI2CSensors() {
  printDivider();
  Serial.println("Initializing I2C sensors...");

  auto tryPins = [&](uint8_t sda, uint8_t scl) -> bool {
    Wire.end();
    Wire.begin(sda, scl);
    Wire.setClock(100000);
    delay(200);

    bool seen10 = i2cAddressResponds(0x10);
    bool seen40 = i2cAddressResponds(0x40);

    Serial.print("I2C pins attempt SDA="); Serial.print(sda);
    Serial.print(" SCL="); Serial.print(scl);
    Serial.print("  seen 0x10="); Serial.print(seen10);
    Serial.print("  seen 0x40="); Serial.println(seen40);

    si7021_ok = false; hdc1080_ok = false; uv6075_ok = false; veml6040_ok = false;

    if (seen40) {
      delay(50);
      hdc1080.begin(0x40);
      float t = hdc1080.readTemperature();
      float h = hdc1080.readHumidity();
      if (!isnan(t) && !isnan(h)) hdc1080_ok = true;
      if (!hdc1080_ok) si7021_ok = si7021.begin();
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
      I2C_SDA = sda; I2C_SCL = scl;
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

// ---------- HX711 ----------
void initScale() {
  Serial.println("Initializing HX711...");
  scale.begin();
  scale.start(1000); // allow up to 1s to stabilize
  scale.setCalFactor(CFG_CAL_FACTOR);
  if (CFG_TARE_OFFSET != 0) scale.setTareOffset(CFG_TARE_OFFSET);
  // Check readiness
  scaleReady = scale.getData() != NAN; // first read to initialize buffer
  Serial.print("CalFactor="); Serial.print(CFG_CAL_FACTOR);
  Serial.print("  TareOffset="); Serial.println(CFG_TARE_OFFSET);
}

void performTare() {
  Serial.println("Tare requested (MQTT)...");
  scale.tareNoDelay();
  unsigned long t0 = millis();
  while (!scale.getTareStatus() && (millis() - t0 < 2000)) {
    scale.update();
    delay(5);
  }
  CFG_TARE_OFFSET = scale.getTareOffset();
  saveConfig();
  Serial.print("Tare complete. New offset="); Serial.println(CFG_TARE_OFFSET);
}

void performCalibration(float knownGrams) {
  if (knownGrams <= 0.0f) return;
  Serial.print("Calibration requested with known mass (g)="); Serial.println(knownGrams);
  // Temporarily set cal factor to 1 to measure raw-minus-tare
  float prevCal = CFG_CAL_FACTOR;
  scale.setCalFactor(1.0f);
  delay(50);
  // Take multiple readings for stability
  float sum = 0.0f; int n = 0; unsigned long t0 = millis();
  while (n < 20 && millis() - t0 < 2000) {
    scale.update();
    if (scale.newDataReady()) { sum += scale.getData(); n++; }
    delay(5);
  }
  if (n == 0) { scale.setCalFactor(prevCal); return; }
  float avgRawMinusTare = sum / (float)n;
  // New cal factor: raw-per-gram
  CFG_CAL_FACTOR = avgRawMinusTare / knownGrams;
  scale.setCalFactor(CFG_CAL_FACTOR);
  saveConfig();
  Serial.print("Calibration done. New CalFactor="); Serial.println(CFG_CAL_FACTOR, 6);
}

// ---------- MQTT ----------
void publishHAConfig();

void mqttCallback(char* topic, uint8_t* payload, unsigned int len) {
  String t = String(topic);
  String msg;
  for (unsigned int i = 0; i < len; i++) msg += (char)payload[i];

  if (t == topicCmdTare) {
    // Use a switch semantics: any payload triggers tare, then we set state to OFF
    performTare();
    mqttClient.publish(topicStateTare.c_str(), "OFF", true);
  } else if (t == (topicBaseState + "cmd/calibrate")) {
    // Payload should be grams as number (e.g., "500", "1000", "2500", "5000")
    float grams = msg.toFloat();
    if (grams > 0.0f) performCalibration(grams);
  } else if (t == (topicBaseState + "cmd/enter_portal")) {
    enterConfigPortalNow();
  }
}

void connectWiFi() {
  printDivider();
  Serial.print("Connecting to WiFi: "); Serial.println(CFG_WIFI_SSID);
  if (CFG_WIFI_SSID.length() == 0) {
    Serial.println("No SSID configured; entering config portal...");
    enterConfigPortalNow();
    return;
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
      enterConfigPortalNow();
    }
  }
}

void ensureMqttConnected() {
  if (mqttClient.connected()) return;
  mqttClient.setServer(CFG_MQTT_HOST.c_str(), CFG_MQTT_PORT);
  mqttClient.setCallback(mqttCallback);
  String clientId = String("esp32-") + String((uint32_t)ESP.getEfuseMac(), HEX);

  // Last Will & Testament
  String willTopic = topicAvail; // e.g. home/<device>/status
  const char* willMsg = "offline";
  bool ok = mqttClient.connect(clientId.c_str(), CFG_MQTT_USER.c_str(), CFG_MQTT_PASS.c_str(), willTopic.c_str(), 0, true, willMsg);
  if (!ok) return;

  // Announce online and subscriptions
  mqttClient.publish(topicAvail.c_str(), "online", true);
  mqttClient.subscribe(topicCmdTare.c_str());
  mqttClient.subscribe((topicBaseState + "cmd/calibrate").c_str());
  mqttClient.subscribe((topicBaseState + "cmd/enter_portal").c_str());

  publishHAConfig();
}

// ---------- Home Assistant Discovery ----------
void publishHAConfig() {
  // Device object
  String devJson = String("{\"identifiers\":[\"") + DEVICE_NAME + "\"],\"name\":\"" + DEVICE_NAME + "\",\"manufacturer\":\"javazdd\",\"model\":\"esp32_hx711_scale\"}";

  auto pubRetained = [&](const String& topic, const String& payload){
    mqttClient.publish(topic.c_str(), payload.c_str(), true);
  };

  // Weight sensor (grams)
  {
    String topic = String("homeassistant/sensor/") + DEVICE_NAME + "_weight/config";
    String payload = String("{")
      + "\"name\":\"Weight\",";
    payload += String("\"unique_id\":\"") + DEVICE_NAME + "_weight\",";
    payload += String("\"state_topic\":\"") + topicBaseState + "weight_g\",";
    payload += String("\"unit_of_measurement\":\"g\","\"state_class\":\"measurement\",");
    payload += String("\"availability_topic\":\"") + topicAvail + "\",";
    payload += String("\"device\":") + devJson + "}";
    pubRetained(topic, payload);
  }

  // Raw ADC sensor
  {
    String topic = String("homeassistant/sensor/") + DEVICE_NAME + "_raw/config";
    String payload = String("{")
      + "\"name\":\"Raw ADC\",";
    payload += String("\"unique_id\":\"") + DEVICE_NAME + "_raw\",";
    payload += String("\"state_topic\":\"") + topicBaseState + "raw\",";
    payload += String("\"availability_topic\":\"") + topicAvail + "\",";
    payload += String("\"device\":") + devJson + "}";
    pubRetained(topic, payload);
  }

  // Stability binary_sensor
  {
    String topic = String("homeassistant/binary_sensor/") + DEVICE_NAME + "_stable/config";
    String payload = String("{")
      + "\"name\":\"Stable\",";
    payload += String("\"unique_id\":\"") + DEVICE_NAME + "_stable\",";
    payload += String("\"state_topic\":\"") + topicBaseState + "stable\",";
    payload += String("\"payload_on\":\"true\",\"payload_off\":\"false\",");
    payload += String("\"availability_topic\":\"") + topicAvail + "\",";
    payload += String("\"device\":") + devJson + "}";
    pubRetained(topic, payload);
  }

  // Tare switch (command)
  {
    String topic = String("homeassistant/switch/") + DEVICE_NAME + "_tare/config";
    String payload = String("{")
      + "\"name\":\"Tare\",";
    payload += String("\"unique_id\":\"") + DEVICE_NAME + "_tare\",";
    payload += String("\"command_topic\":\"") + topicCmdTare + "\",";
    payload += String("\"state_topic\":\"") + topicStateTare + "\",";
    payload += String("\"availability_topic\":\"") + topicAvail + "\",";
    payload += String("\"optimistic\":true,");
    payload += String("\"device\":") + devJson + "}";
    pubRetained(topic, payload);
  }

  // Environmental sensors (if present)
  if (hdc1080_ok || si7021_ok) {
    String topic = String("homeassistant/sensor/") + DEVICE_NAME + "_temperature/config";
    String payload = String("{")
      + "\"name\":\"Temperature\",";
    payload += String("\"unique_id\":\"") + DEVICE_NAME + "_temperature\",";
    payload += String("\"state_topic\":\"") + topicBaseState + "temperature_f\",";
    payload += String("\"unit_of_measurement\":\"°F\","\"state_class\":\"measurement\",");
    payload += String("\"availability_topic\":\"") + topicAvail + "\",";
    payload += String("\"device\":") + devJson + "}";
    pubRetained(topic, payload);

    topic = String("homeassistant/sensor/") + DEVICE_NAME + "_humidity/config";
    payload = String("{")
      + "\"name\":\"Humidity\",";
    payload += String("\"unique_id\":\"") + DEVICE_NAME + "_humidity\",";
    payload += String("\"state_topic\":\"") + topicBaseState + "humidity_rh\",";
    payload += String("\"unit_of_measurement\":\"%\","\"state_class\":\"measurement\",");
    payload += String("\"availability_topic\":\"") + topicAvail + "\",";
    payload += String("\"device\":") + devJson + "}";
    pubRetained(topic, payload);
  }
  if (veml6040_ok) {
    String topic = String("homeassistant/sensor/") + DEVICE_NAME + "_lux/config";
    String payload = String("{")
      + "\"name\":\"Lux\",";
    payload += String("\"unique_id\":\"") + DEVICE_NAME + "_lux\",";
    payload += String("\"state_topic\":\"") + topicBaseState + "lux\",";
    payload += String("\"unit_of_measurement\":\"lx\","\"state_class\":\"measurement\",");
    payload += String("\"availability_topic\":\"") + topicAvail + "\",";
    payload += String("\"device\":") + devJson + "}";
    pubRetained(topic, payload);
  }
}

// ---------- Telemetry ----------
float computeStdDev(const float* arr, int n) {
  if (n <= 1) return NAN;
  double sum = 0.0; for (int i = 0; i < n; ++i) sum += arr[i];
  double mean = sum / (double)n;
  double var = 0.0; for (int i = 0; i < n; ++i) { double d = arr[i] - mean; var += d * d; }
  var /= (double)(n - 1);
  return (float)sqrt(var);
}

void publishTelemetry() {
  // Update HX711 continuously to keep filter fresh and get last value
  float valueG = NAN; float rawVal = NAN;
  unsigned long t0 = millis(); int reads = 0;
  while (millis() - t0 < 250) { // collect a short burst of samples
    scale.update();
    if (scale.newDataReady()) {
      float v = scale.getData(); // in grams with current CalFactor (raw-minus-tare divided by cal)
      valueG = v;
      if (CFG_CAL_FACTOR != 0.0f) rawVal = v * CFG_CAL_FACTOR; // approximate raw-minus-tare
      // ring buffer for stability
      recentValues[recentIndex] = v;
      recentIndex = (recentIndex + 1) % STABILITY_WINDOW;
      if (recentCount < STABILITY_WINDOW) recentCount++;
      reads++;
    }
    delay(5);
  }

  // Stability heuristic: stddev over recent window < 2.0 g
  bool stable = false;
  if (recentCount >= 5) {
    float sd = computeStdDev(recentValues, recentCount);
    stable = (!isnan(sd) && sd < 2.0f);
  }

  // Environmental reads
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
  float temperatureF = NAN; if (!isnan(temperatureC)) temperatureF = (temperatureC * 9.0f / 5.0f) + 32.0f;

  // MQTT publishes
  char buf[48]; bool anyMqttOk = false;
  if (!isnan(valueG)) {
    dtostrf(valueG, 0, 2, buf);
    String t = topicBaseState + "weight_g";
    Serial.print("MQTT topic: "); Serial.println(t);
    anyMqttOk |= mqttClient.publish(t.c_str(), buf, true);
  }
  if (!isnan(rawVal)) {
    dtostrf(rawVal, 0, 2, buf);
    anyMqttOk |= mqttClient.publish((topicBaseState + "raw").c_str(), buf, true);
  }
  anyMqttOk |= mqttClient.publish((topicBaseState + "stable").c_str(), stable ? "true" : "false", true);

  if (!isnan(temperatureF)) {
    dtostrf(temperatureF, 0, 2, buf);
    anyMqttOk |= mqttClient.publish((topicBaseState + "temperature_f").c_str(), buf, true);
  }
  if (!isnan(humidity)) {
    dtostrf(humidity, 0, 2, buf);
    anyMqttOk |= mqttClient.publish((topicBaseState + "humidity_rh").c_str(), buf, true);
  }
  if (!isnan(lux)) {
    dtostrf(lux, 0, 2, buf);
    anyMqttOk |= mqttClient.publish((topicBaseState + "lux").c_str(), buf, true);
  }

  // DogStatsD
  if (!isnan(valueG)) sendDogStatsDGauge("iot.weight_g", valueG, buildTags("hx711", "g", "ambient").c_str());
  if (!isnan(temperatureF)) sendDogStatsDGauge("iot.temperature", temperatureF, buildTags(hdc1080_ok ? "hdc1080" : (si7021_ok ? "si7021" : "unknown"), "degrees", "ambient").c_str());
  if (!isnan(humidity)) sendDogStatsDGauge("iot.humidity", humidity, buildTags(hdc1080_ok ? "hdc1080" : (si7021_ok ? "si7021" : "unknown"), "%", "ambient").c_str());
  if (!isnan(lux)) sendDogStatsDGauge("iot.lux", lux, buildTags(veml6040_ok ? "veml6040" : (uv6075_ok ? "veml6075" : "unknown"), "lumens", "ambient").c_str());
  sendDogStatsDGauge("iot.uptime_s", millis() / 1000.0f, buildTags("system", "seconds", "ambient").c_str());

  if (anyMqttOk) lastPublishOkMs = millis();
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

  // Topics
  topicBaseState = String("home/") + DEVICE_NAME + "/";
  topicAvail     = topicBaseState + "status";
  topicCmdTare   = topicBaseState + "cmd/tare";
  topicStateTare = topicBaseState + "tare";

  setWifiLed(false);
  loadConfig();
  if (runConfigPortalIfRequested()) return;

  connectWiFi();
  statsdUdp.begin(0);

  // Sensors
  initI2CSensors();
  initScale();
}

void loop() {
  if (WiFi.status() != WL_CONNECTED) { setWifiLed(false); connectWiFi(); } else { setWifiLed(true); }
  ensureMqttConnected();
  mqttClient.loop();

  // In-field trigger: hold CONFIG_PIN LOW >= 2s to enter config portal
  static bool bootPressed = false; static unsigned long bootPressStart = 0;
  int bootState = digitalRead(CONFIG_PIN);
  if (bootState == LOW) {
    if (!bootPressed) { bootPressed = true; bootPressStart = millis(); }
    if (millis() - bootPressStart > 2000) { enterConfigPortalNow(); }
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

  delay(10);
}


