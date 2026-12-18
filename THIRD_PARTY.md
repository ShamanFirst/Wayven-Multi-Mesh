# Wayven Multi Mesh · dependency and attribution record

Release 0.1.1-rc.1. The private-use grant in [LICENSE](LICENSE) is limited to the project author's own work. The original component terms, attributions and exceptions remain in force. [NOTICES.txt](NOTICES.txt) accompanies the source and the binary distribution. File headers take precedence over this inventory.

| Component or reference | Licence and scope |
|---|---|
| [ESP-IDF v5.5.6](https://docs.espressif.com/projects/esp-idf/en/v5.5.6/esp32s3/COPYRIGHT.html), Espressif Systems | Apache-2.0 for original code including the respective radio support library licences. Third-party terms below. ESP-IDF contains prebuilt libraries, including Wi-Fi and PHY. Their source is not part of this repository. |
| FreeRTOS, cJSON, HTTP Parser, Xtensa headers | MIT and original notices in the SDK |
| lwIP, wpa_supplicant, TLSF allocator, Newlib | Component-specific notices including BSD and permissive terms. Newlib's notice collection also covers optional code that may not be linked. |
| Mbed TLS | Apache-2.0 option selected |
| GCC runtime | GCC Runtime Library Exception 3.1 with the corresponding GPLv3 text. Compiler and build tools are not distributed. |
| [esp-dsp 1.8.2](https://github.com/espressif/esp-dsp), Espressif Systems | Apache-2.0. The source header in firmware/components/lora/lora_fft_s3.S records the symbol change and removal of length and table checks. |
| [Monocypher](https://monocypher.org/) | BSD-2-Clause option selected. Both original alternatives are retained in [LICENCE.md](firmware/components/mesh/monocypher/LICENCE.md). |
| [MeshCore](https://github.com/meshcore-dev/MeshCore), Scott Powell / rippleradios.com | MIT. Protocol reference for the MeshCore implementation. |
| [LR2021 I/Q work](https://github.com/SAMS0N1TE/lr2021-sdr) and [lr2021-re](https://github.com/beala/lr2021-re) | MIT notices for SAMS0N1TE and Alex Beal. Their published research on the undocumented I/Q route and radio configuration informed the driver. |
| [RadioLib](https://github.com/jgromes/RadioLib), Jan Gromeš | MIT notice retained for the radio configuration reference. |
| [Montserrat](https://github.com/JulietaUla/Montserrat) Medium 7.200 and Bold 8.000 | SIL OFL 1.1. Original copyright lines from the two WOFF2 files are included. |
| [OpenStreetMap contributors](https://www.openstreetmap.org/copyright) | ODbL 1.0 for map data. No tiles are bundled. Optional remote tiles follow the [OSMF policy](https://operations.osmfoundation.org/policies/tiles/). |

Meshtastic® is a registered trademark of Meshtastic LLC. The packet implementation follows published protocol descriptions, as documented in firmware/components/mesh/mt_proto.h. The Meshtastic firmware and generated protobuf sources are not bundled. MeshCore and LoRa are names of their respective owners. These references identify interoperability and attribution. They imply no sponsorship.

The upstream projects and reference materials above are not all linked libraries. The build-specific list of archives from the application and bootloader linker maps is included in NOTICES.txt.
