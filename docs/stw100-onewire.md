# STW-100 i czujniki DS18B20 – wyniki dochodzenia

Dochodzenie z 2026-11-27/28: dlaczego STW-100 wykrywał nowe czujniki DS18B20, ale
pokazywał na nich 0 °C. Ramki 1-Wire nagrane analizatorem logicznym (Saleae, sigrok),
a protokół sprawdzony emulatorem czujników na ML-12, który udawał 1–32 czujniki
o dowolnych adresach, temperaturach i bajtach scratchpada.

## Najważniejsze: numer punktu siedzi w czujniku

**STW-100 przypisuje czujnik do punktu Pn na podstawie bajtów TH i TL scratchpada:
TH = TL = n.** Sprawdzone emulatorem dla n = 1…23. Oryginalna sonda ma inaczej:
numer jest w TH, a TL = 1 (niżej).

- Nowe DS18B20 mają fabrycznie TH = 0x4B, TL = 0x46. STW-100 je wykrywa (liczy w
  „sonda posiada N czujników”), ale nie przypisuje do żadnego punktu.
- Nieprzypisany punkt STW-100 odpytuje pod adresem `00 00 00 00 00 00 00 00`. Nikt nie
  odpowiada, przychodzi `FF…`, a punkt pokazuje **0 °C**.
- STW-100 nigdy nie zapisuje TH/TL (w ramkach nie ma `4E` ani `48`). W oryginalnej
  sondzie numery są zaprogramowane fabrycznie. Czujnik zastępczy trzeba zaprogramować
  samemu (niżej).
- Wartość temperatury przy pierwszym odczycie (np. 85 °C po włączeniu) nie ma wpływu na
  przypisanie. Liczą się tylko TH/TL.

GrainMeter bierze numer z TH i przypisuje czujnik automatycznie do punktu n (1…8), gdy
TL = 1 (oryginalna sonda) albo TL = TH (czujnik zaprogramowany jak niżej). Wersje 0.4.4
i 0.4.5 rozpoznawały tylko TH = TL, czyli z oryginalnej sondy sam czujnik nr 1.

## Oryginalna sonda: jak jest zrobiona

Odczytane 2026-12-29 z prawdziwej sondy 8-punktowej podłączonej do GrainMeter 0.4.5
(`measure` pokazuje TH/TL każdego czujnika).

| Cecha | Wartość |
| --- | --- |
| Czujniki | 8 × DS18B20 (rodzina 0x28) na jednej linii 1-Wire |
| Numer punktu | **TH = 1…8**, każdy numer raz |
| TL | **1 we wszystkich czujnikach** |
| Rozdzielczość | 9 bitów, czyli krok 0,5 °C |
| Czas konwersji | około 80 ms |
| Zasilanie i przewody | osobne VCC: czarny VCC, niebieski GND, czerwony DATA, zielony niepodłączony ([wiring.md](wiring.md)) |

- **Rozdzielczość** wynika z wartości co 0,5 °C i czasu konwersji (12 bitów to do 750 ms).
  Samego bajtu konfiguracji nie odczytano.
- **Kolejność adresów ROM nie ma związku z numerem.** Czujniki posortowane po ROM mają
  numery 8, 6, 4, 3, 5, 7, 2, 1, więc przypisanie w kolejności ROM daje złe punkty.
- **Temperatura też nie wskazuje kolejności.** Sąsiednie punkty różniły się o 0–0,5 °C, czyli
  o jeden krok pomiaru, i ułożenie od najzimniejszego pomyliło 4 z 8 punktów.
- **Znaczenie TL = 1** nie jest znane (może to być numer sondy). Zbadano jedną sondę.
- **Nie sprawdzono**, który koniec sondy to punkt 1.

W wersjach 0.4.4 i 0.4.5 nie używaj z tą sondą `automap`: czujniki 2–8 przypisze w kolejności
ROM. Przypisz je ręcznie: `measure` (TH pokazuje od 0.4.5), a potem dla każdego czujnika
`map <ROM> <TH> [wysokość_cm]`. Nowsze wersje przypisują je same przy pierwszym pomiarze,
ale nie zmieniają punktów, które czujniki już mają.

## Jak zaprogramować czujnik dla STW-100

Wystarczy dowolny master 1-Wire. Programuj **jeden czujnik naraz** (sam na magistrali),
wtedy można użyć Skip ROM (`CC`) zamiast adresu. Przykład dla punktu 3:

| Krok | Bajty | Uwagi |
| --- | --- | --- |
| 1. Zapis do scratchpada | reset, `CC 4E 03 03 7F` | TH = 3, TL = 3, konfiguracja 0x7F (12 bit) |
| 2. Sprawdzenie | reset, `CC BE`, odczyt 9 bajtów | bajty 2 i 3 = `03 03`, CRC poprawne |
| 3. Utrwalenie w EEPROM | reset, `CC 48`, potem ≥ 10 ms linii w stanie wysokim | przy zasilaniu pasożytniczym silny pull-up na te 10 ms |
| 4. Kontrola | odłącz zasilanie albo reset, `CC B8` (Recall), `CC BE` | bajty 2 i 3 nadal `03 03` |

Przykład zapisuje TH = TL, bo to sprawdzono na STW-100; GrainMeter rozpoznaje oba zapisy.
Zapis jak w oryginalnej sondzie (TH = n, TL = 1, 9 bitów) to `CC 4E 03 01 1F`; na czujniku
zastępczym nie był sprawdzany.

Z kilkoma czujnikami na raz: zamiast `CC` użyj `55` + 8 bajtów adresu ROM danego czujnika.
Numery w sondzie muszą być unikalne. Kolejność punktów wynika z numerów, nie z adresów
ani kolejności wykrycia.

Arduino (biblioteka OneWire), jeden czujnik na magistrali:

```cpp
ow.reset(); ow.skip(); ow.write(0x4E); ow.write(n); ow.write(n); ow.write(0x7F);
ow.reset(); ow.skip(); ow.write(0x48, 1);   // 1 = zostaw linię zasiloną
delay(20);
```

## Zachowanie STW-100 na magistrali

- **Start:** dwa przebiegi Search ROM (każdy znajduje wszystkie czujniki), potem dla
  każdego czujnika `55 <ROM> BE` i odczyt 8 bajtów (bez CRC). Na tym odczycie przypisuje
  punkty.
- **Cykl:** dla kolejnych punktów `55 <ROM> 44` (Convert T), po około 709 ms
  `55 <ROM> BE` i 8 bajtów. Jeden punkt mniej więcej co 4,8 s (pierwsze trzy szybciej).
- **Timing:** reset około 490 µs. Zapis „1” trwa **15–19 µs**, czyli poza specyfikacją
  (master powinien zwolnić linię przed 15 µs). Prawdziwe DS18B20 to tolerują, ale dekoder
  sigrok `onewire_link` próbkuje w 15 µs i czyta takie jedynki jako zera. Do dekodowania
  używaj progu szerokości impulsu: < 24 µs → 1, 24…300 µs → 0, > 400 µs → reset.
  Zapis „0” trwa 75–80 µs, slot odczytu 10–15 µs.
- **Czas konwersji:** odczyt około 709 ms po `44`, czyli mniej niż 750 ms z dokumentacji
  dla 12 bitów. Oryginalne czujniki się mieszczą (typowo około 600 ms).
- **Brak sprawdzania CRC:** czyta 8 bajtów, dziewiątego (CRC) nie. Brak odpowiedzi
  przypisanego czujnika (same `FF`) pokazuje jako **−0,0625 °C**, zamiast alarmu.
- **Limit: 23 punkty.** Przy 24 czujnikach jeden ginie, a P23 powiela wartość z P22. Przy
  32 STW-100 przepełnia własną tablicę adresów i odpytuje adresy złożone ze śmieci
  (kawałki ROM przesunięte o 2 bajty), a wiele punktów pokazuje to samo.
- Po zmianach konfiguracji emulatora w trakcie pracy zdarzało się, że pojedyncze punkty
  pokazywały wartość innego czujnika aż do restartu STW-100. Nie badane dalej.

## Podłączanie przyrządów do linii STW-100

- Linia DATA jest podciągnięta w STW-100 do 5 V. Wejścia 3,3 V (ESP32) tylko przez diodę
  (anoda przy DATA, katoda przy GPIO, pull-up po stronie ESP) albo konwerter z otwartym
  drenem (BSS138).
- Wejścia z rezystorem szeregowym, filtrem RC albo transoptorem (wejścia dwustanowe i NTC
  sterowników, wejścia KC868-A4) zniekształcają albo zjadają impulsy 10–15 µs. Do 1-Wire
  trzeba wpiąć się bezpośrednio w pin mikrokontrolera.
- Saleae (klon FX2, `fx2lafw`) można podłączyć bezpośrednio do linii 5 V. 2 MHz wystarcza.

## Narzędzia z dochodzenia

- Sniffer i emulator na ESP32-C6 (FireBeetle) z Wi-Fi i captive portalem:
  [tools/ow_sniffer](../tools/ow_sniffer/README.md) i [tools/ow_emulator](../tools/ow_emulator/README.md).
- Build diagnostyczny ML-12 (listwaTFF, gałąź `feature/onewire-diag`, niezacommitowany):
  komendy CLI `ow` (sniffer na TIM1_CH3, PE13, JP2 pin 11) i `owe` (emulator do 32
  czujników: `preset`, `rom`, `temp`, `thtl`, `raw`, `matchany`, `timing`, `log`).
