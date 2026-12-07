# MenuQue w viblivion: analiza implementacyjna

Gałąź `menuque` (od `main`, upstream `36e5600`). Stan na 2026-12-07.
Tabela wszystkich komend: [komendy.md](komendy.md).

## 1. Cel i zakres

MenuQue 16b (autor: Kyoma) to wtyczka OBSE rozszerzająca interfejs: komendy skryptowe, nowe funkcje XML menu, zdarzenia menu, dodatkowe fonty i pliki `strings`. viblivion nie ładuje DLL wtyczek, więc mody od niej zależne nie działają w pełni.

Cel: **natywny zamiennik w źródłach silnika**, zgodny binarnie na poziomie skryptów (te same opkody, sygnatury i nazwa wtyczki), tak żeby mody działały bez zmian.

Skrót: da się to zrobić głównie w nowych plikach. Silnik ma gotowy mechanizm `OBSEExtension`. Najbardziej inwazyjne są fonty i nowe funkcje XML.

## 2. Źródła i ich wiarygodność

| Źródło | Co daje | Wiarygodność |
|---|---|---|
| `Game.log` zainstalowanej wtyczki | 90 komend z opkodami, lista rozszerzeń XML | wysoka, log z działającej gry |
| Tablice `CommandInfo` w `Submodule.Game.dll` | sygnatury 88 z 90 komend | odczyt danych, bez uruchamiania |
| `menuque_command_doc.html`, Readme, `MenuQue.ini` | zachowanie, ustawienia | oficjalne, ale niepełne |
| Skan modów z profilu `Default` (`mo2-stable`) | co jest naprawdę używane | skan tekstu w esp/esm/txt/xml; nie widzi BSA ani wywołań bez źródła skryptu |

Publicznego repozytorium ze źródłami nie znalazłem. Implementujemy od zera na podstawie dokumentacji i obserwacji. **Nie dekompilujemy logiki wtyczki i nie kopiujemy kodu**; licencja MenuQue nie jest znana.

## 3. Co jest potrzebne twoim modom

Pięć modów wywołuje komendy MenuQue. Łącznie 21 z 90 komend.

| Mod | Komendy |
|---|---|
| Extended UI | `tile_GetFloat/GetString/SetFloat/SetString/GetInfo`, `InsertXML`, `SetMenuEventHandler`, `ShowMagicPopupMenu`, `IsTextEditInUse`, `GetAllSkills`, `GetSkillForm`, `GetAVSkillMasteryLevelC` |
| Progress Tracker | `ShowGenericMenu`, `InsertXML`, `InsertXMLTemplate`, `SetMenuEventHandler`, `GetFontLoaded`, `GetMousePos` |
| LINK | `ShowGenericMenu`, `InsertXMLTemplate`, `SetMenuEventHandler`, `GetMousePos`, `tile_FadeFloat` |
| Guar's Little Helpers | `ShowGenericMenu`, `GetGenericButtonPressed`, `InsertXML`, `InsertXMLTemplate`, `SetMenuEventHandler`, `mqGetActiveQuestTargets` |
| Map Marker Overhaul | `mqSetMenuChildFloatValue`, `mqSetMenuChildStringValue` |

Poza komendami:

- Extended UI, Extended UI Integrations i Descriptions Addon dostarczają pliki w `Data\Menus\Strings` (8 plików).
- Progress Tracker dostarcza 2 fonty w `Data\Fonts\Extra`.
- Guar's Little Helpers używa `&Scroll;` w XML.
- Extended UI, LINK i Progress Tracker sprawdzają `IsPluginInstalled "OBSE_Kyoma_MenuQue"`.
- `&GenericMenu;` to element **samej gry** (`Tile.cpp`), nie MenuQue.

Nie sprawdziłem XML pod kątem nazw nowych fontów (`&NazwaFonta;`).

## 4. Co już jest w silniku

| Potrzeba | Stan |
|---|---|
| Rejestracja wbudowanej „wtyczki” | `OBSE_REGISTER_EXTENSION(query, load)` (`OBSE/PluginAPI.h`), wywoływane przez `PluginManager::Init`. Nikt jeszcze z tego nie korzysta |
| Opkody wtyczek | `SetOpcodeBase` dopełnia tabelę pustymi komendami (`PadTo`) |
| `IsPluginInstalled`, `GetPluginVersion` | działają dla rozszerzeń |
| Napisy, tablice, funkcje użytkownika | port xOBSE: `StringVar`, `ArrayVar`, `FunctionScripts` |
| Menu i tile | `Tile.cpp`, `InterfaceManager.cpp`, `OBSE/Commands_Menu.cpp` |
| XML z pamięci | `Tile::ReadXMLText`: dobra podstawa dla `InsertXML` |
| Poprawka czasu komunikatów | `Cmd_MessageEX` już przyjmuje czas (komentarz o MenuQue) |
| 4 komendy `*C` o tych samych nazwach | są w tabeli OBSE; opkody MenuQue trzeba zarejestrować osobno |

## 5. Architektura

```
src/MenuQue/
  MqExtension.cpp     OBSE_REGISTER_EXTENSION, nazwa "OBSE_Kyoma_MenuQue", wersja 16
  MqCommands.cpp      tablica 90 komend w kolejności opkodów
  MqTilePath.cpp      ścieżki "a\b#2\trait", korzenie 1 (strings) i 2 (aktywny)
  MqTiles.cpp         tile_*, InsertXML, InsertXMLTemplate
  MqMenus.cpp         ShowGenericMenu i pozostałe menu, TextEdit, mysz
  MqEvents.cpp        SetMenuEventHandler i kolejka zdarzeń
  MqQuests.cpp, MqMap.cpp, MqSkills.cpp
  MqFonts.cpp, MqStrings.cpp, MqXml.cpp
  MqSettings.cpp      MenuQue.ini (te same klucze)
  MqHooks.h           jedyny nagłówek includowany przez pliki upstreamu
```

### Rejestracja

Trzy bloki opkodów:

| Blok | Zakres | Zawartość |
|---|---|---|
| A | `25D0`–`25EE` | starsze UI i zadania |
| B | `26B0`–`26CF` | menu, zdarzenia, tile, mapa |
| C | `27B0`–`27CA` | skille |

Zasady:

1. `SetOpcodeBase` przed każdym blokiem, komendy dokładnie w kolejności z tabeli. Przesunięcie o jeden zepsuje wszystkie skompilowane skrypty.
2. Komendy niezaimplementowane rejestrujemy od razu jako zaślepki z poprawną sygnaturą, zwracające 0 i logujące pierwsze użycie. Dzięki temu skrypty parsują argumenty, a log pokazuje, czego brakuje.
3. Komendy zwracające napis lub tablicę rejestrujemy przez `RegisterTypedCommand`.
4. Test przy starcie: opkod każdej komendy zgodny z tabelą.

### Build

Pliki muszą trafić do projektu `Oblivion` (jego obiekty są linkowane bezpośrednio). W bibliotece statycznej linker mógłby usunąć plik, do którego nikt się nie odwołuje, razem z samorejestracją. Dopisujemy je jednym blokiem w `build_x64.py` i `CMakeLists.txt` albo w `Oblivion.vcproj` (tak jak robi to upstream dla OBSE; wybór przy etapie 1). Jednostki OBSE kompilują się w C++20, nasze tak samo.

### Wpięcia w kod upstreamu

| Id | Gdzie | Po co | Ryzyko konfliktu |
|---|---|---|---|
| M01 | build | nowe pliki | niskie |
| M02 | `InterfaceManager.cpp`, kliknięcia (`DoClick` wołane z kilku miejsc) i najechanie | `OnClick`, `OnMouseover` | średnie |
| M03 | `Menu.cpp`, otwarcie i zamknięcie | `OnOpen`, `OnClose` | niskie |
| M04 | `InterfaceManager.cpp`, po wczytaniu `strings.xml` | dodatkowe `Data\Menus\Strings\*.xml` | niskie |
| M05 | `Tile.cpp`, tablica nazw (`AddToTable`) i operatory | nowe traits, operatory, `&Scroll;` itd. | średnie |
| M06 | `Font.h`/`Font.cpp` | więcej niż 5 fontów | **wysokie** |
| M07 | wejście klawiatury | własne pola `&TextEdit;` | średnie |

**Fonty (M06).** `FontManager::pFont[5]` i pętle `< 5` są wpisane na sztywno (także `ptri_index[5]`). Trzeba wprowadzić stałą i większe tablice lub osobną tablicę dodatkowych fontów z jednym akcesorem. To jedyna zmiana, której nie da się zamknąć w nowych plikach. Dodatkowe fonty dostają ID od 7, jak w oryginale.

## 6. Etapy

| Etap | Zakres | Efekt dla gracza | Rozmiar |
|---|---|---|---|
| 0 | Build bazowy (wspólny z DLSS, patrz niżej) | | S |
| 1 | Rozszerzenie, 90 zaślepek z sygnaturami, test opkodów | skrypty nie wysypują się na argumentach, log braków | S |
| 2 | `tile_*`, `mqSetMenuChild*`, `InsertXML`, `InsertXMLTemplate`, pliki `Strings` | większość Extended UI, Map Marker Overhaul | M |
| 3 | Zdarzenia menu, `ShowGenericMenu`, `GetGenericButtonPressed`, `GetMousePos` | okna LINK, Progress Tracker, Guar | M |
| 4 | `tile_FadeFloat`, `&Scroll;`, `ShowMagicPopupMenu`, `IsTextEditInUse`, `mqGetActiveQuestTargets`, skille podstawowe | reszta użycia w twoich modach | M |
| 5 | Dodatkowe fonty, `GetFontLoaded` | czcionki Progress Trackera | M |
| 6 | Pozostałe traits i operatory XML, pola tekstowe, przeciąganie | inne mody UI | L |
| 7 | Reszta komend (mapa, zadania, `mqGetMenu*`) i poprawki z INI | pełna zgodność | M |

Etapy 2–4 pokrywają wszystkie 21 używanych komend poza `GetFontLoaded` (etap 5).

**Poza zakresem:** X-Skills (własne umiejętności). Wymagają wtyczki AddActorValues, której u ciebie MenuQue nie znajduje (`Game.log`). Komendy z bloku C działają wtedy tylko dla zwykłych skilli. Edytor CS nie dotyczy silnika.

## 7. Testowanie

Masz działający wzorzec: oryginalną grę 32-bit z prawdziwym MenuQue.

1. Mod testowy `MqTest.esp` z funkcją wywołującą każdą komendę i wypisującą wyniki do konsoli lub pliku.
2. Uruchomienie w 32-bit i w viblivion, porównanie wyników.
3. Zrzuty ekranu menu z Extended UI, LINK, Progress Tracker w obu grach.
4. Po każdej aktualizacji upstreamu: test opkodów i test z `toolchain/tests/obse`.

To szczególnie ważne dla zachowań nieopisanych w dokumentacji.

## 8. Ryzyka i niewiadome

| Temat | Opis |
|---|---|
| Dwie brakujące sygnatury | `mqSetMenuChildFloatValue` (`25D8`) i `tile_FadeFloat` (`26CA`) nie dały się odczytać automatycznie, a obie są używane. Pierwsza prawdopodobnie jak wariant tekstowy z `float` na końcu; obie trzeba potwierdzić |
| Komendy bez dokumentacji | m.in. rodzina `mq*Menu*`, `tile_FadeFloat`, `tile_GetVar` |
| Zachowanie XML | nowe operatory (`append`, `prepend`, `incl`, `cmp`, `tostring`, `length`) i traits (`locus*`, `rotation*`, `ratio`, `animtime`) mają szczegóły znane tylko z obserwacji |
| Skala UI i pad | upstream ma `iUIScale` i sterowanie padem; `GetMousePos` i własne menu trzeba z nimi sprawdzić |
| Duplikacja pracy | README upstreamu zapowiada przenoszenie funkcji popularnych wtyczek. **Przed pisaniem kodu warto otworzyć issue i zapytać o MenuQue** |
| Pliki znaków | wtyczka ostrzega o konflikcie dodatkowych fontów z wtyczkami dla języków azjatyckich; polskie znaki w fontach sprawdzić osobno |

## 9. Relacja z gałęzią `dlss`

- `menuque` wychodzi od `main` i nie zawiera zmian DLSS. Dzięki temu nadaje się na PR do upstreamu.
- Znaczniki wpięć: `// [MQ:Mxx]`.
- Instrukcja budowania i stan środowiska: `plan.md` na gałęzi `dlss`, etap 0. Na dziś brakuje narzędzi C++ w Visual Studio i WSL.

## 10. Stan implementacji (2026-12-07)

Zamiast katalogu `src/MenuQue/` jest jeden plik `src/OBSE/MenuQue.cpp` (+ `MenuQue.h` z wpięciami), dopisany do `Oblivion.vcproj` jak reszta OBSE.
Rejestruje wszystkie 90 komend w trzech blokach opkodów. Nie testowane jeszcze w grze.

**Działa (etapy 2–4 i część 5):**

- ścieżki: `name`, `name#n`, `#n` (od 1, w kolejności z pliku XML; ujemne od końca), korzenie 1 (strings) i 2 (aktywny kafel);
- `tile_GetFloat/GetString/HasTrait/SetFloat/SetString/FadeFloat/GetInfo/GetName/GetVar`;
- rodziny `mq*MenuChild*` (indeks dla tokenu `#nazwa`, od 0), `mq*MenuActive*`, `mq*MenuGlobal*` (korzeń strings), `mqCreateMenu*Value`;
- `InsertXML` (plik z `Data\Menus\Prefabs` albo tekst XML; brak pliku = 0, bez crasha), `InsertXMLTemplate` (obie kolejności: szablon|komponent i komponent|szablon, opcjonalna nowa nazwa);
- `Data\Menus\Strings\*.xml` wczytywane pod korzeń strings (alfabetycznie);
- zdarzenia `OnOpen`, `OnClose`, `OnClick`, `OnMouseover` (nazwy bez rozróżniania wielkości liter), `GetMenuEventType`. Zdarzenia są kolejkowane i wywoływane w `OBSEHooks::OnFrame`, czyli do jednej klatki po fakcie, a nie w trakcie obsługi kliknięcia;
- `ShowGenericMenu` z `closingID`, `GetGenericButtonPressed`;
- `GetMousePos` (tryby 0/1/2), `IsTextEditInUse`, `GetTextEditString`, `ShowMagicPopupMenu` (1 ponawia `DoEnter` na kaflu pod kursorem, 0 chowa);
- `mqGetActiveQuestTargets`, wrappery zadań, klas, mapy i `mqGetEnchMenuBaseItem` (komendy OBSE);
- `GetAllSkills`, `GetSkillForm`, `GetAVSkillMasteryLevelC`;
- `GetFontLoaded` / `GetLoadedFonts` tylko dla 5 fontów gry (dodatkowe fonty, M06, nie są zrobione: Progress Tracker dostaje 0).

**Zaślepki** (poprawna sygnatura, wynik 0 lub pusty): mapa (`UpdateLocalMap`, `GetWorldMap*`, `SetWorldMapData`, `GetLocalMapSeen`), `ShowTrainingMenu`, `ShowLevelUpMenu`, `ShowTextEditMenu`, `SetTextEditString`, `GetTextEditBox`, `Get/SetMouseImage`, rozszerzone skille z bloku C, `Kyoma_Test`. Zdarzenia `OnTextEdit*` dają się zarejestrować, ale się nie wywołują.

**Wpięcia:** M02 (`InterfaceManager.cpp`, kliknięcia i najechanie), M03 (`obse.cpp`, `OnFrame`: odpytywanie `Menu::xMenuList` zamiast wpięcia w `Menu.cpp`), M04 (strings), M07 (`EditableTextField::SetEditing` i destruktor), M08 (`GenericMenu::DoClick`, `closingID`). M05 i M06 nie są użyte.
- Żeby grać z obiema funkcjami naraz, później powstanie gałąź łącząca `dlss` i `menuque`.
