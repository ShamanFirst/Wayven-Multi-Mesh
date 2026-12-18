![Wayven Multi Mesh — radio links over the Carpathians at night](assets/wayven-multi-mesh.webp)

<p align="center">
  <strong>English</strong> · <a href="README.pl.md">Polski</a> · <a href="#first-setup">See the setup</a> · <a href="docs/hardware.md">Hardware</a> · <a href="docs/tests.md">Tests</a>
</p>

# Two mesh networks. One radio.

**Wayven Multi Mesh** lets you follow [Meshtastic®](https://meshtastic.org/) and [MeshCore](https://meshcore.io/) at the same time. Connect your phone to the board over Wi-Fi, open a browser and choose which network to reply on. Messaging works without an internet connection or a phone app.

**[0.1.1-rc.1 · Pre-release](RELEASE.md)** · [Install and build](INSTALL.md) · [Licence](LICENSE)

## First setup

<p align="center">
  <a href="assets/first-start-en.gif"><img src="assets/first-start-en.gif" width="520" alt="Choose a name, select your country, set a Wi-Fi password and save."></a><br>
  <sub>English setup wizard · 4 steps · 12 s</sub>
</p>

Source available for personal, non-commercial use and private modifications. We verified USB installation, boot and the four-step Wi-Fi setup on an ESP32-S3-Zero. The measurements below are from prototype 0.1.0.

![Meshtastic and MeshCore signals enter the same LR2021 radio. The ESP32-S3 decodes both streams and serves the dashboard over Wi-Fi.](assets/receiver.svg)

The LR2021 captures a 500 kHz slice of the band. Two decoders on the ESP32-S3 read the same samples in parallel. Each conversation stays on its own network. The radio pauses reception while it transmits.

## What the radio hears

In one 12-hour run, the board received **3,658 Meshtastic packets** and **1,761 MeshCore packets**. The traffic chart shows when each network was active. The waterfall shows where signals appeared in the band.

<p align="center">
  <a href="assets/traffic.jpg"><img src="assets/traffic.jpg" width="69%" alt="Packet counts, airtime and noise on both networks"></a>
  <a href="assets/spectrum.webp"><img src="assets/spectrum.webp" width="25%" alt="Live spectrum with the two channels highlighted above a waterfall"></a>
</p>

*Captured on the prototype in Polish. Select either image for a closer look. The dashboard supports nine languages.*

- **Chat** privately, reply to a specific message and send reactions.
- **Check reception** with [signal strength, signal-to-noise ratio and airtime](assets/signal.webp).
- **Keep message history** on the board through power cycles. The oldest entries roll off as storage fills.

## Six trials, six acknowledgements

We paired the prototype with a RAK WisBlock RAK4631 running Meshtastic 2.7.26. All six encrypted messages and reactions were acknowledged. Each appeared once in the Wayven Multi Mesh history.

![USB acknowledgement times. To the RAK4631, 886, 1170 and 1612 ms. In the reverse direction, 813, 831 and 954 ms.](assets/ack.svg)

**The median across all six trials was 920 ms.** The times include USB polling. We tested the ShortSlow profile at close range. [See the six measurements, storage tests and open questions →](docs/tests.md)

## On the workbench

The prototype pairs a **Waveshare ESP32-S3-Zero** with a **Core2021-HF** module and an 868 MHz antenna. The [hardware guide](docs/hardware.md) shows all nine connections and how to identify BOOT and RESET.

Next up are over-the-air LongFast reception, a field comparison of antennas and confirmation that a second device receives a position shared from a phone. We are also investigating occasional gaps in reception.

## Take part

Have a test site in mind? Tell us about the terrain and the hardware you could bring. A rough description such as “two wooded ridges, 3 km apart” is enough. Keep exact locations and node IDs private.

**[Suggest a test](mailto:contact@multimesh.eu)** · **[Buy Me a Coffee](https://buymeacoffee.com/wayvenmultimesh)** · **[Report a security issue privately](SECURITY.md)**

Contributions help us compare radio modules and antennas on the same routes. For bugs and feature ideas, use the repository’s Issues tab.

---

Wayven Multi Mesh is an independent project. It is unaffiliated with Meshtastic and MeshCore. [Meshtastic® is a registered trademark of Meshtastic LLC](https://meshtastic.org/docs/legal/licensing-and-trademark/).

**Wayven Multi Mesh** · powered by [about_IT](https://about-it.pl/) 2026
