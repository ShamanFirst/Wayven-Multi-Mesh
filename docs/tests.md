[← Wayven Multi Mesh](../README.md) · [Polski](tests.pl.md) · [Hardware](hardware.md)

# Hardware test log

## 18 December 2026 · Wayven Multi Mesh 0.1.1-rc.1

We ran the website installer locally in desktop Chrome using Web Serial on one ESP32-S3-Zero with a Core2021-HF. Chrome checked the four downloads against SHA-256. The ESP checked the programmed contents using its native MD5 command. An independent USB readback matched every byte and SHA-256 digest. The app version and build ID matched the device API after reboot.

For the [setup walkthrough](../assets/first-start-en.gif), we backed up and temporarily cleared the user partitions separately. The installer does not perform that step. A local relay connected the browser to the board over Wi-Fi. All three configuration requests returned HTTP 200. No external requests were observed during setup. We restored the original settings, node records and messages and compared them byte for byte before reboot. The GIF adds the full product name to the captured screens. This test did not cover reconnecting with the temporary password, OTA or radio range.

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

These counts describe operations across the test runs. They do not measure the board’s capacity, write speed or endurance.

## What remains open

- **Reception gaps.** After 8 h 18 min of uptime in a separate session, the radio stream had restarted 50 times. One sampled window included about 10.2 seconds of gaps classified as “other”. The cause is still under investigation. The device reported zero failed writes and zero lost messages in its storage counters. Packets missed before decoding cannot appear in those counters.
- **Position sharing.** Safari on an iPhone 15 supplied a position to the local dashboard. Receipt by a second device after automatic sharing still needs testing with simulated coordinates.
- **Field testing.** We still need an over-the-air LongFast packet, repeatable MeshCore delivery measurements and comparisons over known distances.
