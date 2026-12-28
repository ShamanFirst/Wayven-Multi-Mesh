# Wayven Multi Mesh · dependency and attribution record

Release 0.1.1-rc.3. The private-use grant in [LICENSE](LICENSE) is limited to the project author's own work. The original component terms, attributions and exceptions remain in force. [NOTICES.txt](NOTICES.txt) accompanies the source and the binary distribution. File headers take precedence over this inventory.

| Component or reference | Licence and scope |
|---|---|
| [ESP-IDF v5.5.6](https://docs.espressif.com/projects/esp-idf/en/v5.5.6/esp32s3/COPYRIGHT.html), Espressif Systems | Apache-2.0 for original code including the respective radio support library licences. Third-party terms below. ESP-IDF contains prebuilt libraries, including Wi-Fi and PHY. Their source is not part of this repository. |
| FreeRTOS, cJSON, HTTP Parser, Xtensa headers | MIT and original notices in the SDK |
| lwIP, wpa_supplicant, TLSF allocator, Newlib | Component-specific notices including BSD and permissive terms. Newlib's notice collection also covers optional code that may not be linked. |
| Mbed TLS | Apache-2.0 option selected |
| GCC runtime | GCC Runtime Library Exception 3.1 with the corresponding GPLv3 text. Compiler and build tools are not distributed. |
| [esp-dsp 1.8.2](https://github.com/espressif/esp-dsp), Espressif Systems | Apache-2.0. The source header in firmware/components/lora/lora_fft_s3.S records the symbol change and removal of length and table checks. |
| [Apache NimBLE](https://github.com/espressif/esp-nimble), The Apache Software Foundation, with changes by Espressif Systems | Apache-2.0. The Bluetooth host from ESP-IDF v5.5.6, with TinyCrypt (Intel) and micro-ecc (Kenneth MacKay) under BSD licences. Their notices are in NOTICES.txt. The Bluetooth controller library comes from Espressif Systems with ESP-IDF, Apache-2.0. |
| [Monocypher](https://monocypher.org/) | BSD-2-Clause option selected. Both original alternatives are retained in [LICENCE.md](firmware/components/mesh/monocypher/LICENCE.md). |
| [MeshCore](https://github.com/meshcore-dev/MeshCore), Scott Powell / rippleradios.com | MIT. The packet code in firmware/components/mesh/mc_proto.c is our own C implementation, written after reading the format documents and the reference source (revision 0ec9083). It is not presented as independent of that source, so the MIT notice is kept. |
| [LR2021 I/Q work](https://github.com/SAMS0N1TE/lr2021-sdr) and [lr2021-re](https://github.com/beala/lr2021-re) | MIT, SAMS0N1TE (revision a382932) and Alex Beal (revision 0e71835). Their published research on the undocumented I/Q route (0x0290) and on the gain and RSSI registers is used by the driver. Up to release 0.1.1-rc.1 the register access and the start of the stream were adapted from lr2021-sdr. Later versions use firmware/components/lr2021/lr2021_ctl.c in their place. The notices are kept. |
| [RadioLib](https://github.com/jgromes/RadioLib), Jan Gromeš | MIT. All 32 rows of the power amplifier table in firmware/components/lr2021/lr2021.c have the values of paOptTableLf in LR2021_config.cpp. The library itself is not linked. |
| [Semtech LR20xx driver (usp)](https://github.com/Lora-net/usp) | Clear BSD. Reference for the command formats and the 1024-byte receive FIFO (revision cdbe2c5). No code is included. |
| [Montserrat](https://github.com/JulietaUla/Montserrat) Medium 7.200 and Bold 8.000 | SIL OFL 1.1. Original copyright lines from the two WOFF2 files are included. |
| [Geologica](https://github.com/googlefonts/geologica) | SIL OFL 1.1. The words MULTI MESH in docs/assets/wayven-multi-mesh-logo-dark.svg are outlines drawn with it, as on the project's website. The font itself is not bundled. |
| [OpenStreetMap contributors](https://www.openstreetmap.org/copyright) | ODbL 1.0 for map data. No tiles are bundled. The map in the README screenshots (assets/en/map.webp, assets/pl/map.webp) is © OpenStreetMap contributors. Optional remote tiles follow the [OSMF policy](https://operations.osmfoundation.org/policies/tiles/). |

Meshtastic® is a registered trademark of Meshtastic LLC. The packet implementation follows published protocol descriptions, as documented in firmware/components/mesh/mt_proto.h. Port, role, hardware model and telemetry field numbers were also looked up in the public .proto files (GPL-3.0). Only these identifiers are used. The Meshtastic firmware, its .proto files and generated protobuf sources are not bundled. MeshCore and LoRa are names of their respective owners. These references identify interoperability and attribution. They imply no sponsorship.

The upstream projects and reference materials above are not all linked libraries. The build-specific list of archives from the application and bootloader linker maps is included in NOTICES.txt.
