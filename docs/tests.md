[← Wayven Multi Mesh](../README.md) · [Polski](tests.pl.md) · [Hardware](hardware.md)

# Hardware test log

## 20 December 2026 · Wayven Multi Mesh 0.1.1-rc.2

**One ESP32-S3-Zero with a Core2021-HF, ROM 1.24.** The test build added artificial LoRa packets to the samples coming from the radio. Nothing was transmitted in this part. These results show whether the decoders keep up, not the range.

| Meshtastic profiles | Decoded |
| --- | ---: |
| All five profiles alone and all ten pairs, 25 runs of six packets | 148 of 150 |
| ShortSlow + LongFast, repeated run | 20 of 20 |
| **MediumSlow + LongFast, repeated run under load** | **31 of 40** |

With the decoder from 0.1.1-rc.1, 0 of 16 LongFast packets came through.

**Real traffic, 572 seconds** with ShortSlow, LongFast and MeshCore decoded together: 31 valid ShortSlow packets and 34 MeshCore packets, none damaged, no samples lost. No LongFast packet was on the air during that time.

On a computer, all twenty ordered pairs of profiles were decoded together with MeshCore at the same moment. Sensitivity stayed within about 0.1 dB of the previous decoder at 400 packets for each point.

### Messages with other devices

The test build exchanged private messages with a RAK WisBlock RAK4631 running Meshtastic, at close range. Nothing was sent to a public channel. LongFast and the other three profiles ran as the second profile next to ShortSlow.

| Test | Delivered |
| --- | ---: |
| ShortSlow, 190 bytes | 50 of 50 |
| ShortFast, MediumFast and MediumSlow: texts, replies, reactions, 190 bytes, both directions | 24 of 24 |
| LongFast: texts, replies and reactions, both directions | 16 of 17 |
| LongFast, 110 bytes at 22 dBm, a single transmission | 21 of 25 |
| LongFast, 110 bytes at 22 dBm, with automatic repeats | 8 of 8 |
| **LongFast, 190 bytes at 22 dBm after a pause, a single transmission** | **0 of 6** |

The last row is why LongFast texts are limited to 110 bytes. At 8 dBm the same long messages arrived 6 of 6 times. The likely reason is the crystal of the radio module: its frequency drifts as the module warms up while sending, and LongFast tolerates the least drift.

**MeshCore:** announcements and private messages went both ways between the board and our second prototype, with acknowledgements. One message needed a repeat.

**48 minutes of reception** with ShortSlow, LongFast and MeshCore: 284 valid ShortSlow packets and 110 MeshCore packets, one damaged. The radio stream restarted once, a gap of 0.13 seconds.

**Security and updates:** key export and update are refused without a PIN. Wrong PINs, requests from other pages and a false session are refused, and five wrong attempts lock the login. An update from a file started from the second slot. A restart within the first minute brought the previous version back. After a minute the new version stayed. A file that is not a program was refused.

## 18 December 2026 · Wayven Multi Mesh 0.1.1-rc.1

We ran the website installer locally in desktop Chrome using Web Serial on one ESP32-S3-Zero with a Core2021-HF. Chrome checked the four downloads against SHA-256. The ESP checked the programmed contents using its native MD5 command. An independent USB readback matched every byte and SHA-256 digest. The app version and build ID matched the device API after reboot.

## Previous radio measurements

**17 December 2026 · Wayven Multi Mesh 0.1.0 · ESP32-S3-Zero + Core2021-HF**

## Meshtastic direct messages

Two radios were connected to the same computer by USB at close range. The peer was a RAK WisBlock RAK4631 with Meshtastic 2.7.26. Both used ShortSlow. Wi-Fi on the prototype was off. We used direct messages with matching public keys and sent no test messages to a public channel.

| Trial and sender | ACK |
| --- | ---: |
| **1 · Wayven Multi Mesh** <br>Short text | 886 ms |
| **2 · RAK4631** <br>Reply to 1 | 813 ms |
| **3 · Wayven Multi Mesh** <br>Polish characters and emoji | 1,170 ms |
| **4 · RAK4631** <br>Reaction to 3 | 831 ms |
| **5 · RAK4631** <br>Polish characters and emoji | 954 ms |
| **6 · Wayven Multi Mesh** <br>Reaction to 5 | 1,612 ms |

**6/6 acknowledged · 920 ms median · 0 duplicate entries** in the prototype history. We verified the reply and reaction links. The timer ran from the send request until the host read the acknowledgement (ACK). It includes USB and polling overhead. The sample is too small to estimate field reliability or range. This series covered Meshtastic only.

## Reception and storage on hardware

| Observation | Result |
| --- | --- |
| Separate 12-hour reception run | 3,658 valid Meshtastic packets and 1,761 MeshCore packets |
| Five minutes with Wi-Fi off | 45 valid Meshtastic packets and 7 MeshCore packets across 151 readings |
| Spectrum under load | 660 successful USB spectrum reads over seven minutes of measurements |
| Hard resets in an earlier test | 57 of 57 stored messages recovered |

Packet counters include traffic other than chat. The number of packets transmitted nearby is unknown. A reception count alone cannot establish a delivery rate.

## Storage simulations on a computer

- **27,041 message writes** and **61 storage reinitializations** in the message-store test.
- **1,631 simulated power cuts** in a separate flash journal recovery test.

Both tests were repeated with 0.1.1-rc.2 and passed.

These counts describe operations across the test runs. They do not measure the board’s capacity, write speed or endurance.

## What remains open

- **Reception gaps.** After 8 h 18 min of uptime in a separate session, the radio stream had restarted 50 times. One sampled window included about 10.2 seconds of gaps classified as “other”. The cause is still under investigation. The device reported zero failed writes and zero lost messages in its storage counters. Packets missed before decoding cannot appear in those counters.
- **Position sharing.** Safari on an iPhone 15 supplied a position to the local dashboard. Receipt by a second device after automatic sharing still needs testing with simulated coordinates.
- **LongFast at the first attempt.** We are looking for the cause of the single transmissions that get lost.
- **Field testing.** We still need repeatable MeshCore delivery measurements, comparisons over known distances and runs of many hours.
