# ESP32 Environmental Plus - Quick Reference

## 🚀 Quick Start

### 1. Flash Firmware
```bash
cd /Users/javier.vazquez/Documents/Cursor/esp32-environmental-plus
./flash_esphome.sh
# Choose option 1 for initial USB flash
```

### 2. Monitor Logs
```bash
esphome logs /Users/javier.vazquez/Documents/Cursor/esphome/esp32_environmental_plus.yaml
```

### 3. Check Web Interface
```
http://<ESP32_IP_ADDRESS>/
```

### 4. Add to Home Assistant
- Settings → Devices & Services → ESPHome
- Enter API key from secrets.yaml

---

## 📡 Network Configuration

| Service | Address | Port | Credentials |
|---------|---------|------|-------------|
| **WiFi** | PrediccioNet | - | emulsify.impearl.tress |
| **DogStatsD** | 192.168.88.204 | 8125 | - |
| **MQTT** | 192.168.88.205 | 1883 | esp32 / o4JpyaWGTZ |
| **Config Portal** | ESP32-Environmental-Setup | - | configure123 |

---

## 🔧 Hardware Pinout

```
ESP32 DevKit V1
┌─────────────────┐
│   USB    EN  VP │
│           ▼     │
├─────────────────┤
│ 3V3          36 │
│ EN           39 │
│ VP           34 │
│ VN           35 │
│ 34           32 │
│ 35           33 │
│ 32           25 │
│ 33           26 │
│ 25           27 │ ← Config Button (w/pullup)
│ 26           14 │
│ 27           12 │
│ 14           13 │
│ 12       GND    │
│ 13   23 22 21 3 │
│ GND  │  │  │  TX│
│ VIN  5  SCL SDA 1│
└──────┴──┴──┴────┘
        │  │  │
        │  │  └─ GPIO21 (SDA)
        │  └──── GPIO22 (SCL)
        └─────── GPIO5 (LED2)

GPIO2 → Status LED 1
GPIO5 → Status LED 2
GPIO21 → I2C SDA
GPIO22 → I2C SCL
GPIO27 → Config Button
```

---

## 🌡️ I2C Sensors

| Sensor | Address | Measures |
|--------|---------|----------|
| **HDC1080** | 0x40 | Temperature (°F), Humidity (%) |
| **VEML6040** | 0x10 | Ambient Light (lux), RGBW |
| **SHT3x** | 0x44 | Temp/Humidity (fallback) |

**I2C Check**: Watch boot logs for "Found i2c device at address 0x__"

---

## 📊 Metrics & Topics

### DogStatsD Metrics (every 15s → 192.168.88.204:8125)
```
iot.temperature{env:prod,location:gym,sensor:hdc1080,source:esp32_XXXXXX,...}
iot.humidity{env:prod,location:gym,sensor:hdc1080,source:esp32_XXXXXX,...}
iot.lux{env:prod,location:gym,sensor:veml6040,source:esp32_XXXXXX,...}
iot.uptime_s{env:prod,location:gym,sensor:system,source:esp32_XXXXXX,...}
```

**Datadog Query**:
```
iot.temperature{service:ambient,source:esp32*}
```

### MQTT Topics (→ 192.168.88.205:1883)
```
/esp32_XXXXXX/temperature_f → 72.50
/esp32_XXXXXX/humidity_rh   → 45.20
/esp32_XXXXXX/lux           → 120.80
```

**Subscribe**:
```bash
mosquitto_sub -h 192.168.88.205 -p 1883 -u esp32 -P o4JpyaWGTZ -t '/#' -v
```

---

## 🚨 LED Status Codes

| Pattern | Meaning |
|---------|---------|
| **Solid ON** | WiFi connected, operating normally |
| **Slow Blink (500ms)** | Connecting to WiFi |
| **Fast Blink (300ms)** | Config portal active |
| **OFF** | No power or boot mode |

---

## ⚙️ Configuration Methods

### Method 1: Home Assistant (Recommended)
- Entities → `text.mqtt_host`, `text.dogstatsd_host`, etc.
- Change values and they persist across reboots

### Method 2: Config Portal
1. **Double-press EN button** (within 3 seconds)
2. Connect to AP: `ESP32-Environmental-Setup` / `configure123`
3. Configure WiFi and services
4. Save → auto-reboot

### Method 3: Edit secrets.yaml
```bash
nano /Users/javier.vazquez/Documents/Cursor/esphome/secrets.yaml
# Edit values, then reflash with OTA
```

---

## 🔄 Update Firmware (OTA)

```bash
cd /Users/javier.vazquez/Documents/Cursor/esp32-environmental-plus
./flash_esphome.sh
# Choose option 2 for OTA
```

No USB cable needed after initial flash!

---

## 🐛 Troubleshooting

### Sensors Not Working
```bash
esphome logs esphome/esp32_environmental_plus.yaml | grep i2c
# Should show: Found i2c device at address 0x10, 0x40
```

### WiFi Not Connecting
- Double-press EN → enter config portal
- Verify 2.4GHz WiFi (ESP32 doesn't support 5GHz)
- Check SSID/password in secrets.yaml

### DogStatsD Not Sending
```bash
# From Datadog host (192.168.88.204)
sudo tcpdump -i any -n udp port 8125 | grep iot.
# Should see metrics every 15 seconds
```

### MQTT Not Publishing
```bash
# Test broker connectivity
mosquitto_pub -h 192.168.88.205 -p 1883 -t test -m hello -u esp32 -P o4JpyaWGTZ
```

### Device Rebooting Every 5 Minutes
- Watchdog triggered (no successful telemetry for 5 min)
- Check network connectivity
- Verify DogStatsD/MQTT configurations
- Check sensor readings are valid

---

## 🧪 Quick Tests

### Test 1: Ping Device
```bash
ping <ESP32_IP>
```

### Test 2: Web UI
```bash
curl http://<ESP32_IP>/
```

### Test 3: Check Metrics
```bash
# On 192.168.88.204
sudo tcpdump -i any -n udp port 8125 -c 10
```

### Test 4: MQTT Subscribe
```bash
mosquitto_sub -h 192.168.88.205 -p 1883 -u esp32 -P o4JpyaWGTZ -t '/esp32_#' -v
```

### Test 5: Home Assistant
- Check entity states update every 15s
- Graphs should show smooth data

---

## 📦 Files Overview

```
esp32-environmental-plus/
├── flash_esphome.sh          # 🔧 Flash helper script
├── push_to_github.sh         # 📤 GitHub push script
├── VERSION.txt               # 📋 Current version
├── README.md                 # 📖 Full documentation
├── DEPLOYMENT.md             # 🚀 Deployment guide
├── QUICKREF.md               # ⚡ This file
└── esp32_telemetry/          # 🗄️ Original Arduino firmware (backup)

esphome/
├── esp32_environmental_plus.yaml  # 🎯 Main ESPHome config
├── secrets.yaml              # 🔐 Credentials
└── dogstatsd_util.h         # 📡 DogStatsD library
```

---

## 🎯 Common Tasks

### Change WiFi Network
```bash
./flash_esphome.sh
# Choose option 1 (double-press EN first to enter portal)
```

### Change DogStatsD Server
**Via Home Assistant**:
- Entity: `text.dogstatsd_host` → new IP
- Entity: `number.dogstatsd_port` → new port

### View Real-time Logs
```bash
esphome logs esphome/esp32_environmental_plus.yaml
```

### Backup Configuration
```bash
cp esphome/esp32_environmental_plus.yaml esphome/esp32_environmental_plus.yaml.bak
cp esphome/secrets.yaml esphome/secrets.yaml.bak
```

### Restore Arduino Firmware
```bash
cd esp32_telemetry
# Flash with Arduino IDE or PlatformIO
```

---

## 🔐 Security Notes

- API encryption key required for Home Assistant
- OTA password protects wireless updates
- WiFi credentials stored in flash (encrypted by ESP32)
- MQTT password transmitted in plaintext (use VPN/isolated network)
- Web interface has no authentication (local network only)

---

## 📈 Production Checklist

- ✅ Device stable for 30+ minutes
- ✅ All sensors reading valid values
- ✅ DogStatsD metrics arriving in Datadog
- ✅ MQTT topics publishing
- ✅ Home Assistant integration working
- ✅ OTA updates tested
- ✅ Config portal tested
- ✅ Watchdog tested (optional but recommended)
- ✅ Status LEDs functioning
- ✅ Web interface accessible

---

## 🆘 Emergency Commands

### Hard Reset (Clear All Config)
```bash
esphome run esphome/esp32_environmental_plus.yaml
# In ESPHome dashboard: click "Clean Build Files"
# Reflash completely
```

### Factory Reset Device
1. Hold EN button
2. Press and release BOOT button
3. Release EN button
4. Device in download mode → reflash

### Restore to Arduino Firmware
```bash
cd esp32_telemetry/build
esptool.py --port /dev/tty.usbserial-* write_flash 0x0 esp32_telemetry.ino.merged.bin
```

---

## 📞 Support

- **Logs**: `esphome logs esphome/esp32_environmental_plus.yaml`
- **GitHub**: https://github.com/javazdd/esp32-environmental-plus
- **ESPHome Docs**: https://esphome.io
- **Home Assistant**: https://www.home-assistant.io/integrations/esphome

---

**Version**: 2.0.0-esphome  
**Platform**: ESPHome 2025.10.2+  
**Last Updated**: Dec 2, 2025

