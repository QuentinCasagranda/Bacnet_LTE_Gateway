# BACnet LTE Gateway

> BACnet/IP gateway based on ESP32-S3, Zephyr RTOS and the Steve Karg BACnet Stack.

## Overview

BACnet LTE Gateway is an embedded project that exposes physical I/Os as standard BACnet objects, discovers and controls other BACnet devices on the network, and offers a web interface for supervision. It supports several network interfaces:

- **Ethernet** (WIZnet W5500 over SPI)
- **Wi-Fi** (station + access point)
- **LTE-M** (cellular modem over UART / PPP)

The gateway runs on an **ESP32-S3 N8R8** with **Zephyr RTOS** and uses the open-source **BACnet Stack** by Steve Karg.

## Features

### BACnet Server

Local objects, declared in the devicetree and linked to hardware:

| Object Type | Description |
|-------------|-------------|
| Binary Output (BO) | GPIO outputs (e.g. LEDs) |
| Binary Input (BI) | GPIO inputs (e.g. push buttons) |
| Analog Output (AO) | PWM outputs (LEDC) |
| Binary / Analog Value | Software values |
| Schedule | Weekly schedules linked to an object property |
| Network Port | BACnet/IP port description |

Other server features:

- BACnet/IP on UDP port 47808
- Writable properties saved in flash (Zephyr settings / NVS) and restored at boot
- TimeSynchronization and ReinitializeDevice support

### BACnet Client

- Periodic and on-demand device discovery (`Who-Is` / `I-Am`)
- Reading the object list and properties of remote devices (ReadProperty / ReadPropertyMultiple)
- Reading remote Schedule objects
- Writing the Present_Value of remote objects (WriteProperty)
- Client requests run in a dedicated work queue

### Web Interface

An HTTP server (with WebSocket support) serves a web page (`web/index.html`, `web/main.js`) to view discovered devices, their objects and their values, and to write values.

| Endpoint | Purpose |
|----------|---------|
| `/` , `/main.js` | Web interface |
| `/uptime` | Gateway uptime |
| `/led` | Local LED control |
| `/bacnet` | Discovered devices |
| `/bacnet/whois` | Start a Who-Is |
| `/bacnet/read` | Read the objects of a device |
| `/bacnet/objects` | Objects of a device |
| `/bacnet/object/property` | Read an object property |
| `/bacnet/object/write` | Write an object property |

The server starts and stops automatically depending on network availability.

### Networking

| Interface | Hardware | Addressing | Status |
|-----------|----------|------------|--------|
| Ethernet | W5500 on SPI3 | DHCP (30 s timeout) | Done |
| Wi-Fi | ESP32-S3 integrated | DHCP, STA + AP mode | Done |
| LTE-M | Modem on UART1 | PPP | In progress |

The network is considered available as soon as Wi-Fi **or** Ethernet is connected. Each interface is handled by its own supervision thread, which tracks link state changes.

## Hardware

### Main MCU

- ESP32-S3 N8R8 (8 MB flash, 8 MB octal PSRAM)
- Dual-core Xtensa LX7
- Integrated Wi-Fi and Bluetooth

### Pinout (ESP32-S3 DevKitC)

| Function | Pins |
|----------|------|
| Binary Output (LED) | GPIO6 |
| Binary Input (button) | GPIO5 |
| Analog Outputs (PWM, LEDC ch0/ch1) | GPIO1, GPIO2 |
| W5500 SPI3 (SCLK / MOSI / MISO / CS) | GPIO12 / GPIO14 / GPIO13 / GPIO15 |
| W5500 INT / RESET | GPIO4 / GPIO16 |
| LTE modem UART1 (TX / RX, 115200 baud) | GPIO17 / GPIO18 |

The full mapping is in [boards/esp32s3_devkitc_procpu.overlay](boards/esp32s3_devkitc_procpu.overlay).

### External Components

| Component | Interface | Purpose |
|-----------|-----------|---------|
| WIZnet W5500 | SPI | Ethernet controller |
| LTE-M modem | UART | Cellular connectivity |
| FRAM 256 KB | SPI | Non-volatile data storage |
| RTC (BQ32000) | I²C | Real-time clock and scheduling |

## Project Structure

```
Bacnet_LTE_Gateway/
├── boards/            Devicetree overlay (GPIOs, PWM, SPI/W5500, UART)
├── modules/gpios/     Zephyr module: custom BO / BI / AO drivers and DT bindings
├── src/
│   ├── main.c         BACnet device init and main loop
│   ├── app/           Application threads
│   ├── bacnet/        BACnet client, discovery, schedules
│   ├── hardware/      GPIO helpers
│   └── network/       Ethernet, Wi-Fi, LTE modem, HTTP server
├── web/               Web interface (embedded gzipped in the firmware)
├── prj.conf           Base (production) configuration
├── debug.conf         Development options (shells, logs, stack analysis)
└── secrets.conf       Wi-Fi credentials (not committed)
```

## Build Environment

### Requirements

- Zephyr SDK and West (Zephyr workspace with the BACnet Stack module)
- Espressif HAL blobs: `west blobs fetch hal_espressif`
- CMake and Ninja

### Wi-Fi Credentials

Create `secrets.conf` at the root of the project (it is ignored by git):

```
CONFIG_WIFI_SAMPLE_SSID="my-ssid"
CONFIG_WIFI_SAMPLE_PSK="my-password"
```

> **Note:** this is a temporary solution. The goal is to remove Wi-Fi credentials hard-coded in a file and to configure the Wi-Fi connection from the web interface instead, by scanning the surrounding networks and selecting one.

The BACnet device instance can be changed with `CONFIG_BACNET_DEVICE_ID` (default: 260126).

### Build

Production build:

```bash
west build -b esp32s3_devkitc/esp32s3/procpu .
```

Development build (shells, debug logs, thread analyzer):

```bash
west build -b esp32s3_devkitc/esp32s3/procpu . -- -DEXTRA_CONF_FILE="debug.conf"
```

### Flash and Monitor

```bash
west flash
west espressif monitor
```

## Roadmap

- [x] BACnet server with GPIO / PWM objects
- [x] Schedules linked to local objects
- [x] Settings persistence in flash
- [x] Who-Is / I-Am discovery
- [x] Remote object reading (RP / RPM)
- [x] Remote Present_Value writing
- [x] Web interface
- [x] Wi-Fi connectivity
- [x] Ethernet connectivity (W5500)
- [ ] LTE-M connectivity (PPP)
- [ ] Wi-Fi setup from the web interface (network scan), replacing hard-coded credentials
- [ ] Schedules display in the web interface
- [ ] Exception schedules management
- [ ] FRAM integration
- [ ] RTC integration and time sync
- [ ] Remote monitoring through LTE-M

## References

- https://github.com/bacnet-stack/bacnet-stack
- https://www.zephyrproject.org/
- https://www.bacnet.org/
- https://docs.zephyrproject.org/latest/boards/espressif/esp32s3_devkitc/doc/index.html

## License

MIT License — see [LICENSE](LICENSE).
