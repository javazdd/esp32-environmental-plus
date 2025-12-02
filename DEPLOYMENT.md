# ESP32 Environmental Plus - Deployment Guide

## Pre-Deployment Checklist

### ✅ Hardware Verification
- [ ] ESP32 DevKit V1 connected via USB
- [ ] I2C sensors connected (HDC1080 @ 0x40, VEML6040 @ 0x10)
- [ ] SDA → GPIO21, SCL → GPIO22
- [ ] Status LEDs on GPIO2 and GPIO5 (optional)
- [ ] Config button on GPIO27 (optional)

### ✅ Software Preparation
- [ ] ESPHome installed (`pip3 install esphome`)
- [ ] USB drivers installed (CP210x or CH340)
- [ ] Device visible in `/dev/tty*` or `COM*`

## Step-by-Step Deployment

### 1. Generate API Encryption Key

```bash
cd /Users/javier.vazquez/Documents/Cursor/esphome
esphome config esp32_environmental_plus.yaml
```

**Action Required**: Copy the generated `api_encryption_key` from output and update `secrets.yaml`

### 2. Update secrets.yaml

Edit `/Users/javier.vazquez/Documents/Cursor/esphome/secrets.yaml`:

```yaml
api_encryption_key: "PASTE_YOUR_GENERATED_KEY_HERE"
```

### 3. Compile Firmware (Dry Run)

```bash
esphome compile esp32_environmental_plus.yaml
```

**Expected Output**:
```
INFO Successfully compiled program.
RAM:   [====      ]  40.2% (used 209088 bytes from 520192 bytes)
Flash: [====      ]  38.5% (used 1266141 bytes from 3342336 bytes)
```

### 4. Flash Device via USB

```bash
esphome run esp32_environmental_plus.yaml
```

**Select**: USB port (e.g., `/dev/tty.usbserial-*` on macOS)

**Expected Output**:
```
INFO Successfully uploaded program.
INFO Starting log output...
```

### 5. Monitor Initial Boot

Watch for these log messages:

```
[I][app:102] ESPHome version 2025.10.2 compiled on Dec 2 2025
[I][boot:xxx] Device started: XX:XX:XX:XX:XX:XX
[I][i2c.arduino:183] Scanning i2c bus for active devices...
[I][i2c.arduino:190] Found i2c device at address 0x10
[I][i2c.arduino:190] Found i2c device at address 0x40
[I][wifi:xxx] WiFi connected!
[I][wifi:xxx] IP Address: 192.168.88.XXX
```

### 6. Verify Sensor Detection

Look for sensor initialization:

```
[C][hdc1080:xxx] HDC1080:
[C][hdc1080:xxx]   Address: 0x40
[C][veml6040:xxx] VEML6040:
[C][veml6040:xxx]   Address: 0x10
```

### 7. Test Telemetry Output

After 15 seconds, verify:

```
[I][telemetry:xxx] ----------------------------------------
[I][telemetry:xxx] Sending telemetry...
[I][dogstatsd:xxx] Sent temperature: 72.50°F
[I][dogstatsd:xxx] Sent humidity: 45.20%
[I][dogstatsd:xxx] Sent lux: 120.80
[I][dogstatsd:xxx] Sent uptime: 15 seconds
[I][telemetry:xxx] Telemetry cycle complete
```

## Verification Tests

### Test 1: WiFi Connectivity
```bash
ping <ESP32_IP_ADDRESS>
```
**Expected**: Successful ping responses

### Test 2: Web Interface
```bash
curl http://<ESP32_IP_ADDRESS>/
```
**Expected**: HTML page returned

### Test 3: DogStatsD Metrics

On your Datadog agent host (192.168.88.204), monitor UDP traffic:

```bash
# macOS/Linux
sudo tcpdump -i any -n udp port 8125 | grep iot.
```

**Expected Output**:
```
iot.temperature:72.50|g|#env:prod,location:gym,sensor:hdc1080,...
iot.humidity:45.20|g|#env:prod,location:gym,sensor:hdc1080,...
iot.lux:120.80|g|#env:prod,location:gym,sensor:veml6040,...
iot.uptime_s:15.00|g|#env:prod,location:gym,sensor:system,...
```

### Test 4: MQTT Topics

If you have mosquitto_sub installed:

```bash
mosquitto_sub -h 192.168.88.205 -p 1883 -u esp32 -P o4JpyaWGTZ -t '/#' -v
```

**Expected Output**:
```
/esp32_XXXXXX/temperature_f 72.50
/esp32_XXXXXX/humidity_rh 45.20
/esp32_XXXXXX/lux 120.80
```

### Test 5: Home Assistant Integration

1. Open Home Assistant
2. Navigate to Settings → Devices & Services
3. Look for "ESPHome" discovered device
4. Click "Configure" and enter API encryption key
5. Device should show all sensors

**Expected Entities**:
- `sensor.temperature`
- `sensor.humidity`
- `sensor.ambient_light`
- `sensor.uptime`
- `sensor.wifi_signal`
- `text.mqtt_host`
- `text.dogstatsd_host`
- `number.mqtt_port`
- `number.dogstatsd_port`

### Test 6: Config Portal

1. Double-press EN button on ESP32 (within 3 seconds)
2. Device should broadcast AP: `ESP32-Environmental-Setup`
3. Connect with password: `configure123`
4. Browser should open captive portal
5. Configure WiFi credentials
6. Device should save and reboot

### Test 7: Watchdog

This test verifies the 5-minute watchdog:

1. Temporarily block DogStatsD traffic (firewall or unplug network)
2. Wait 6 minutes
3. Device should log watchdog error and reboot

**Expected Log**:
```
[E][watchdog:xxx] No telemetry published for >5 minutes. Rebooting...
```

### Test 8: OTA Update

After initial flash, test wireless updates:

```bash
esphome run esp32_environmental_plus.yaml
```

**Select**: Network device (should show IP address)

**Expected**: Successful upload over WiFi

## Success Criteria

All of the following must pass:

- ✅ Device boots without errors
- ✅ All I2C sensors detected
- ✅ WiFi connects successfully
- ✅ Web interface accessible
- ✅ DogStatsD metrics arriving at 192.168.88.204:8125
- ✅ MQTT topics publishing to 192.168.88.205:1883
- ✅ Home Assistant discovers device
- ✅ Temperature, humidity, lux readings are valid
- ✅ Config portal works (double-reset test)
- ✅ OTA updates work over WiFi
- ✅ Status LEDs indicate WiFi state
- ✅ Watchdog triggers after 5 min without telemetry
- ✅ Device runs stable for 30+ minutes

## Troubleshooting

### Issue: Sensors Not Detected

**Symptoms**:
```
[I][i2c.arduino:xxx] No devices found on i2c bus
```

**Solutions**:
1. Check wiring (SDA=21, SCL=22, 3.3V, GND)
2. Try swapping SDA/SCL pins
3. Check sensor power (should be 3.3V)
4. Verify I2C pull-up resistors (usually built-in)

### Issue: WiFi Won't Connect

**Symptoms**:
```
[W][wifi:xxx] WiFi connection failed
```

**Solutions**:
1. Verify SSID/password in secrets.yaml
2. Check 2.4GHz WiFi is enabled (ESP32 doesn't support 5GHz)
3. Try config portal mode (double-reset)
4. Check WiFi signal strength

### Issue: DogStatsD Metrics Not Arriving

**Symptoms**: No metrics in Datadog

**Solutions**:
1. Verify host IP: `ping 192.168.88.204`
2. Check port is open: `nc -uz 192.168.88.204 8125`
3. Verify Datadog agent is listening: `netstat -an | grep 8125`
4. Check firewall rules
5. Test manual send: `echo "test:1|g" | nc -u 192.168.88.204 8125`

### Issue: MQTT Not Working

**Symptoms**: No MQTT topics

**Solutions**:
1. Verify broker IP: `ping 192.168.88.205`
2. Test connection: `mosquitto_pub -h 192.168.88.205 -p 1883 -t test -m hello -u esp32 -P o4JpyaWGTZ`
3. Check credentials in secrets.yaml
4. Verify broker is running

### Issue: Device Keeps Rebooting

**Symptoms**: Reboot loop every 5 minutes

**Solutions**:
1. Watchdog is triggering - telemetry not succeeding
2. Check DogStatsD configuration
3. Verify sensors are working
4. Check network stability
5. Temporarily disable watchdog (comment out watchdog interval)

### Issue: OTA Updates Fail

**Symptoms**: Can't upload over WiFi

**Solutions**:
1. Verify device is on network: `ping <IP>`
2. Check OTA password in secrets.yaml
3. Ensure no firewall blocking ports
4. Try USB flash if OTA completely broken

## Post-Deployment

After successful deployment:

1. **Document Device Info**:
   - IP Address: _____________
   - MAC Address: _____________
   - Hostname: _____________

2. **Verify Datadog Dashboard**:
   - Query: `iot.temperature{source:esp32_*}`
   - Should see metrics flowing

3. **Configure Home Assistant**:
   - Add to Lovelace dashboard
   - Set up automations if needed

4. **Monitor Stability**:
   - Watch logs for 30 minutes
   - Verify no unexpected reboots
   - Check metric continuity in Datadog

5. **Update GitHub**:
   - Commit changes with new version
   - Tag release
   - Update README
   - Push to remote

## Rollback Plan

If deployment fails:

### Option 1: Reflash Arduino Firmware

```bash
# Navigate to original firmware
cd /Users/javier.vazquez/Documents/Cursor/esp32_telemetry

# Flash using Arduino IDE or CLI
arduino-cli upload -p <PORT> -b esp32:esp32:esp32 esp32_telemetry.ino
```

### Option 2: Safe Mode

If ESPHome boots but has issues:

1. Press "Restart (Safe Mode)" button in Home Assistant
2. Device boots with minimal config
3. OTA flash corrected firmware

### Option 3: Factory Reset

1. Flash blank firmware to clear settings
2. Reflash ESPHome from scratch

## Next Steps After Success

1. ✅ Run all verification tests
2. ✅ Monitor for 30+ minutes
3. ✅ Update version number
4. ✅ Commit to Git
5. ✅ Push to GitHub
6. ✅ Tag release
7. ✅ Update documentation

---

**Deployment Date**: __________  
**Deployed By**: __________  
**Device MAC**: __________  
**Firmware Version**: 2.0.0-esphome  
**Status**: ⏳ Pending / ✅ Success / ❌ Failed

