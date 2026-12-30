# ViceHook 0.38.0: установка и подробный разбор данных нативов (30.12.2026)

> По просьбе пользователя: поставить свежий ViceHook (в игру и исходники) и внимательно разобрать его
> данные нативов — «вдруг это всё таки не артефакты, а нужные нам нативы». **Не артефакты.** В словаре
> имён ViceHook найден полный API чтения/записи повреждений по частям машины, чтение уровня вмятин и
> сохранение/восстановление состояния транспорта. Это прямое продолжение задачи 7 (захват повреждений).
> Подробности установки — ниже; кандидаты — в разделах A–G; план — в конце.

## 1. Установка (выполнено 30.12.2026, игра закрыта)

Было: **ViceHook 0.28.1** — гибрид: корневой `ViceHook.dll` был **сборкой VISE** (SHA-256
`20e3d4a7…` совпадает с копией из `VISE-Runner-Bundle-1.1.0`), а четыре `.asi` в `plugins\` —
официальные 0.28.1 (совпали с хэшами `mods\ViceHook-installed.json`). Официальный установщик такие
папки намеренно пропускает (`install.ps1`: «VISE's own ViceHook.dll — the folder is left as it is»).

Сделано по явной команде пользователя:
- исходники склонированы: `D:\Work\modding\ViceHook` (main, `8de01f3` — новее тега релиза);
- релиз **v0.38.0** (29.12.2026) скачан, SHA-256 артефакта сверен (`9fbaefaf…` — совпал);
- в игру поставлены официальные 0.38.0: корневой `ViceHook.dll` + `plugins\Vice{JS,Lua,Luau,ModSdk}.asi`;
  хэши установленных файлов сверены с bin релиза; `mods\ViceHook-installed.json` перезаписан
  (version 0.38.0, menu None — как было); `ViceHook.ini` (reload_key=145) сохранён; ViceMenu не ставился
  (его не было и раньше);
- резервная копия всего заменённого: `C:\Users\kreux\AppData\Local\Temp\opencode\vicehook-backup-0.28.1\`
  (dll, 4 asi, старый installed.json) — откат одной копией.

Осторожности (записать на будущее):
- `vise_core.dll`, `plugins\vise-*.asi`, `xinput1_4.dll` — из VISE-бандла 1.1.0 и рассчитаны на ветку
  ViceHook от VISE. Если после запуска VISE-скрипты/тренажёр заглохнут — откат из копии выше.
- Наш `RockstarEditor.dll` нативы резолвит сам (своя таблица в `game.h`) — на ViceHook не завязан;
  подтверждение — строки загрузки в логах при следующем прогоне пользователя.
- В старом логе: «natives bound: **6820**» при таблице 6829 — 9 нативов биндингу не подверлись;
  в 0.38.0 может измениться (проверить по `ViceHook.log` после запуска).

## 2. Как устроены данные ViceHook (методика имён)

- `data/natives-1794606036.json` — таблица **6829** нативов билда 1.0.2.1 (`game_scarlett_master.exe`,
  PE timestamp 1794606036): id (Joaat), **handler RVA**, число VM-ячеек аргументов, params, ret,
  namespace, confidence. Ключи — канон./guide-имена; безымянные — `_0xHASH`. Таблица та же, что у
  Kerosene и нашего VISE-профиля (сверка 161/161 хэшей `game.h` — 0 пропусков).
- `data/native-names.json` — **2016 имён, данных ViceHook**, для безымянных записев таблицы. У каждого:
  id, имя, confidence, takes/gives и **evidence** (kind: code/scripts/game + текст разбора кода
  обработчика и наблюдений по вызовам в скриптах игры).
- Префикс **`VI_` — это имена самих ViceHook** (не «виc-специфичные» и не добавления слоя):
  `verified-descriptive` — запущено в игре и проверено вручную; `inferred-descriptive` — имя выведено
  из кода/скриптов, в игре ещё не запускалось. `verified-deny` — **2 натива, намеренно роняющие игру:
  `VI_CRASH_NOW_INT`, `VI_CRASH_NOW_STRING` — не вызывать никогда.**
- По нашим словам (VEHICLE|PART|DEFORM|CONDITION|WHEEL|TYRE|DOOR|WINDOW|DIRT|WRECK|GLASS|BREAK|FIXED|
  DAMAGE|BODY) в словаре **324 имени**: 29 verified-descriptive, 7 inferred-high, 32 inferred-medium,
  256 inferred-descriptive. Ниже — relevant-кластеры с хэшами и RVA.

## A. Повреждения по частям — то, чего не хватало задаче 7 (RVA 0x2B78C00–0x2B79600)

Все — inferred-descriptive (семантика разобрана по коду обработчиков; в игре ViceHook не проверял).
Пары «хэш / RVA / сигнатура / суть по evidence»:

| Имя (ViceHook) | Хэш | RVA | Сигнатура | Суть |
|---|---|---|---|---|
| VI_GET_VEHICLE_PART_ID_FROM_NAME | 0x282FA1C2890CEA5F | 0x2B78C00 | (e,int,any)->bool | поиск части по hash имени |
| VI_GET_VEHICLE_PARTS_OF_TYPE | 0x6E0B2C1768B0DA7B | 0x2B78C70 | (e,uint,any)->bool | список частей по hash типа |
| VI_GET_VEHICLE_DAMAGE | 0xC26C7E69CF94CBB1 | 0x2B78D50 | (e)->float | общий урон; скрипты сверяют с 1.0 при engine/fuel 0 |
| VI_GET_VEHICLE_PART_HEALTH | 0x93C629215C54A852 | 0x2B78DC0 | (e,uint)->float | здоровье части /1000; те же данные у BODY/PETROL_TANK health |
| VI_GET_VEHICLE_PART_MAX_DAMAGE | 0x127FAA37E18754BC | 0x2B78E30 | (e,int)->float | максимум урона части |
| VI_GET_VEHICLE_PART_PROPERTY | 0x3A3276E85EA2736E | 0x2B78EA0 | (e,int,uint)->any | настройка части из глобального списка |
| VI_GET_VEHICLE_PART_DAMAGE | 0x3AF90116C7183177 | 0x2B78F20 | (e,int)->float | урон части; скрипты сверяют с 1…1000 |
| VI_GET_VEHICLE_PART_DAMAGE_RATIO | 0x5D3957FD8E8CFC2D | 0x2B79000 | (e,int)->float | урон/макс, 0..1 |
| VI_SET_VEHICLE_PART_FIXED | 0x39BF898F1305D8F6 | 0x2B79130 | (e,int) | снять весь урон с части |
| VI_SET_VEHICLE_FIXED_AND_REMOVE_FX | 0xE645C63385285F13 | 0x2B79190 | (e,bool) | ремонт как SET_VEHICLE_FIXED + снятие FX машины |
| VI_SET_VEHICLE_PART_DAMAGE | 0x7D6D6C67FD875D32 | 0x2B79400 | (e,int,f,b,b,e,i) | **запись урона части**: bool1 — умножить на максимум; bool2 — add или set; скрипты передают долю 0..1 при bool1=on |
| VI_SET_VEHICLE_PARTS_OF_TYPE_DAMAGE | 0xAE3C5DD8D5A27CA5 | 0x2B79510 | (e,uint,f,b,b,e,i) | урон всем частям типа; «вызывается с 1.0 для нескольких типов подряд, чтобы сделать wreck» |
| VI_SET_VEHICLE_PART_PROPERTY | 0x610E49FFC0081A6C | 0x2B79600 | (e,uint,uint,any)->bool | запись настройки части |

Значение для задачи 7: состояние повреждений **читается и пишется по частям** — это и есть «захват по
частям», которого не хватало. Утверждение Kerosene «Dents: none found that reads them» неверно как
минимум для damage-состояния частей (их evidence — [code], т.е. «что делают моды», а не каталог).

## B. Вмятины/деформация — читаются

- **VI_GET_VEHICLE_DEFORMATION_LEVEL** 0x67DBA2EBEC606795 @0x4A86F50 (e)->float — «даёт **среднее по
  dent-записям** машины»; скрипты (28 вызовов) сверяют с порогами 0.15…0.85. Т.е. у машин есть
  записи вмятин и они читаемы; вопрос лишь в том, видно ли их воспроизведение (визуал движок рисует
  сам по этим записям — гипотеза, проверить).
- VI_GET_VEHICLE_CONDITION 0x1721E2C44D50D142 @0x4A86EE0 (e,bool)->float — доля из списка повреждённых
  частей; нет урона — 1.0; рядом с IS_VEHICLE_DRIVEABLE в скриптах.

## C. Сохранение/восстановление состояния машины (готовый механизм «capture state»)

- VI_ADD_STORED_VEHICLE 0xB06B500DCD937238 @0x4A7E690 (e,bool)->uint — запись в список stored-машин
  (с частями и краской); применяется VI_APPLY_STORED_VEHICLE; лимит 50 записей с уроном.
- VI_ADD_TEMPORARY_STORED_VEHICLE 0x7C4A420DE0927E91 @0x4A7E700 (e)->uint — временная запись (сейвы её
  не пишут).
- **VI_STORE_VEHICLE_CONDITION** 0x22F74E670A7452D6 @0x4A95AA0 (e)->uint — временная запись состояния
  (без частей и краски); id хранят, потом восстанавливают.
- **VI_RESTORE_VEHICLE_CONDITION** 0x14E5F2782BB15189 @0x4A8DA00 (e,int,int)->bool — кладёт состояние
  записи на машину; биты последнего аргумента пропускают урон и грязь; топливо восстанавливается всегда.
- VI_REMOVE_TEMPORARY_STORED_VEHICLE 0x18E5C2204FFA7A1F @0x4A8CC00 (i); VI_UPDATE_STORED_VEHICLE
  0x2D38D84FA78DE555 @0x4A96C00 (e,int,bool) — marks «damage/fuel/dirt» на записи.

Для нашего воспроизведения: при записи клипа — STORE на каждую участвующую машину (id в кадр), при
воспроизведении/перемотке — RESTORE с нужными пропуск-битами. Это точнее и дешевле, чем наш текущий
порт Vice Editor (стёкла/шины/двери поштучно).

## D. Отрывание частей (физика) — для дверей/колёс/бамперов

- VI_BREAK_OFF_ENTITY_PART 0x6794003CE830F2E7 @0x3C05E80 (e,int bone,bool) — находит физическую часть
  по кости и отделяет от тела; 74 вызова в 8 скриптах, почти все с GET_ENTITY_BONE_INDEX_BY_NAME.
- VI_IS_ENTITY_PART_BROKEN_OFF 0xD336C4798690C1D2 @0x3C0EBB0 (e,int)->bool; VI_GET_ENTITY_PART_BONE_INDEX
  0x3585EE0796705488 @0x3C0AF00 (e,int)->int.
- В скриптах также встречается GET_VEHICLE_NUM_OF_BROKEN_LOOSEN_PARTS («сломанные/болтающиеся части») —
  кандидат на добор при чтении задачи D.

## E. Колёса/шины/управление — к наблюдению S1.6.2 (неверный поворот колёс, «шум»)

- VI_IS_VEHICLE_ANY_TYRE_MISSING 0xF6EEA69D3C3FC26A @0x4A89CD0 — «лоосная» шина; SET_VEHICLE_TYRE_FIXED
  снимает метку и возвращает радиус.
- VI_GET_VEHICLE_WHEEL_COUNT 0x3FFEBA819F9FD60A @0x4A87440; VI_GET_VEHICLE_WHEELS_CAN_BREAK
  0xB2A7B40FB307E3DD @0x4A874A0.
- SET_VEHICLE_CAN_DEFORM_WHEELS 0x62DC67671EB57C32 @0x4A92330 — единственный DEFORM-натив каталогов
  (колёса, не кузов).
- **VI_GET_VEHICLE_CONTROL_INPUT** 0x2FB102F52A8CC950 @0x3C26A10 (e,any name-hash,any)->bool и
  VI_SET_VEHICLE_CONTROL_INPUT 0x67ECBD982B3D09A5 @0x38268E0 — чтение/запись **steering/throttle/brake**
  по hash имён (скрипты игры так и делают). Для колёс: можно писать/читать истинное состояние руля
  машины клипа вместо чтения только угла поворота из компонента.
- Соседи SET_VEHICLE_TYRE_BURST без имён: 0x4A94C10 (e,int,bool) — кандидат на «состояние шины».

## F. Двери/свет/стёкла — к S1.6.3 (двери перестали открываться, свет не работает)

- SET_VEHICLE_DOOR_BROKEN 0x5E39287F699930DF (у нас есть); рядом безымянные (e,int,bool):
  **0x4A92C80, 0x4A92CE0, 0x4A92DC0** — в густой кластер дверных сеттеров (DOOR_CONTROL/LATCHED/OPEN/SHUT)
  — кандидаты «дверь сломана/открыта наполовину» и т.п.; проверять в diag-сборке, не gọi вслепую.
- Свет: у нас SET_VEHICLE_LIGHTS есть; в таблице также VI_SET_VEHICLE_HAZARD_LIGHTS 0x?,
  SET_VEHICLE_INDICATOR_LIGHTS, SET_VEHICLE_FULLBEAM, SET_VEHICLE_INTERIORLIGHT,
  SET_VEHICLE_HAS_UNBREAKABLE_LIGHTS, SUPPRESS_NEONS_ON_VEHICLE — «свет не работает» может решаться
  комбинацией; копать в diag-сборке.
- SMASH_VEHICLE_WINDOW 0x6E20D1C36CF323AE @0x4A95660 — подтверждён: «использует таблицу окно→кость из
  IS_VEHICLE_WINDOW_INTACT/REMOVE_VEHICLE_WINDOW и начинает слом по этой кости»; скрипты зовут с
  окнами 0…6 рядом с DOOR_OPEN/TYRE_BURST. Наш вызов корректен ( ложная тревога рев.1 снята).
- Сирены: кластер из четырёх (e,bool) слотов 0x4A94660/0x4A946C0/0x4A94720/**0x4A94780**; именованный
  SET_VEHICLE_SIREN — на 0x4A94780 (хэш 0x1B9107B9A2DDFF65, inferred-high), а наш текущий хэш
  0xBF8DB1700AE93DC1 стоит на 0x4A94660 (безымянный). Кандидат на замену — проверить в diag.

## G. События урона — для захвата во время записи

- VI_REGISTER_ENTITY_DAMAGE_CALLBACK / VI_UNREGISTER_ENTITY_DAMAGE_CALLBACK (0xF6EC0E721D91F1EA @0x3C10580)
  — колбэк урона на сущности из скрипта; VI_GET_ENTITY_LAST_DAMAGE_ENTITY (verified-descriptive),
  VI_HAS_ENTITY_BEEN_DAMAGED_BY_ANY_ENTITY (verified-descriptive), VI_GET_ENTITY_DAMAGE_BY_ENTITY,
  VI_HAS_ENTITY_BEEN_DAMAGED_BY_DAMAGE_TYPE. Можно ловить факт удара по машине клипа в момент записи и
  писать damage-ключи точечно, а не опросом раз в 0.25 с.

## Выводы и план

1. «Офлайн-поиск нативов» (RE образа на структуру панелей) **пока не нужен**: состояние повреждений
   частей, уровень вмятин и stored-condition читаются/пишутся существующими нативами. RE остаётся
   только если diag-сборка покажет, что вызовы мертвы/нет-op в нашей сборке рантайма.
2. **Сборка 99 (предложение): guarded-диагностика без изменения поведения** — по образцу `diag.cpp`:
   на машинах клипа один раз прочитать и записать в лог: VI_GET_VEHICLE_PART_DAMAGE_RATIO по индексам
   0..N и по типам, DEFORMATION_LEVEL, CONDITION, stored/restore roundtrip (STORE→RESTORE),
   CONTROL_INPUT steering/throttle/brake, TYRE_MISSING; зафиксировать, какие вызовы живы в vodka-amd
   0.9.4 + ViceHook 0.38. Ничего не применять — только чтение и лог (риск минимален;deny-нативы не
   трогаем).
3. Затем (сборка 100?): захват/восстановление повреждений по частям через найденный API вместо/рядом
   с портом Vice Editor; STORE/RESTORE condition как основной механизм воспроизведения состояния.
4. Исправления в наших документах: утверждение «вмятины не читает никто» (natives-web-search-2026-12-30,
   ред. 2) снято — см. разделы A–B; хэш сирены под вопросом (F).

## Источники

- `D:\Work\modding\ViceHook` (main `8de01f3`): `data/natives-1794606036.json`, `data/native-names.json`,
  `docs/NATIVE-NAMES.md`, `docs/wiki/natives.md`.
- Релиз v0.38.0: SHA-256 `9fbaefaf41d96b9007270a4aa0e3f0de3afb3123f1acea5e84a92ee502976bd4`.
- Полный дамп разбора (324 имени с evidence): сохранённый вывод shell-сессии 30.12.2026
  (`sh_2c4ac32d…out`, 972 строки) — при надобности перегенерируется скриптом из репозитория.
