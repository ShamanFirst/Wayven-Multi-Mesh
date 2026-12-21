![Wayven Multi Mesh — nocna panorama Karpat z połączeniami radiowymi](assets/wayven-multi-mesh.webp)

<p align="center">
  <a href="README.md">English</a> · <strong>Polski</strong> · <a href="#pierwsze-uruchomienie">Zobacz konfigurator</a> · <a href="docs/hardware.pl.md">Sprzęt</a> · <a href="docs/tests.pl.md">Pomiary</a>
</p>

# Dwie sieci mesh. Jedno radio.

**Wayven Multi Mesh** pozwala jednocześnie śledzić rozmowy w sieciach [Meshtastic®](https://meshtastic.org/) i [MeshCore](https://meshcore.io/). Łączysz telefon z płytką przez Wi-Fi, otwierasz przeglądarkę i wybierasz, w której sieci chcesz odpowiedzieć. Wiadomości działają bez internetu i bez instalowania aplikacji.

**[0.1.1-rc.2 · Wydanie przedpremierowe](RELEASE.md#polski)** · [Instalacja i kompilacja](INSTALL.md#polski) · [Licencja](LICENSE)

## Pierwsze uruchomienie

<p align="center">
  <a href="assets/first-start-en.gif"><img src="assets/first-start-en.gif" width="520" alt="Wybierz nazwę, wskaż kraj, ustaw hasło Wi-Fi i zapisz ustawienia."></a><br>
  <sub>Konfigurator w języku angielskim · 4 kroki · 12 s</sub>
</p>

Kod możesz czytać, kompilować i zmieniać na własny użytek prywatny i niekomercyjny. Wersja 0.1.1-rc.2 działa na naszej płytce ESP32-S3-Zero i wymieniała wiadomości z innymi urządzeniami w obu sieciach. **Naprawiliśmy w niej odbiór LongFast. Jeśli masz 0.1.1-rc.1, [zaktualizuj program](INSTALL.md#polski).** Próba 12-godzinna i sześć prób opisanych niżej dotyczą prototypu 0.1.0.

![Sygnały Meshtastic i MeshCore odbiera jeden układ LR2021. ESP32-S3 dekoduje oba strumienie i udostępnia panel przez Wi-Fi.](assets/receiver.svg)

LR2021 odbiera fragment pasma o szerokości 500 kHz. Dekodery na ESP32-S3 analizują te same próbki równolegle. Każda rozmowa pozostaje w swojej sieci. Na czas nadawania radio przerywa odbiór.

## Dwa profile Meshtastic naraz

W Twoim mieście używa się ShortSlow, a przyjezdni mają LongFast? Wybierz w ustawieniach drugi profil i śledź oba, obok MeshCore. Każdy profil ma w czacie własne kanały. Drugi jest nieobowiązkowy.

<p align="center">
  <a href="assets/two-profiles.webp"><img src="assets/two-profiles.webp" width="88%" alt="Czat z osobnymi listami kanałów dla ShortSlow i LongFast. Rozmowy prywatne mają nazwę swojego profilu."></a><br>
  <sub>Panel 0.1.1-rc.2 po angielsku, dane przykładowe</sub>
</p>

[Które pary sprawdziliśmy i z jakim wynikiem →](docs/tests.pl.md)

## Co słychać w eterze

Podczas 12-godzinnej próby płytka odebrała **3 658 pakietów Meshtastic** i **1 761 pakietów MeshCore**. Na wykresie ruchu widać, kiedy każda z sieci była aktywna. Na wykresie wodospadowym można odczytać, na których częstotliwościach pojawiały się sygnały.

<p align="center">
  <a href="assets/traffic.jpg"><img src="assets/traffic.jpg" width="69%" alt="Liczba pakietów, zajętość eteru i poziom szumu w obu sieciach"></a>
  <a href="assets/spectrum.webp"><img src="assets/spectrum.webp" width="25%" alt="Widmo z zaznaczonymi kanałami oraz wykres wodospadowy"></a>
</p>

*Zrzuty z polskiej wersji panelu prototypu. Kliknij obraz, żeby zobaczyć szczegóły. Panel obsługuje dziewięć języków.*

- **Rozmawiaj prywatnie**, odpowiadaj na wybrane wiadomości i dodawaj reakcje. Prywatna wiadomość bez potwierdzenia sama idzie ponownie.
- **Sprawdzaj odbiór** na podstawie [siły sygnału, stosunku sygnału do szumu i czasu nadawania](assets/signal.webp).
- **Zajrzyj głębiej** w trybie Nerd: rodzaje pakietów, najaktywniejsi nadawcy, przeskoki, zapas sygnału i kalkulator czasu nadawania.
- **Zachowaj historię rozmów** po odłączeniu zasilania. Kiedy pamięć się zapełni, najstarsze wpisy ustępują miejsca nowym.

## Sześć prób, sześć potwierdzeń

Do próby użyliśmy prototypu i płytki RAK WisBlock RAK4631 z Meshtastic 2.7.26. Otrzymaliśmy potwierdzenia wszystkich sześciu szyfrowanych wiadomości i reakcji. Każda pojawiła się w historii Wayven Multi Mesh dokładnie raz.

![Czasy do potwierdzenia przez USB. Do RAK4631 kolejno 886, 1170 i 1612 ms, w drugą stronę 813, 831 i 954 ms.](assets/ack.svg)

**Mediana dla sześciu prób wyniosła 920 ms.** Pomiar obejmuje odczyt przez USB. Urządzenia pracowały w profilu ShortSlow i znajdowały się blisko siebie. [Zobacz wyniki sześciu prób, testy zapisu i otwarte pytania →](docs/tests.pl.md)

## Z czego składa się prototyp

Połączyliśmy **Waveshare ESP32-S3-Zero**, moduł **Core2021-HF** i antenę 868 MHz. W [opisie sprzętu](docs/hardware.pl.md) znajdziesz dziewięć połączeń oraz wskazówkę, jak odróżnić BOOT od RESET.

Planujemy sprawdzić zasięg w terenie, porównać anteny i potwierdzić na drugim urządzeniu odbiór pozycji udostępnionej z telefonu. Badamy również sporadyczne przerwy w odbiorze.

## Dołącz do testów

Znasz dobre miejsce do porównania zasięgu? Opisz teren i sprzęt, z którym możesz przyjechać. Wystarczy informacja w rodzaju „dwa zalesione grzbiety oddalone o 3 km”. Zachowaj dla siebie dokładne współrzędne i identyfikatory węzłów.

**[Zaproponuj test](mailto:kontakt@multimesh.pl)** · **[Postaw nam kawę](https://buymeacoffee.com/wayvenmultimesh)** · **[Zgłoś poufnie problem z bezpieczeństwem](SECURITY.md#polski)**

Wsparcie pomaga nam porównywać moduły radiowe i anteny na tych samych trasach. Błędy i pomysły możesz opisać w zakładce Issues.

---

Wayven Multi Mesh jest niezależnym projektem. Nie jest powiązany z zespołami Meshtastic ani MeshCore. [Meshtastic® jest zarejestrowanym znakiem towarowym Meshtastic LLC](https://meshtastic.org/docs/legal/licensing-and-trademark/).

**Wayven Multi Mesh** · powered by [about_IT](https://about-it.pl/) 2026
