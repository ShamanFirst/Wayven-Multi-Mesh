[![Wayven Multi Mesh — nocna panorama Karpat z połączeniami radiowymi](assets/wayven-multi-mesh.webp)](https://multimesh.info/pl/)

<p align="center">
  <a href="README.md">English</a> · <strong>Polski</strong>
  &nbsp; | &nbsp;
  <a href="https://multimesh.info/pl/">Strona projektu</a> &emsp;
  <a href="#pierwsze-uruchomienie">Instalacja</a> ·
  <a href="#co-potrafi">Funkcje</a> ·
  <a href="docs/hardware.pl.md">Sprzęt</a> ·
  <a href="docs/tests.pl.md">Pomiary</a>
  <a href="#wesprzyj-wayven-multi-mesh"><strong>♡ Wesprzyj</strong></a>
</p>

<h1 align="center">Dwie sieci mesh. Jedno radio.</h1>

<p align="center">
  <strong>Wayven Multi Mesh</strong> (w skrócie MultiMesh) to firmware dla małej płytki ESP32-S3, która odbiera jednocześnie wiadomości z <a href="https://meshtastic.org/">Meshtastic®</a> i <a href="https://meshcore.io/">MeshCore</a>.<br>
  Połącz telefon z płytką przez Wi-Fi. Czat działa w przeglądarce, bez internetu i instalowania aplikacji.
</p>

<p align="center">
  <a href="https://github.com/ShamanFirst/Wayven-Multi-Mesh/releases/tag/v0.1.1-rc.3"><strong>↓ Pobierz v0.1.1-rc.3</strong></a>
  · Wersja testowa &emsp; <a href="RELEASE.md#polski">Co nowego?</a> · <a href="LICENSE">Licencja</a>
</p>

<p align="center">
  <a href="assets/pl/hero.webp"><img src="assets/pl/hero.webp" alt="Panel na komputerze z kanałami ShortSlow i LongFast. Przed nim dwa telefony: czat z 48 zwiniętymi wiadomościami ze spamem i widmo radiowe na żywo"></a><br>
  <sub>Panel działa prosto z płytki · Przykładowe dane</sub>
</p>

<table align="center">
  <tr>
    <td align="center" width="25%"><strong>2 sieci</strong><br><sub>Meshtastic i MeshCore, dekodowane równolegle</sub></td>
    <td align="center" width="25%"><strong>9 profili</strong><br><sub>Meshtastic w paśmie 868 MHz, dowolne dwa naraz</sub></td>
    <td align="center" width="25%"><strong>9 języków</strong><br><sub>panelu, w jasnym i ciemnym wyglądzie</sub></td>
    <td align="center" width="25%"><strong>1 przeglądarka</strong><br><sub>i nic więcej w telefonie</sub></td>
  </tr>
</table>

## Nowości w 0.1.1-rc.3

- **Więcej pakietów MeshCore dochodzi.** Poprzedni dekoder gubił ich około 8%. W nowej próbie odebrał [174 ze 175](docs/tests.pl.md).
- **Sieci w okolicy.** Płytka po kolei nasłuchuje wszystkich dziewięciu profili i pokazuje, które są u Ciebie w użyciu. Na znaleziony profil przełączysz się jednym dotknięciem.
- **Filtr antyspamowy.** Zwija zalew podobnych wiadomości i pozwala blokować nadawców, nazwy i słowa. Domyślnie wyłączony.
- **WPA2/WPA3 i mocne hasło** własnej sieci płytki, wymagane od pierwszej konfiguracji.
- **Bluetooth LE** gotowy na aplikację na telefon, nad którą pracujemy. Aplikacji jeszcze nie udostępniamy.

[Wszystkie zmiany →](RELEASE.md#polski) · **Masz starszą wersję?** [Zaktualizuj ją z pliku w panelu](INSTALL.md#polski). Wiadomości i ustawienia zostaną.

## Zobacz, jak działa

<table>
  <tr>
    <td width="25%" align="center" valign="top"><a href="assets/pl/networks.webp"><img src="assets/pl/networks.webp" alt="Szukanie sieci: pakiety, węzły i sygnał każdego profilu Meshtastic"></a><br><strong>Sieci w okolicy</strong><br><sub>Które profile Meshtastic są u Ciebie w użyciu</sub></td>
    <td width="25%" align="center" valign="top"><a href="assets/pl/map.webp"><img src="assets/pl/map.webp" alt="Mapa z węzłami Meshtastic na pomarańczowo i MeshCore na niebiesko"></a><br><strong>Mapa obu sieci</strong><br><sub>Z odległością i kierunkiem do każdego węzła</sub></td>
    <td width="25%" align="center" valign="top"><a href="assets/pl/caught.webp"><img src="assets/pl/caught.webp" alt="Lista nadawców zatrzymanych przez filtr antyspamowy z powodami"></a><br><strong>Filtr antyspamowy</strong><br><sub>Kogo zatrzymał i z jakiego powodu</sub></td>
    <td width="25%" align="center" valign="top"><a href="assets/pl/node.webp"><img src="assets/pl/node.webp" alt="Szczegóły węzła: droga pakietu, urządzenie i położenie"></a><br><strong>Szczegóły węzła</strong><br><sub>Sygnał, droga, urządzenie, położenie i telemetria</sub></td>
  </tr>
</table>

<p align="center"><sub>Zrzuty z wersji 0.1.1-rc.3 z przykładowymi danymi. Wybierz obraz, żeby go powiększyć.</sub></p>

## Co potrafi

### 💬 Wiadomości

- **Obie sieci w jednym oknie**, każda w swojej zakładce. Rozmowy zostają w swojej sieci.
- **Dwa profile Meshtastic naraz**, na przykład ShortSlow w mieście i LongFast na szlaku. MeshCore działa obok nich.
- **Kanały publiczne i prywatne**, do ośmiu w każdej sieci. Dodasz kanał z linku, utworzysz go z losowym kluczem albo udostępnisz własny.
- **Szyfrowane wiadomości prywatne** ze stanem dostarczenia. Gdy brakuje potwierdzenia, płytka wysyła wiadomość do trzech razy.
- **Odpowiedzi i reakcje** w Meshtastic, wzmianki w MeshCore.
- **Wyszukiwanie, liczniki nieprzeczytanych, wyciszanie, dźwięk nowej wiadomości** i zapis rozmowy do pliku.
- **Historia przetrwa brak zasilania.** Najstarsze wiadomości znikają dopiero, gdy skończy się pamięć.

### 🗺️ Węzły i mapa

- **Do 384 węzłów w każdej sieci** z wyszukiwaniem, sortowaniem, filtrami i ulubionymi.
- **Szczegóły węzła:** sygnał, przeskoki, droga, urządzenie, rola, bateria, czujniki, położenie, a w Meshtastic także adres MAC.
- **Pytania do węzła Meshtastic:** dokładna trasa (traceroute), dane, położenie i telemetria.
- **Mapa obu sieci** z odległością i kierunkiem. Działa bez internetu, a podkład OpenStreetMap jest dodatkiem.
- **Twoje położenie** wpisane ręcznie albo z GPS telefonu. Sam wybierasz, jak często je wysyłać, od 5 minut do 48 godzin, i jak dokładnie, nawet do ±3 km. Domyślnie wyłączone.

### 🔍 Sieci w okolicy

- **Dziewięć profili Meshtastic:** ShortFast, ShortSlow, MediumFast, MediumSlow, LongFast, LongModerate, LongSlow, NarrowFast i NarrowSlow.
- **Dla każdego profilu:** pakiety, węzły, najsilniejszy sygnał, zajętość eteru i to, czy ktoś używa kanału publicznego.
- **Płytka niczego przy tym nie nadaje**, a MeshCore działa także podczas szukania.

### 🛡️ Filtr antyspamowy

- **Reguły automatyczne** na podobne wiadomości, nazwy z numerem, zalew od jednego nadawcy i falę nieznanych. Trzy poziomy czułości.
- **Własna lista** blokowanych nadawców, początków nazw i słów oraz zaufanych osób, które zawsze przechodzą.
- **Jasne powody.** Widzisz, kogo filtr zatrzymał i za co, a także numer, klucz i adres MAC, jeśli są znane.
- **Nic nie jest kasowane.** Ukryte wiadomości czekają zwinięte w rozmowie. Pokażesz je jednym dotknięciem.

### 📡 Tryb Nerd

- **Widmo i wykres wodospadowy na żywo** w paśmie 869,275–869,775 MHz.
- **Każdy pakiet** po rozkodowaniu, z filtrami i wyszukiwaniem.
- **Wykresy z 24 godzin:** ruch, zajętość eteru i szum.
- **Analiza:** rodzaje pakietów, najaktywniejsi nadawcy, przeskoki, zapas sygnału, kalkulator czasu nadawania i obciążenie procesora.
- **Raport techniczny** bez nazw, kluczy i wiadomości.

### ⚙️ Radio

- **Limit czasu nadawania.** Płytka liczy swoje transmisje i zatrzymuje się na 324 sekundach w godzinie.
- **Kulturalne nadawanie.** Najpierw sprawdza, czy kanał jest wolny. Moc ustawisz od 0 do 22 dBm.
- **Wybór kraju.** Nadawanie jest możliwe w 32 krajach Europy. W pozostałych płytka tylko odbiera.

### 🔒 Połączenie i bezpieczeństwo

- **Własna sieć Wi-Fi albo Twoja domowa.** Panel otworzysz pod `http://multimesh.local` lub przez `https://` z certyfikatem płytki.
- **WPA2/WPA3** z hasłem od 12 znaków. Płytka może je za Ciebie wylosować.
- **PIN panelu** z coraz dłuższą przerwą po błędnych próbach.
- **Kopia i przywracanie kluczy** oraz reset fabryczny, który wymazuje klucze i hasła.
- **Aktualizacja z pliku.** Jeśli nowa wersja nie wystartuje poprawnie, wróci poprzednia.
- **Bluetooth LE** z szyfrowanym parowaniem, dla przyszłej aplikacji na telefon. [Protokół →](docs/bluetooth.pl.md)

## Jak działa jedno radio w dwóch sieciach?

Układ LR2021 odbiera fragment pasma o szerokości 500 kHz. ESP32-S3 analizuje te same próbki równolegle dla obu sieci. **Wayven nie przekazuje wiadomości między sieciami.** Gdy radio nadaje, na chwilę przerywa odbiór.

![Sygnały Meshtastic i MeshCore trafiają do jednego odbiornika LR2021. ESP32-S3 udostępnia panel przez Wi-Fi.](assets/receiver.svg)

<details>
<summary><strong>Tak to wygląda w eterze</strong> · ruch i widmo zapisane na prototypie</summary>

Na wykresie ruchu widać, kiedy każda z sieci była aktywna. Wykres wodospadowy pokazuje, na których częstotliwościach pojawiały się sygnały.

<p align="center">
  <a href="assets/traffic.jpg"><img src="assets/traffic.jpg" width="69%" alt="Ruch w obu sieciach, zajętość pasma i poziom szumu"></a>
  <a href="assets/spectrum.webp"><img src="assets/spectrum.webp" width="25%" alt="Widmo z zaznaczonymi kanałami i wykres wodospadowy"></a>
</p>

</details>

## Pierwsze uruchomienie

1. **Sprawdź sprzęt.** Potrzebujesz płytki **Waveshare ESP32-S3-Zero** (4 MB flash, 2 MB quad PSRAM) z modułem **Core2021-HF** (LR2021, ROM 1.24). Odłącz zasilanie i sprawdź [połączenia oraz antenę](docs/hardware.pl.md).
2. **Wgraj firmware.** Zrób kopię danych i przeczytaj [instrukcję instalacji](INSTALL.md#polski). Na komputerze otwórz [instalator USB](https://multimesh.info/pl/flasher.html) lub [skompiluj kod źródłowy](INSTALL.md#from-source--ze-źródeł).
3. **Połącz telefon.** W zaufanym miejscu dołącz do otwartej sieci Wi-Fi `Wayven Multi Mesh XXXX` i otwórz `http://192.168.4.1`. Wybierz nazwę, kraj i hasło Wi-Fi, a potem ustaw w ustawieniach PIN panelu.

<details>
<summary><strong>Zobacz 4 kroki konfiguracji</strong> · 14 s</summary>

<p align="center">
  <img src="assets/first-start-pl.gif" width="320" alt="Wybór nazwy i kraju, losowanie hasła Wi-Fi i zapis konfiguracji">
</p>

</details>

## Wyniki testów

| Na płytce | Wynik |
| --- | ---: |
| MeshCore · 76 minut prawdziwego ruchu obok drugiego odbiornika | **174 ze 175** |
| Meshtastic · te same 76 minut | **441 z 441** |
| Sieci w okolicy · dziewięć profili, pakiety testowe | **26 z 26** |
| Prywatne wiadomości ShortSlow do RAK4631 · 190 bajtów · 0.1.1-rc.2 | **50 z 50** |
| Prywatne wiadomości LongFast z ponawianiem · 110 bajtów · 0.1.1-rc.2 | **8 z 8** |

Na komputerze odtworzyliśmy prawdziwą falę spamu nagraną z eteru. Filtr ukrył **111 ze 111** wiadomości ze spamem i przez pomyłkę jedną z 1199 pozostałych.

[Pełne wyniki, testy zapisu i otwarte pytania →](docs/tests.pl.md)

### Co warto wiedzieć na start

- **To prototyp.** Zasięg w terenie wciąż wymaga pomiarów i zdarzają się przerwy w odbiorze. W sytuacji alarmowej na nim nie polegaj.
- **Płytka nie przekazuje dalej cudzych wiadomości**, także między sieciami.
- **W LongFast tekst może mieć do 110 bajtów.** Część wiadomości wymaga drugiej próby.
- **LongModerate, LongSlow, NarrowFast i NarrowSlow** sprawdziliśmy na razie tylko sztucznymi pakietami.
- **Kto podszywa się pod znaną osobę** i pisze zwykłe wiadomości, może ominąć filtr antyspamowy.

## Wesprzyj Wayven Multi Mesh

**„Jesteśmy w schronisku. Zamówić Ci herbatę?”** Dziś taką wiadomość z Meshtastic lub MeshCore przeczytasz w przeglądarce. Chcemy, żeby następnym razem telefon mógł zostać w plecaku.

**W czym pomoże Twoja wpłata?**

- **Samodzielne urządzenie z ekranem E Ink.** Planujemy połączyć radio i wyświetlacz w jednej obudowie i zabrać gotowy prototyp na szlak.
- **Rozwój oprogramowania.** Pracujemy nad tym, żeby więcej wiadomości docierało za pierwszym razem, także przy dużym ruchu w obu sieciach.
- **Testy w terenie.** Porównamy anteny i moduły radiowe na tych samych trasach, żeby sprawdzić, jaki zasięg można uzyskać w lesie i w górach.

<p align="center">
  <a href="https://buymeacoffee.com/wayvenmultimesh?utm_source=github&amp;utm_medium=referral&amp;utm_campaign=support&amp;utm_content=readme_pl"><img src="assets/buy-me-a-coffee.svg" width="240" alt="Postaw nam kawę przez Buy Me a Coffee"></a>
  <a href="https://patronite.pl/about-it"><img src="assets/patronite.svg" width="240" alt="Wspieraj projekt na Patronite"></a>
</p>

**Znasz dobrą trasę do testów?** [Napisz do nas](mailto:kontakt@multimesh.pl). Wystarczy krótki opis terenu i sprzętu, np. „dwa zalesione grzbiety oddalone o 3 km, dwie anteny 868 MHz”. Pomiń dokładne współrzędne i identyfikatory węzłów.

[Zgłoś błąd](https://github.com/ShamanFirst/Wayven-Multi-Mesh/issues/new?template=01-feedback.yml) · [Podziel się pomysłem](https://github.com/ShamanFirst/Wayven-Multi-Mesh/issues/new?template=02-idea.yml) · [Zgłoś poufnie problem z bezpieczeństwem](SECURITY.md#polski)

---

Kod możesz kompilować i zmieniać na [prywatny, niekomercyjny użytek](LICENSE). [Licencje komponentów](THIRD_PARTY.md) · [Noty autorów](NOTICES.txt)

Wayven Multi Mesh to niezależny projekt [about_IT](https://about-it.pl/), bez powiązań z zespołami Meshtastic i MeshCore. [Meshtastic® jest zarejestrowanym znakiem towarowym Meshtastic LLC](https://meshtastic.org/docs/legal/licensing-and-trademark/).
