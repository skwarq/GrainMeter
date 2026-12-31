# Zmiany

Co wnosi każda wersja oprogramowania GrainMeter. Urządzenie samo tylko
informuje o nowej wersji; instalacja jest zawsze decyzją użytkownika
(portal → Aktualizacja → Zainstaluj).

## 0.5.1

2026-12-31

- Aktualizacja przy słabym Wi-Fi: urządzenie ma 8 minut na pobranie obrazu
  (było 2,5), a portal czeka na instalację do 10 minut.
- Przekroczenie czasu pobierania jest zgłaszane jako „took too long”, a nie
  jako błędna suma SHA-256.
- Nowy skrypt `frontend/scripts/remote-update.mjs`: aktualizacja śpiącego
  urządzenia przez internet, bez pilnowania momentu wybudzenia.

## 0.5.0

2026-12-31

- Powiadomienie „miernik milczy” przez ntfy (`alarm_silent_h`, domyślnie 12 h,
  0 wyłącza). Wiadomość czeka na serwerze ntfy, a miernik przesuwa ją przy
  kontakcie, więc przychodzi także po rozładowaniu baterii lub utracie Wi-Fi.
- Dashboard: szacunkowa ilość zboża w m³ i tonach. Średnicę silosu i gęstość
  zboża można zmienić w ustawieniach strony.
- Dashboard: trend, czyli zmiana średniej dobowej każdego punktu w ciągu
  tygodnia (przy krótszej historii od 3 dni).

## 0.4.9

2026-12-30

- Alarm wzrostu: awaria czujnika nie zasłania już grzania w innym punkcie, a
  brak danych do porównania nie kończy trwającego alarmu. Gdy alarm trzyma już
  tylko punkt bez danych, nowy grzejący się punkt daje osobne powiadomienie.
- Mniej fałszywych alarmów przy powierzchni zboża i przy nagłym ociepleniu po
  pochmurnych dniach: poziom zboża bierze pod uwagę kilka ostatnich dni, a od
  wzrostu odejmowana jest większa ze zmian powietrza (teraz i pół doby temu).
- Średnia dobowa wymaga 22 godzin danych. Przestawiony wstecz zegar nie
  zniekształca średnich.
- Dashboard: poziom zboża na rysunku jest najwyżej sprzed 7 dni.
- Zastępuje wersję 0.4.8, która nie została opublikowana do instalacji.

## 0.4.8

2026-12-30

- Alarm wzrostu temperatury (`alarm_rise_c`) nie reaguje już na słońce i
  pogodę: porównuje średnie dobowe zamiast dwóch pojedynczych odczytów, a gdy
  z danych widać poziom zboża, od wzrostu punktów nad zbożem i na jego
  powierzchni odejmuje wzrost powietrza u góry silosu. Pierwsza ocena jest po
  ok. 2 dobach historii.
- Powiadomienie o wzroście podaje punkt, wzrost średniej dobowej i obecną
  temperaturę.
- Dashboard: orientacyjny poziom zboża na rysunku silosu, bez wpisywania
  czegokolwiek.
- Dashboard i portal: ostrzeżenia o samozagrzewaniu działają według tych
  samych zasad co alarm wzrostu.

## 0.4.7

2026-12-29

- Portal: temperatura płytki (z czujnika w procesorze, przy ostatnim pomiarze)
  w kafelku Bateria i w Diagnostyce.
- Dashboard: temperatura płytki w karcie Urządzenie i na wykresie historii
  („Temp. płytki”). Idzie z każdym napięciem baterii w tym samym zbiorczym
  żądaniu, bez dodatkowej wysyłki.
- Kanał diagnostyczny: `field5` to teraz temperatura płytki [°C] zamiast
  liczby próbek w buforze (ta jest w `status` pełnego wiersza jako `buf=…`).
  Nazwę pola w ustawieniach kanału ThingSpeak trzeba zmienić samemu.

## 0.4.6

2026-12-29

- Sonda: automatyczne przypisywanie działa z oryginalną sondą STW-100. Numer
  punktu jest w bajcie TH, a TL ma wartość 1 we wszystkich czujnikach; dotąd
  rozpoznawane były tylko czujniki z TH = TL, czyli z oryginalnej sondy sam
  nr 1. Zapis TH = TL nadal działa. Istniejące przypisania się nie zmieniają.
- Oszczędność baterii: cała diagnostyka idzie jednym żądaniem co
  `diag_every_h` (domyślnie 6 godzin). Dotąd napięcie baterii wymagało
  osobnego żądania w każdym oknie. Temperatury nadal idą co godzinę.
- Siła sygnału, liczba czujników i liczniki są zapisywane w każdym oknie
  wysyłki (domyślnie co godzinę), a nie raz na 6 godzin, więc wykres sygnału
  jest gęstszy. Na dashboardzie bateria i sygnał odświeżają się teraz co
  `diag_every_h`.
- Dashboard: karta urządzenia pokazuje ostatnią znaną siłę sygnału także
  wtedy, gdy najnowszy wpis zawiera samo napięcie baterii.
- Pierwsze uruchomienie po aktualizacji czyści bufor RTC (nowy układ stanu):
  przepadają najwyżej próbki, których jeszcze nie wysłano. Od nowa liczy się
  też statystyka zużycia baterii, a sesja zdalna lub LAN, z której zlecono
  aktualizację, nie wznowi się po restarcie. Sama instalacja działa normalnie.
- Dokumentacja budowy oryginalnej sondy (`docs/stw100-onewire.md`).

## 0.4.5

2026-12-29

- Diagnostyka sondy: `measure` w konsoli oraz pomiar w `/api/status`
  i `/api/diag` pokazują surowe bajty TH/TL każdego czujnika (`th`, `tl`),
  czyli miejsce, w którym sondy STW-100 trzymają numer punktu.

## 0.4.4

2026-12-28

- Sonda: czujniki DS18B20 z numerem punktu zapisanym w bajtach TH = TL = n
  (1–8, jak w sondach do STW-100) są same przypisywane do punktu n przy
  pomiarze, a przypisanie jest zapamiętywane. Wymieniony czujnik z tym samym
  numerem przejmuje punkt, gdy poprzedniego nie ma na magistrali. Dwa czujniki
  z tym samym numerem nie są przypisywane, a błąd trafia do diagnostyki.
- `automap` (portal, konsola): zawsze skanuje magistralę, najpierw przypisuje
  po TH/TL, a pozostałe czujniki jak dotąd według kolejności ROM.
- Dokumentacja zachowania STW-100 na 1-Wire oraz narzędzia ESP32-C6: sniffer
  i emulator DS18B20.

## 0.4.3

2026-11-27

- Dashboard: karta „Wybudzenie” – „Wybudzenie o godzinie HH:MM (za N min)”,
  kolejne okna i najpóźniejszy moment na `make lan-console` albo „Wybudź”
  w portalu zdalnym; obsługa economy/critical. Dla starszego firmware
  interwały zapamiętane przy połączeniu przez portal zdalny.
- Status kanału diagnostycznego: `up`, `ms`, `lan`, `tb` z konfiguracją okien,
  konsoli LAN i TalkBack.

## 0.4.2

2026-11-26

- Więcej wolnej pamięci: kod sterownika Wi-Fi działa z flash zamiast z IRAM
  (+33 KB sterty; w trakcie TLS minimum 62 KB zamiast 29 KB, największy wolny
  blok ~2×). Obiekty tworzone przy pierwszym użyciu (przerwania MPI i AES,
  semafor lwIP) powstają przy starcie, nie w środku wolnej pamięci.
- Dashboard: bateria i sygnał Wi-Fi na dużym wykresie historii (przełącznik
  widoku Temperatury / Bateria / Sygnał Wi-Fi), ciągłe linie zamiast kropek,
  tabela „Zmiany” (temperatury, bateria, urządzenie).

## 0.4.1

2026-11-26

- Dashboard i strona zdalna mają wspólne ustawienia: zdalny dostęp (broker,
  ID urządzenia, TalkBack) wpisujesz raz – w Ustawieniach dashboardu albo w
  `remote.html`; hasła zapisują się tylko na życzenie.
- `remote.html`: przy uśpionej płytce link „Dane z ThingSpeak”.
- Link z `scripts/remote_link.py` wypełnia też ID kanałów w dashboardzie.
- Szybsze wybudzenie zdalne: po resecie jedno połączenie Wi-Fi zamiast dwóch,
  TalkBack sprawdzany od razu po synchronizacji zegara, a sprawdzanie
  aktualizacji odkładane, gdy czeka sesja – „Wybudź” + reset: ~17 s do
  połączenia zamiast ~30 s (zwykłe wybudzenie w oknie wysyłki: ok. 6 s szybciej).
- EMQX: reguły uprawnień przy loginach (Username), nie przy Client ID;
  opis zarządzania nimi przez API. Linki do dashboardu na górze README.

## 0.4.0

2026-11-26

**Zdalny dostęp przez internet (MQTT, EMQX Cloud)**

- Portal serwisowy przez MQTT: `remote.html` (także na GitHub Pages, link
  „Połączenie zdalne” w dashboardzie) – konfiguracja, status, diagnostyka,
  historia, logi i aktualizacja z dowolnego miejsca, bez otwierania portów.
- Protokół gm2: klucz z hasła serwisowego (PBKDF2), szyfrowana i podpisana
  treść żądań i odpowiedzi, podpisany status urządzenia, osobna numeracja dla
  każdej karty przeglądarki, blokada po błędnych podpisach.
- Wybudzanie przez ThingSpeak TalkBack („Wybudź”), dzienny budżet minut sesji
  (bezpiecznik baterii), przyciski „Przedłuż” i „Zakończ sesję”, limit
  bezczynności `remote_idle_min` – liczą się tylko działania użytkownika.
- Wgrywanie dowolnego pliku `.bin` przez MQTT (kawałki, SHA-256, wznawianie,
  anulowanie, raport wyniku po restarcie z wykrywaniem rollbacku).
- Historia z pamięci płytki przez MQTT (identyczna z lokalną).
- `scripts/remote_link.py`: link do strony zdalnej z wypełnionym formularzem.

**Logi**

- Podgląd logów w portalu (Diagnostyka → Logi), lokalnie i zdalnie.
- Wybór „Wysyłanie logów”: tylko podgląd w portalu (domyślnie), UDP albo
  MQTT, oraz poziom logów; `tools/mqtt_log.py` do odbioru na PC.

**Aktualizacje**

- Zaplanowane sprawdzanie manifestu **tylko informuje** o nowej wersji
  (portal; raz na wersję także ntfy/Telegram) – urządzenie nie instaluje
  się samo. Link „Co nowego” prowadzi do tego pliku.

**Bateria, czas, alarmy**

- Przewidywany czas pracy na baterii z mierzonego zużycia (mAh/dobę) w
  portalu i na dashboardzie; pojemność `batt_capacity_mah`.
- Alarmy temperatury i jej wzrostu, powiadomienia ntfy/Telegram, prognoza i
  statystyki baterii, czas z nagłówka HTTP Date.
- Zegar zachowany przez restart programowy i awarię.

**Inne**

- Konsola LAN na PC (`tools/lan_console.py`) i wybudzanie przez LAN,
  opóźniony SoftAP, okna heartbeat.
- Dynamiczne bufory TLS: sprawdzanie aktualizacji działa w trakcie sesji
  MQTT (więcej wolnej pamięci).
- Poprawki: stos konsoli LAN/USB, poprawny JSON diagnostyki, pusta kolejka
  TalkBack, jedno odpytywanie statusu w portalu, `provision.py` dla
  symulatora.

## 0.3.0

2026-11-25

- Wybór sieci Wi-Fi w portalu („Połącz i zapisz”), tryb na biurku (portal w
  sieci lokalnej, komputer na USB), captive portal w stylu WIFI_RS.
- Logi przez UDP, rozszerzona diagnostyka (sterta, zadania, ostatnia awaria).
- Dashboard bez danych w zakresie nie znika; poprawka pobierania manifestu z
  GitHuba, wydruk konsoli USB, wersja w buildzie.

## 0.2.2

2026-11-24

- Przyciski zdalnej aktualizacji w portalu (sprawdź, potem zainstaluj).
- Dashboard oznacza znaczniki czasu z przyszłości; poprawka wyjścia z
  symulatora.

## 0.2.1

2026-11-24

- Te same zmiany co 0.2.0 (tag v0.2.0 pozostał na wcześniejszym buildzie).

## 0.2.0

2026-11-24

- Lokalna historia pomiarów (tylko zmiany, stan baterii/Wi-Fi) i zakładka
  Historia w portalu; dashboard na GitHub Pages.
- Plik ustawień urządzenia i konfiguracja przez USB (`provision.py`).
- Nowa tabela partycji (partycja historii): wgraj przez USB.

## 0.1.0

2026-11-23

- Pierwsza wersja: pomiar temperatury silosu (DS18B20), wysyłka do
  ThingSpeak, portal serwisowy, symulator PC, podpisane wydania na GitHubie.
