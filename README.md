# BACnet LTE Gateway

> BACnet/IP gateway based on ESP32-S3, Zephyr RTOS and the Steve Karg BACnet Stack.

## Overview

BACnet LTE Gateway is an embedded project designed to expose physical I/Os through standard BACnet objects while providing multiple communication interfaces:

- LTE-M
- Ethernet
- Wi-Fi

The gateway is built around an **ESP32-S3 N8R8** running **Zephyr RTOS** and uses the open-source **BACnet Stack** developed by Steve Karg.

## Features

### BACnet Server

The gateway exposes several BACnet objects that can be directly linked to hardware resources:

| Object Type | Description |
|-------------|-------------|
| BO | Binary Outputs mapped to GPIOs |
| BI | Binary Inputs mapped to GPIOs |
| AO | Analog Outputs |
| Schedule | Time-based automation and control |

### BACnet Client (Work in Progress)

Planned functionalities:

- Device discovery using `Who-Is` / `I-Am`
- Reading objects from remote BACnet devices
- Ignoring self-generated `I-Am` responses during discovery
- Separation of BACnet client and server logic

## Hardware

### Main MCU

- ESP32-S3 N8R8
- Dual-core Xtensa LX7
- Integrated Wi-Fi and Bluetooth

### External Components

|  Component  | Interface |            Purpose             |
|-------------|-----------|--------------------------------|
| FRAM 256 KB |    SPI    |   Non-volatile data storage    |
|     RTC     |    I²C    | Real-time clock and scheduling |

## Software Stack

- **Zephyr RTOS**
- **BACnet Stack (Steve Karg)**
- ESP32 HAL and drivers
- SPI drivers
- I²C drivers
- LTE-M connectivity stack
- Ethernet networking stack
- Wi-Fi networking stack

## Current Status

### Completed

- BACnet server implementation
- GPIO mapping
- Zephyr integration

### In Progress

- BACnet client implementation
- Remote object reading
- Discovery improvements
- Client/server architecture cleanup

### Planned

- Persistent storage in FRAM
- Advanced scheduling support
- Alarm and event management
- Remote monitoring through LTE-M

## Build Environment

### Requirements

- Zephyr SDK
- West
- ESP-IDF toolchain
- CMake
- Ninja

### Build

```bash
west build -b esp32s3_devkitm .
```

### Flash

```bash
west flash
```

## Roadmap

- [x] BACnet Server
- [x] BACnet Client
- [x] Who-Is / I-Am discovery
- [ ] Remote object reading
- [ ] FRAM persistence layer
- [ ] Schedule execution engine
- [ ] LTE-M remote monitoring
- [ ] Documentation

## References

- https://github.com/bacnet-stack/bacnet-stack
- https://www.zephyrproject.org/
- https://www.bacnet.org/

## License

MIT License