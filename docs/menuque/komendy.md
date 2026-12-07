# Tabela komend MenuQue 16b

Wygenerowana z `Game.log` (nazwy, opkody) i statycznych tablic `CommandInfo` w `Submodule.Game.dll` (sygnatury). `?` = parametr opcjonalny.
`formatString` = napis z maksymalnie 20 argumentami (konwencja OBSE). Sygnatury nie były sprawdzane przez uruchomienie.

Skróty modów: ExUI = Extended UI, Guar = Guar's Little Helpers, LINK, MMO = Map Marker Overhaul, PT = Progress Tracker.

| Opkod | Komenda | Parametry | Używana przez |
|---|---|---|---|
| `25D0` | `mqSetMessageBoxSource` | quest? |  |
| `25D1` | `mqGetSelectedClass` | (brak) |  |
| `25D2` | `mqGetHighlightedClass` | (brak) |  |
| `25D3` | `Kyoma_Test` | int?, float?, float?, float?, float?, float?, float? |  |
| `25D4` | `mqGetEnchMenuBaseItem` | (brak) |  |
| `25D5` | `mqGetMapMarkers` | int?, int? |  |
| `25D6` | `mqGetMenuChildFloatValue` | formatString, int, int, int? |  |
| `25D7` | `mqGetMenuChildStringValue` | formatString, int, int, int? |  |
| `25D8` | `mqSetMenuChildFloatValue` | **nieodczytana** | MMO |
| `25D9` | `mqSetMenuChildStringValue` | formatString, int, int, int? | MMO |
| `25DA` | `mqGetMenuChildHasTrait` | formatString, int, int, int? |  |
| `25DB` | `mqGetMenuChildName` | formatString, int, int, int? |  |
| `25DC` | `mqGetMenuChildCount` | formatString, int |  |
| `25DD` | `mqCreateMenuFloatValue` | formatString, int, float? |  |
| `25DE` | `mqCreateMenuStringValue` | formatString, int |  |
| `25DF` | `mqGetMenuActiveFloatValue` | formatString, int |  |
| `25E0` | `mqGetMenuActiveStringValue` | formatString, int |  |
| `25E1` | `mqSetMenuActiveFloatValue` | formatString, int, float |  |
| `25E2` | `mqSetMenuActiveStringValue` | formatString, int |  |
| `25E3` | `mqGetMenuActiveChildIndex` | int?, int? |  |
| `25E4` | `InsertXML` | formatString, int, int?, int? | ExUI, Guar, PT |
| `25E5` | `mqGetCurrentQuests` | int? |  |
| `25E6` | `mqGetCompletedQuests` | (brak) |  |
| `25E7` | `mqGetActiveQuest` | (brak) |  |
| `25E8` | `mqSetActiveQuest` | quest |  |
| `25E9` | `mqGetQuestCompleted` | quest |  |
| `25EA` | `mqUncompleteQuest` | quest |  |
| `25EB` | `mqGetActiveQuestTargets` | (brak) | Guar |
| `25EC` | `InsertXMLTemplate` | formatString, int, int?, int? | Guar, LINK, PT |
| `25ED` | `mqGetMenuGlobalStringValue` | formatString, int? |  |
| `25EE` | `mqSetMenuGlobalStringValue` | formatString, int? |  |
| `26B0` | `mqSetMenuGlobalFloatValue` | formatString, int?, float? |  |
| `26B1` | `mqGetMenuGlobalFloatValue` | formatString, int? |  |
| `26B2` | `ShowGenericMenu` | string, int? | Guar, LINK, PT |
| `26B3` | `ShowMagicPopupMenu` | int | ExUI |
| `26B4` | `ShowTrainingMenu` | int, int, int? |  |
| `26B5` | `GetGenericButtonPressed` | (brak) | Guar |
| `26B6` | `SetMenuEventHandler` | string, magicItem, int, int?, int? | ExUI, Guar, LINK, PT |
| `26B7` | `RemoveMenuEventHandler` | string, magicItem, int, int?, int? |  |
| `26B8` | `GetMenuEventType` | (brak) |  |
| `26B9` | `GetFontLoaded` | formatString | PT |
| `26BA` | `UpdateLocalMap` | formatString, int, int? |  |
| `26BB` | `GetLocalMapSeen` | float?, float?, float? |  |
| `26BC` | `GetWorldMapData` | worldspace?, int? |  |
| `26BD` | `IsTextEditInUse` | int | ExUI |
| `26BE` | `GetMousePos` | axis, int? | LINK, PT |
| `26BF` | `SetWorldMapData` | int, worldspace? |  |
| `26C0` | `GetWorldMapDoor` | int?, worldspace? |  |
| `26C1` | `GetTextEditString` | (brak) |  |
| `26C2` | `ShowTextEditMenu` | formatString |  |
| `26C3` | `SetTextEditString` | formatString, int? |  |
| `26C4` | `tile_GetFloat` | formatString, int | ExUI |
| `26C5` | `tile_GetString` | formatString, int | ExUI |
| `26C6` | `tile_HasTrait` | formatString, int |  |
| `26C7` | `GetLoadedFonts` | int? |  |
| `26C8` | `tile_SetFloat` | formatString, int, float?, int? | ExUI |
| `26C9` | `tile_SetString` | formatString, int, int? | ExUI |
| `26CA` | `tile_FadeFloat` | **nieodczytana** | LINK |
| `26CB` | `tile_GetInfo` | formatString, int, int | ExUI |
| `26CC` | `tile_GetName` | formatString, int, int |  |
| `26CD` | `GetTextEditBox` | (brak) |  |
| `26CE` | `GetMouseImage` | (brak) |  |
| `26CF` | `SetMouseImage` | formatString |  |
| `27B0` | `GetSkillCode` | invObject |  |
| `27B1` | `IncrementPlayerSkillUseF` | invObject, int?, float? |  |
| `27B2` | `TriggerPlayerSkillUseF` | invObject, int?, float? |  |
| `27B3` | `ModPlayerSkillExpF` | invObject, float |  |
| `27B4` | `GetPlayerSkillUseF` | invObject |  |
| `27B5` | `GetPlayerSkillAdvancesF` | invObject |  |
| `27B6` | `SetPlayerSkillAdvancesF` | invObject, int |  |
| `27B7` | `GetRequiredSkillExpF` | invObject |  |
| `27B8` | `GetSkillUseIncrementF` | invObject, int? |  |
| `27B9` | `SetSkillUseIncrementF` | float, invObject, int? |  |
| `27BA` | `GetSkillGoverningAttributeF` | invObject |  |
| `27BB` | `SetSkillGoverningAttributeF` | invObject, int |  |
| `27BC` | `GetSkillSpecializationF` | invObject |  |
| `27BD` | `SetSkillSpecializationF` | invObject, int |  |
| `27BE` | `GetAllSkills` | (brak) | ExUI |
| `27BF` | `ShowLevelUpMenu` | (brak) |  |
| `27C0` | `SetTrainerSkillC` | int, npc? |  |
| `27C1` | `GetRequiredSkillExpC` | int |  |
| `27C2` | `GetSkillSpecializationC` | int |  |
| `27C3` | `SetSkillSpecializationC` | int, int |  |
| `27C4` | `GetTrainingMenuSkill` | (brak) |  |
| `27C5` | `GetTrainingMenuLevel` | (brak) |  |
| `27C6` | `GetTrainingMenuCost` | (brak) |  |
| `27C7` | `GetSkillForm` | int | ExUI |
| `27C8` | `GetAVSkillMasteryLevelC` | ref. int | ExUI |
| `27C9` | `GetAVSkillMasteryLevelF` | ref. invObject |  |
| `27CA` | `tile_GetVar` | formatString, int |  |
