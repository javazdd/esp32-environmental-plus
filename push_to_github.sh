#!/bin/bash
# Push ESP32 Environmental Plus to GitHub
# Only run after successful deployment testing!

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

VERSION=$(cat VERSION.txt 2>/dev/null || echo "2.0.0-esphome")
REPO_URL="https://github.com/javazdd/esp32-environmental-plus"

echo "=========================================="
echo "ESP32 Environmental Plus - GitHub Push"
echo "Version: $VERSION"
echo "=========================================="
echo ""

# Verify we're in a git repo
if [ ! -d ".git" ]; then
    echo "Initializing git repository..."
    git init
    # Remote will be configured by setup_git_credentials.sh
fi

# Check if credentials are configured
if ! git remote get-url origin &>/dev/null; then
    echo "⚠️  Git remote not configured!"
    echo ""
    echo "Please run first:"
    echo "  ./setup_git_credentials.sh"
    echo ""
    exit 1
fi

echo "📋 Pre-flight checks..."
echo ""

# Check if deployment was successful
read -p "Have you completed ALL tests in DEPLOYMENT.md? (yes/no): " tests_done
if [ "$tests_done" != "yes" ]; then
    echo "❌ Please complete deployment testing first!"
    echo "See DEPLOYMENT.md for checklist"
    exit 1
fi

read -p "Is the device running stable for 30+ minutes? (yes/no): " stable
if [ "$stable" != "yes" ]; then
    echo "❌ Please verify stability before pushing to GitHub"
    exit 1
fi

read -p "Have DogStatsD metrics been verified in Datadog? (yes/no): " datadog
if [ "$datadog" != "yes" ]; then
    echo "❌ Please verify metrics in Datadog first"
    exit 1
fi

read -p "Is the device integrated with Home Assistant? (yes/no): " homeassistant
if [ "$homeassistant" != "yes" ]; then
    echo "⚠️  Warning: Home Assistant integration not verified"
    read -p "Continue anyway? (yes/no): " continue
    if [ "$continue" != "yes" ]; then
        exit 1
    fi
fi

echo ""
echo "✅ All checks passed!"
echo ""

# Show git status
echo "📁 Files to be committed:"
git add -A
git status --short
echo ""

read -p "Continue with commit? (yes/no): " commit
if [ "$commit" != "yes" ]; then
    echo "Aborted."
    exit 0
fi

# Create commit
echo ""
echo "📝 Creating commit..."
git commit -m "ESPHome firmware v${VERSION}

Features:
- WiFi captive portal for easy configuration
- Multiple I2C sensor support (HDC1080, VEML6040, SHT3x)
- DogStatsD metrics to Datadog (192.168.88.204:8125)
- MQTT telemetry to broker (192.168.88.205:1883)
- Home Assistant native integration
- OTA wireless updates
- 5-minute watchdog timer
- Web interface for monitoring
- Status LEDs for WiFi state

Migration from Arduino firmware to ESPHome platform.
Tested and verified stable in production.
"

# Create tag
echo ""
echo "🏷️  Creating version tag..."
git tag -a "v${VERSION}" -m "Release v${VERSION} - ESPHome Edition"

# Show remote
echo ""
echo "🌐 Remote repository:"
git remote -v

# Push
echo ""
read -p "Push to GitHub now? (yes/no): " push
if [ "$push" = "yes" ]; then
    echo ""
    echo "⬆️  Pushing to GitHub..."
    git push -u origin main || git push -u origin master
    git push --tags
    echo ""
    echo "✅ Successfully pushed to GitHub!"
    echo ""
    echo "🔗 View at: $REPO_URL"
    echo ""
    echo "📋 Post-push tasks:"
    echo "  1. Create GitHub release with notes"
    echo "  2. Update repository description"
    echo "  3. Add topics: esphome, esp32, iot, environmental-monitoring"
    echo "  4. Consider creating release binary"
else
    echo ""
    echo "Commit created locally but not pushed."
    echo "To push later, run:"
    echo "  git push -u origin main"
    echo "  git push --tags"
fi

echo ""
echo "=========================================="
echo "GitHub Push Complete!"
echo "=========================================="

