# ESP32-S3-ETH RS232 Web Terminal

RS232 web terminal for **Waveshare ESP32-S3-ETH** board with W5500 Ethernet chip.

## Features

- ✅ **Dual Connectivity**: Ethernet (DHCP) + WiFi Access Point
- ✅ **Web-based xterm.js terminal** accessible via browser
- ✅ **WebSocket bridge** between browser and RS232 UART
- ✅ **OLED display** showing Ethernet IP and WiFi AP name
- ✅ **Configurable WiFi AP** settings via web GUI (persists to flash)
- ✅ **On-the-fly baud rate** changes from web interface

## Hardware

### Board
**Waveshare ESP32-S3-ETH** (Amazon ASIN: B0DKXCGDT8)
- ESP32-S3R8 chip
- W5500 Ethernet controller (SPI)
- 16MB Flash, OPI PSRAM

### Wiring

#### RS232-TTL Module (Amazon ASIN: B0DLN3DQMN)
| RS232-TTL Pin | ESP32-S3 Pin |
|---------------|-------------|
| RX | GPIO17 (TX) |
| TX | GPIO16 (RX) |
| VCC | 3.3V |
| GND | GND |

#### OLED Display - SSD1306 128x64 (GME12864-11-12-14)
| OLED Pin | ESP32-S3 Pin |
|----------|-------------|
| VCC | 3.3V |
| GND | GND |
| SDA | GPIO1 |
| SCL | GPIO2 |

> **Note:** GPIO4/5/6/7 are used by the on-board SD/TF card, so the OLED uses GPIO1 (SDA) and GPIO2 (SCL) instead.

#### W5500 Ethernet
Already wired on-board via SPI (CS=GPIO14, SCK=GPIO12, MISO=GPIO13, MOSI=GPIO11, RST=GPIO9, INT=GPIO10)

## How to Use

### 1. Flash Firmware

**Option A: Single merged binary (easiest)**
```bash
esptool.py --chip esp32s3 --port /dev/ttyUSB0 --baud 921600 \
  write_flash 0x0 Flash/ESP32S3_RS232_Terminal_merged.bin
```

**Option B: Individual files**
```bash
esptool.py --chip esp32s3 --port /dev/ttyUSB0 --baud 921600 \
  write_flash 0x0      Flash/bootloader.bin \
              0x8000   Flash/partitions.bin \
              0xE000   Flash/boot_app0.bin \
              0x10000  Flash/ESP32S3_RS232_Terminal_app.bin
```

**Web Flasher (no install needed):**
- **ESPboards.dev**: https://www.espboards.dev/tools/program/
- Upload `ESP32S3_RS232_Terminal_merged.bin` at address `0x0`

### 2. Connect

After flashing, the board will:
- Connect to your network via **Ethernet** (DHCP) and show IP on OLED
- Broadcast **WiFi AP**: `ESP32-Terminal` / `terminal123`

**Access the terminal:**
- Via Ethernet: `http://<DHCP-IP>`
- Via WiFi: Connect to `ESP32-Terminal` AP, then browse to `http://192.168.4.1`

### 3. Configure WiFi AP (Optional)

Click the **⚙ WiFi** button on the web page to change:
- AP SSID
- AP Password (min 8 chars for WPA2, or type "OPEN" for open network)

Settings are saved to flash and persist across reboots.

## OLED Display

**On boot:**
```
ESP32-S3-ETH
RS232 Terminal
─────────────
Ethernet:
Connecting...

WiFi: ESP32-Terminal
```

**After Ethernet connects:**
```
ESP32-S3-ETH Term
─────────────
ETH: Connected
192.168.
100.200
AP: ESP32-T..
```

**If Ethernet disconnected:**
```
ESP32-S3-ETH Term
─────────────
ETH: Disconnected

WiFi AP Active:
ESP32-Terminal
192.168.4.1
```

## Build from Source

### Requirements
- Arduino IDE or arduino-cli
- ESP32 core v3.x or later
- Libraries (Arduino Library Manager):
  - `arduinoWebSockets` by Markus Sattler
  - `Adafruit SSD1306`
  - `Adafruit GFX`

### Arduino IDE Settings
- **Board**: ESP32S3 Dev Module
- **Flash Size**: 16MB (128Mb)
- **PSRAM**: OPI PSRAM
- **USB CDC On Boot**: Enabled

### Compile with arduino-cli
```bash
arduino-cli compile \
  --fqbn "esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=cdc" \
  --output-dir ./build \
  ESP32S3_RS232_Terminal/
```

## Troubleshooting

### Ethernet not getting DHCP IP
If the OLED shows "Connecting..." forever:
1. Check Ethernet cable connection
2. Try changing `ETH_PHY_ADDR` from `1` to `0` in the source code (line 58)
3. Verify W5500 chip is working (check for 3.3V on VCC)

### OLED shows "SSD1306 not found"
- Verify wiring: SDA→GPIO1, SCL→GPIO2
- Check OLED I2C address (default 0x3C)
- Firmware will continue without OLED if not detected

### WiFi AP not visible
- SSID might be hidden if custom name has special characters
- Default credentials: `ESP32-Terminal` / `terminal123`
- Try resetting saved settings by re-flashing

## Default Settings

| Parameter | Default Value |
|-----------|--------------|
| WiFi AP SSID | `ESP32-Terminal` |
| WiFi AP Password | `terminal123` |
| WiFi AP IP | `192.168.4.1` |
| RS232 Baud Rate | 115200 |
| WebSocket Port | 81 |
| HTTP Port | 80 |

## License

MIT License - feel free to modify and use for your projects!

## Related Projects

- [ESP32-RS232-Terminal](https://github.com/pyroblacktheone/ESP32-RS232-Terminal) - WiFi AP only version (LAFVIN ESP32)
- [ESP32P4-RS232-Terminal](https://github.com/pyroblacktheone/ESP32P4-RS232-Terminal) - ESP32-P4 PoE Ethernet version with built-in PHY

---

**Hardware Links:**
- [Waveshare ESP32-S3-ETH Board](https://www.amazon.com/dp/B0DKXCGDT8)
- [RS232-TTL Converter Module](https://www.amazon.com/dp/B0DLN3DQMN)
