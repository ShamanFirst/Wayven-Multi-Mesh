# Wayven Multi Mesh v0.1.1-rc.2

**Pre-release · 20 December 2026 · ESP32-S3-Zero + Core2021-HF**
[Polski](#polski) · [Hardware](docs/hardware.md) · [Installation](INSTALL.md) · [Tests](docs/tests.md) · [Terms](LICENSE)

## LongFast works, and you can follow two profiles

**Please update if you use 0.1.1-rc.1.** That version did not receive LongFast packets: the decoder was too slow while a packet was arriving. LongFast is preselected outside Poland.

### Changes since 0.1.1-rc.1

- **Faster LoRa decoder.** LongFast and MediumSlow now decode on the ESP32-S3. Very strong signals no longer get lost.
- **Two Meshtastic profiles at once.** The second one is optional. Each has its own channels in the chat. A private message goes out with the profile the node was last heard on. Announcements go to both profiles, your position only to the first.
- **Private messages are repeated.** If no acknowledgement arrives, the board sends the message up to three times. The recipient sees it once. In Meshtastic it also introduces itself to a node that does not know its key yet.
- **Shorter texts in LongFast.** One message can have up to 110 bytes. Longer ones got lost at full power, because the radio module drifts while it warms up. Other profiles keep 200 bytes, and longer messages from others are still received.
- **Transmitting next to another radio.** When a nearby device was sending at the same moment, a message could fail and reception stopped for ten seconds. This is fixed.
- **More in Nerd mode.** Packet types, the busiest senders, hops, signal margin, an air time calculator, processor load, packet search and a technical report without names, keys or messages.
- **Position sharing up to every 48 hours.** Choose from 5 minutes to 48 hours. From an hour up, a restart does not trigger an extra transmission while the clock is set. Announcements can go out every 48 hours too.
- **Position privacy.** A location request from another node is answered only with a position you typed in. A position from your phone's GPS is not used for that.
- **First setup** now reminds you about the antenna, local radio rules and emergencies.
- New control code for the radio: tuning, start of reception and gain reading.
- The Multi Mesh logo, and conversation notes in the language of the dashboard.

### Evidence and limits

Compiled with ESP-IDF v5.5.6 and Xtensa GCC esp-14.2.0_20260121. On the board we added test packets to the samples coming from the radio. 148 of 150 were decoded across all five profiles and ten pairs. We then exchanged private messages with a RAK4631 on all five profiles, and with a second device over MeshCore, with acknowledgements in both directions. PIN, key export, update from a file and the return to the previous version were checked on the board too. [See the results](docs/tests.md).

- **MediumSlow together with LongFast is the limit of the chip.** In heavy traffic some packets get lost. The dashboard says so.
- **In LongFast some messages need a second attempt.** At close range 21 of 25 texts of 110 bytes arrived at the first one.
- Field range, position reception at another node and runs of many hours still need testing on this build. Reception gaps can occur.

### Before using

Use the specified 4 MB flash, 2 MB quad PSRAM board and Core2021-HF with LR2021 ROM 1.24. Connect the appropriate antenna first. Back up your data, check local radio rules and protect the setup network. The first Wi-Fi network is open. Set a Wi-Fi password and PIN immediately. The images are unsigned. Check the SHA-256 files from a trusted copy of the release. Do not rely on this prototype for emergency messages.

**Source available for personal, non-commercial use only.** Private modifications are permitted. Separate permission is required for commercial use and redistribution of the author's work, subject to statutory and platform rights. Third-party terms are preserved. See LICENSE, THIRD_PARTY.md and NOTICES.txt.

## Polski

**Wersja przedpremierowa · 20 grudnia 2026 · ESP32-S3-Zero + Core2021-HF**

### LongFast działa, a do tego możesz śledzić dwa profile

**Jeśli używasz 0.1.1-rc.1, zaktualizuj program.** Tamta wersja nie odbierała pakietów LongFast, bo dekoder był za wolny, gdy pakiet właśnie nadchodził. Poza Polską LongFast jest wybrany domyślnie.

### Zmiany względem 0.1.1-rc.1

- **Szybszy dekoder LoRa.** LongFast i MediumSlow dekodują się teraz na ESP32-S3. Bardzo silne sygnały już nie giną.
- **Dwa profile Meshtastic naraz.** Drugi jest nieobowiązkowy. Każdy ma w czacie własne kanały. Wiadomość prywatna idzie profilem, w którym ostatnio było słychać węzeł. Ogłoszenia trafiają do obu profili, położenie tylko do pierwszego.
- **Wiadomości prywatne są ponawiane.** Gdy nie ma potwierdzenia, urządzenie wysyła wiadomość do trzech razy. Odbiorca widzi ją raz. W Meshtastic przedstawia się też węzłowi, który nie zna jeszcze jego klucza.
- **Krótsze teksty w LongFast.** Jedna wiadomość może mieć do 110 bajtów. Dłuższe ginęły przy pełnej mocy, bo częstotliwość modułu radiowego zmienia się, gdy się nagrzewa. W pozostałych profilach zostaje 200 bajtów, a dłuższe wiadomości od innych nadal odbierzesz.
- **Nadawanie obok innego radia.** Gdy bliskie urządzenie nadawało w tej samej chwili, wiadomość mogła przepaść, a odbiór stawał na dziesięć sekund. To naprawione.
- **Więcej w trybie Nerd.** Rodzaje pakietów, najaktywniejsi nadawcy, przeskoki, zapas sygnału, kalkulator czasu nadawania, obciążenie procesora, wyszukiwanie pakietów i raport techniczny bez nazw, kluczy i wiadomości.
- **Położenie nawet co 48 godzin.** Do wyboru odstępy od 5 minut do 48 godzin. Od godziny wzwyż restart nie powoduje dodatkowego wysłania, jeśli zegar jest ustawiony. Ogłoszenia też mogą iść co 48 godzin.
- **Prywatność położenia.** Na pytanie innego węzła o położenie urządzenie odpowiada tylko wtedy, gdy wpisano je ręcznie. Położenie z GPS telefonu nie jest do tego używane.
- **Pierwsza konfiguracja** przypomina o antenie, przepisach radiowych i sytuacjach alarmowych.
- Nowy kod sterujący radiem: strojenie, start odbioru i odczyt wzmocnienia.
- Logo Multi Mesh oraz opisy rozmów w języku panelu.

### Weryfikacja i ograniczenia

Kompilacja w ESP-IDF v5.5.6 z Xtensa GCC esp-14.2.0_20260121. Na płytce dodawaliśmy pakiety testowe do próbek z radia. We wszystkich pięciu profilach i dziesięciu parach odczytaliśmy 148 ze 150. Potem wymienialiśmy wiadomości prywatne z RAK4631 we wszystkich pięciu profilach, a z drugim urządzeniem przez MeshCore, z potwierdzeniami w obie strony. Na płytce sprawdziliśmy też PIN, eksport kluczy, aktualizację z pliku i powrót do poprzedniej wersji. [Zobacz wyniki](docs/tests.pl.md).

- **MediumSlow razem z LongFast to granica możliwości układu.** Przy dużym ruchu część pakietów przepada. Panel o tym uprzedza.
- **W LongFast część wiadomości wymaga drugiej próby.** Z bliska za pierwszym razem doszło 21 z 25 tekstów po 110 bajtów.
- Na tej wersji trzeba jeszcze sprawdzić zasięg w terenie, odbiór pozycji na drugim węźle i wielogodzinną pracę. Możliwe są przerwy w odbiorze.

### Przed uruchomieniem

Sprawdź płytkę z 4 MB flash i 2 MB quad PSRAM, moduł Core2021-HF z LR2021 ROM 1.24 i antenę. Wykonaj kopię danych i sprawdź lokalne przepisy radiowe. Pierwsza sieć Wi-Fi jest otwarta. Od razu ustaw hasło Wi-Fi i PIN. Obrazy nie są podpisane, więc porównaj SHA-256 z zaufaną kopią zestawienia. Nie polegaj na prototypie w łączności alarmowej.

**Kod dostępny wyłącznie do prywatnego, niekomercyjnego użytku.** Możesz modyfikować go na własne potrzeby. Komercyjne korzystanie i dalsze rozpowszechnianie własnych składników autora wymagają osobnej zgody z zachowaniem wyjątków ustawowych i regulaminu platformy. Licencje innych autorów pozostają w mocy. Szczegóły w LICENSE, THIRD_PARTY.md i NOTICES.txt.
