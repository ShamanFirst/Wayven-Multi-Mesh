[Wayven Multi Mesh](README.md) · [Polski](#polski)

# Reporting a security issue

Please send a short description to **[contact@multimesh.eu](mailto:contact@multimesh.eu)** before opening a public issue. Include the prototype version, affected feature, what you expected and what you observed. Describe the impact without sharing personal data. We can arrange a separate way to exchange sensitive details.

Keep keys, PINs, network names, precise locations, node identifiers, message contents and raw radio logs out of email and public reports. Check screenshots and metadata before sharing. Only use equipment you control when reproducing an issue.

The first setup uses a local access point. Configure a Wi-Fi password and a dashboard PIN in a trusted location. Keep position sharing and automatic replies to location requests disabled during ordinary tests. A long BOOT press can reopen the access point and clear the PIN.

A phone can be paired over Bluetooth only during the first setup and for two minutes after a short BOOT press or “Add phone”. Pairing shows no number to compare, so do it in a trusted location. Bluetooth can be turned off in the settings.

**What the device does not protect against.**

- Without a PIN everybody in its network can use the page. Updates and the export of keys always need a PIN.
- The device's own network uses WPA2/WPA3 and needs a password of 12 characters or more with a small and a capital letter, a digit and a special character. A password set earlier stays in use until it is changed. Only holding BOOT for five seconds opens the network again.
- During the first setup over Wi-Fi that network is still open, so somebody in range could read the passwords being typed in. The phone app, not available yet, will do the setup over encrypted Bluetooth.
- In a home network the device uses WPA3 when the router has it, otherwise WPA2.
- The page at `http://` is not encrypted, so the PIN can be overheard in a network you share with others. The page at `https://` is encrypted. The browser warns about it because the device makes its own certificate.
- The flash memory is not encrypted. Whoever holds the board can read its keys and passwords. A factory reset erases them.
- An update is checked for damage and for the right device, not for its author. Install only files you trust.
- A message in a channel does not prove who sent it, in Meshtastic or in MeshCore. Everybody has the keys of public channels.

## Polski

Zgłoszenie dotyczące bezpieczeństwa wyślij najpierw na **[kontakt@multimesh.pl](mailto:kontakt@multimesh.pl)**. Podaj wersję prototypu, funkcję, której dotyczy problem, oczekiwany wynik i zaobserwowane zachowanie. Opisz skutki bez danych osobowych. Sposób przekazania poufnych szczegółów ustalimy osobno.

Nie wysyłaj pocztą ani nie publikuj kluczy, PIN-ów, nazw sieci, dokładnych lokalizacji, identyfikatorów węzłów, treści rozmów i surowych dzienników radia. Sprawdź zrzuty ekranu i metadane. Odtwarzaj problem na sprzęcie, który kontrolujesz.

Przy pierwszej konfiguracji płytka uruchamia lokalny punkt dostępowy. Ustaw hasło Wi-Fi i PIN panelu w zaufanym miejscu. Podczas zwykłych prób wyłącz udostępnianie pozycji i automatyczne odpowiedzi na pytania o położenie. Długie przytrzymanie BOOT może ponownie otworzyć sieć i skasować PIN.

Telefon można sparować przez Bluetooth tylko podczas pierwszej konfiguracji i przez dwie minuty po krótkim naciśnięciu BOOT albo wybraniu „Dodaj telefon”. Parowanie nie pokazuje numeru do porównania, dlatego rób to w zaufanym miejscu. Bluetooth można wyłączyć w ustawieniach.

**Przed czym urządzenie nie chroni.**

- Bez PIN-u ze strony może korzystać każdy w jej sieci. Aktualizacja i eksport kluczy zawsze wymagają PIN-u.
- Własna sieć urządzenia używa WPA2/WPA3 i wymaga hasła od 12 znaków z małą i dużą literą, cyfrą i znakiem specjalnym. Hasło ustawione wcześniej działa do zmiany. Sieć otwiera ponownie tylko przytrzymanie BOOT przez pięć sekund.
- Podczas pierwszej konfiguracji przez Wi-Fi ta sieć jest jeszcze otwarta, więc ktoś w zasięgu mógłby podejrzeć wpisywane hasła. Aplikacja na telefon, której jeszcze nie udostępniamy, zrobi konfigurację przez szyfrowany Bluetooth.
- W domowej sieci urządzenie używa WPA3, gdy ma je router, a inaczej WPA2.
- Strona pod `http://` nie jest szyfrowana, więc w sieci współdzielonej z innymi PIN da się podsłuchać. Strona pod `https://` jest szyfrowana. Przeglądarka ostrzega przed nią, bo urządzenie samo tworzy swój certyfikat.
- Pamięć flash nie jest szyfrowana. Kto ma płytkę w ręku, odczyta klucze i hasła. Przywrócenie ustawień fabrycznych je kasuje.
- Przy aktualizacji urządzenie sprawdza, czy plik jest cały i przeznaczony dla niego, ale nie sprawdza autora. Wgrywaj tylko pliki z zaufanego źródła.
- Wiadomość na kanale nie dowodzi, kto ją wysłał, ani w Meshtastic, ani w MeshCore. Klucze kanałów publicznych zna każdy.
