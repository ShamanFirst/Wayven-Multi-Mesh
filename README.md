[![Wayven Multi Mesh — radio links over the Carpathians at night](assets/wayven-multi-mesh.webp)](https://multimesh.info/)

<p align="center">
  <strong>English</strong> · <a href="README.pl.md">Polski</a>
  &nbsp; | &nbsp;
  <a href="https://multimesh.info/">Website</a> &emsp;
  <a href="#quick-start">Quick start</a> ·
  <a href="#everything-it-does">Features</a> ·
  <a href="docs/hardware.md">Hardware</a> ·
  <a href="docs/tests.md">Test results</a>
  <a href="#support-wayven-multi-mesh"><strong>♡ Support us</strong></a>
</p>

<h1 align="center">Two mesh networks. One radio.</h1>

<p align="center">
  <strong>Wayven Multi Mesh</strong> (MultiMesh) is firmware for a small ESP32-S3 board that receives <a href="https://meshtastic.org/">Meshtastic®</a> and <a href="https://meshcore.io/">MeshCore</a> messages at the same time.<br>
  Connect over Wi-Fi and chat in your phone’s browser. No app or internet connection required.
</p>

<p align="center">
  <a href="https://github.com/ShamanFirst/Wayven-Multi-Mesh/releases/tag/v0.1.1-rc.3"><strong>↓ Download v0.1.1-rc.3</strong></a>
  · Pre-release &emsp; <a href="RELEASE.md">What’s new?</a> · <a href="LICENSE">Licence</a>
</p>

<p align="center">
  <a href="assets/en/hero.webp"><img src="assets/en/hero.webp" alt="The dashboard on a computer with ShortSlow and LongFast channels. In front of it, two phones: a chat with 48 spam messages folded away and a live radio spectrum"></a><br>
  <sub>The dashboard comes straight from the board · Sample data</sub>
</p>

<table align="center">
  <tr>
    <td align="center" width="25%"><strong>2 networks</strong><br><sub>Meshtastic and MeshCore, decoded in parallel</sub></td>
    <td align="center" width="25%"><strong>9 profiles</strong><br><sub>of Meshtastic in the 868 MHz band, any two at once</sub></td>
    <td align="center" width="25%"><strong>9 languages</strong><br><sub>on the dashboard, in light and dark</sub></td>
    <td align="center" width="25%"><strong>1 browser</strong><br><sub>is all your phone needs</sub></td>
  </tr>
</table>

## New in 0.1.1-rc.3

- **More MeshCore packets get through.** The previous decoder lost about 8% of them. In the new test it received [174 of 175](docs/tests.md).
- **Networks around here.** The board listens to all nine profiles in turn and shows which ones are in use near you. One tap switches to a profile it found.
- **Spam filter.** It folds away floods of similar messages and lets you block senders, names and words. Off by default.
- **WPA2/WPA3 and a strong password** for the board’s own Wi-Fi, required from the first setup.
- **Bluetooth LE**, ready for a phone app we are working on. The app is not available yet.

[All changes →](RELEASE.md) · **Running an earlier version?** [Update from a file in the dashboard](INSTALL.md#english). Messages and settings stay.

## See it in action

<table>
  <tr>
    <td width="25%" align="center" valign="top"><a href="assets/en/networks.webp"><img src="assets/en/networks.webp" alt="Search for networks: packets, nodes and signal of each Meshtastic profile"></a><br><strong>Networks around here</strong><br><sub>Which Meshtastic profiles are in use near you</sub></td>
    <td width="25%" align="center" valign="top"><a href="assets/en/map.webp"><img src="assets/en/map.webp" alt="Map with Meshtastic nodes in orange and MeshCore nodes in blue"></a><br><strong>Map of both networks</strong><br><sub>With distance and direction to each node</sub></td>
    <td width="25%" align="center" valign="top"><a href="assets/en/caught.webp"><img src="assets/en/caught.webp" alt="List of senders caught by the spam filter with the reasons"></a><br><strong>Spam filter</strong><br><sub>Who was caught, and for what reason</sub></td>
    <td width="25%" align="center" valign="top"><a href="assets/en/node.webp"><img src="assets/en/node.webp" alt="Details of one node: signal strength, path and device"></a><br><strong>Node details</strong><br><sub>Signal, path, device, position and telemetry</sub></td>
  </tr>
</table>

<p align="center"><sub>Screenshots of 0.1.1-rc.3 with sample data. Select one to enlarge it.</sub></p>

## Everything it does

### 💬 Messages

- **Both networks in one window**, each with its own tab. Conversations stay on their own network.
- **Two Meshtastic profiles at once**, for example ShortSlow for your town and LongFast for the trail. MeshCore stays active next to them.
- **Public and private channels**, up to eight per network. Add one from a link, create one with a random key or share your own.
- **Encrypted private messages** with delivery status. Without an acknowledgement the board sends the message up to three times.
- **Replies and reactions** in Meshtastic, mentions in MeshCore.
- **Search, unread counters, muting, a sound for new messages** and saving a conversation to a file.
- **History that survives a power cut.** The oldest messages make room only when the memory is full.

### 🗺️ Nodes and map

- **Up to 384 nodes per network** with search, sorting, filters and favourites.
- **Details of each node:** signal, hops, path, device, role, battery, sensors, position and, in Meshtastic, the MAC address.
- **Questions to a Meshtastic node:** its exact route (traceroute), details, position and telemetry.
- **A map of both networks** with distance and direction. It works without the internet, and an OpenStreetMap background is optional.
- **Your position**, typed in or taken from your phone’s GPS. You choose how often it goes out, from 5 minutes to 48 hours, and how exact it is, down to ±3 km. Off by default.

### 🔍 Networks around here

- **Nine Meshtastic profiles:** ShortFast, ShortSlow, MediumFast, MediumSlow, LongFast, LongModerate, LongSlow, NarrowFast and NarrowSlow.
- **For each profile:** packets, nodes, the strongest signal, airtime in use and whether anyone uses the public channel.
- **Nothing is transmitted**, and MeshCore keeps working during the search.

### 🛡️ Spam filter

- **Automatic rules** for similar messages, numbered names, a flood from one sender and a wave of strangers. Three levels of sensitivity.
- **Your own list** of blocked senders, beginnings of names and words, plus trusted senders who always get through.
- **Clear reasons.** You see who was caught, for what, and the number, key and MAC address when they are known.
- **Nothing is deleted.** Hidden messages stay folded in the conversation, one tap away.

### 📡 Nerd mode

- **Live spectrum and waterfall** of the 869.275–869.775 MHz band.
- **Every packet**, decoded, with filters and search.
- **24-hour charts** of traffic, airtime and noise.
- **Analysis:** packet types, the busiest senders, hops, signal margin, an airtime calculator and processor load.
- **A technical report** without names, keys or messages.

### ⚙️ Radio

- **Airtime limit.** The board counts its transmissions and stops at 324 seconds an hour.
- **Polite transmitting.** It checks that the channel is free and sends at 0 to 22 dBm.
- **Country selection.** Transmitting is possible in 32 European countries. Elsewhere the board only receives.

### 🔒 Connection and security

- **Wi-Fi of its own or yours at home.** Open `http://multimesh.local`, or use `https://` with the board’s own certificate.
- **WPA2/WPA3** with a password of 12 characters or more. The board can make one up for you.
- **Dashboard PIN** with longer and longer waits after wrong attempts.
- **Key backup and restore**, and a factory reset that erases keys and passwords.
- **Updates from a file.** If the new version does not start properly, the previous one comes back.
- **Bluetooth LE** with encrypted pairing, for the future phone app. [Protocol →](docs/bluetooth.md)

## How one radio follows both networks

The LR2021 captures a 500 kHz slice of the band. The ESP32-S3 decodes both networks from the same samples in parallel. **Each conversation stays on its own network.** The radio pauses reception while it transmits.

![Meshtastic and MeshCore signals enter the same LR2021 receiver. The ESP32-S3 serves the dashboard over Wi-Fi.](assets/receiver.svg)

<details>
<summary><strong>What it looks like on the air</strong> · traffic and spectrum recorded on the prototype, dashboard in Polish</summary>

The traffic chart shows when each network was active. The waterfall shows which frequencies carried signals over time.

<p align="center">
  <a href="assets/traffic.jpg"><img src="assets/traffic.jpg" width="69%" alt="Traffic, airtime and noise on both networks"></a>
  <a href="assets/spectrum.webp"><img src="assets/spectrum.webp" width="25%" alt="Live spectrum with the two channels highlighted above a waterfall"></a>
</p>

</details>

## Quick start

1. **Check your hardware.** This build targets the **Waveshare ESP32-S3-Zero** (4 MB flash, 2 MB quad PSRAM) and **Core2021-HF** (LR2021, ROM 1.24). With power disconnected, check the [nine connections and antenna](docs/hardware.md).
2. **Install the firmware.** Back up your data and read the [installation guide](INSTALL.md#english). For a fresh install, open the [USB flasher](https://multimesh.info/flasher.html) in a desktop browser. You can also [build from source](INSTALL.md#from-source--ze-źródeł).
3. **Connect your phone.** In a trusted location, join the open `Wayven Multi Mesh XXXX` Wi-Fi network and open `http://192.168.4.1`. Choose a name, your country and a Wi-Fi password, then set a dashboard PIN in the settings.

<details>
<summary><strong>Watch the four setup steps</strong> · 14 seconds</summary>

<p align="center">
  <img src="assets/first-start-en.gif" width="320" alt="Choose a name, select your country, make a Wi-Fi password and save">
</p>

</details>

## Test results

| On the board | Result |
| --- | ---: |
| MeshCore · 76 minutes of live traffic next to a second receiver | **174 of 175** |
| Meshtastic · the same 76 minutes | **441 of 441** |
| Networks around here · all nine profiles, test packets | **26 of 26** |
| Private ShortSlow messages to a RAK4631 · 190 bytes · 0.1.1-rc.2 | **50 of 50** |
| Private LongFast messages with automatic retries · 110 bytes · 0.1.1-rc.2 | **8 of 8** |

On a computer we replayed a real spam wave recorded over the air. The filter hid **111 of 111** spam messages and one of the 1,199 others by mistake.

[Full results, storage tests and open questions →](docs/tests.md)

### Good to know before you start

- **This is a prototype.** Field range still needs testing and reception gaps can occur. Do not rely on it for emergency messages.
- **The board does not relay other people’s messages** and does not pass them between the networks.
- **LongFast texts can have up to 110 bytes.** Some need a second attempt.
- **LongModerate, LongSlow, NarrowFast and NarrowSlow** have only been tested with artificial packets so far.
- **Somebody who poses as a known person** and writes ordinary messages can get past the spam filter.

## Support Wayven Multi Mesh

**“We’re at the mountain hut. Shall we order you a cup of tea?”** Today you can read that message from Meshtastic or MeshCore in your browser. Our next goal is to let you read it while your phone stays in your backpack.

**What will your contribution fund?**

- **A standalone device with an E Ink display.** We want to bring the radio and screen together in a single prototype you can take on the trail.
- **Software development.** We’re working to get more messages through on the first try, even when both networks are busy.
- **Field tests.** We’ll compare antennas and radio modules on the same routes to measure how far messages travel in forests and mountains.

<p align="center">
  <a href="https://buymeacoffee.com/wayvenmultimesh?utm_source=github&amp;utm_medium=referral&amp;utm_campaign=support&amp;utm_content=readme_en"><img src="assets/buy-me-a-coffee.svg" width="240" alt="Support Wayven on Buy Me a Coffee"></a>
  <a href="https://patronite.pl/about-it"><img src="assets/patronite.svg" width="240" alt="Support Wayven on Patronite"></a>
</p>

**Know a good test route?** [Tell us about it](mailto:contact@multimesh.eu). A brief description of the terrain and equipment is enough, such as “two wooded ridges 3 km apart, two 868 MHz antennas”. Keep exact coordinates and node IDs private.

[Report a bug](https://github.com/ShamanFirst/Wayven-Multi-Mesh/issues/new?template=01-feedback.yml) · [Suggest a feature](https://github.com/ShamanFirst/Wayven-Multi-Mesh/issues/new?template=02-idea.yml) · [Report a security issue privately](SECURITY.md)

---

The [licence](LICENSE) allows you to build and modify the code for personal, non-commercial use. [Third-party licences](THIRD_PARTY.md) · [Notices](NOTICES.txt)

Wayven Multi Mesh is an independent project by [about_IT](https://about-it.pl/). It is unaffiliated with Meshtastic and MeshCore. [Meshtastic® is a registered trademark of Meshtastic LLC](https://meshtastic.org/docs/legal/licensing-and-trademark/).
