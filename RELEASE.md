# Wayven Multi Mesh v0.1.1-rc.1

**Pre-release · 18 December 2026 · ESP32-S3-Zero + Core2021-HF**
[Polski](#polski) · [Hardware](docs/hardware.md) · [Installation](INSTALL.md) · [Terms](LICENSE)

## One radio for two networks

Receive Meshtastic and MeshCore on a single LR2021. Use a phone or laptop to set up Wi-Fi, chat, inspect signal quality and view the spectrum. Messages and node records are stored in flash. Reception pauses during transmission. This is a client, not a cross-network message relay.

### Changes since the 0.1.0 prototype

- The release omits the development USB command bridge. The ROM USB bootloader is still available on supported boards.
- A dashboard PIN is required for exporting private keys and for local firmware uploads, even on a protected network. The browser uses a session cookie, with Secure over HTTPS. On a shared computer, clear site data after use.
- Online OpenStreetMap tiles start disabled on a fresh setup. Existing settings are preserved where possible. Enable them in the dashboard only if you want to send map requests to the provider.
- Local updates check the ESP32-S3 image header and project before starting a write. Repeated receive timeouts abort the upload. The images are unsigned. Check the SHA-256 files from a trusted copy of the release.
- The package contains four separate USB images, a flash manifest, integrity checks and third-party notices. For a compatible existing installation, the local update file is multimesh.bin only.

### Evidence and limits

The release was compiled with ESP-IDF v5.5.6 and Xtensa GCC esp-14.2.0_20260121. Host tests passed for 27,041 stored messages, 61 simulated restarts and 1,631 simulated power cuts. These are storage tests on a computer. The six ShortSlow acknowledgements and field observations in docs/tests.md belong to prototype 0.1.0. We verified USB installation, boot and the four-step Wi-Fi setup on an ESP32-S3-Zero. An independent readback matched all four images byte for byte. PIN, OTA recovery, GPS reception at another node and both radio networks still need testing on this build. LongFast over the air remains unconfirmed. Reception gaps can occur.

### Before using

Use the specified 4 MB flash, 2 MB quad PSRAM board and Core2021-HF with LR2021 ROM 1.24. Connect the appropriate antenna first. Back up your data, check local radio rules and protect the setup network. The first Wi-Fi network is open. Set a Wi-Fi password and PIN immediately. Do not rely on this prototype for emergency messages.

**Source available for personal, non-commercial use only.** Private modifications are permitted. Separate permission is required for commercial use and redistribution of the author's work, subject to statutory and platform rights. Third-party terms are preserved. See LICENSE, THIRD_PARTY.md and NOTICES.txt.

## Polski

**Wersja przedpremierowa · 18 grudnia 2026 · ESP32-S3-Zero + Core2021-HF**

Jedno radio LR2021 odbiera Meshtastic i MeshCore. Przez Wi-Fi możesz skonfigurować płytkę, rozmawiać, sprawdzać jakość sygnału i oglądać widmo. Urządzenie zapisuje wiadomości i dane węzłów we flash. Podczas nadawania odbiór jest wstrzymany. Urządzenie nie przekazuje wiadomości między sieciami.

### Zmiany względem prototypu 0.1.0

- Wydanie pomija serwisowy most USB, który przyjmował polecenia bez PIN-u. Pozostaje możliwość instalacji przez bootloader USB.
- Eksport kluczy prywatnych i aktualizacja z panelu wymagają ustawienia PIN-u, również w zabezpieczonej sieci. Przeglądarka przechowuje token w ciasteczku sesyjnym, z flagą Secure przy HTTPS. Na współdzielonym komputerze usuń po pracy dane strony.
- Przy pierwszej konfiguracji pobieranie map OpenStreetMap jest wyłączone. Aktualizacja może zachować wcześniejsze ustawienie. Włącz podkład tylko wtedy, gdy chcesz wysyłać zapytania do dostawcy map.
- Panel przed zapisem sprawdza oznaczenie ESP32-S3 oraz nazwę projektu. Kolejne przekroczenia czasu odbioru przerywają przesyłanie. Obrazy nie są podpisane. Porównaj SHA-256 z zaufaną kopią zestawienia.
- Paczka USB zawiera cztery obrazy, wykaz adresów zapisu, sumy kontrolne i noty licencyjne. Do aktualizacji zgodnej wersji z panelu służy wyłącznie multimesh.bin.

### Weryfikacja i ograniczenia

Kompilacja w ESP-IDF v5.5.6 z Xtensa GCC esp-14.2.0_20260121. Testy syntetyczne zapisu na komputerze przeszły dla 27 041 wiadomości, 61 restartów i 1 631 symulowanych przerw zasilania. Sześć potwierdzeń ShortSlow opisanych w docs/tests.pl.md dotyczy wersji 0.1.0. Na ESP32-S3-Zero sprawdziliśmy instalację przez USB, start i cztery kroki konfiguratora przez Wi-Fi. Niezależny odczyt potwierdził zgodność wszystkich czterech obrazów bajt po bajcie. Do sprawdzenia pozostają PIN, odzyskiwanie po aktualizacji, odbiór pozycji na drugim węźle i obie sieci radiowe. Odbiór LongFast w eterze nadal wymaga potwierdzenia. Możliwe są przerwy w odbiorze.

### Przed uruchomieniem

Sprawdź płytkę z 4 MB flash i 2 MB quad PSRAM, moduł Core2021-HF z LR2021 ROM 1.24 i antenę. Wykonaj kopię danych i sprawdź lokalne przepisy radiowe. Pierwsza sieć Wi-Fi jest otwarta. Od razu ustaw hasło Wi-Fi i PIN. Nie polegaj na prototypie w łączności alarmowej.

**Kod dostępny wyłącznie do prywatnego, niekomercyjnego użytku.** Możesz modyfikować go na własne potrzeby. Komercyjne korzystanie i dalsze rozpowszechnianie własnych składników autora wymagają osobnej zgody z zachowaniem wyjątków ustawowych i regulaminu platformy. Licencje innych autorów pozostają w mocy. Szczegóły w LICENSE, THIRD_PARTY.md i NOTICES.txt.
