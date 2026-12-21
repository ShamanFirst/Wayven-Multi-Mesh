[![Wayven Multi Mesh — radio links over the Carpathians at night](assets/wayven-multi-mesh.webp)](https://multimesh.info/)

<p align="center">
  <strong>English</strong> · <a href="README.pl.md">Polski</a>
  &nbsp; | &nbsp;
  <a href="https://multimesh.info/">Website</a> &emsp;
  <a href="#first-setup">Quick start</a> ·
  <a href="docs/hardware.md">Hardware</a> ·
  <a href="docs/tests.md">Test results</a>
  <a href="#support-wayven-multi-mesh"><strong>♡ Support us</strong></a>
</p>

<h1 align="center">Two mesh networks. One radio.</h1>

<p align="center">
  <strong>Wayven Multi Mesh</strong> (MultiMesh) receives <a href="https://meshtastic.org/">Meshtastic®</a> and <a href="https://meshcore.io/">MeshCore</a> messages at the same time.<br>
  Connect over Wi-Fi and chat in your phone’s browser. No app or internet connection required.
</p>

<p align="center">
  <a href="https://github.com/ShamanFirst/Wayven-Multi-Mesh/releases/tag/v0.1.1-rc.2"><strong>↓ Download v0.1.1-rc.2</strong></a>
  · Pre-release &emsp; <a href="RELEASE.md">What’s new?</a> · <a href="LICENSE">Licence</a>
</p>

<p align="center">
  <a href="assets/two-profiles.webp"><img src="assets/two-profiles.webp" width="680" alt="Chat dashboard with separate ShortSlow and LongFast channel lists and a MeshCore tab"></a><br>
  <sub>ShortSlow and LongFast in one window · Sample conversations · Dashboard in 9 languages</sub>
</p>

## First setup

> **Running 0.1.1-rc.1?** [Update from a file in the dashboard](INSTALL.md#english). Version 0.1.1-rc.2 restores LongFast reception.

1. **Check your hardware.** This build targets the **Waveshare ESP32-S3-Zero** (4 MB flash, 2 MB quad PSRAM) and **Core2021-HF** (LR2021, ROM 1.24). With power disconnected, check the [nine connections and antenna](docs/hardware.md).
2. **Install the firmware.** Back up your data and read the [installation guide](INSTALL.md#english). For a fresh install, open the [USB flasher](https://multimesh.info/flasher.html) in a desktop browser. You can also [build from source](INSTALL.md#from-source--ze-źródeł).
3. **Connect your phone.** In a trusted location, join the open `Wayven Multi Mesh XXXX` Wi-Fi network and open `http://192.168.4.1`. Set a Wi-Fi password and dashboard PIN right away. Select your country before transmitting.

<details>
<summary><strong>Watch the four setup steps</strong> · 12 seconds</summary>

<p align="center">
  <img src="assets/first-start-en.gif" width="360" alt="Choose a name, select your country, set a Wi-Fi password and save">
</p>

</details>

## How one radio follows both networks

The LR2021 captures a 500 kHz slice of the band. The ESP32-S3 decodes both networks from the same samples in parallel. **Each conversation stays on its own network.** The radio pauses reception while it transmits.

![Meshtastic and MeshCore signals enter the same LR2021 receiver. The ESP32-S3 serves the dashboard over Wi-Fi.](assets/receiver.svg)

- **Two Meshtastic profiles.** If your local group uses ShortSlow and friends on the trail use LongFast, enable a second profile. Each gets its own channel list while MeshCore stays active.
- **Private chats.** Reply to messages and send reactions. The board retries unacknowledged private messages and keeps your history through power cycles.
- **Signal monitoring.** Check [signal strength and signal-to-noise ratio](assets/signal.webp). Open Nerd mode for hop counts, packet types and an airtime calculator.

<details>
<summary><strong>Network traffic and radio spectrum</strong> · screenshots from the Polish dashboard</summary>

The traffic chart shows when each network was active. The waterfall shows which frequencies carried signals over time.

<p align="center">
  <a href="assets/traffic.jpg"><img src="assets/traffic.jpg" width="69%" alt="Traffic, airtime and noise on both networks"></a>
  <a href="assets/spectrum.webp"><img src="assets/spectrum.webp" width="25%" alt="Live spectrum with the two channels highlighted above a waterfall"></a>
</p>

</details>

## Test results

With **0.1.1-rc.2**, we exchanged private messages with a nearby RAK4631 on all five Meshtastic profiles. On MeshCore, two prototypes exchanged messages and acknowledgements in both directions.

| Meshtastic test | Delivered |
| --- | ---: |
| ShortSlow · 190 bytes | **50 of 50** |
| LongFast · 110 bytes · 22 dBm · single attempt | **21 of 25** |
| LongFast · 110 bytes · 22 dBm · automatic retries | **8 of 8** |

LongFast limits outgoing texts to **110 bytes**. Running MediumSlow and LongFast together can lead to packet loss in heavy traffic. Field range still needs testing. Do not rely on this prototype for emergency messages.

<details>
<summary><strong>Earlier tests</strong> · 12 hours of reception and 6 acknowledgements on 0.1.0</summary>

In 12 hours the prototype received **3,658 Meshtastic packets** and **1,761 MeshCore packets**. The counts include traffic beyond chat messages.

In a separate close-range ShortSlow test, all six encrypted messages and reactions were acknowledged. Each appeared once in the history. The median time to acknowledgement was **920 ms**, including USB polling.

![Acknowledgement times. To the RAK4631, 886, 1170 and 1612 ms. In the reverse direction, 813, 831 and 954 ms.](assets/ack.svg)

</details>

[Full results, storage tests and open questions →](docs/tests.md)

## Support Wayven Multi Mesh

**“We’re at the mountain hut. Shall we order you a cup of tea?”** Today you can read that message from Meshtastic or MeshCore in your browser. Our next goal is to let you read it while your phone stays in your backpack.

**What will your contribution fund?**

- **A standalone device with an E Ink display.** We want to bring the radio and screen together in a single prototype you can take on the trail.
- **Software development.** We’re working to get more messages through on the first try, even when both networks are busy.
- **Field tests.** We’ll compare antennas and radio modules on the same routes to measure how far messages travel in forests and mountains.

<p align="center">
  <a href="https://buymeacoffee.com/wayvenmultimesh"><img src="assets/buy-me-a-coffee.svg" width="240" alt="Support Wayven on Buy Me a Coffee"></a>
  <a href="https://patronite.pl/about-it"><img src="assets/patronite.svg" width="240" alt="Support Wayven on Patronite"></a>
</p>

**Know a good test route?** [Tell us about it](mailto:contact@multimesh.eu). A brief description of the terrain and equipment is enough, such as “two wooded ridges 3 km apart, two 868 MHz antennas”. Keep exact coordinates and node IDs private.

[Report a bug](https://github.com/ShamanFirst/Wayven-Multi-Mesh/issues/new?template=01-feedback.yml) · [Suggest a feature](https://github.com/ShamanFirst/Wayven-Multi-Mesh/issues/new?template=02-idea.yml) · [Report a security issue privately](SECURITY.md)

---

The [licence](LICENSE) allows you to build and modify the code for personal, non-commercial use. [Third-party licences](THIRD_PARTY.md) · [Notices](NOTICES.txt)

Wayven Multi Mesh is an independent project by [about_IT](https://about-it.pl/). It is unaffiliated with Meshtastic and MeshCore. [Meshtastic® is a registered trademark of Meshtastic LLC](https://meshtastic.org/docs/legal/licensing-and-trademark/).
