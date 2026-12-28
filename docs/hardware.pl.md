[← Wayven Multi Mesh](../README.pl.md) · [English](hardware.md) · [Wyniki testów](tests.pl.md)

# W środku prototypu

Testowany egzemplarz składa się z płytki **Waveshare ESP32-S3-Zero** (4 MB flash, 2 MB PSRAM) oraz modułu **Core2021-HF** z układem Semtech LR2021, ROM 1.24. Do złącza sub-GHz podłączyliśmy antenę 868 MHz. Panel działa na płytce. Telefon łączy się z nią przez Wi-Fi.

## Połączenia

**Odłącz zasilanie przed podłączeniem przewodów.** Zasilanie i poziomy logiczne modułu Core2021-HF wynoszą 3,3 V. Podanie 5 V grozi uszkodzeniem modułu. Sprawdź [parametry radia](https://www.waveshare.com/Core2021-XF.htm) i [rozmieszczenie wyprowadzeń ESP32-S3-Zero](https://docs.waveshare.com/ESP32-S3-Zero#pinout) dla swojej wersji sprzętu. Przed nadawaniem podłącz odpowiednią antenę do złącza sub-GHz.

![Dziewięć połączeń między ESP32-S3-Zero a Core2021-HF](../assets/pin-map.svg)

Na schemacie przewody są pogrupowane według funkcji. Kieruj się oznaczeniami pól na płytkach. Po odwróceniu modułu radiowego kolejność wyprowadzeń będzie odwrotna.

| ESP32-S3-Zero → Core2021-HF | Funkcja |
| --- | --- |
| 3V3 → 3.3V | Zasilanie modułu |
| GND → GND | Wspólna masa, obok 3.3V na module radiowym |
| GPIO10 → CS | Wybór układu SPI |
| GPIO12 → CLK | Zegar SPI |
| GPIO11 → MOSI | Dane do radia |
| GPIO13 → MISO | Dane z radia |
| GPIO9 → RESET | Reset radia |
| GPIO8 → BUSY | Sygnał zajętości radia |
| GPIO7 → DIO11 | Przerwanie z radia |

## Który przycisk to BOOT?

Trzymaj ESP32-S3-Zero **układem scalonym do siebie, z USB-C u góry**. Na [rysunku Waveshare](https://docs.waveshare.com/ESP32-S3-Zero#onboard-resources) **BOOT jest po lewej** (6), a **RESET po prawej** (7). Przewód RESET w tabeli służy do osobnego resetowania radia.

Krótkie naciśnięcie BOOT podczas pracy wybudza Wi-Fi i przez dwie minuty pozwala sparować nowy telefon przez Bluetooth. **Przytrzymanie BOOT przez około pięć sekund usuwa PIN panelu i hasło punktu dostępowego, wyłącza automatyczne łączenie z domową siecią i otwiera sieć Wi-Fi płytki.**

## Panel lokalny

Na egzemplarzu testowym z wgranym programem konfigurator pierwszego uruchomienia działa przez Wi-Fi płytki. Po połączeniu z jej punktem dostępowym możesz wpisać w przeglądarce `http://192.168.4.1/`. Konfigurator wymaga mocnego hasła Wi-Fi. Przed korzystaniem z urządzenia w pobliżu innych osób ustaw też PIN panelu. Podczas zwykłych prób pozostaw udostępnianie pozycji wyłączone. [Prywatność i zgłoszenia](../SECURITY.md#polski).

Opis dotyczy naszego stanowiska testowego. Przed wgraniem przeczytaj [instrukcję instalacji](../INSTALL.md#polski). Przestrzegaj lokalnych zasad korzystania z pasma radiowego.
