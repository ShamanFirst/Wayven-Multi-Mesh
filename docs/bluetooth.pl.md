[← Wayven Multi Mesh](../README.pl.md) · [English](bluetooth.md) · [Pomiary](tests.pl.md)

# Bluetooth

Od 0.1.1-rc.3 urządzenie rozmawia przez Bluetooth LE z aplikacją na telefon. Strona przez Wi-Fi działa jak dotąd, także w tym samym czasie. Ten opis jest dla osób, które piszą lub sprawdzają aplikację.

## Zasady

- **Aplikacja robi wszystko sama.** Przechowuje wiadomości i węzły, rysuje mapę i wykresy, rozkodowuje pakiety. Od urządzenia bierze tylko to, czego jeszcze nie ma.
- **Wiadomości zapisuje też urządzenie.** Gdy z braku miejsca kasuje najstarsze, w telefonie zostają.
- **Usunięcie przez właściciela działa wszędzie:** na urządzeniu i na każdym sparowanym telefonie.
- **Jeden telefon naraz.** Pozostałe sparowane telefony czekają, aż ten się rozłączy.

## Parowanie

LE Secure Connections z zapamiętaniem telefonu. Nowy telefon można sparować tylko:

- przez 2 minuty po krótkim naciśnięciu BOOT,
- przez 2 minuty po wybraniu „Dodaj telefon” na stronie lub w aplikacji,
- dopóki pierwsza konfiguracja nie jest skończona.

Poza tym czasem urządzenie odmawia. Telefon, który nie sparuje się w 40 sekund, zostaje rozłączony. Urządzenie nie ma ekranu, więc przy parowaniu nie pokazuje numeru do porównania. Paruj w zaufanym miejscu. Jeśli ustawisz PIN, aplikacja też musi go podać.

Bluetooth i Wi-Fi można wyłączyć na stronie i w aplikacji: Ustawienia → Bluetooth lub Wi-Fi. **Jedno z nich zawsze zostaje włączone**, bo inaczej urządzenie byłoby niedostępne. Pilnuje tego samo urządzenie:

- odrzuca ustawienie, które wyłącza oba (`POST /api/cfg/dev`, pola `wifi` i `bt`),
- włącza Wi-Fi z powrotem, gdy Bluetooth przestanie działać,
- nie usypia nieużywanego Wi-Fi, gdy Bluetooth jest wyłączony.

Wyłączone Wi-Fi wraca po włączeniu w aplikacji albo po przytrzymaniu BOOT przez 5 sekund. Krótkie naciśnięcie budzi tylko uśpione. W `GET /api/state` pole `wifi.set` mówi, co jest ustawione, a `wifi.on`, czy Wi-Fi teraz działa.

Sparowane telefony usuwa przycisk „Zapomnij telefony” i ustawienia fabryczne.

## Rozgłaszanie i usługa

W rozgłoszeniu jest identyfikator usługi, a w odpowiedzi na skanowanie nazwa własnej sieci Wi-Fi i dane producenta `FF FF nn`: `01`, gdy można parować, `00`, gdy nie.

| | Identyfikator | Działanie |
| --- | --- | --- |
| Usługa | `5a0a0001-a94e-4269-b9f9-2daa4701c815` | |
| Pytanie | `5a0a0002-…` | zapis, szyfrowany |
| Odpowiedź | `5a0a0003-…` | powiadomienia, szyfrowane |

## Pytania i odpowiedzi

W obie strony płynie ciąg bajtów pocięty na zapisy i powiadomienia. Liczby są w kolejności little endian.

**Telefon:** `u8 1`, `u8 numer`, `u16 długość nagłówka`, `u32 długość treści`, nagłówek, treść. Nagłówek to `GET /api/state` albo `POST /api/send`, znak nowej linii i token z logowania (pusty, gdy nie ma PIN-u). Nagłówek ma do 1024 bajtów, treść do 8192.

**Urządzenie:** `u8 rodzaj` (1 odpowiedź, 2 wieść), `u8 numer`, `u16 stan` jak w HTTP, `u8 kodowanie` (0 zwykłe, 2 jeden blok LZ4), trzy zera, `u32 długość wysłana`, `u32 długość po rozpakowaniu`, dane.

Następne pytanie wysyła się po całej odpowiedzi. Zły lub za duży nagłówek kończy połączenie. Ścieżki i dane są takie same jak na stronie, a trzy są tylko dla aplikacji:

| Ścieżka | Co daje |
| --- | --- |
| `GET /api/sync` | wszystko, co zmieniło się od ostatniego razu |
| `GET /api/log?net=&before=&since=&n=` | starsze wiadomości, do 100 naraz |
| `GET /api/cfg` | ustawienia i kanały, gdy zmieni się pole `cfg` |

**Parametry `sync`:** `boot`, `n` i `d` z poprzedniej odpowiedzi (na początku `d=0`), `mt` i `mc` to numery najnowszych znanych wiadomości, `mto` i `mco` to numery własnych wiadomości, których los jest jeszcze nieznany, rozdzielone kropkami. `live=1` oznacza, że aplikacja jest na ekranie i chce wiedzieć także o węzłach.

**W odpowiedzi** każda sieć ma `msgs` (nowe wiadomości), `last` (najnowszy numer), `more` (jest ich więcej, dalej przez `log`), `own` (stan własnych) i `reads` (dokąd przeczytano). `nodes` to zmienione węzły, najwyżej 100. Sam numer zamiast danych oznacza, że węzła już nie ma. `rest` mówi, że trzeba zapytać jeszcze raz, `full` że lista zaczyna się od nowa.

**Usunięcia:** gdy zapytanie ma `d`, odpowiedź ma `gone`, listę tego, co usunął właściciel: `["mt", 123]` to jedna wiadomość, `["mt", 123, "ch:0a1b2c3d"]` to cała rozmowa do wiadomości 123 włącznie. Najpierw zapisz `msgs`, potem zastosuj `gone`. Ten sam wpis może przyjść dwa razy. `d_more` mówi, że trzeba zapytać jeszcze raz. Wiadomości skasowanych z braku miejsca nigdy tu nie ma. Wpisy przetrwają restart i nadpisanie dziennika, do 1000 najnowszych.

**Filtr antyspamowy:** pole `spam` ma `on` i `v`, numer ustawień. Gdy `v` się zmieni, pobierz `GET /api/spam`: ustawienia i listę właściciela. `POST /api/spam` przyjmuje `on`, `find` (suma 1 podobne wiadomości, 2 nazwy z numerem, 4 zalew, 8 fala nieznanych), `level` od 0 do 2 oraz `add` i `del`, wpis albo tablicę wpisów: `{"k":"block","net":"mt","id":"1a2b3c4d","t":"nazwa"}`. `k` to `block`, `allow`, `block_name`, `allow_name` (początek nazwy) albo `block_word`. Nadawca z kanału MeshCore ma `id` równe `0`, liczy się nazwa.

Co znalazł filtr, mówi `sa` przy wiadomości (te same liczby co w `find`), a dla wiadomości pobranych wcześniej `spam_found` obok `gone`: `["mc", 123, 3]`. Nowy wpis zastępuje poprzedni. Aplikacja sama sprawdza, czy filtr jest włączony i co mówi lista. `via` to przekaźnik MeshCore, który usłyszał nadawcę jako pierwszy. Nikt go nie podpisuje, więc można go podrobić.

**Usuwanie z aplikacji:** `POST /api/delmsg` z `net` i `uid` albo `POST /api/delconv` z `net`, `k` (klucz rozmowy) i `upto`, numerem najnowszej wiadomości znanej aplikacji. To, co przyszło później, zostaje.

**Wieść** `{"m":…,"v":…}` przychodzi po zmianie wiadomości, a przy `live=1` także węzłów, nie częściej niż co 2 sekundy. Aplikacja pyta wtedy o `sync`.

## Aktualizacja

`POST /api/update/begin` z rozmiarem pliku w treści, potem `/api/update/data` w częściach do 8192 bajtów i `/api/update/end`. Jak na stronie wymaga ustawionego PIN-u. Uszkodzony plik zostaje odrzucony, a program, który nie przepracuje minuty, ustępuje poprzedniemu.

## Pamięć

Bluetooth zajmuje około 33 kB wewnętrznej pamięci układu. Tyle samo potrzebują tablice wolnych profili, dlatego kolejność startu w `main.c` ma znaczenie: najpierw Bluetooth, potem dekodery. Dzięki temu długie tablice trafiają w całości do szybkiej pamięci. Po każdym włączeniu i wyłączeniu Bluetooth dekodery dzielą pamięć od nowa (`mesh_modem_reserve`).
