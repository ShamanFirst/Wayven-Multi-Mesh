# Wayven Multi Mesh v0.1.1-rc.3

**Pre-release · 28 December 2026 · ESP32-S3-Zero + Core2021-HF**
[Polski](#polski) · [Hardware](docs/hardware.md) · [Installation](INSTALL.md) · [Tests](docs/tests.md) · [Terms](LICENSE)

## Better MeshCore reception, a network search and a spam filter

### Changes since 0.1.1-rc.2

- **More MeshCore packets get through.** The decoder sometimes locked onto a false copy of the signal and lost about 8% of the packets. This is fixed.
- **Networks around here.** The board listens to nine Meshtastic profiles in turn and shows which ones are in use near you. One tap sets a profile it found. It transmits nothing during the search.
- **Four more Meshtastic profiles:** LongModerate, LongSlow, NarrowFast and NarrowSlow. MediumSlow together with LongFast loses fewer packets.
- **Spam filter**, off by default. It hides similar messages, numbered names, floods and waves of strangers in channels. You can block senders, names and words, or trust them. Nothing is deleted.
- **WPA2/WPA3 for the board's own Wi-Fi.** The first setup requires a password of 12 characters or more and can make one up. At home the board uses WPA3 when the router has it.
- **Bluetooth LE** for a phone app we are working on. The app is not available yet. Wi-Fi and Bluetooth can be turned off, but never both.
- **Safer in trouble.** A program that hangs restarts after about 30 seconds. Wrong PINs lead to longer and longer waits. A factory reset erases keys and passwords.
- **Small things.** MAC addresses of Meshtastic nodes, the first repeater of MeshCore channel messages, settings in folded sections and a faster return of Wi-Fi.

### Known limits

- The four new profiles have only been tested with artificial packets.
- Somebody who poses as a known person and writes ordinary messages can get past the spam filter.
- Field range and runs of many hours still need testing. Reception gaps can occur.

[See the test results](docs/tests.md). Compiled with ESP-IDF v5.5.6 and Xtensa GCC esp-14.2.0_20260121.

### Before using

Use the specified 4 MB flash, 2 MB quad PSRAM board and Core2021-HF with LR2021 ROM 1.24. Connect the appropriate antenna first. Back up your data and check local radio rules. The Wi-Fi network of a new board is open until you finish the setup, so do it in a trusted location and set a PIN. The images are unsigned. Check the SHA-256 files from a trusted copy of the release. Do not rely on this prototype for emergency messages.

**Source available for personal, non-commercial use only.** Private modifications are permitted. Separate permission is required for commercial use and redistribution of the author's work, subject to statutory and platform rights. Third-party terms are preserved. See LICENSE, THIRD_PARTY.md and NOTICES.txt.

## Polski

**Wersja przedpremierowa · 28 grudnia 2026 · ESP32-S3-Zero + Core2021-HF**

### Lepszy odbiór MeshCore, szukanie sieci i filtr antyspamowy

### Zmiany względem 0.1.1-rc.2

- **Więcej pakietów MeshCore dochodzi.** Dekoder czasem łapał fałszywą kopię sygnału i gubił około 8% pakietów. To naprawione.
- **Sieci w okolicy.** Płytka po kolei nasłuchuje dziewięciu profili Meshtastic i pokazuje, które są u Ciebie w użyciu. Znaleziony profil ustawisz jednym dotknięciem. Podczas szukania niczego nie nadaje.
- **Cztery nowe profile Meshtastic:** LongModerate, LongSlow, NarrowFast i NarrowSlow. MediumSlow razem z LongFast gubi mniej pakietów.
- **Filtr antyspamowy**, domyślnie wyłączony. Ukrywa na kanałach podobne wiadomości, nazwy z numerem, zalew od jednego nadawcy i fale nieznanych. Nadawców, nazwy i słowa możesz też zablokować albo uznać za zaufane. Nic nie jest kasowane.
- **WPA2/WPA3 we własnej sieci Wi-Fi płytki.** Pierwsza konfiguracja wymaga hasła od 12 znaków i może je wylosować. W domu płytka używa WPA3, gdy ma je router.
- **Bluetooth LE** dla aplikacji na telefon, nad którą pracujemy. Aplikacji jeszcze nie udostępniamy. Wi-Fi i Bluetooth można wyłączyć, ale nigdy oba naraz.
- **Bezpieczniej, gdy coś pójdzie źle.** Zawieszony program uruchamia się ponownie po około 30 sekundach. Błędne PIN-y wydłużają przerwę między próbami. Reset fabryczny wymazuje klucze i hasła.
- **Drobiazgi.** Adresy MAC węzłów Meshtastic, pierwszy przekaźnik wiadomości z kanałów MeshCore, zwijane sekcje ustawień i szybszy powrót Wi-Fi.

### Znane ograniczenia

- Cztery nowe profile sprawdziliśmy tylko sztucznymi pakietami.
- Kto podszywa się pod znaną osobę i pisze zwykłe wiadomości, może ominąć filtr antyspamowy.
- Zasięg w terenie i wielogodzinna praca wciąż wymagają prób. Możliwe są przerwy w odbiorze.

[Zobacz wyniki testów](docs/tests.pl.md). Kompilacja w ESP-IDF v5.5.6 z Xtensa GCC esp-14.2.0_20260121.

### Przed uruchomieniem

Sprawdź płytkę z 4 MB flash i 2 MB quad PSRAM, moduł Core2021-HF z LR2021 ROM 1.24 i antenę. Wykonaj kopię danych i sprawdź lokalne przepisy radiowe. Sieć Wi-Fi nowej płytki jest otwarta do końca konfiguracji, więc zrób ją w zaufanym miejscu i ustaw PIN. Obrazy nie są podpisane, więc porównaj SHA-256 z zaufaną kopią zestawienia. Nie polegaj na prototypie w łączności alarmowej.

**Kod dostępny wyłącznie do prywatnego, niekomercyjnego użytku.** Możesz modyfikować go na własne potrzeby. Komercyjne korzystanie i dalsze rozpowszechnianie własnych składników autora wymagają osobnej zgody z zachowaniem wyjątków ustawowych i regulaminu platformy. Licencje innych autorów pozostają w mocy. Szczegóły w LICENSE, THIRD_PARTY.md i NOTICES.txt.
