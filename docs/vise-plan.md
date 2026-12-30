# План: скрещивание VISE с RockstarEditorVI

Статус на 2026-12-27: сборка 87 (`kBuild = "1.0 + diagnostics 87"`).
VISE-Runner-Bundle установлен в игру; SDK kit — офлайн-хосты.
Сделано в предыдущем проходе: `docs/research/vlod_probe.luau`,
`docs/research/vehicle_part_dump.luau`, `docs/research/is_ped_in_writhe.md`,
каталог в `tools/exe_tool.py` / `tools/names.py`, безымянные нативы названы.

Принцип: **наш `RockstarEditor.dll` остаётся главным** (vodka `mods/`,
MinHook, свои хуки). VISE — второй слой: диагностика, каталог нативов,
Luau-пробы и, возможно, пилот-плагин. Никакой миграции «всё на VISE» до
доказательств. Одна задача — одна проверка глазом пользователя.

## 0. Что уже скрещено (не трогать)

| Наш код | VISE-эквивалент | Статус |
|---|---|---|
| `game.cpp::scanNatives` | `profiles/natives.1.0.2.1.json` | сверено: 6820 совпадений, 0 расхождений |
| `scene.cpp::relodVehicles` (`vlod`) | `VEHICLE::SET_VEHICLE_LOD_MULTIPLIER` | хэш совпадает; эффект на сидящих не проверен |
| `spawn.cpp` асинхронные задачи | `vise::spawn` tracked (`_CREATE_*_TRACKED`) | не пробовано |
| `look.cpp` ключи вещей | outfit-семья каталога + `_FETCH_..._ASYNC` | не пробовано |
| `car.cpp` каталог деталей | `VISEVP*` параметры деталей | дамп готов, не прогон |
| `lod.cpp` `redirectCall` (AVX) | `register_hook` (ABI 1.6) | неизвестно, держит ли AVX |

## 1. Проверка в игре (глаз пользователя) — первый шаг

Пробы лежат в `docs/research/`, класть их надо в `scripts/` установленного
бандла (hot-reload), **не в `plugins/`** (.asi там).

1. `vlod_probe.luau`: во время просмотра клипа с сидящими — `F9`
   (1.0 ↔ 2.0), смотреть, рисуются ли сидящие на 20–40 м. HUD: число машин
   с сидящими, ближайшее расстояние.
   - Критерий: если сидящие остаются невидимыми при 2.0 — натив на машину
     не помогает педам → вопрос возвращается в `lod.cpp`.
   - Ключи: проверить, что `F9/F10/F11` не заняты загруженными модами
     (Menyoo по README — F6/F7/F9). При конфликте — сменить клавиши в пробе.
2. `vehicle_part_dump.luau`: `F12` на целой машине и на битой (урон по
   `GET_VEHICLE_BODY/ENGINE/PETROL_HEALTH`) → дамп всех `VISEVP*`-параметров.
   - Критерий: параметры, отличающиеся между целой и битой, = кандидаты
     урона. Без этого запись/восстановление (пункт 7) не начинается.
3. Перед любым экспериментом с позами: `vise.log` + `is_hook_active`
   (FK-хук VISE), поведение `register_hook` (`ALREADY_REGISTERED`).
   - `0x4DA5740` — три претендента: наш мод, FK-хук VISE, `ViceEditor.asi`.
   - `ViceEditor.asi` в `plugins/` — **не класть** (конфликт хука).

## 2. C++-пилот VISE-плагина (офлайн, без игры)

Отдельный проект (не трогать `CMakeLists.txt` главного мода), по образцу
`VISE-Offline-Luau-0.1.0/examples/sdk-consumer`:

- `find_package(VISE 0.1 CONFIG)` с `CMAKE_PREFIX_PATH` → SDK kit.
- `VISE_PLUGIN_ENTRY` + `register_script` (фибра на скрипт-тике) вместо
  наших MinHook-тиков — для спавна/одевания.
- `invoke_native` + `resolve_native_name` вместо своей таблицы хэшей.
- `register_hook` на безопасной цели + тест AVX-начала (`0x55B53D0`-аналог).
- Проверка: `vise-sdk-host.exe` (init → тики → shutdown) и `vise-mod-test.exe`
  (поддельный ввод). В игру — только после офлайна.

Критерий перехода: `register_hook` держит AVX и безопасно снимается.
Если нет — MinHook остаётся, пилот остаётся диагностическим.

## 3. Порт фич по приоритету (только после пунктов 1–2)

1. **7. Повреждения машин**: от дампа (п.1.2) → запись параметров в клип
   (`VISEVPSF/VPSI/VPSB/VPRT`) → восстановление. Наш `car.cpp` уже знает
   каталог деталей; VISE даёт параметры, а не вид.
2. **8. Одежда между сессиями**: сравнить `look.cpp` (ключи) с
   `_FETCH_OUTFIT_COLLECTION_KITS_ASYNC` / `_FILL_OUTFIT_COLLECTION_WITH_FILTER_ASYNC`
   (семантика не проверена). Опора — `wardrobe_shop.luau`.
3. **5. Двери и мир**: door-нативы каталога + `door_helpers.luau`; сверить
   с нашей таблицей дверей (`game+0x7C22888` из `notes.md`).
4. **2а. Лица**: `PLAY_FACIAL_ANIM` + старт директора (`0x434EB0`), LOD 0
   через `lodhook`. Не начато, FACE.md.
5. **17. Колёса**: **не VISE** — `wheels.cpp` из ViceEditor (пункт 19).
6. **1, 10, 18**: ядро позы (наш `0x4DA5740`, `tilt`/`seatpose`/`nospawn`
   сборки 87) — VISE не заменяет; Luau-диагностика (`vise.ui.on_hud`,
   `vise.perf`) помогает, FK-оверрайд — только после пункта 1.3.

## 4. Что НЕ делать

- Не класть `ViceEditor.asi` в `plugins/` (хук `0x4DA5740`).
- Не заменять MinHook на `register_hook` без AVX-теста (п.2).
- Не переносить `RockstarEditor.dll` в `plugins/` — загрузчики разные
  (vodka `mods/` vs VISE `plugins/`).
- Не править бандл VISE (только читать; пробы — в его `scripts/` при
  установке, не в репозитории).
- Не изобретать семантику `_FETCH_OUTFIT_*_ASYNC` и FK-хука VISE —
  только эксперимент.

## Следующий шаг

Проверка в игре: `vlod_probe` (F9) и `vehicle_part_dump` (F12) —
в порядке пунктов 1.1 и 1.2. После глаз — пилот (п.2) или фича (п.3),
в зависимости от результата.
