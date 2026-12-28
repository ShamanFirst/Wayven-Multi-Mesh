[← Wayven Multi Mesh](../README.md) · [Polski](bluetooth.pl.md) · [Tests](tests.md)

# Bluetooth

Since 0.1.1-rc.3 the device talks to a phone app over Bluetooth LE. The dashboard over Wi-Fi works as before, also at the same time. This page is for people who write or check an app.

## Principles

- **The app does everything itself.** It keeps messages and nodes, draws the map and the charts and decodes packets. From the device it takes only what it does not have yet.
- **The device stores messages too.** When it runs out of room and deletes the oldest ones, the phone keeps them.
- **One phone at a time.** Other paired phones wait until this one disconnects.

## Pairing

LE Secure Connections with bonding. A new phone can be paired only:

- for 2 minutes after a short press of BOOT,
- for 2 minutes after choosing “Add phone” on the dashboard or in the app,
- until the first setup is finished.

At any other time the device refuses. A phone that has not paired within 40 seconds is disconnected. The device has no screen, so it shows no number to compare while pairing. Pair in a trusted location. If you set a PIN, the app has to give it as well.

Bluetooth and Wi-Fi can be turned off on the dashboard and in the app: Settings → Bluetooth or Wi-Fi. **One of them always stays on**, or the device would be out of reach. The device itself makes sure of that. It:

- refuses settings that turn both off (`POST /api/cfg/dev`, fields `wifi` and `bt`),
- turns Wi-Fi on again when Bluetooth stops working,
- does not put unused Wi-Fi to sleep while Bluetooth is off.

Turned off, Wi-Fi comes back when it is turned on in the app or when BOOT is held for 5 seconds. A short press wakes only sleeping Wi-Fi. In `GET /api/state`, `wifi.set` is the setting and `wifi.on` tells whether Wi-Fi is running now.

The “Forget phones” button and the factory reset remove the paired phones.

## Advertising and service

The advertisement carries the service identifier. The scan response carries the name of the device's own Wi-Fi and the manufacturer data `FF FF nn`: `01` when pairing is possible, `00` when it is not.

| | Identifier | Use |
| --- | --- | --- |
| Service | `5a0a0001-a94e-4269-b9f9-2daa4701c815` | |
| Request | `5a0a0002-…` | write, encrypted |
| Answer | `5a0a0003-…` | notifications, encrypted |

## Requests and answers

Both ways are a stream of bytes cut into writes and notifications. Numbers are little endian.

**Phone:** `u8 1`, `u8 number`, `u16 head length`, `u32 body length`, head, body. The head is `GET /api/state` or `POST /api/send`, a new line and the token from logging in (empty without a PIN). The head has up to 1024 bytes, the body up to 8192.

**Device:** `u8 kind` (1 answer, 2 news), `u8 number`, `u16 status` as in HTTP, `u8 coding` (0 plain, 2 one LZ4 block), three zeros, `u32 length as sent`, `u32 length unpacked`, data.

The next request is sent after the whole answer. A wrong or too long head ends the connection. Paths and data are the same as on the dashboard. Three are for the app only:

| Path | What it gives |
| --- | --- |
| `GET /api/sync` | everything that has changed since the last time |
| `GET /api/log?net=&before=&since=&n=` | older messages, up to 100 at once |
| `GET /api/cfg` | settings and channels, when the `cfg` field changes |

**Parameters of `sync`:** `boot` and `n` from the previous answer, `mt` and `mc` are the numbers of the newest known messages, `mto` and `mco` the numbers of the app's own messages whose fate is still open, separated by dots. `live=1` means that the app is on the screen and wants to know about nodes too.

**In the answer** each network has `msgs` (new messages), `last` (the newest number), `more` (there are more, continue with `log`), `own` (the state of own messages) and `reads` (read up to). `nodes` are the changed nodes, 100 at most. A bare number instead of data means that the node is gone. `rest` says to ask once more, `full` that the list begins anew.

**News** `{"m":…,"v":…}` comes after messages change, and with `live=1` after nodes change, at most every 2 seconds. The app then asks for `sync`.

**Deletions:** when the request has `d` (0 at first, then the `d` of the last answer), the answer has `gone`, the list of what the owner deleted: `["mt", 123]` is one message, `["mt", 123, "ch:0a1b2c3d"]` a whole conversation up to and including message 123. Store `msgs` first, then apply `gone`. The same entry may come twice. `d_more` means: ask again. Messages erased for lack of space are never on this list. Entries survive restarts and the log going round, up to the newest 1000.

**Spam filter:** the field `spam` has `on` and `v`, a number of the settings. When `v` changes, get `GET /api/spam`: the settings and the owner's list. `POST /api/spam` takes `on`, `find` (the sum of 1 similar messages, 2 numbered names, 4 flood, 8 wave of strangers), `level` from 0 to 2, and `add` and `del`, one entry or an array: `{"k":"block","net":"mt","id":"1a2b3c4d","t":"name"}`. `k` is `block`, `allow`, `block_name`, `allow_name` (beginning of a name) or `block_word`. A sender from a MeshCore channel has the `id` `0`: the name counts.

What the filter found is `sa` next to a message (the numbers of `find`) and, for messages fetched earlier, `spam_found` beside `gone`: `["mc", 123, 3]`. A new entry replaces the one before. The app itself checks whether the filter is on and what the list says. `via` is the MeshCore repeater that heard the sender first. Nobody signs it, so it can be forged.

**Deleting from the app:** `POST /api/delmsg` with `net` and `uid`, or `POST /api/delconv` with `net`, `k` (the key of the conversation) and `upto`, the newest message the app knows. What came in later stays.

## Update

`POST /api/update/begin` with the file size as the body, then `/api/update/data` in parts of up to 8192 bytes and `/api/update/end`. As on the dashboard, it needs a PIN to be set. A damaged file is refused, and firmware that does not run for a minute gives way to the previous one.

## Memory

Bluetooth takes about 33 kB of the chip's internal memory. The tables of slow profiles need the same memory, so the order in `main.c` matters: Bluetooth first, then the decoders. This way the long tables fit into fast memory in one piece. Whenever Bluetooth is turned on or off, the decoders share the memory anew (`mesh_modem_reserve`).
