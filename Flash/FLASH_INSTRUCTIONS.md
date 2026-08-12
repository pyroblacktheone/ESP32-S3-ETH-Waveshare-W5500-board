# Flashing Instructions for ESP32-S3 Dual RS232 Terminal

## Quick Flash (Easiest Method)

Use the **merged binary** for a single-command flash:

```bash
esptool.py --chip esp32s3 --port /dev/ttyUSB0 --baud 921600 write_flash 0x0 ESP32S3_RS232_Terminal_merged.bin
```

Replace `/dev/ttyUSB0` with your actual port (e.g., `COM3` on Windows).

---

## Manual Flash (Individual Components)

If you prefer to flash each component separately:

```bash
esptool.py --chip esp32s3 --port /dev/ttyUSB0 --baud 921600 \
  --before default_reset --after hard_reset \
  write_flash --flash_mode dio --flash_freq 80m --flash_size 16MB \
  0x0 bootloader.bin \
  0x8000 partitions.bin \
  0xe000 boot_app0.bin \
  0x10000 ESP32S3_RS232_Terminal_app.bin
```

---

## Files Included

| File | Address | Purpose |
|------|---------|---------|
| `ESP32S3_RS232_Terminal_merged.bin` | 0x0 | All-in-one binary (use this for simplest flashing) |
| `bootloader.bin` | 0x0 | ESP32-S3 bootloader |
| `partitions.bin` | 0x8000 | Partition table |
| `boot_app0.bin` | 0xe000 | OTA data initial state |
| `ESP32S3_RS232_Terminal_app.bin` | 0x10000 | Main application firmware |

---

## First Boot

After flashing:

1. **Connect to Ethernet** (DHCP will assign an IP)
2. **Check your router** for the device IP address
3. **Open browser**: `http://<device-ip>/`
4. **Login** with default credentials:
   - Username: `pyro`
   - Password: `buckner`

---

## Default Configuration

- **Terminal 01 (UART1)**: GPIO17 (TX), GPIO16 (RX), 115200 baud
- **Terminal 02 (UART2)**: GPIO2 (TX), GPIO1 (RX), 115200 baud
- **WebSocket Ports**: 81 (Terminal 01), 82 (Terminal 02)

Change these settings from the web interface after login.

---

## Troubleshooting

If esptool.py is not installed:
```bash
pip install esptool
```

If the flash fails, try:
- Holding the BOOT button while connecting USB
- Reducing baud rate to 115200
- Using `--before default_reset --after hard_reset` flags
