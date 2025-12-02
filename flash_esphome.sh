#!/bin/bash
# ESP32 Environmental Plus - Flash ESPHome Firmware
# Usage: ./flash_esphome.sh

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ESPHOME_DIR="/Users/javier.vazquez/Documents/Cursor/esphome"
CONFIG_FILE="${ESPHOME_DIR}/esp32_environmental_plus.yaml"
SECRETS_FILE="${ESPHOME_DIR}/secrets.yaml"

echo "=========================================="
echo "ESP32 Environmental Plus - ESPHome Flash"
echo "=========================================="
echo ""

# Check if ESPHome is installed
if ! command -v esphome &> /dev/null; then
    echo "❌ ESPHome not found!"
    echo "Install with: pip3 install esphome"
    exit 1
fi

echo "✅ ESPHome found: $(esphome version)"
echo ""

# Check if config file exists
if [ ! -f "$CONFIG_FILE" ]; then
    echo "❌ Config file not found: $CONFIG_FILE"
    exit 1
fi

echo "✅ Config file found: $CONFIG_FILE"

# Check if secrets file exists
if [ ! -f "$SECRETS_FILE" ]; then
    echo "❌ Secrets file not found: $SECRETS_FILE"
    echo "Creating from template..."
    cp "${SECRETS_FILE}.example" "$SECRETS_FILE" 2>/dev/null || true
fi

echo "✅ Secrets file found: $SECRETS_FILE"
echo ""

# Check if API key is configured
if grep -q "REPLACE_WITH_GENERATED_KEY" "$SECRETS_FILE" 2>/dev/null; then
    echo "⚠️  API encryption key not configured!"
    echo ""
    echo "Generating key now..."
    echo ""
    esphome config "$CONFIG_FILE" | grep "api_encryption_key:" || true
    echo ""
    echo "❌ Please update the api_encryption_key in $SECRETS_FILE"
    echo "Then run this script again."
    exit 1
fi

echo "✅ API encryption key configured"
echo ""

# Show menu
echo "Select flash method:"
echo "  1) USB (initial flash)"
echo "  2) OTA (wireless update)"
echo "  3) Compile only (no flash)"
echo "  4) View logs only"
echo ""
read -p "Choice [1-4]: " choice

case $choice in
    1)
        echo ""
        echo "🔌 USB Flash Mode"
        echo "Connect ESP32 via USB cable..."
        echo ""
        sleep 2
        esphome run "$CONFIG_FILE"
        ;;
    2)
        echo ""
        echo "📡 OTA Update Mode"
        echo "Device must be on network..."
        echo ""
        sleep 1
        esphome run "$CONFIG_FILE"
        ;;
    3)
        echo ""
        echo "🔨 Compile Only"
        echo ""
        esphome compile "$CONFIG_FILE"
        ;;
    4)
        echo ""
        echo "📋 Log Viewer"
        echo "Press Ctrl+C to exit"
        echo ""
        sleep 1
        esphome logs "$CONFIG_FILE"
        ;;
    *)
        echo "❌ Invalid choice"
        exit 1
        ;;
esac

echo ""
echo "=========================================="
echo "Operation complete!"
echo "=========================================="

if [ "$choice" = "1" ] || [ "$choice" = "2" ]; then
    echo ""
    echo "📊 Next steps:"
    echo "  1. Check logs for errors"
    echo "  2. Verify sensors detected"
    echo "  3. Test web interface: http://<ESP32_IP>/"
    echo "  4. Check DogStatsD metrics"
    echo "  5. Add to Home Assistant"
    echo ""
    echo "See DEPLOYMENT.md for full testing checklist"
fi

