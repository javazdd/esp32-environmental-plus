# ESP32 Environmental Plus - ESPHome Edition

Complete ESPHome firmware for ESP32 DevKit V1 with environmental sensors, WiFi config portal, MQTT, DogStatsD, and Home Assistant integration.

## Features

✅ **WiFi Configuration Portal** - Captive portal on boot for easy WiFi setup  
✅ **Multiple I2C Sensors** - HDC1080, VEML6040, SHT3x, Si7021 support  
✅ **DogStatsD Metrics** - Real-time metrics to Datadog (192.168.88.204:8125)  
✅ **MQTT Telemetry** - Custom topic publishing to 192.168.88.205  
✅ **Home Assistant** - Full integration with auto-discovery  
✅ **OTA Updates** - Over-the-air firmware updates  
✅ **Watchdog Timer** - Auto-reboot if telemetry fails >5 minutes  
✅ **Status LEDs** - Visual feedback on GPIO2 and GPIO5  
✅ **Web Interface** - Local web server for monitoring  

## Hardware

- **Board**: ESP32 DevKit V1
- **I2C Pins**: SDA=GPIO21, SCL=GPIO22
- **Status LEDs**: GPIO2, GPIO5
- **Config Button**: GPIO27 (with internal pull-up)

### Supported Sensors

| Sensor | I2C Address | Measurements |
|--------|-------------|--------------|
| HDC1080 | 0x40 | Temperature (°F), Humidity (%) |
| VEML6040 | 0x10 | Ambient Light (lux), RGBW |
| SHT3x | 0x44 | Temperature, Humidity (alt) |
| Si7021 | 0x40 | Temperature, Humidity (alt) |

## Quick Start

### 1. Install ESPHome

```bash
pip3 install esphome
```

### 2. Configure API Key

Generate your API encryption key:

```bash
esphome config esphome/esp32_environmental_plus.yaml
```

Copy the generated key and update `esphome/secrets.yaml`:

```yaml
api_encryption_key: "YOUR_GENERATED_KEY_HERE"
```

### 3. Initial Flash via USB

Connect your ESP32 via USB and flash:

```bash
esphome run esphome/esp32_environmental_plus.yaml
```

### 4. WiFi Configuration

On first boot:
- Device creates AP: `ESP32-Environmental-Setup`
- Password: `configure123`
- Connect and configure your WiFi
- Default credentials: PrediccioNet / emulsify.impearl.tress

### 5. Configure from Home Assistant

After adoption in Home Assistant, configure services:

**DogStatsD Settings:**
- Host: `192.168.88.204`
- Port: `8125`

**MQTT Settings:**
- Host: `192.168.88.205`
- Port: `1883`
- User: `esp32`
- Password: `o4JpyaWGTZ`

### 6. OTA Updates

After initial flash, update wirelessly:

```bash
esphome run esphome/esp32_environmental_plus.yaml
```

## Configuration

All settings configurable via Home Assistant entities:

### Text Inputs
- `text.mqtt_host` - MQTT broker address
- `text.mqtt_username` - MQTT username
- `text.mqtt_password` - MQTT password
- `text.dogstatsd_host` - DogStatsD server address

### Number Inputs
- `number.mqtt_port` - MQTT port (default 1883)
- `number.dogstatsd_port` - DogStatsD port (default 8125)

## MQTT Topics

Device publishes to custom topics:

```
/<hostname>/temperature_f  → Temperature in Fahrenheit
/<hostname>/humidity_rh    → Relative humidity %
/<hostname>/lux            → Ambient light in lux
```

Example with hostname `esp32-abc123`:
```
/esp32-abc123/temperature_f  → 72.5
/esp32-abc123/humidity_rh    → 45.2
/esp32-abc123/lux            → 120.8
```

## DogStatsD Metrics

Sends metrics every 15 seconds to Datadog:

### Metric Format
```
iot.temperature{env:prod,location:gym,sensor:hdc1080,service:ambient,source:esp32_abc123,system:environmental,unit:degrees,version:1.0}
iot.humidity{env:prod,location:gym,sensor:hdc1080,service:ambient,source:esp32_abc123,system:environmental,unit:%,version:1.0}
iot.lux{env:prod,location:gym,sensor:veml6040,service:ambient,source:esp32_abc123,system:environmental,unit:lumens,version:1.0}
iot.uptime_s{env:prod,location:gym,sensor:system,service:ambient,source:esp32_abc123,system:environmental,unit:seconds,version:1.0}
```

### Query in Datadog
```
iot.temperature{service:ambient,source:esp32*}
iot.humidity{service:ambient,location:gym}
iot.lux{sensor:veml6040}
```

## Watchdog

- Monitors telemetry success
- Reboots device if no successful publish for **5 minutes**
- Prevents hung states
- Logs warning before reboot

## Config Mode Entry

Three ways to enter configuration mode:

### 1. GPIO27 Button (Runtime)
- Hold GPIO27 LOW for 2+ seconds while running
- Device enters config portal immediately

### 2. Double Reset (Boot)
- Press EN button twice within 3 seconds
- Device boots into config portal

### 3. Failed WiFi (Auto)
- After 3 consecutive WiFi failures
- Automatically enters config portal

## LED Indicators

| Pattern | Meaning |
|---------|---------|
| **Solid ON** | WiFi connected |
| **Blinking** | Connecting to WiFi |
| **Fast Blink** | Config portal active |
| **OFF** | Not connected |

## Troubleshooting

### Sensors Not Detected

Check I2C wiring:
```
SDA → GPIO21
SCL → GPIO22
VCC → 3.3V
GND → GND
```

ESPHome will auto-scan and log detected addresses on boot.

### WiFi Won't Connect

1. Enter config portal (GPIO27 button or double-reset)
2. Connect to `ESP32-Environmental-Setup` AP
3. Password: `configure123`
4. Enter correct WiFi credentials

### DogStatsD Metrics Missing

Check configuration:
```yaml
DogStatsD Host: 192.168.88.204
DogStatsD Port: 8125
```

Verify agent is listening:
```bash
nc -uz 192.168.88.204 8125 && echo "OK" || echo "FAIL"
```

### MQTT Not Working

Verify broker is accessible:
```bash
mosquitto_pub -h 192.168.88.205 -p 1883 -t test -m hello -u esp32 -P o4JpyaWGTZ
```

### Device Reboots Every 5 Minutes

Watchdog triggered - telemetry not succeeding:
- Check DogStatsD configuration
- Verify sensors are detected
- Check network connectivity

## Files

```
esphome/
├── esp32_environmental_plus.yaml   # Main ESPHome config
├── secrets.yaml                    # Credentials (ignored by git)
└── dogstatsd_util.h                # DogStatsD library
```

## Comparison: Arduino Firmware vs ESPHome

| Feature | Arduino Firmware | ESPHome Firmware |
|---------|------------------|------------------|
| WiFi Portal | ✅ Manual implementation | ✅ Built-in captive_portal |
| MQTT | ✅ PubSubClient | ✅ Home Assistant integration |
| DogStatsD | ✅ Custom UDP | ✅ Custom UDP (same lib) |
| OTA Updates | ✅ ArduinoOTA | ✅ ESPHome OTA |
| Home Assistant | ❌ No integration | ✅ Native API |
| Web Interface | ❌ None | ✅ Built-in |
| Configuration | ⚠️ Serial/Portal only | ✅ HA entities + portal |
| Code Size | ~500 lines C++ | ~300 lines YAML |
| Sensor Auto-discovery | ⚠️ Manual | ✅ Automatic |

## Migration from Arduino Firmware

Your device currently runs custom Arduino firmware. Here's how to migrate:

1. **Backup Current Settings** (if needed)
   - Current WiFi credentials are already in config
   - MQTT/DogStatsD IPs match

2. **Flash ESPHome**
   ```bash
   esphome run esphome/esp32_environmental_plus.yaml
   ```

3. **Verify Sensors**
   - Check ESPHome logs for I2C scan results
   - Sensors should be auto-detected

4. **Add to Home Assistant**
   - ESPHome integration will discover device
   - Adopt with API encryption key

5. **Verify Telemetry**
   - Check DogStatsD metrics in Datadog
   - Verify MQTT topics are publishing

## Benefits of ESPHome

1. **Home Assistant Native** - First-class integration
2. **Web Interface** - Monitor without HA
3. **Easy Updates** - OTA via WiFi
4. **Configuration UI** - Change settings from HA
5. **Auto-discovery** - Sensors automatically configured
6. **Robust** - Proven, well-tested platform
7. **Community** - Large user base and documentation

## Advanced Configuration

### Change Telemetry Interval

Edit `esp32_environmental_plus.yaml`:

```yaml
interval:
  - interval: 30s  # Change from 15s to 30s
    then:
      - lambda: |-
          # Telemetry code...
```

### Add Custom Metrics

```yaml
interval:
  - interval: 15s
    then:
      - lambda: |-
          // Add your custom metrics
          dogstatsd_send_gauge(id(dog_host), id(dog_port), 
                             "iot.custom_metric", 123.45, "tag:value");
```

### Customize Tags

Edit the `base_tags` in telemetry interval:

```yaml
std::string base_tags = "env:prod,location:office,service:ambient";
```

## Technical Specifications

- **Platform**: ESP32 (Arduino framework)
- **RAM**: ~520KB (ESPHome uses ~40%)
- **Flash**: 4MB (ESPHome uses ~30%)
- **Update Rate**: 15 seconds (configurable)
- **I2C Speed**: 100kHz
- **WiFi**: 802.11 b/g/n (2.4GHz)
- **Power**: USB 5V or Vin 7-12V

## Support

For issues:
1. Check ESPHome logs: `esphome logs esphome/esp32_environmental_plus.yaml`
2. Verify wiring and sensor addresses
3. Test network connectivity
4. Review Home Assistant integration

## License

MIT License

## Related Projects

- [water-pressure-monitor-firmware](https://github.com/javazdd/water-pressure-monitor-firmware) - 4-channel pressure monitoring
- [esp32-environmental-mass](https://github.com/javazdd/esp32-environmental-mass) - Extended environmental sensors

---

**Status**: ✅ Ready for production  
**Platform**: ESPHome 2025.10.2+  
**Last Updated**: December 2, 2025
