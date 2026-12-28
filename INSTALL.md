# Wayven Multi Mesh · installation / instalacja

[English](#english) · [Polski](#polski) · [Wiring / połączenia](docs/hardware.md) · [Licence / licencja](LICENSE)

## English

**Experimental release 0.1.1-rc.3.** It runs on our ESP32-S3-Zero, and the first setup over Wi-Fi was checked there with an Android phone. The complete USB package was last tested with 0.1.1-rc.1. Only for the Waveshare ESP32-S3-Zero with 4 MB flash and 2 MB quad PSRAM, wired as documented to a Core2021-HF LR2021 (ROM 1.24). Do not install on a RAK WisBlock or on boards with flash encryption, Secure Boot or restricted download mode. The browser cannot verify the wiring, PSRAM, radio or antenna.

1. With power disconnected, check the pin map, 3.3 V supply and suitable antenna. Back up messages, keys and settings and prepare a known working recovery image. Keys are sensitive. Disconnect other USB boards. Use a data cable and stable power.
2. Check the downloaded ZIP against SHA256SUMS.txt. Extract the USB archive, open a terminal inside it and verify its contents with the command below. Read LICENSE, RELEASE.md and the third-party notices.
3. For first installation, use the website USB flasher in a desktop browser supporting Web Serial over HTTPS, or use the esptool 4.13 command below. Select the correct port. If needed, hold BOOT while pressing and releasing RESET, then release BOOT. A long BOOT press during normal operation can reset Wi-Fi access and the PIN. Do not remove power while writing or verifying.
4. USB replaces the bootloader, partition table, OTA selection and first application slot. It does not erase the entire flash. Existing data may be lost, exposed or reused. Only use a new board or one you control. Do not assume that old credentials have been wiped. If the device does not start, retry in ROM download mode with the verified complete package or restore the original firmware. A USB installation is not an OTA rollback.
5. On a fresh board join the open Wayven Multi Mesh XXXX Wi-Fi in a trusted location. Open http://192.168.4.1 and follow the four steps. The Wi-Fi password needs at least 12 characters with a small and a capital letter, a digit and a special character. “Make a password” fills one in. Write it down, then join the network again with it. Choose the correct country before using the radio and set a dashboard PIN in Settings. An unprotected dashboard is accessible to other users of the network. Only use trusted networks. Internet map tiles are optional.
6. **Updating from 0.1.1-rc.1 or rc.2:** messages, nodes, keys and settings stay. Your Wi-Fi password also stays, even if it is shorter than the new rules require. If your network has no password, set one in Settings → Wi-Fi. For an existing compatible installation with this partition table, use only multimesh.bin in the local dashboard (Settings → Device → Update from file). Set a PIN first. Verify the SHA-256 digest before upload. The firmware does not verify a publisher signature. Keep the device powered and allow at least one minute for validation after an OTA restart. Recovery depends on having a valid previous slot.

## Polski

**Wydanie eksperymentalne 0.1.1-rc.3.** Działa na naszej płytce ESP32-S3-Zero, a pierwszą konfigurację przez Wi-Fi sprawdziliśmy na niej telefonem z Androidem. Pełną paczkę USB sprawdziliśmy ostatnio w wersji 0.1.1-rc.1. Przeznaczone tylko dla Waveshare ESP32-S3-Zero z 4 MB flash i 2 MB quad PSRAM oraz Core2021-HF z LR2021 (ROM 1.24) podłączonym według schematu. Nie instaluj na RAK WisBlock ani płytkach z szyfrowaniem flash, Secure Boot lub ograniczonym trybem pobierania. Przeglądarka nie sprawdzi przewodów, PSRAM, radia ani anteny.

1. Przy odłączonym zasilaniu sprawdź połączenia, napięcie 3,3 V i odpowiednią antenę. Zabezpiecz wiadomości, klucze i ustawienia. Przygotuj sprawdzony obraz do odzyskiwania. Odłącz pozostałe płytki USB. Użyj kabla z transmisją danych i stabilnego zasilania.
2. Porównaj sumę ZIP z SHA256SUMS.txt. Rozpakuj paczkę USB, otwórz terminal w środku i sprawdź pliki poniższym poleceniem. Przeczytaj LICENSE, RELEASE.md i noty licencyjne.
3. Do pierwszej instalacji użyj flashera strony przez HTTPS w przeglądarce z Web Serial na komputerze lub polecenia esptool 4.13 poniżej. Wybierz właściwy port. W razie potrzeby przytrzymaj BOOT, wciśnij i puść RESET, następnie puść BOOT. Długie przytrzymanie BOOT podczas zwykłej pracy może wyzerować dostęp do Wi-Fi i PIN. Nie odłączaj zasilania podczas zapisu i weryfikacji.
4. USB zastępuje bootloader, tablicę partycji, wybór OTA i pierwszy slot aplikacji. Nie kasuje całej pamięci. Stare dane mogą zostać utracone, ujawnione lub ponownie użyte. Używaj tylko nowej lub własnej płytki. Nie zakładaj, że klucze zostały usunięte. Jeśli urządzenie nie startuje, ponów instalację pełnej paczki w trybie pobierania ROM lub przywróć oryginalny firmware. Wycofanie OTA nie zabezpiecza przed nieudanym zapisem przez USB.
5. Po pierwszym starcie w zaufanym miejscu połącz się z otwartą siecią Wayven Multi Mesh XXXX i wejdź na http://192.168.4.1. Przejdź cztery kroki konfiguracji. Hasło Wi-Fi ma mieć co najmniej 12 znaków, w tym małą i dużą literę, cyfrę i znak specjalny. Przycisk „Wylosuj hasło” wpisze gotowe. Zapisz je i połącz się z siecią ponownie. Przed użyciem radia wybierz właściwy kraj, a w ustawieniach dodaj PIN panelu. Niezabezpieczony panel jest dostępny dla innych osób w sieci. Podkład mapy z internetu jest opcjonalny.
6. **Aktualizacja z 0.1.1-rc.1 lub rc.2:** wiadomości, węzły, klucze i ustawienia zostają. Zostaje też Twoje hasło Wi-Fi, nawet krótsze niż w nowych zasadach. Jeśli sieć nie ma hasła, ustaw je w Ustawienia → Wi-Fi. Do aktualizacji zgodnej wersji z tym samym układem partycji przez panel użyj tylko multimesh.bin (Ustawienia → Urządzenie → Aktualizuj z pliku). Ustaw wcześniej PIN. Sprawdź SHA-256 przed wysłaniem pliku. Firmware nie weryfikuje podpisu wydawcy. Po restarcie OTA pozostaw zasilanie i zaczekaj przynajmniej minutę na sprawdzenie startu. Powrót do wcześniejszej wersji wymaga sprawnego poprzedniego slotu.

## USB package / paczka USB

macOS · replace PORT with your device / zastąp PORT właściwym urządzeniem. The second command writes to flash / drugie polecenie zapisuje pamięć.

```sh
shasum -a 256 -c SHA256SUMS.txt
python -m esptool --chip esp32s3 --port PORT --baud 460800 write_flash --flash_mode dio --flash_freq 80m --flash_size 4MB 0x0 bootloader.bin 0x8000 partition-table.bin 0x19000 ota_data_initial.bin 0x20000 multimesh.bin
```

## From source / ze źródeł

Use the [ESP-IDF v5.5.6 environment](https://docs.espressif.com/projects/esp-idf/en/v5.5.6/esp32s3/get-started/index.html), including its Xtensa compiler (esp-14.2.0_20260121). Run these commands from the repository root in an activated ESP-IDF shell. They only build files. / W aktywnym środowisku ESP-IDF v5.5.6 wykonaj w katalogu repozytorium. Polecenia tylko budują pliki.

```sh
python tools/gen_web.py
cd firmware
idf.py -D IDF_TARGET=esp32s3 build
```

If you built an earlier version in the same folder, delete firmware/sdkconfig and firmware/build first, because the default settings changed. / Po kompilacji starszej wersji w tym samym katalogu usuń najpierw firmware/sdkconfig i firmware/build, bo zmieniły się ustawienia domyślne.

The generated flash offsets are in build/flasher_args.json. The application is build/multimesh.bin. For optional tests of the storage, the radio commands and the LoRa receivers from the repository root on macOS, run `zsh tests/host/run.sh` with Clang and its sanitizers. / Adresy zapisu zawiera build/flasher_args.json. Aplikacja to build/multimesh.bin. Testy zapisu, poleceń radia i odbiorników LoRa na Macu uruchom z katalogu repozytorium przez `zsh tests/host/run.sh` z zainstalowanym Clangiem.
