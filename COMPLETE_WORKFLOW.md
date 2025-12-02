# ESP32 Environmental Plus - Complete Deployment Workflow

## 📋 **Complete Step-by-Step Guide**

### **Phase 1: Pre-Deployment Setup**

#### ✅ Step 1: Install ESPHome
```bash
pip3 install esphome
esphome version
```

**Expected**: `Version: 2025.10.2 or later`

#### ✅ Step 2: Generate API Encryption Key
```bash
cd /Users/javier.vazquez/Documents/Cursor/esphome
esphome config esp32_environmental_plus.yaml
```

**Look for output**:
```
api_encryption_key: "AbCdEf123456789..."
```

#### ✅ Step 3: Update secrets.yaml
```bash
nano /Users/javier.vazquez/Documents/Cursor/esphome/secrets.yaml
```

Replace `REPLACE_WITH_GENERATED_KEY` with your key:
```yaml
api_encryption_key: "YOUR_ACTUAL_KEY_HERE"
```

Save and exit (Ctrl+X, Y, Enter)

---

### **Phase 2: Flash Firmware**

#### ✅ Step 4: Connect ESP32 via USB
- Plug ESP32 DevKit V1 into USB port
- Check connection: `ls /dev/tty.usbserial-*` or `ls /dev/ttyUSB*`

#### ✅ Step 5: Flash ESPHome Firmware
```bash
cd /Users/javier.vazquez/Documents/Cursor/esp32-environmental-plus
./flash_esphome.sh
```

Choose option **1** (USB flash)

**Expected output**:
```
INFO Reading configuration...
INFO Successfully compiled program.
INFO Connecting to /dev/tty.usbserial-XXXXX
INFO Uploading...
INFO Successfully uploaded program.
INFO Starting log output...
```

#### ✅ Step 6: Monitor Initial Boot
Watch logs for:

✅ **WiFi Connected**:
```
[I][wifi:xxx] WiFi connected!
[I][wifi:xxx] IP Address: 192.168.88.XXX
```

✅ **I2C Sensors Detected**:
```
[I][i2c.arduino:190] Found i2c device at address 0x10
[I][i2c.arduino:190] Found i2c device at address 0x40
```

✅ **Sensors Initialized**:
```
[C][hdc1080:xxx] HDC1080:
[C][veml6040:xxx] VEML6040:
```

✅ **Telemetry Working**:
```
[I][telemetry:xxx] Sending telemetry...
[I][dogstatsd:xxx] Sent temperature: 72.50°F
[I][dogstatsd:xxx] Sent humidity: 45.20%
[I][dogstatsd:xxx] Sent lux: 120.80
```

**Note device IP address**: `192.168.88.___`

---

### **Phase 3: Verification Tests**

#### ✅ Test 1: Network Connectivity
```bash
ping 192.168.88.XXX
```
**Expected**: Successful responses, <10ms latency

#### ✅ Test 2: Web Interface
```bash
curl http://192.168.88.XXX/
```
**Expected**: HTML page with device info

#### ✅ Test 3: DogStatsD Metrics

**On your Datadog agent host (192.168.88.204)**:
```bash
sudo tcpdump -i any -n udp port 8125 | grep iot.
```

**Expected** (every 15 seconds):
```
iot.temperature:72.50|g|#env:prod,location:gym...
iot.humidity:45.20|g|#env:prod,location:gym...
iot.lux:120.80|g|#env:prod,location:gym...
iot.uptime_s:45.00|g|#env:prod,location:gym...
```

Press Ctrl+C after verifying.

#### ✅ Test 4: MQTT Topics
```bash
mosquitto_sub -h 192.168.88.205 -p 1883 -u esp32 -P o4JpyaWGTZ -t '/#' -v
```

**Expected**:
```
/esp32_XXXXXX/temperature_f 72.50
/esp32_XXXXXX/humidity_rh 45.20
/esp32_XXXXXX/lux 120.80
```

Press Ctrl+C after verifying.

#### ✅ Test 5: Home Assistant Integration

1. Open Home Assistant web interface
2. Navigate to **Settings** → **Devices & Services**
3. Look for **ESPHome** integration
4. Click **Configure** on discovered device
5. Enter API encryption key from `secrets.yaml`
6. Click **Submit**

**Expected entities**:
- ✅ `sensor.temperature`
- ✅ `sensor.humidity`
- ✅ `sensor.ambient_light`
- ✅ `sensor.uptime`
- ✅ `sensor.wifi_signal`
- ✅ `text.mqtt_host`
- ✅ `text.dogstatsd_host`
- ✅ `number.mqtt_port`
- ✅ `number.dogstatsd_port`

#### ✅ Test 6: Config Portal (Optional)

1. Press **EN button twice** quickly (within 3 seconds)
2. Device should reboot into config mode
3. Check WiFi networks for: `ESP32-Environmental-Setup`
4. Connect with password: `configure123`
5. Captive portal should open automatically
6. Verify you can see WiFi configuration page
7. Cancel without changing anything

#### ✅ Test 7: OTA Update

```bash
cd /Users/javier.vazquez/Documents/Cursor/esp32-environmental-plus
./flash_esphome.sh
```

Choose option **2** (OTA)

**Expected**: Firmware uploads over WiFi without USB cable

---

### **Phase 4: Stability Monitoring**

#### ✅ Step 7: Monitor for 30+ Minutes

Leave device running and monitor:

```bash
esphome logs /Users/javier.vazquez/Documents/Cursor/esphome/esp32_environmental_plus.yaml
```

**Watch for**:
- ✅ No unexpected reboots
- ✅ Telemetry every 15 seconds
- ✅ Temperature readings stable (±2°F variations are normal)
- ✅ No error messages
- ✅ WiFi stays connected

**Check Datadog**:
- Open Datadog Metrics Explorer
- Query: `iot.temperature{source:esp32*}`
- Verify continuous data stream with no gaps

**Note**: Press Ctrl+C to exit logs when done monitoring

---

### **Phase 5: GitHub Deployment**

#### ✅ Step 8: Configure Git Credentials
```bash
cd /Users/javier.vazquez/Documents/Cursor/esp32-environmental-plus
./setup_git_credentials.sh
```

**Expected**:
```
✅ Set git user.name: javazdd
✅ Using macOS Keychain for credentials
✅ Remote configured: origin
✅ GitHub authentication successful!
```

#### ✅ Step 9: Push to GitHub
```bash
./push_to_github.sh
```

**Answer the prompts**:
```
Have you completed ALL tests in DEPLOYMENT.md? yes
Is the device running stable for 30+ minutes? yes
Have DogStatsD metrics been verified in Datadog? yes
Is the device integrated with Home Assistant? yes
Continue with commit? yes
Push to GitHub now? yes
```

**Expected**:
```
✅ Successfully pushed to GitHub!
🔗 View at: https://github.com/javazdd/esp32-environmental-plus
```

---

### **Phase 6: Post-Deployment**

#### ✅ Step 10: Create GitHub Release

1. Visit: https://github.com/javazdd/esp32-environmental-plus/releases
2. Click **"Create a new release"**
3. Select tag: `v2.0.0-esphome`
4. Release title: `v2.0.0-esphome - ESPHome Migration`
5. Description:
```markdown
# ESP32 Environmental Plus - ESPHome Edition

Complete migration from Arduino firmware to ESPHome platform with Home Assistant integration.

## 🎯 Features
- WiFi captive portal for easy configuration
- HDC1080 temperature (°F) and humidity sensor
- VEML6040 ambient light sensor
- DogStatsD metrics to Datadog
- MQTT telemetry publishing
- Home Assistant native integration
- OTA wireless updates
- 5-minute watchdog timer
- Web interface for monitoring

## 📊 Improvements Over v1.0
- ✅ Home Assistant native integration
- ✅ Web interface for local monitoring
- ✅ Configuration from HA entities (no reflash needed)
- ✅ Automatic OTA updates
- ✅ Better stability and error handling
- ✅ Comprehensive documentation

## 📦 Installation
See [README.md](README.md) for complete installation instructions.

## ⚠️ Breaking Changes
- VEML6075 UV sensor removed (ESPHome doesn't support it)
- Requires ESPHome 2025.10.2 or later
- API encryption key required for Home Assistant

## 🔗 Links
- Documentation: [README.md](README.md)
- Deployment Guide: [DEPLOYMENT.md](DEPLOYMENT.md)
- Quick Reference: [QUICKREF.md](QUICKREF.md)

Tested and verified stable in production.
```
6. Click **"Publish release"**

#### ✅ Step 11: Update Repository Settings

1. Go to repository **Settings**
2. Under **About** (top right):
   - Description: `ESP32 DevKit V1 environmental monitoring with ESPHome, Home Assistant, DogStatsD, and MQTT`
   - Website: `https://esphome.io`
   - Topics: `esphome`, `esp32`, `iot`, `environmental-monitoring`, `home-assistant`, `datadog`, `mqtt`, `arduino`
3. Click **Save changes**

#### ✅ Step 12: Document Device Info

Create a note with your device details:

```
Device: ESP32 Environmental Plus
MAC Address: XX:XX:XX:XX:XX:XX
IP Address: 192.168.88.XXX
Hostname: esp32_XXXXXX
Location: Gym
Firmware Version: 2.0.0-esphome
Deployment Date: [TODAY'S DATE]

Sensors:
- HDC1080 @ 0x40 (Temperature °F, Humidity %)
- VEML6040 @ 0x10 (Ambient Light lux)

Telemetry:
- DogStatsD: 192.168.88.204:8125
- MQTT: 192.168.88.205:1883
- Home Assistant: Integrated ✓

Status: ✅ Running in production
```

---

## 🎉 **Deployment Complete!**

Your ESP32 Environmental Plus is now running ESPHome firmware and is ready for production use.

### **Next Steps**

1. ✅ Add to Lovelace dashboard in Home Assistant
2. ✅ Create Datadog dashboard for metrics
3. ✅ Set up alerts for sensor failures
4. ✅ Create automations based on sensor readings
5. ✅ Monitor device health regularly

### **Maintenance**

**Weekly**:
- Check device uptime in Home Assistant
- Verify metrics in Datadog

**Monthly**:
- Check for ESPHome updates
- Update firmware via OTA if needed
- Review sensor accuracy

**As Needed**:
- Adjust DogStatsD/MQTT settings via HA entities
- Update WiFi credentials via config portal
- Check logs for any errors

---

## 📞 **Support & Troubleshooting**

If you encounter issues:

1. **Check Logs**:
   ```bash
   esphome logs esphome/esp32_environmental_plus.yaml
   ```

2. **View Documentation**:
   - README.md - Full guide
   - QUICKREF.md - Quick reference
   - DEPLOYMENT.md - Detailed tests

3. **Rollback to Arduino Firmware** (if needed):
   ```bash
   cd esp32_telemetry/build
   esptool.py --port /dev/tty.usbserial-* write_flash 0x0 esp32_telemetry.ino.merged.bin
   ```

4. **GitHub Issues**:
   - Open issue at: https://github.com/javazdd/esp32-environmental-plus/issues

---

**Deployment Status**: ✅ Ready  
**Version**: 2.0.0-esphome  
**Platform**: ESPHome  
**Date**: December 2, 2025

