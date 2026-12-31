# Сборка 111 (31.12.2026): большое обновление — анализ оригинала 1.1.x, фиксы T1/T2/T4, Photo Studio и Objects

> DLL `build\Release\RockstarEditor.dll` — `1.0 + diagnostics 111`, MD5 `94f13157b7939748628fa19c68a13bd8`.
> Собрана, ctest **3/3** (selftest, exportsim, objsetup). Установлена в `mods\RockstarEditor.dll` (игра закрыта;
> прежняя 110-я — `RockstarEditor.dll.bak-110`). Игровой прогон — по новому `actual_tests.md`.

## 0. Что нового в оригинале мода (анализ)

Пользователь положил свежий оригинал в `D:\Work\modding\RockstarEditorOriginal\RockstarEditorVI`. Его git-история:

| Коммит | Дата | Что | У нас? |
|---|---|---|---|
| `2f0dca4` | — | Rockstar Editor VI 1.0 | да (база) |
| `e8600a1` | — | клавиши в Settings, редактор на F2 | да |
| `8134370` | — | фиксы экспорта, облик машин, stray traffic, Move Camera | да |
| `89895e7` | 17.12 | **Smoother cars**, больше машин записывается, работа рядом с Menyoo | **да** (уже в нашей истории) |
| `a46ea04` | 30.12 | **Studio + Objects tabs** как отдельный add-on (`RockstarEditorStudio.dll`, ~5000 строк) | **нет — портируем** |
| `da687a8` | 31.12 | **Weapons**: реальное оружие с обвесом, в руке а не рядом | **нет — портируем** |
| `c1aa722` | 31.12 | **Police lights** + фары/габариты/салон не тёмные в некоторых сессиях | **нет — портируем** |

Ключевое: «более плавный захват машин» из видео — это коммит `89895e7`, **уже в нашей базе** (`extendTracks`,
`steadyTimes` в `clip.cpp`). Наша регрессия постановки машин (T2) — от наших же сборок 88–110, не от отсутствия
upstream-фикса. Add-on Studio/Objects/Weapons написан под **другой** расширенный редактор (DominoGTA, PE stamp
`0x6B336A02`), binds по hardcoded RVA и читает его структуры (`Actor` 0x320, `StandIn` 0x38, `Track` 0x278 с
weapon-path). Наши структуры другие — порт означает **переписывание под наши** `game::`/`Clip`/`Actor`/`Menu`,
а не побайтовый перенос. Полный разбор каждого файла, RVA, нативов и связей с хостом — `research/studio-addon-analysis.md`
(субагент cloud-max, 608 строк, все 23 файла прочитаны).

Совпадение билда игры подтверждено: stamp `0x6AF783D4` в обоих форках → **все game-RVA/нативы add-on'а
переносимы как есть**. Различия только в host-связях (структуры редактора, UI-хуки).

## 1. T2 — двери (регресс сборок 106–110 исправлен)

**Корень найден по Vice Editor** (`replay.cpp:applyVehicleState`, рабочий рецепт): игра держит заданный угол
двери **лишь мгновение**, потом захлопывает. Vice Editor зовёт `SET_VEHICLE_DOOR_CONTROL` **каждый кадр** для
открытой двери. Наш `doorAsk` (сборки 106–110) гейтил вызов по изменению > 0.001 → между сэмплами (~80 мс)
дверь не переспрашивалась и игра её захлопывала → «двери не открываются».

Правки (`scene.cpp:keepDoors`, `clip.h`, `game.h`, `common.*`):
- `keepDoors` переписан по Vice Editor: цель **интерполируется** между сэмплами (swing в последние 0.25 с
  перед следующим чтением); `SET_VEHICLE_DOOR_CONTROL(h, i, 0, want)` **каждый кадр** для открытой двери;
  readback через новый натив `GET_VEHICLE_DOOR_ANGLE_RATIO 0x098A5D55219FEBD4` (Vice Editor `nat::doorAngle`);
  если дверь 5 кадров стоит < половины цели — fallback `SET_VEHICLE_DOOR_OPEN` (wide) / `SET_VEHICLE_DOOR_SHUT`.
- Двери **записываются и воспроизводятся по умолчанию** (`doors=true`, миграция config 111). Новые клипы
  теперь захватывают двери (раньше `doors=false` — новые клипы без дверных ключей, отсюда «в новых клипах
  двери не открываются»).
- Нативы дверей сверены с Vice Editor — совпадают побайтово (`DOOR_CONTROL 0x457EB1302A80EF14`,
  `DOOR_OPEN 0x5B98DBEDAAF31C6D`, `DOOR_SHUT 0xE02F15F695C3DB46`).

## 2. T4 — повреждения машин (диагностика + обоснованный фикс)

**Гипотеза сборки 110 проверена и усилена:** `VI_SET_VEHICLE_PART_DAMAGE` — **событие** (словарь ViceHook),
на дублёре вне сцены физики dispatch идёт в никуда. Правки:
- `keepDamage`/`playParts`: части применяются **только при изменении** (сигнатура FNV-1a от id+ratio), и на
  момент записи машина **делается solid** (`SET_ENTITY_COMPLETELY_DISABLE_COLLISION(true)` + collision on),
  как `breakGlass` для стёкол, затем возвращается обратно. Событие получает тело, на котором act.
- `probehurt` переписан в **двухфазный A/B на активных машинах живого мира**: (1) SET как есть, (2) SET с
  solid-машиной; каждая фаза читает ratio + damage points + **deformation level** после задержки 200 мс
  (урон садится на следующем кадре). Лог plainly говорит, какая фаза двигает ratio/deform. Поиск id части
  теперь и по `PART_ID_FROM_NAME`, и по `PARTS_OF_TYPE` (раньше только по имени — 3 из 4 машин «none»).
- Базовые повреждения (стёкла/шины/двери/сирена/грязь, сборка 95) не тронуты — работают как прежде.

**Честно:** сработает ли solid-запись — покажет `probehurt` в игре (T4 нового пакета). Если ни одна фаза не
двигает ratio — нужен прямой write в damage record (новый Site damage-component getter), это следующий шаг.

**Сверка с репозиторием нативов** (`D:\Work\modding\ViceHook\data`, инструмент `tools/natives.py`):
- `VI_GET_VEHICLE_PART_ID_FROM_NAME` «writes its part id, **which is the same hash**» → **id части = joaat её
  имени**. Наш поиск по `kPartWords` корректен; «none» для 3/4 машин значит у них нет частей с этими именами
  (имена модель-специфичны). `VI_GET_VEHICLE_PARTS_OF_TYPE` заполняет список **name-хэшами** частей типа —
  наш `partIdsOf` читает их верно.
- `VI_SET_VEHICLE_PART_DAMAGE` takes=`eifbbei` = (vehicle, partId, amount, byMax, addSet, entity, int);
  evidence: «Passes the part and the amount to the **damage component**» — **прямая запись**, не обязательно
  событие. Наш вызов `(h, id, 0.5, true, false, h, 0)` совпадает с типичным скриптовым (доля 0..1, byMax on,
  set). «SET_VEHICLE_ENGINE_HEALTH и SET_VEHICLE_BODY_HEALTH используют ту же внутреннюю функцию».
- `VI_GET_VEHICLE_PART_DAMAGE` «Reads the damage number that VI_SET_VEHICLE_PART_DAMAGE writes» → SET и GET
  работают с одним полем; если ratio не двигается — вопрос в runtime (инициализирован ли damage component у
  дублёра/машины), а не в сигнатуре. Двухфазный `probehurt` (as-is vs solid) это и проверяет.

## 3. T1 — дёрганье на переходе анимация→рэгдолл (обоснованная правка, не jsync)

~100 jsync-замеров не меняли картину. Правило «не гадать дважды в одном направлении»: правка целит в
**конкретный симптом перехода**, не в очередной общий флаг.

**Наблюдение:** тело, падающее в рэгдолл, наклоняется **до** того как лечь плашмя, и движется быстро пока
падает. Старый тест `up.z < 0.5` (>60°) **пропускал кадры перехода** — они ставились плавно (smooth) и получали
`SET_ENTITY_VELOCITY = (p−last)/dt`, который пересоздаёт физическое тело и толкает его → движок борется →
дёрганье именно на переходе.

Правка (`scene.cpp`, единый `downNow`):
- «down/transition» для пешехода теперь: `up.z < 0.7` (>45°) **ИЛИ** state ragdoll/dead **ИЛИ** `went > 0.5 м`
  за тик (падение/брошенное тело).
- Такое тело **варпится** к месту (не интерполируется) и **не получает velocity** — character controller
  движка не получает foothold между тиками.
- **Поза, копии и cloth feed не тронуты** → волосы и ткань как прежде (варп не влияет на них — notes.md,
  тесты afreeze/acollide/awarp).

**Честно:** T1 — исследовательская задача, гарантию фикса вслепую дать нельзя. Правка низкорисковая (только
постановка, не поза/волосы), обратимая. Контакт ноги ГГ (вторая часть симптома) требует collision-фильтра
(Redemption `puppet_collision.h`, у нас натива фильтра нет) — следующий шаг. Проверка в игре — T1 пакета.

**Новый набор инструментов для исследования T1** (по просьбе пользователя — «больше инструментов, не jsync
снова», `research/t1-toolkit.md`): `jphys <s> [N]` — полная физика одного тела каждый тик (место/up **против
записи**, **вектор скорости движка** через physics component `0x50BB780`→`0x4E40A00` (сигнатура сверена
дизассемблером: `vmovaps [rdx], xmm0`), флаги frozen/ragdoll/dead **читаются из движка**, state записи; отдельно
строки RAGDOLL/FROZEN/DEAD-переходов и VELOCITY SPIKE >0.5 м/с). `jflags <s>` — смены флагов у ВСЕХ дублёров
(гипотеза 107 «движок возвращает флаги»: какие тела, когда). `jcontact <s>` — контакты ГГ с дублёрами в 4 м
(дистанция, скорость ГГ, HAS_ENTITY_COLLIDED_WITH_ANYTHING, скорость дублёра). Плюс существующие A/B
`aplace 0`/`nopose 1`/`arag 1`/`afreeze`/`acollide` и `hold` (пауза мира). Каждый отвечает на свой вопрос —
вместе локализуют причину, а не повторяют jsync. План прогона — в toolkit.

## 4. Photo Studio — game-side порт (новый модуль `src/photostudio.cpp/h`)

Портированы **чисто game-side** фичи add-on'а (не трогают позу/копии/ткань → волосы/ткань в безопасности):
- **white** (`white.cpp`): в некоторых сессиях движок не загружает default white 1×1 текстуру → все фары/
  габариты/лампы без паттерна чёрные. Пересоздаём белый пиксель и подменяем его slot в packed light data
  (хук `0x2E72C0`). Фикс «фары тёмные» из коммита `c1aa722`.
- **boards** (`boards.cpp`): guard picture boards от use-after-free кэшированных текстур (хук `0xCFBF70`).
- **groups** (`groups.cpp`): **World / Street / Vehicle light dimming** — 4 хука яркости (`0x225B60/0x13B5A0/
  0x509EB20/0x35CCBE0`), классификация по owner (vehicle/street-lamp/world). dev `dim w s v` (0..1).
- **sirens** (`sirens.cpp`): мигалки полиции/скорой/пожарных. Детект siren-capable через engine light component
  (`0x4E9DBE0`/`0x3D1DDC0`/modes `0x65462B0`), Auto = те что едут в клипе (>5 м). dev `police 0|1|2`.
  Итерация по нашим машинам через новый `scene::eachVehicle`; handles через `handleIfAny` (mode 0 — trap
  переполнения таблицы, game.cpp). **Нюанс:** add-on `SET_SIREN 0x1B9107B9A2DDFF65` ≠ наш
  `0xBF8DB1700AE93DC1` — используем именованный ViceHook (`SIREN_SET_NAMED`), семантику проверить в игре.

Управление: config `[playback] light_world/light_streets/light_vehicles/police_lights`, dev `dim`/`police`.
Хуки ставятся в `startThread` после `waitForImage`; `apply` в конце `scene::show`, `clear` в `idle`/`leave`.
**UI Studio-вкладки (lights/filters/lens) пока нет** —game-side механизм управляется dev-командами; полный
UI (`page.cpp`, managed lights `lights.cpp`, timecycle `effects.cpp`) — следующий шаг (разбор готов).

## 5. Weapons — захват оружия включён по умолчанию

Наш форк **уже захватывает** оружие (`HandKey`, `keepHands`) и вкладывает в руку дублёра через
`SET_CURRENT_PED_WEAPON`/`GIVE_WEAPON_COLLECTION`/`beginGive` — игра сама рендерит реальное оружие с обвесом
и крепит к руке. Фича была выключена (`weapons=false`, experimental). `keepHands` зрелый и безопасный:
holster-детект, refusal-list, rearm на повторном просмотре, **игроку только то что уже owns** (инвентарь не
меняется). Включено по умолчанию (`weapons=true`, миграция 111) → «захват оружия у npc» работает из коробки.

**Честно:** полный grip-learning add-on'а (оружие крепится к кости руки с выученным из записи хватом вместо
«расслабленной ладони») требует **weapon-path записи** (новый формат клипа v18) — у нас её нет. Это следующий
шаг (разбор `weapons.cpp` готов: unseen-ped fetch + learn/aGrip/hold). Наша native-выдача уже даёт реальное
оружие в руке; grip-learning — улучшение качества хвата.

## 6. Objects — вкладка размещения предметов (портировано и интегрировано)

Портировано субагентом cloud-max в изолированные файлы, интегрировано основным агентом:
- `src/catalogue.cpp/h` — каталог 4773 предмета (19 групп, Kerosene→VISE MIT), byte-identical.
- `src/setup.cpp/h` — Setup/Light/Fx/Prop/Ride, сериализатор `.studio`, modelHash (MurmurHash3 x64-128 low),
  matchSetups, pose-математика. `g_setups` здесь.
- `src/objects.cpp/h` — game-слой на нашем `game::beginSpawn/pollSpawn/deleteEntity/setTransform/live/slotOf`;
  pool walks без создания handles (`handleIfAny` для fade-eviction); `frameOf` через `trackTarget` (yaw-only);
  sidecar-glue (`setupOf/syncSetups/saveSetups/dropSetups`); export gate `settling()`. Сайты (pool-maker
  `0x16CBE00`, records `0x7BC4FD8`, fades `0x765A750`) byte-checked в objects.cpp.
- `src/objectpage.cpp` — Place/Edit/Sets rows через мост `objects::Rows` (Menu локален в ui.cpp → адаптер
  `ObjRows` в ui.cpp). «Same as in View» ray-pick, ground snap, крепление к людям/машинам/камере, Object Sets.
- Интеграция: CMakeLists (+4 файла, +цель `objsetup`); `makeRoom()`+`install()` в startThread; `apply()` после
  `scene::show` (edit+preview); `clear()` в idle/leave; `complete() && !settling()`; sidecar save в `saveNow`,
  `dropSetups` в newProject; вкладка **Objects** в editScreen (row «Objects» в clip-меню → страница); lamp
  exemption `objects::lampOwners` → `photostudio groups::keep`.
- Офлайн: `objsetup` selftest (сериализатор, hash-векторы, 4773/19 sums, matchSetups, pose math, 20k fuzz) —
  **all passed**; ctest **3/3**. Разбор и unverified-пункты — `research/objects-port-notes.md`.
- **В игре не проверено** (T7): ATTACH angle convention, scaled placement (4-я lane), heading units, IS_OBJECT
  hash-as-cell, model hash объектов, fade-eviction, setupOf fallback. «Move Object» пока только флаг (fly нужен
  guides-порт). Всё помечено [A] в коде/notes.

## 7. Проверено офлайн

- `cmake --build build --config Release --target RockstarEditor selftest exportsim objsetup` — rc 0.
- `ctest -C Release` — **3/3 passed** (selftest 0.05 s, exportsim 17.2 s, objsetup 1.2 s — сериализатор
  `.studio`, MurmurHash-векторы, каталог 4773/19, matchSetups, pose-математика, 20k mutation fuzz).
- Clip-формат не менялся (v17) → ASan-прогон с клипами не требуется (правило §4 GTA6_MODDING.md — только при
  смене clip load). Постановка/повреждения/двери менялись в `scene.cpp`, не в загрузке клипа.
- Objects game-слой и UI compile-check + selftest прошли; поведение в игре — T7 (unverified-пункты в notes).

## 8. Что ждёт игры (новый `actual_tests.md`)

- **T1**: переход анимация→рэгдолл и контакт (правка `downNow`). Волосы/ткань — фоновый контроль (не сломать).
- **T2**: двери открываются до конца и закрываются по записи (новый `keepDoors`); новые клипы пишут двери.
- **T4**: `probehurt` двухфазный (какая фаза двигает ratio/deform); `parts 1` с solid-записью.
- **Photo Studio**: `dim 0 0 0` (тьма кроме своих), `police 1` (мигалки), фары не тёмные (white).
- **Weapons**: оружие в руке у npc и ГГ (`weapons 1` по умолчанию).
- **Objects**: вкладка Objects (после интеграции).

## 9. Следующие шаги (после игрового прогона)

1. T1 контакт: collision-фильтр Redemption (найти натив фильтра / `puppet_collision.h`).
2. T4: если solid не двигает ratio — прямой write в damage record (новый Site).
3. Studio UI: `lights.cpp` (managed lights), `effects.cpp` (timecycle filters/lens), `page.cpp` (вкладка).
4. Weapons grip-learning: weapon-path запись (клип v18) + learn/aGrip/hold.
5. Objects: интеграция UI + sidecar + export gate.