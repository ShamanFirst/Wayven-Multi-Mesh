[← Wayven Multi Mesh](../README.pl.md) · [English](tests.md) · [Sprzęt](hardware.pl.md)

# Dziennik testów sprzętowych

## 18 grudnia 2026 · Wayven Multi Mesh 0.1.1-rc.1

Na jednym zestawie ESP32-S3-Zero z Core2021-HF uruchomiliśmy lokalną kopię instalatora strony w Chrome przez Web Serial. Chrome porównał sumy SHA-256 czterech pobranych plików. ESP32 sprawdził zawartość flash wbudowanym poleceniem MD5. Niezależny odczyt przez USB potwierdził zgodność każdego bajtu i sum SHA-256. Po restarcie API urządzenia zwróciło właściwą wersję i identyfikator kompilacji.

Do [nagrania konfiguratora](../assets/first-start-en.gif) wykonaliśmy kopię i tymczasowo wyczyściliśmy partycje użytkownika. To osobna czynność poza instalatorem. Przeglądarka korzystała z lokalnego pośrednika łączącego się z płytką przez Wi-Fi. Wszystkie trzy żądania zapisu ustawień otrzymały odpowiedź HTTP 200. Podczas konfiguracji nie zaobserwowaliśmy żądań zewnętrznych. Przywróciliśmy ustawienia, węzły i wiadomości oraz porównaliśmy je bajt po bajcie przed restartem. W GIF-ie uzupełniliśmy logo o pełną nazwę projektu. Próba nie obejmowała ponownego łączenia z tymczasowym hasłem, OTA ani zasięgu radiowego.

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

Liczby opisują operacje w trakcie symulacji. Nie określają pojemności pamięci płytki, prędkości zapisu ani trwałości flash.

## Co jeszcze sprawdzamy

- **Przerwy w odbiorze.** W osobnej sesji po 8 godz. i 18 min pracy urządzenie odnotowało 50 wznowień strumienia radiowego. W jednym z okien pomiarowych suma przerw w kategorii „inne” wyniosła około 10,2 s. Badamy przyczynę. Liczniki zapisu wskazały zero błędów i zero utraconych wiadomości. Pakiety pominięte przed dekodowaniem nie trafiają do tych liczników.
- **Udostępnianie pozycji.** Safari na iPhonie 15 przekazało pozycję do lokalnego panelu. Odbiór na drugim urządzeniu po automatycznej wysyłce wymaga jeszcze próby z fikcyjnymi współrzędnymi.
- **Próby terenowe.** Planujemy sprawdzić odbiór pakietu LongFast z eteru, przeprowadzić powtarzalne próby dostarczania wiadomości MeshCore i porównać wyniki na znanych odległościach.
