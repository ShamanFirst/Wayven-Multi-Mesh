[← Wayven Multi Mesh](../README.md) · [Polski](hardware.pl.md) · [Test results](tests.md)

# Inside the prototype

The tested unit combines a **Waveshare ESP32-S3-Zero** (4 MB flash, 2 MB PSRAM) and a **Core2021-HF** with a Semtech LR2021, ROM 1.24. We used the sub-GHz antenna connection and an 868 MHz antenna. The prototype hosts the dashboard locally. The phone needs no additional radio hardware.

## Connections

**Disconnect power before wiring.** Use 3.3 V power and logic on the Core2021-HF. Connecting it to 5 V can damage it. Check the [module specifications](https://www.waveshare.com/Core2021-XF.htm) and the [ESP32-S3-Zero pinout](https://docs.waveshare.com/ESP32-S3-Zero#pinout) for your hardware revision. Fit a suitable antenna to the sub-GHz port before transmitting.

![Signal map for the nine connections between the ESP32-S3-Zero and Core2021-HF](../assets/pin-map.svg)

The diagram groups wires by function. Follow the printed pin names on each board. Turning the radio module over reverses the order you see.

| ESP32-S3-Zero → Core2021-HF | Function |
| --- | --- |
| 3V3 → 3.3V | Module power |
| GND → GND | Common ground, adjacent to 3.3V on the radio |
| GPIO10 → CS | SPI chip select |
| GPIO12 → CLK | SPI clock |
| GPIO11 → MOSI | Data to the radio |
| GPIO13 → MISO | Data from the radio |
| GPIO9 → RESET | Radio reset |
| GPIO8 → BUSY | Radio busy signal |
| GPIO7 → DIO11 | Radio interrupt |

## Which button is BOOT?

Hold the ESP32-S3-Zero with **the chip facing you and USB-C at the top**. [Waveshare’s diagram](https://docs.waveshare.com/ESP32-S3-Zero#onboard-resources) labels the left button **BOOT** (6) and the right button **RESET** (7). The radio’s RESET wire in the table is a separate connection.

A short press of BOOT during normal operation wakes Wi-Fi and lets a new phone pair over Bluetooth for two minutes. **Holding BOOT for about five seconds clears the dashboard PIN and access-point password, disables automatic joining of the home network and opens the board’s Wi-Fi network.**

## Local dashboard

On a provisioned test unit, the first-run wizard opens over the board’s Wi-Fi. If needed, enter `http://192.168.4.1/` in a browser while connected to that access point. The setup asks for a strong Wi-Fi password. Set a dashboard PIN too before using the device around other people. Keep location sharing off during routine tests. [More on privacy and reporting](../SECURITY.md).

This describes our bench setup. Read the [installation guide](../INSTALL.md) before flashing. Follow the radio rules for your location.
