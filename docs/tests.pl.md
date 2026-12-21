[← Wayven Multi Mesh](../README.pl.md) · [English](tests.md) · [Sprzęt](hardware.pl.md)

# Dziennik testów sprzętowych

## 20 grudnia 2026 · Wayven Multi Mesh 0.1.1-rc.2

**Jeden zestaw ESP32-S3-Zero z Core2021-HF, ROM 1.24.** Wersja testowa dodawała sztuczne pakiety LoRa do próbek odbieranych przez radio. W tej części niczego nie nadawaliśmy. Wyniki pokazują, czy dekodery nadążają. Nie mówią nic o zasięgu.

| Profile Meshtastic | Odczytane |
| --- | ---: |
| Wszystkie pięć profili osobno i dziesięć par, 25 serii po sześć pakietów | 148 ze 150 |
| ShortSlow + LongFast, próba powtórzona | 20 z 20 |
| **MediumSlow + LongFast, próba powtórzona pod obciążeniem** | **31 z 40** |

Z dekoderem z wersji 0.1.1-rc.1 przeszło 0 z 16 pakietów LongFast.

**Prawdziwy ruch, 572 sekundy** przy jednoczesnym dekodowaniu ShortSlow, LongFast i MeshCore: 31 poprawnych pakietów ShortSlow i 34 MeshCore, żadnego uszkodzonego, bez utraty próbek. W tym czasie nikt w okolicy nie nadawał w LongFast.

Na komputerze wszystkie dwadzieścia uporządkowanych par profili dekodowało się razem z MeshCore w tej samej chwili. Czułość różni się od poprzedniego dekodera o około 0,1 dB, przy 400 pakietach na każdy punkt.

### Wiadomości z innymi urządzeniami

Wersja testowa wymieniała wiadomości prywatne z RAK WisBlock RAK4631 z Meshtastic, z bliska. Na kanał publiczny niczego nie wysyłaliśmy. LongFast i pozostałe trzy profile działały jako drugi profil obok ShortSlow.

| Próba | Dostarczone |
| --- | ---: |
| ShortSlow, 190 bajtów | 50 z 50 |
| ShortFast, MediumFast i MediumSlow: teksty, odpowiedzi, reakcje, 190 bajtów, w obie strony | 24 z 24 |
| LongFast: teksty, odpowiedzi i reakcje, w obie strony | 16 z 17 |
| LongFast, 110 bajtów przy 22 dBm, jedno nadanie | 21 z 25 |
| LongFast, 110 bajtów przy 22 dBm, z automatycznym ponawianiem | 8 z 8 |
| **LongFast, 190 bajtów przy 22 dBm po przerwie, jedno nadanie** | **0 z 6** |

Ostatni wiersz wyjaśnia, dlaczego w LongFast tekst może mieć najwyżej 110 bajtów. Przy 8 dBm te same długie wiadomości doszły 6 z 6 razy. Prawdopodobna przyczyna to kwarc modułu radiowego: jego częstotliwość zmienia się, gdy moduł nagrzewa się podczas nadawania, a LongFast znosi takie zmiany najsłabiej.

**MeshCore:** ogłoszenia i wiadomości prywatne przeszły w obie strony między płytką a naszym drugim prototypem, z potwierdzeniami. Jedna wiadomość wymagała ponowienia.

**48 minut odbioru** z ShortSlow, LongFast i MeshCore: 284 poprawne pakiety ShortSlow i 110 MeshCore, jeden uszkodzony. Strumień radiowy wznowił się raz, przerwa trwała 0,13 sekundy.

**Zabezpieczenia i aktualizacja:** bez PIN-u eksport kluczy i aktualizacja są odrzucane. Urządzenie odrzuca też zły PIN, żądania z obcych stron i fałszywą sesję, a pięć błędnych prób blokuje logowanie. Aktualizacja z pliku uruchomiła się z drugiego slotu. Restart w ciągu pierwszej minuty przywrócił poprzednią wersję. Po minucie nowa wersja zostawała. Plik, który nie jest programem, został odrzucony.

## 18 grudnia 2026 · Wayven Multi Mesh 0.1.1-rc.1

Na jednym zestawie ESP32-S3-Zero z Core2021-HF uruchomiliśmy lokalną kopię instalatora strony w Chrome przez Web Serial. Chrome porównał sumy SHA-256 czterech pobranych plików. ESP32 sprawdził zawartość flash wbudowanym poleceniem MD5. Niezależny odczyt przez USB potwierdził zgodność każdego bajtu i sum SHA-256. Po restarcie API urządzenia zwróciło właściwą wersję i identyfikator kompilacji.

## Wcześniejsze pomiary radiowe

**17 grudnia 2026 · Wayven Multi Mesh 0.1.0 · ESP32-S3-Zero + Core2021-HF**

## Prywatne wiadomości Meshtastic

Oba urządzenia znajdowały się blisko siebie i były podłączone przez USB do tego samego komputera. Drugim węzłem był RAK WisBlock RAK4631 z Meshtastic 2.7.26. Oba pracowały w profilu ShortSlow. Wi-Fi prototypu było wyłączone. Przed próbą sprawdziliśmy zgodność kluczy publicznych. Wszystkie wiadomości testowe miały jednego adresata. Na kanał publiczny niczego nie wysyłaliśmy.

| Próba i nadawca | ACK |
| --- | ---: |
| **1 · Wayven Multi Mesh** <br>Krótki tekst | 886 ms |
| **2 · RAK4631** <br>Odpowiedź na 1 | 813 ms |
| **3 · Wayven Multi Mesh** <br>Polskie znaki i emoji | 1 170 ms |
| **4 · RAK4631** <br>Reakcja na 3 | 831 ms |
| **5 · RAK4631** <br>Polskie znaki i emoji | 954 ms |
| **6 · Wayven Multi Mesh** <br>Reakcja na 5 | 1 612 ms |

**6/6 potwierdzeń · mediana 920 ms · 0 duplikatów** w historii prototypu. Sprawdziliśmy przypisanie odpowiedzi i reakcji. Mierzyliśmy czas od zlecenia wysyłki do odczytu potwierdzenia (ACK) na komputerze, łącznie z obsługą USB i odpytywaniem urządzeń. Próba dotyczyła tylko Meshtastic. Jest zbyt mała, żeby ocenić zasięg lub niezawodność w terenie.

## Odbiór i zapis na sprzęcie

| Próba | Wynik |
| --- | --- |
| Osobna seria odbioru przez 12 godzin | 3 658 poprawnych pakietów Meshtastic i 1 761 MeshCore |
| Pięć minut z wyłączonym Wi-Fi | 45 poprawnych pakietów Meshtastic i 7 MeshCore w trakcie 151 odczytów |
| Widmo pod obciążeniem | 660 udanych odczytów widma przez USB w ciągu siedmiu minut pomiarów |
| Twarde resety we wcześniejszej próbie | Po ponownym uruchomieniu dostępne było 57 z 57 wiadomości |

Liczniki pakietów obejmują również ruch poza czatem. Nie znamy łącznej liczby transmisji w pobliżu, więc z samego odbioru nie da się wyliczyć skuteczności dostarczania wiadomości.

## Syntetyczne testy zapisu na komputerze

- **27 041 zapisów wiadomości** oraz **61 ponownych inicjalizacji** w teście pamięci wiadomości.
- **1 631 symulowanych zaników zasilania** w osobnym teście odzyskiwania dziennika.

Oba testy powtórzyliśmy dla 0.1.1-rc.2. Przeszły.

Liczby opisują operacje w trakcie symulacji. Nie określają pojemności pamięci płytki, prędkości zapisu ani trwałości flash.

## Co jeszcze sprawdzamy

- **Przerwy w odbiorze.** W osobnej sesji po 8 godz. i 18 min pracy urządzenie odnotowało 50 wznowień strumienia radiowego. W jednym z okien pomiarowych suma przerw w kategorii „inne” wyniosła około 10,2 s. Badamy przyczynę. Liczniki zapisu wskazały zero błędów i zero utraconych wiadomości. Pakiety pominięte przed dekodowaniem nie trafiają do tych liczników.
- **Udostępnianie pozycji.** Safari na iPhonie 15 przekazało pozycję do lokalnego panelu. Odbiór na drugim urządzeniu po automatycznej wysyłce wymaga jeszcze próby z fikcyjnymi współrzędnymi.
- **LongFast za pierwszym razem.** Szukamy przyczyny pojedynczych nadań, które przepadają.
- **Próby terenowe.** Planujemy powtarzalne próby dostarczania wiadomości MeshCore, porównanie wyników na znanych odległościach i wielogodzinną pracę.
