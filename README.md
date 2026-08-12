# ESP32-S3-ETH Dual RS232 Web Terminal

Password-protected **dual** RS232 web terminal for the **Waveshare ESP32-S3-ETH**
board (W5500 Ethernet). Two independent RS232 UARTs, each with its own browser
terminal tab, live over WebSockets.

## Features

- ✅ **Two independent RS232 terminals** — UART1 → *Terminal 01*, UART2 → *Terminal 02*
- ✅ **Tab-based web UI** — switch between *RS232 Terminal 01* / *02* in one window;
  each tab keeps its own scroll buffer when hidden
- ✅ **Login wall** — every page requires a session cookie; unauthenticated
  requests redirect to `/login`
- ✅ **User management** (`/users`) — list, add and delete users (stored in NVS)
- ✅ **Settings page** (`/settings`) — device name, WiFi SSID/password, and
  per-terminal UART config (baud, TX pin, RX pin, enable/disable)
- ✅ **Dual connectivity** — Ethernet (DHCP) + WiFi Access Point at the same time
- ✅ **WebSocket bridge** (one per terminal) between browser and RS232
- ✅ **On-the-fly baud** changes per terminal

> **Note:** The OLED display support from earlier versions has been removed.

## Default login

| Field | Value |
|-------|-------|
| Username | `pyro` |
| Password | `buckner` |

The default account is seeded on first boot. Add or remove users on the
**Users** page. (The last remaining account cannot be deleted.)

## Hardware

### Board
**Waveshare ESP32-S3-ETH** (Amazon ASIN: B0DKXCGDT8)
- ESP32-S3R8 chip, W5500 Ethernet controller (SPI), 16MB Flash, OPI PSRAM
- GPIOs broken out on a Raspberry-Pi-Pico–compatible 2×20 header (`H1` / `H2`)

### RS232 wiring — both modules land on the **same board edge (header H1)**

| Signal | Terminal 01 (UART1) | Terminal 02 (UART2) |
|--------|---------------------|---------------------|
| ESP32 **TX** → module RX | **GPIO17** (H1 pin 7) | **GPIO2** (H1 pin 15) |
| ESP32 **RX** ← module TX | **GPIO16** (H1 pin 9) | **GPIO1** (H1 pin 16) |
| VCC | 3.3V | 3.3V |
| GND | GND | GND |

**Why these pins for Terminal 02?**
UART1 already lives on header **H1** (pins 7 & 9). To keep both RS232 modules on
the *same physical connector* for wiring convenience, UART2 uses **GPIO2 (TX)**
and **GPIO1 (RX)** — H1 pins 15 & 16, just below UART1. These were the old OLED
I2C pins (now free) and they avoid every reserved pin:

- W5500 SPI → GPIO9–14
- RGB LED → GPIO21
- Reserved → GPIO18, GPIO33–37

Pins are configurable at runtime on the **Settings** page if you need to move them.

### W5500 Ethernet (already wired on-board)
`CS=GPIO14  SCK=GPIO12  MISO=GPIO13  MOSI=GPIO11  RST=GPIO9  INT=GPIO10`

## Web interface

After flashing the board:
- Connects to your network via **Ethernet** (DHCP)
- Broadcasts a **WiFi AP**: `ESP32-Terminal` / `terminal123`

Browse to `http://<DHCP-IP>` (Ethernet) or `http://192.168.4.1` (WiFi AP),
sign in, and you get:

| Page | Path | Purpose |
|------|------|---------|
| Terminal | `/terminal` | Two tabs — *Terminal 01* / *02* |
| Settings | `/settings` | Device name, WiFi, per-terminal UART config |
| Users | `/users` | Add / delete login accounts |
| Logout | `/logout` | Ends the session |

Ports: HTTP `80`, WebSocket `81` (Terminal 01), WebSocket `82` (Terminal 02).

## Build from Source

### Requirements
- Arduino IDE or arduino-cli
- ESP32 core v3.x or later
- Library (Arduino Library Manager): `arduinoWebSockets` by Markus Sattler
  (`WiFi`, `WebServer`, `ETH`, `SPI`, `Preferences` ship with the ESP32 core)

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

## Flash Firmware

**Single merged binary (easiest)**
```bash
esptool.py --chip esp32s3 --port /dev/ttyUSB0 --baud 921600 \
  write_flash 0x0 Flash/ESP32S3_RS232_Terminal_merged.bin
```
> The prebuilt binaries in `Flash/` correspond to the *previous* single-terminal
> firmware. Rebuild from source (above) to get this dual-terminal version.

## Default Settings

| Parameter | Default Value |
|-----------|--------------|
| Login user / pass | `pyro` / `buckner` |
| WiFi AP SSID | `ESP32-Terminal` |
| WiFi AP Password | `terminal123` |
| WiFi AP IP | `192.168.4.1` |
| Terminal 01 UART | GPIO17 (TX) / GPIO16 (RX) @ 115200 |
| Terminal 02 UART | GPIO2 (TX) / GPIO1 (RX) @ 115200 |
| HTTP Port | 80 |
| WebSocket Ports | 81 (T01), 82 (T02) |

## Security notes

- Passwords are stored in the device's NVS flash in plaintext (typical for
  hobby ESP32 firmware). Do not reuse important passwords.
- The HTTP pages are session-protected; the WebSocket data ports (81/82) are
  open on the LAN, matching the original design. Keep the device on a trusted
  network.

## License

MIT License - feel free to modify and use for your projects!

## Related Projects

- [ESP32-RS232-Terminal](https://github.com/pyroblacktheone/ESP32-RS232-Terminal) - WiFi AP only version (LAFVIN ESP32)
- [ESP32P4-RS232-Terminal](https://github.com/pyroblacktheone/ESP32P4-RS232-Terminal) - ESP32-P4 PoE Ethernet version with built-in PHY

---

**Hardware Links:**
- [Waveshare ESP32-S3-ETH Board](https://www.amazon.com/dp/B0DKXCGDT8)
- [RS232-TTL Converter Module](https://www.amazon.com/dp/B0DLN3DQMN)
