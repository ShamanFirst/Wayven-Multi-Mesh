[![Wayven Multi Mesh — nocna panorama Karpat z połączeniami radiowymi](assets/wayven-multi-mesh.webp)](https://multimesh.info/pl/)

<p align="center">
  <a href="README.md">English</a> · <strong>Polski</strong>
  &nbsp; | &nbsp;
  <a href="https://multimesh.info/pl/">Strona projektu</a> &emsp;
  <a href="#pierwsze-uruchomienie">Instalacja</a> ·
  <a href="docs/hardware.pl.md">Sprzęt</a> ·
  <a href="docs/tests.pl.md">Pomiary</a>
  <a href="#wesprzyj-wayven-multi-mesh"><strong>♡ Wesprzyj</strong></a>
</p>

<h1 align="center">Dwie sieci mesh. Jedno radio.</h1>

<p align="center">
  <strong>Wayven Multi Mesh</strong> (w skrócie MultiMesh) odbiera jednocześnie wiadomości z <a href="https://meshtastic.org/">Meshtastic®</a> i <a href="https://meshcore.io/">MeshCore</a>.<br>
  Połącz telefon z płytką przez Wi-Fi. Czat działa w przeglądarce, bez internetu i instalowania aplikacji.
</p>

<p align="center">
  <a href="https://github.com/ShamanFirst/Wayven-Multi-Mesh/releases/tag/v0.1.1-rc.2"><strong>↓ Pobierz v0.1.1-rc.2</strong></a>
  · Wersja testowa &emsp; <a href="RELEASE.md#polski">Co nowego?</a> · <a href="LICENSE">Licencja</a>
</p>

<p align="center">
  <a href="assets/two-profiles.webp"><img src="assets/two-profiles.webp" width="680" alt="Panel czatu z osobnymi listami kanałów ShortSlow i LongFast oraz zakładką MeshCore"></a><br>
  <sub>ShortSlow i LongFast w jednym oknie · Przykładowe rozmowy · Panel w 9 językach</sub>
</p>

## Pierwsze uruchomienie

> **Masz wersję 0.1.1-rc.1?** [Zaktualizuj ją z pliku w panelu](INSTALL.md#polski). Wersja 0.1.1-rc.2 przywraca odbiór LongFast.

1. **Sprawdź sprzęt.** Potrzebujesz płytki **Waveshare ESP32-S3-Zero** (4 MB flash, 2 MB quad PSRAM) z modułem **Core2021-HF** (LR2021, ROM 1.24). Odłącz zasilanie i sprawdź [połączenia oraz antenę](docs/hardware.pl.md).
2. **Wgraj firmware.** Zrób kopię danych i przeczytaj [instrukcję instalacji](INSTALL.md#polski). Na komputerze otwórz [instalator USB](https://multimesh.info/pl/flasher.html) lub [skompiluj kod źródłowy](INSTALL.md#from-source--ze-źródeł).
3. **Połącz telefon.** W zaufanym miejscu dołącz do otwartej sieci Wi-Fi `Wayven Multi Mesh XXXX` i otwórz `http://192.168.4.1`. Od razu ustaw hasło Wi-Fi i PIN panelu. Przed nadawaniem wybierz właściwy kraj.

<details>
<summary><strong>Zobacz 4 kroki konfiguracji</strong> · 12 s, po angielsku</summary>

<p align="center">
  <img src="assets/first-start-en.gif" width="360" alt="Wybór nazwy i kraju, ustawienie hasła Wi-Fi i zapis konfiguracji">
</p>

</details>

## Jak działa jedno radio w dwóch sieciach?

Układ LR2021 odbiera fragment pasma o szerokości 500 kHz. ESP32-S3 analizuje te same próbki równolegle dla obu sieci. **Wayven nie przekazuje wiadomości między sieciami.** Gdy radio nadaje, na chwilę przerywa odbiór.

![Sygnały Meshtastic i MeshCore trafiają do jednego odbiornika LR2021. ESP32-S3 udostępnia panel przez Wi-Fi.](assets/receiver.svg)

- **Dwa profile Meshtastic.** Możesz śledzić lokalną grupę na ShortSlow i znajomych w trasie na LongFast. Każdy profil ma własną listę kanałów. MeshCore działa równolegle.
- **Prywatne rozmowy.** Odpowiadaj na wiadomości i dodawaj reakcje. Jeśli zabraknie potwierdzenia, płytka ponowi wysyłkę. Historia rozmów przetrwa odłączenie zasilania.
- **Podgląd sygnału.** Sprawdź [siłę sygnału i stosunek sygnału do szumu](assets/signal.webp). W trybie Nerd zobaczysz też liczbę przeskoków, typy pakietów i kalkulator czasu nadawania.

<details>
<summary><strong>Ruch w obu sieciach i widmo radiowe</strong> · zrzuty z polskiego panelu</summary>

Na wykresie ruchu widać, kiedy każda z sieci była aktywna. Wykres wodospadowy pokazuje, na których częstotliwościach pojawiały się sygnały.

<p align="center">
  <a href="assets/traffic.jpg"><img src="assets/traffic.jpg" width="69%" alt="Ruch w obu sieciach, zajętość pasma i poziom szumu"></a>
  <a href="assets/spectrum.webp"><img src="assets/spectrum.webp" width="25%" alt="Widmo z zaznaczonymi kanałami i wykres wodospadowy"></a>
</p>

</details>

## Wyniki testów

W testach wersji **0.1.1-rc.2** wymienialiśmy wiadomości prywatne z pobliskim węzłem RAK4631 we wszystkich pięciu profilach Meshtastic. W sieci MeshCore dwa prototypy potwierdziły odbiór wiadomości w obu kierunkach.

| Próba w sieci Meshtastic | Dostarczono |
| --- | ---: |
| ShortSlow · 190 bajtów | **50 z 50** |
| LongFast · 110 bajtów · 22 dBm · jedna próba | **21 z 25** |
| LongFast · 110 bajtów · 22 dBm · automatyczne ponawianie | **8 z 8** |

W LongFast możesz wysłać do **110 bajtów** tekstu. Przy dużym ruchu jednoczesny odbiór MediumSlow i LongFast może prowadzić do utraty pakietów. Zasięg w terenie wciąż wymaga pomiarów. W sytuacji alarmowej nie polegaj na prototypie.

<details>
<summary><strong>Wcześniejsze pomiary</strong> · 12 godzin odbioru i 6 potwierdzeń w wersji 0.1.0</summary>

W ciągu 12 godzin prototyp odebrał **3 658 pakietów Meshtastic** i **1 761 pakietów MeshCore**. Liczniki obejmują też ruch poza czatem.

W osobnej próbie z bliska wszystkie sześć szyfrowanych wiadomości i reakcji w profilu ShortSlow dotarło z potwierdzeniem. Każda pojawiła się w historii raz. Mediana czasu do potwierdzenia wyniosła **920 ms** razem z odczytem przez USB.

![Czasy do potwierdzenia. Do RAK4631 kolejno 886, 1170 i 1612 ms, w drugą stronę 813, 831 i 954 ms.](assets/ack.svg)

</details>

[Pełne wyniki, testy zapisu i otwarte pytania →](docs/tests.pl.md)

## Wesprzyj Wayven Multi Mesh

**„Jesteśmy w schronisku. Zamówić Ci herbatę?”** Dziś taką wiadomość z Meshtastic lub MeshCore przeczytasz w przeglądarce. Chcemy, żeby następnym razem telefon mógł zostać w plecaku.

**W czym pomoże Twoja wpłata?**

- **Samodzielne urządzenie z ekranem E Ink.** Planujemy połączyć radio i wyświetlacz w jednej obudowie i zabrać gotowy prototyp na szlak.
- **Rozwój oprogramowania.** Pracujemy nad tym, żeby więcej wiadomości docierało za pierwszym razem, także przy dużym ruchu w obu sieciach.
- **Testy w terenie.** Porównamy anteny i moduły radiowe na tych samych trasach, żeby sprawdzić, jaki zasięg można uzyskać w lesie i w górach.

<p align="center">
  <a href="https://buymeacoffee.com/wayvenmultimesh"><img src="assets/buy-me-a-coffee.svg" width="240" alt="Postaw nam kawę przez Buy Me a Coffee"></a>
  <a href="https://patronite.pl/about-it"><img src="assets/patronite.svg" width="240" alt="Wspieraj projekt na Patronite"></a>
</p>

**Znasz dobrą trasę do testów?** [Napisz do nas](mailto:kontakt@multimesh.pl). Wystarczy krótki opis terenu i sprzętu, np. „dwa zalesione grzbiety oddalone o 3 km, dwie anteny 868 MHz”. Pomiń dokładne współrzędne i identyfikatory węzłów.

[Zgłoś błąd](https://github.com/ShamanFirst/Wayven-Multi-Mesh/issues/new?template=01-feedback.yml) · [Podziel się pomysłem](https://github.com/ShamanFirst/Wayven-Multi-Mesh/issues/new?template=02-idea.yml) · [Zgłoś poufnie problem z bezpieczeństwem](SECURITY.md#polski)

---

Kod możesz kompilować i zmieniać na [prywatny, niekomercyjny użytek](LICENSE). [Licencje komponentów](THIRD_PARTY.md) · [Noty autorów](NOTICES.txt)

Wayven Multi Mesh to niezależny projekt [about_IT](https://about-it.pl/), bez powiązań z zespołami Meshtastic i MeshCore. [Meshtastic® jest zarejestrowanym znakiem towarowym Meshtastic LLC](https://meshtastic.org/docs/legal/licensing-and-trademark/).
