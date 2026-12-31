# VISE и бандл ViceHook: что в пакетах и что уже можно писать

Разбор от 2026-12-27. Два новых пакета в `RockstarEditorVI/`:

- `VISE-Runner-Bundle-1.2.2-windows-x64/` (был 1.1.0) — рантайм VISE с чистым мостом ViceHook 0.38.1; **установлен в игру**.
- `VISE-Offline-Luau-0.1.0-windows-x64/` — SDK kit: заголовки, CMake, офлайн-хосты, тот же каталог нативов.

Пометки: **[Ф]** — проверено мной чтением файлов пакетов; **[Д]** — claimed документацией пакетов (не проверял в игре);
**[?]** — не проверено, нужен эксперимент.

---

## 1. Состав пакетов

### 1.1. VISE-Runner-Bundle-1.1.0 [Ф]

Манифест `vise-bundle.json`: version 1.1.0, platform windows-x64, **target_build 1.0.2.1**, abi 1.1,
**vicehook_abi 0.34.0**, features: packages.

| Что | Файл | Заметки |
|---|---|---|
| Ядро рантайма | `vise_core.dll` | конфиг, скан PE, хост плагинов, тик-луп |
| Точка входа | `xinput1_4.dll` | прокси-адаптер, грузится до маппинга образа игры |
| Мост ViceHook | `ViceHook.dll` | чистая комната, ABI 0.34.0 (см. §7) |
| Профиль игры | `profiles/1.0.2.1.json` | PE-идентичность: SizeOfImage 184995840, COFF timestamp `0x6AF783D4` — **совпадает с нашим билдом из notes.md** [Ф] |
| Каталог нативов | `profiles/natives.1.0.2.1.json` | 6829 нативов, см. §2 |
| Плагины | `plugins/`: `vise-luau.asi`, `vise-menu.asi`, `vise-mnk.asi`, `vise-textures.asi`, `vise-vfs.asi` (+ `plugins/.disabled/`) | Luau-рантайм, меню, виртуальный геймпад, текстуры, VFS |
| Luau-скрипты | `scripts/lib/` (~50 библиотек), `scripts/examples/` (~70 примеров) | см. §6 |
| Kerosene | `optional/kerosene.zip` (9,3 МБ) | трainer, ставится отдельно установщиком |
| Конфиг | `vise.ini` | `tick_hz`, `log_level`, `enable_luau_watch`, `enable_overlay` |
| Установщик | `Install-VISE.cmd` / `.sh` | |
| Утилиты | `tools/vise-manage.ps1/.py/.sh`, `validate-luau-scripts.py` | |
| SDK Luau | `sdk/luau/vise.d.luau` (типы для IDE), `sdk/vscode/` | |
| Доки | `README.md` (runner integration), `docs/compat-layer.md`, `docs/modder-dx.md` | |

Расхождение в доках [Ф]: `README.md` бандла (§7) говорит Kerosene `v0.12.1-alpha`, ViceHook ABI `0.10.1`;
`docs/compat-layer.md` и `vise-bundle.json` — **`v0.15.0-alpha`, ABI `0.34.0`**. Верить бандл-манифесту и compat-layer (старее раздел README).

### 1.2. VISE-Offline-Luau-0.1.0 (SDK kit) [Ф]

- `include/` — публичные заголовки: `vise.h` (C ABI хоста, до 1.7), `vise.hpp` (C++20 обёртка),
  `vise_builtins.hpp` (встроенные нативы VISE::_*), `vise_natives.hpp`, `vise_game.hpp`, `vise_story.hpp`,
  `vise_story_script.h`, `vise_luau.h` (API хоста для встраивания Luau), `vise_startup_vfs.h`,
  **`compat/`** — заголовки совместимости: `vicehook/` (main.h, nativecaller.h, types.h), `shvi/` (shvi.h/hpp), `vise_compat.hpp`.
- `lib/cmake/VISE/` — CMake config: `find_package(VISE 0.1 CONFIG)`, цели `vise::sdk` (C11), `vise::sdk_cpp` (C++20), `vise::luau_host_api`. Рантайм-библиотек не несут.
- `examples/sdk-consumer/` — примеры C11 и C++20 модуля; `examples/starter/`, `examples/demo/` — Luau.
- `bin/` [Ф]: `vise-luau.asi`, **`vise-sdk-host.exe`** (грузит один .asi-модуль по абсолютному пути без игры: init → тики → shutdown),
  **`vise-mod-test.exe`** (офлайн-хост Luau с поддельными клавиша/геймпадом), `vise-offline-demo.exe`.
- `profiles/natives.1.0.2.1.json` — тот же каталог, что в бандле (910 645 байт, совпадает размер) [Ф].
- `scripts/lib/` — библиотеки для офлайн-тестов.

---

## 2. Каталог нативов 1.0.2.1 — главная находка

`profiles/natives.1.0.2.1.json`, схема `vise.native_map.v1`: **6829 записей** `{hash (64-бит), name (каноническое
rage.tools-имя), rva (обработчика)}`. Источник (строка `source` в файле): ragetools/vi-natives + reditec/SparkIV и
openrage + RVA-проверка по `handlers.tsv` сборки 1.0.2.1 [Д].

### 2.1. Сверка с нами [Ф]

- Все 64-битные хэши из notes.md нашлись в каталоге: `SET_GAME_PAUSED` `0xD74E21B50513F772`, `IS_ENTITY_A_MISSION_ENTITY`
  `0xB24B442EEC7E6F09`, `GET_ENTITY_POPULATION_TYPE` `0x492847A4521D779D`, `GET_CURRENT_PED_WEAPON` `0x465FE2ABC5781BB4`,
  `_WARP_PED_OUT_OF_VEHICLE` `0x44C88ED01F49E127`, вся ptx-семья (`USE_PARTICLE_FX_ASSET`, `REQUEST/HAS_NAMED_PTFX_ASSET`,
  `REMOVE_PARTICLE_FX`, `DOES_PARTICLE_FX_LOOPED_EXIST`, `_TRIGGER_PARTICLE_FX_NON_LOOPED_AT_COORD`, `_START_PTFX_LOOPED_AT_COORD`),
  outfit-семья (`0xF3C87E2F9F2FF6B1`, `0xB50C7619AE6B8700`, `0x33E80177B03DA5B6`, `0xAFA09F8BEEEE7FB7`),
  `VI_CREATE_OBJECT_ASYNC` = `OBJECT::CREATE_OBJECT_NO_OFFSET` `0xB5D931480F975EE7`,
  `VI_GIVE_ITEM_TO_PED_ASYNC` = `WEAPON::_GIVE_WEAPON_TO_PED_WITH_OPTIONS` `0xF6B90B9A3B4F8493`.
- Контроль RVA [Ф]: `MISC::SET_GAME_PAUSED` rva `0x03E906E0` = наш обработчик game+0x3E906E0 из notes;
  `ENTITY::FREEZE_ENTITY_POSITION` rva `0x03C08A00` = наш game+0x3C08A00. Каталог RVAs совпадает с образом.
- **Каталог не полон** [Ф]: в нём нет `_IS_PED_CURRENT_WEAPON_HOLSTERED` (пункт 16) и `NO_ROAD_POPULATION` —
  внутренние нативы, которых нет в списках rage.tools. Для них остаемся на своих адресах из notes.

### 2.2. Что именовано для наших задач

| Задача | Имена из каталога [Ф] |
|---|---|
| **8. Одежда между сессиями** | `MISC::_REQUEST_OUTFIT_COLLECTION` (rva `0x03E8F4A0`), `MISC::_COPY_PED_OUTFIT_TO_COLLECTION` (`0x03E83710`), `MISC::_GET_APPEARANCE_OF_OUTFIT_COLLECTION` (`0x03E84BB0`), `MISC::_DOES_OUTFIT_EXIST`, `MISC::_COPY_OUTFIT_COLLECTION_TO_PERSCHAR_OUTFIT`, `MISC::_COPY_PED_BASE_OUTFIT_TO_COLLECTION`, **`MISC::_FETCH_OUTFIT_COLLECTION_KITS_ASYNC`**, **`MISC::_FILL_OUTFIT_COLLECTION_ASYNC`**, **`MISC::_FILL_OUTFIT_COLLECTION_WITH_FILTER_ASYNC`**; `INVENTORY::_APPLY_INVENTORY_ITEM_TO_PED` (`0x03E82A30`), `INVENTORY::_INVENTORY_*` (создание/состояние/освобождение коллекций), `ITEMDATABASE::_ITEMDATABASE_CREATE_ITEM_COLLECTION`, `ENTITY::_GET_ENTITY_APPEARANCE_HASH`, `ENTITY::_SET_ENTITY_APPEARANCE_VISIBLE` |
| **7. Повреждения машин** | `VEHICLE::GET_VEHICLE_BODY_HEALTH`, `GET_VEHICLE_ENGINE_HEALTH`, `GET_VEHICLE_PETROL_TANK_HEALTH`, `IS_VEHICLE_DOOR_DAMAGED`, `GET_IS_LEFT/RIGHT_VEHICLE_HEADLIGHT_DAMAGED`, `GET_HELI_MAIN_ROTOR_HEALTH`, `SET_VEHICLE_CAN_DEFORM_WHEELS`, `SET_VEHICLE_WHEELS_CAN_BREAK` + встроенные VISE-нативы параметров деталей (§4.3) |
| **5. Двери и мир** | `OBJECT::_GET_DOOR_FROM_ENTITY`, `OBJECT::_GET_DOOR_FROM_HASH`, `OBJECT::_GET_DOORS_IN_GROUP`, `OBJECT::IS_DOOR_CLOSED`, `OBJECT::_CLOSE_DOOR`, `OBJECT::_GET_DOOR_ENTITY_FLAG/_GROUP/_HEALTH`, `OBJECT::DOOR_SYSTEM_GET_IS_PHYSICS_LOADED`, `OBJECT::_GET_ARE_DOOR_PHYSICS_ACTIVE`, `OBJECT::_INIT_OBJECT_PHYSICS`, лифты: `MISC::_GET_OPEN_RATIO_OF_ELEVATOR_DOORS`, `MISC::_INSTRUCT_ELEVATOR_TO_OPEN/CLOSE_DOORS` + `door_helpers.luau` (§6) |
| **2а. Лица** | `PED::PLAY_FACIAL_ANIM`, `PED::CLEAR_FACIAL_IDLE_ANIM_OVERRIDE`, `PED::_SET_PLAYER_FACIAL_MOOD`, `PED::_CLEAR_PLAYER_FACIAL_MOOD` |
| **17. Колёса** | `VEHICLE::RESET_VEHICLE_WHEELS`, `IS_VEHICLE_WHEEL_DESTROYED`, `_GET_VEHICLE_WHEEL_COUNT`, `_GET_VEHICLE_WHEEL_TRACTION`, `ANIMSCRIPT::_ANIMSCRIPT_GET_VEHICLE_WHEEL_RADIUS`, `_ANIMSCRIPT_GET_SUSPENSION_COMPRESSION` (диагностика). Основное решение — всё равно `wheels.cpp` из ViceEditor (пункт 19) |
| **9. Вылет** | **`TASK::IS_PED_IN_WRITHE`, rva `0x044C06E0`** [Ф] — ядро можно разобрать (`tools/exe_tool.py`), причина сбоя пока не найдена |
| **1. Посадка** | `VEHICLE::ARE_ANY_VEHICLE_SEATS_FREE`, `GET_VEHICLE_MODEL_NUMBER_OF_SEATS`, `GET_PED_IN_VEHICLE_SEAT`, `GET_LAST_PED_IN_VEHICLE_SEAT`, `PED::GET_SEAT_PED_IS_USING/_TRYING_TO_ENTER`, `TASK::TASK_SHUFFLE_TO_NEXT_VEHICLE_SEAT`, AITRANSPORT-семья сидений |
| **10/13. Состояния тел** | `PED::IS_PED_RAGDOLL`, `PED::_IS_RAGDOLL_TIMER_ACTIVE_FOR_PED`, `PED::_REQUEST_RAGDOLL_FOR_PED`, `PED::SET_RAGDOLL_BLOCKING_FLAGS`, `PED::_SET_PED_RAGDOLL_ON_COLLISION`, `PED::_SET_PED_SUPPRESS_LOW_LOD_RAGDOLL`, `PED::_SET_PED_TO_DISABLE_RAGDOLL`, `PED::_SET_PED_RAGDOLL_BONE_SCALE` |
| **Прочее полезное** | `ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME`, `ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE`, `ENTITY::FORCE_ENTITY_AI_AND_ANIMATION_UPDATE` (теперь именован), `ENTITY::GET_ENTITY_ANIM_CURRENT_TIME`, `ENTITY::HAS_ANIM_EVENT_FIRED`, `STREAMING::OVERRIDE_LODSCALE_THIS_FRAME`, `VEHICLE::SET_VEHICLE_LOD_MULTIPLIER` (rva `0x04A93CD0`, открытый вопрос `vlod` из notes), ANIMSCRIPT-семья параметров/blackboard (`_ANIMSCRIPT_SET_VECTOR_PARAMS`, `_EVALUATE_NODE_TRANSFORMS`, слушатели property/blackboard), `PED::SET_PED_CAN_PLAY_AMBIENT_ANIMS` (rva `0x04BD81F0`) |

### 2.3. Как пользоваться [Ф]

- C++: `resolve_native_name` в ABI хоста (§3) или просто словарь в `tools/`; `tools/names.py` и `exe_tool.py`
  можно расширить чтением этого JSON (хэш → имя → RVA → дамп обработчика).
- Luau: `vise.native.resolve(name)` → `"0x…"`; `vise.native.call(target, sig, …)`.
- Research-отчёты (`docs/research/replay-natives.md`, `ptfx.md`): безымянные нативы из них можно назвать по каталогу.

---

## 3. Плагинный ABI VISE (`include/vise.h`, до 1.7) [Ф]

Точка входа: экспорт `vise_plugin_init(host, info)` (макрос `VISE_PLUGIN_ENTRY`); опционально
`vise_plugin_shutdown`, `vise_plugin_start_early` (до чтения игрой startup-файлов, известен только образ).
Совместимость: major строгое равенство, minor — «хост не старше».

Слоты хоста по версиям ABI:

| ABI | Что даёт |
|---|---|
| 1.0 | `log`, `register_tick` (per-frame), `query_capability`, `register_ui` (вкладка меню VISE) |
| 1.1 | **`invoke_native`** (64-бит хэш, до 32 аргументов / 4 возврата, слоты по 8 байт: entity=2 слота, Vector3=2), **`invoke_interface`** (типизированный виртуальный слот: type_id + method_slot), **`resolve_native_name`** (из загруженного каталога сборки) |
| 1.2 | `is_menu_open`, **`target_image`** (base, size, COFF timestamp, build) |
| 1.3 | `subscribe_event` / `emit_event` (именованные события, JSON-пayload, колбэки на скрипт-тике с изоляцией) |
| 1.4 | **`register_script`** (фибра на скрипт-тике: доступ к нативам, изоляция сбоев), `script_wait` (0..60000 мс), `register_hud` (per-frame 2D-отрисовка на рендер-потоке, даже при закрытом меню), `register_key` (Win32-переходы клавиш) |
| 1.5 | `register_pause_entry` / `set_pause_page_active` / `return_to_pause_entry` — **своя строка в нативном пауз-меню** со своей страницей настроек |
| 1.6 | **`register_hook` / `unregister_hook`** — см. ниже |
| 1.7 | `read_log` — чтение vise.log по строкам (sequence) из любого потока |

Каверны хоста: `fibers`, `hooks`, `keyboard`, `overlay_draw`, `pause_menu`, `log_read` (+ `natives` с ABI 1.1).

### 3.1. `register_hook` (ABI 1.6, Windows x64)

- Дескриптор `vise_hook_desc_v1`: `target_rva` (от base образа), `detour`, `**original` (адрес с той же сигнатурой,
  живёт вечно, доступен и после unregister_hook), `expected`/`expected_len` (до 32 байт — функция должна начинаться
  с них, иначе регистрация падает с `VISE_ERR_NOT_FOUND`).
- Детур вызывается на потоке игры, **вне fault-гарда хоста**; сигнатура должна точно совпадать.
- Автоматически снимается при выгрузке плагина или карантине сбоя; если снять нельзя — detour больше не вызывается.
- Ошибки: `ALREADY_REGISTERED` (этот образ уже захукан другим плагином), `NOT_SUPPORTED` (нет каверна или первые
  инструкции непереносимы — в лог пишется почему), `OUT_OF_MEMORY` (нет свободных хуков/памяти рядом), `UNAVAILABLE` (повторить).

**Что это нам даёт:** кандидат на замену MinHook для наших точек — pose pass `0x4DA5740`, copy job `0x48ADB00`,
выражения `0x2BB3E70`, взрывы `0x1C581A0`, старт эффектов `0xB6C9D0`, хук ткани `0x048B0590` (пункт 19).
Плюсы: проверка байтов (наша защита от не того образа), безопасное снятие, карантин, единый лог.
**Не проверено [?]:** как VISE траллит функции, начинающиеся с AVX (у нас MinHook споткнулся на `0x55B53D0`,
пришлось делать `redirectCall` в lod.cpp); нужен тест на нашем списке целей.

### 3.2. Мод как плагин VISE

Наш `RockstarEditor.dll` можно собрать и как VISE-плагин (`plugins/`): фибры для спавна/одевания вместо наших
асинхронных задач, HUD/клавиши/пауз-меню без своего ввода, события и read_log, изоляция сбоев на границах плагина,
перезагрузка под управлением VISE (механика для нативных плагинов — проверить [?]). Сейчас мод живёт отдельно,
в `mods/` vodka; это не мешает (§8).

---

## 4. Встроенные нативы и сервисы VISE

### 4.1. Спавн с отслеживанием (`vise_builtins.hpp`, namespace `vise::spawn`) [Ф]

`VISE::_CREATE_PED/_CREATE_VEHICLE/_CREATE_OBJECT` (очередь), **отслеживаемые variants** `_CREATE_PED_TRACKED` и др.
→ request id → `_CREATE_RESULT(id)` → `{state: pending/ready/failed, entity}`, `_CREATE_RELEASE(id)`.
`_GIVE_ITEM_TO_PED(ped, item, count, fit)` с режимами keep/swap_drop/swap_remove/store; `_SET_ENTITY_CAN_BREAK`.
Это готовый ответ на наши грабли «create task did not finish» и лимиты владельца (98 машин / 120 педов) —
но лимиты игры он не снимает [Д].

### 4.2. Гардероб/предметы (`vise::wardrobe`) [Ф]

`_WARDROBE_ITEM_COUNT/_GET_ITEM/_HAS_ITEM/_ADD_ITEM` (по педу или инвентарю), `_WARDROBE_GRANT(item, slot, mode)`,
`_WARDROBE_GRANT_V(+variant)`, `_WARDROBE_SLOT_OF(item)`. Связано с каталогом §2.2 (outfit-семья) и `wardrobe_shop.luau` (§6).

### 4.3. Машины (`vise::vehicle`) [Ф]

- **Параметры деталей:** `_GET_VEHICLE_PART_PARAM_F32/I32/BOOL(veh, part_id, param_id)`, `_SET_…`, `_RESET_…`,
  `_GET_VEHICLE_PART_COUNT`, `_GET_VEHICLE_PART_ID_AT`, перечисление всех параметров машины: `_GET_VEHICLE_PARAM_COUNT`,
  `_GET_VEHICLE_PARAM_AT(i)` → `{param_hash, tag}`. **Прямой путь к пункту 7:** дамп всех параметров детали → найти
  параметры урона → писать/восстанавливать.
- Handling: `_GET/SET_VEHICLE_HANDLING_F32`, `_RESET_VEHICLE_HANDLING(_FIELD)`, перечисление полей с именами.
- Mod kit: хэш кита, группы, элементы. Пластина (`_SET/GET_VEHICLE_PLATE_TEXT`), краска (каталог, `_GET_PAINT_RGB`),
  пресеты, световые группы, `_VEHICLE_KIT_ADD` (свой кит в магазин).
- Мост ViceHook тоже умеет `getVehicleParts/addVehiclePart/removeVehiclePart` (§7).

### 4.4. Прочее (`vise::ui`, `vise::text`, `vise::timecycle`, `vise::gps`, `vise::economy`, `vise::subtitle`) [Ф]

Субтитры/объективы/подсказки (`_SHOW_OBJECTIVE`, `_SHOW_HINT`, `_CLEAR_*`), текстовые метки (`_SET_TEXT_LABEL` и др.),
переменные таймсайкла (`_SET_TIMECYCLE_VAR_OVERRIDE`), GPS-маршруты, деньги/банк. Для редактора пригодятся
подсказки/метки; таймсайкл — управление временем клипа.

### 4.5. Сервис поз `vise.anim_pose.v1` + `VISE::_PED_BONE_*` [Ф]

Пер-костный FK-оверрайт. Структура `vise_anim_pose_override_v1`:

- `bone` — **JOAAT32 от имени кости в нижнем регистре**;
- `flags`: `WRITE_ROTATION` (кватернион rot_x..w), `WRITE_TRANSLATION` (pos_x..z), `ADDITIVE` (иначе replace), `WRITE_SCALE`;
- `weight` 0..1 (бленд), `ttl_ms` (0 — до clear; положительный — истекает), `owner_tag` (куки вызывающего).

API: `set_override(ped, owner_tag, override)`, `clear_ped(ped)`, `clear_owner(tag)`, `is_hook_active()`
(1 — FK-хук VISE установлен). Не слот хост-таблицы, а отдельный сервис; Luau-плагин экспортирует
`vise_luau_set_anim_pose_bridge` для привязки/отвязки таблицы [Ф]. Скриптовый путь — 7 встроенных нативов
`VISE::_PED_BONE_*`, обёрнутых в `pose_helpers.luau` (rot/offset/scale/blend) [Ф].

**Что можно писать [?]:**
- Пункты 2/10 (кисти, дёрганье): у нас установлено, что движок кладёт позу кистей **после** нашей точки захвата.
  Если FK-оверрайт VISE стоит ещё позже — это готовый канал для рук: наложить записанные позы костей кистей и
  посмотреть, переживают ли их IK движка. Требуется эксперимент в игре.
- `tilt`/корень (пункт 18): оверрайт корневой кости как альтернативный путь возврата наклонённой матрицы.
- Фото-режим/позы для скриншотов без нашего редактора.

**Осторожно:** на какой функции стоит FK-хук VISE — не установлено [?]; возможна связка/конфликт с нашим
`0x4DA5740` (§8). `is_hook_active` и vise.log — первые точки проверки.

---

## 5. Luau-рантайм (`vise-luau.asi`)

API из README пакета [Ф], что нам полезно:

- **Исполнение:** `vise.on_tick(fn)`, `vise.wait(ms)`/`WAIT`, `vise.on_unload(fn)` (до 8 на скрипт; на
  "reload"/"removed" нативы ещё работают — можно чистить что создал).
- **Нативы:** `vise.native.available/resolve/handle_valid/call(target, "<args>-><rets>", …)` — сигнатурные слоты
  (`i32/u32/b/f32/i64/u64/h/v3/str/buf`); u64-возвраты строкой `"0x…"`. Ошибки хоста — ловимые `pcall`-ошибки.
  `vise.native.interface_call(type_id, slot, sig, …)`.
- **Память:** `vise.memory.read(addr, size)` (до 4096 байт в buffer) и `read_string(addr)` — **проверенные чтения,
  не падают**; записи нет [Ф]. Годится для проверок offset'ов из notes (LOD-байт `comp+0x98`, frozen `entity+0x36`,
  population type) без пересборки C++.
- **Ввод:** `vise.input.is_down/just_pressed` (имена клавиш), геймпад (SDL3 → XInput → GameInput fallback;
  `pad_backend()`), в офлайн-хосте — поддельный ввод.
- **События:** `vise.events.on/off/emit` — шина между скриптами, автоочистка при reload.
- **Хранилище:** `vise.storage.get/set/remove/clear/keys` — JSON KV на скрипт, `<scripts_dir>/.data/`.
- **UI:** `vise.ui.available/on_menu/on_hud` (рендер-поток, каждый кадр), виджеты (окна, кнопки, слайдеры, цвета),
  `draw_rect/text/line/image`, шрифты, `measure_text`. Нативы внутри UI-колбэков запрещены [Ф].
- **Скриншоты:** `vise.screen.capture_png(path, opts)` — кадр окна игры через Windows Graphics Capture
  (crop, max sizes), файлы в `vise_exports/` под scripts_dir; `save_rgba_png` — свои пиксели. **Для артефактов
  (пункты 11, 14) — снимать самим, не ждать скриншотов.**
- **Производительность:** `vise.perf.stats/reset/now_ms` (по-скриптовое время тика, память) — `docs/modder-dx.md`.
- **Прочее:** `vise.audio` (WAV/Opus, позиционные), `vise.modshop` (части в магазин), `vise.vehicle.durability`
  (крэмпл-правила, бронированные стёкла), `vise.story.*` (инспекция/запуск story-скриптов; мост к `flowRun`, §7).

Пакеты и hot reload [Ф]: папки-пакеты с `vise.mod.json` (`scripts/lib` через `require("@/…")`, ассеты `@/assets`),
watch-каталог с двумя снимками за 250 мс, last-good-версия при ошибке, `vise_luau_watch_directory`.
Лимиты: исходник ≤ 256 КиБ, 64 скрипта (макс 256), 8 МиБ аллокатор на VM, 20 000 safepoint'ов на init/resume,
лог 16 сообщений × 256 байт за тик; песочница: без `print/os/io/debug/require/loadfile/dofile` как глобалов
(`require` библиотек — через механизм пакетов/lib) [Д].

---

## 6. Готовые библиотеки и примеры бандла [Ф]

`scripts/lib/` — что пригодно как опорный код или инструмент:

| Библиотека | Что делает | Нам куда |
|---|---|---|
| `pose_helpers.luau` | обёртка 7 `VISE::_PED_BONE_*` (rot/offset/scale/blend) | эксперименты с костями (§4.5) |
| `anim_graph.luau`, `anim_visualizer.luau` | графы/визуализация анимаций | отладка поз (пункты 1, 2, 10) |
| `npc_director.luau` | спавн NPC: запрос/освобождение модели, ground-Z snap, claim миссии, async-очереди, пресеты поведения | наши спавн-грабли (лимиты, «create task did not finish») |
| `wardrobe_shop.luau` | одежда в гардероб/магазин игры | пункт 8 (эталон работы с/item-семейством) |
| `door_helpers.luau` | двери | пункт 5 |
| `vehicle_helpers.luau`, `vehicle_telemetry.luau`, `vehicle_parts_tuning.luau` | машины | пункты 7, 17 |
| `world_helpers.luau`, `world_nav.luau`, `world_director.luau` (пример) | мир | пункт 5, зачистки |
| `debug_inspect.luau`, `debug_draw.luau`, `native_inspector.luau` (пример) | инспекция сущностей/нативов | диагностика |
| `entity_meta.luau` | метаданные на entity-хэндлы с GC-очисткой и storage-персистом | учёт сущностей клипа |
| `prompt_hub.luau`, `prompt_helpers.luau` | координация интерактивных подсказок | UI-подсказки редактора |
| `mission_flow.luau`, `state_machine.luau` | flow/состояния | обвязка сцен |
| `ui_kit*.luau` (10 файлов) | полный UI-кит (плотность 4K, страницы, пауза) | если делать UI на Luau |
| `freecam.luau`, `photo_mode_director.luau` | свободная камера | сравнение с нашим редактором |
| `perf_hud.luau`, `session_logger_hud.luau` | HUD профиля/сессии | диагностика тиков (пункт 10) |
| `test_custom_clothing_mod.luau` | пример одежды | пункт 8 |

`docs/modder-dx.md` [Ф]: по-скриптовый профайлер `vise.perf`, компактная плотность UI для 4K, `entity_meta`, `prompt_hub`.

---

## 7. Мосты ViceHook и ScriptHook-VI

### 7.1. ViceHook.dll (чистая комната VISE) [Ф/Д]

Репортит `0x002200`, экспортирует **351/351 функций ViceHook 0.34.0** + 5 привязок хоста. Что из этого наше:

- **Скриптовые фибры** `scriptRegister/scriptWait` — cooperative-волокна на скрипт-тике (наши фоновые задачи:
  выдача оружия, одежда, спавн — как в их `src/spawn.cpp`, который мы уже цитируем в notes).
- **Нативы** `nativeInit/nativePush64/nativeCall/nativeExists` — 64-бит хэши, 16-байтные сущности, векторы.
- `nativeWatch` — до 4 вотчеров на известный натив (PLAYER_PED_ID и неизвестные отклоняются), автоочистка при выгрузке.
  Наш тик на 8 нативах не заменит, но для точечной диагностики (напр. позы) пригодно.
- `getVehicleParts/addVehiclePart/removeVehiclePart` — детали машины через нативы игры (пункт 7; что нативы
  запрещают, то и не работает).
- `mapMarkerAdd/AddForEntity/Move/Remove/Name` — блипы (координата или следование сущности): можно отмечать
  сущности клипа в мире.
- `holdGameSaves/dropHeldSaves/autosaveRunning` — держать сюжетные операции 0/1 и автосейвы фрирума (полезно,
  чтобы эксперименты с записями не портили сейвы; hold истекает сам).
- `flowRun(line, out, cap)` — сюжетный контроллер 1.0.2.1: `status`, `active`, `jump NODE`, `launch SCRIPT`
  (mission replay через VISE story controller). Не наша задача, но запись/прогон миссий — опция на будущее.
- `unloadHandlerRegister` — колбэк выгрузки на скрипт-потоке игры (чистить.spawned-сущности; нативы внутри
  разрешены, spawn-экспорты внутри — нет).
- Оверлей: `drawRect/drawText/createTexture/drawImage/showNotification` + `drawTextFont/drawPoly/drawLine/
  beginMask/endMask` (6 шрифтов Windows, фон через Direct2D поверх DX12-оверлея VISE).
- Служебное: `getGameBase/getGameVersion/getHookVersion/logLine/getPatterns` (диагностика движка по паттернам),
  `getNativeCount`, `pluginsReload/getPluginCount/getPluginInfo`, `getHookKey/setHookKey` (ViceHook.ini),
  `gameInView`, `keyToText/getTextWidth`, `blockGameKey/blockGameInput/getPadState`.
- Опциональный экспорт `ViceHookOnLoad` в .asi — один раз на загрузку, вне loader lock (нативы внутри запрещены).

### 7.2. ScriptHook-VI bridge (ABI 1.0–1.14) [Ф]

- **`game_find`** — паттерн-скан образа (PatternScanner); **`game_call`** — защищённый вызов любой функции по
  адресу (0..12 аргументов, `invoke_guarded`). Наши прямые вызовы движка (`0x6F6AD0` LOD, `0x55B53D0`,
  `0x4DA4DB0` rebuild) можно гонять через guard вместо «голых» вызовов из тика.
- `game_hook/game_unhook` — **UNSUPPORTED by design**: хуки только через VISE `register_hook` (§3.1) или MinHook.
- `world_get_all/entity_ptr/static_ptr` — не поддерживаются (прямого обхода пула по ABI нет); `global_ptr` —
  NULL (в GTA VI нет глобального массива).
- Полный `shvi_api` 1.14: лог, клавиши, HUD-подсказки/субтитры, `ped_create`, `notify`, `texture_load`, `draw_image`.

### 7.3. Заголовки совместимости [Ф]

`include/compat/` в SDK kit: `vicehook/main.h`, `vicehook/nativecaller.h`, `vicehook/types.h` (компиляция против
`ViceHook.lib` из цели `vise_compat_vicehook`), `shvi/shvi.h|hpp` (C11/C++20), `vise_compat.hpp`
(`EntityRef`, `Vec3Cell`, `engine_hash()`, `wait_ms()`, `invoke_hash<R>()` поверх `<vise.hpp>` без внешних DLL).
Существующие ViceHook-.asi можно компилировать без переписывания [Д].

---

## 8. Замечания по интеграции и конфликты

1. **`0x4DA5740` — три претендента** [Ф/Д]: наш мод (MinHook, запись поз), FK-хук VISE (vise-luau, локация не
   установлена [?]), `ViceEditor.asi` (предупреждение пункта 19 — в `plugins/` не класть). Перед экспериментами
   проверить: vise.log, `is_hook_active`, поведение `register_hook` (`ALREADY_REGISTERED`).
2. **AVX-функции** [?]: MinHook не траллит `0x55B53D0` (начинается с AVX) — у нас `redirectCall` в lod.cpp.
   Механизм VISE hooks неизвестен: протестировать на нашем списке целей до миграции.
3. **Наш мод остаётся отдельным** DLL в `mods/` vodka; VISE-плагины — в своём `plugins/`. Загрузчики разные
   (VODKA «Native mods» не хостит VISE plugins — troubleshooting в README бандла). Клавиши не пересекаются:
   наш F1–F3, vodka F5–F8/F10, VISE Menu Insert, Kerosene F4, reload ViceHook — Scroll Lock (`ViceHook.ini`).
4. **Оверлей:** для рисования ViceHook-мостов/Kerosene нужно `enable_overlay = true` в vise.ini [Д].
5. **vise-luau watch:** our Luau-инструменты кладём в `scripts/` бандла — hot reload без рестарта игры.
6. **Безопасность проб:** `vise.memory.read` — проверенное чтение (не fault'ит); записи из Luau нет вообще —
   эксперименты с памятью из скриптов не могут уронить игру записью [Ф].
7. **Каталог нативов грузится хостом** (`resolve_native_name` работает изloaded-карты сборки) — в C++-плагине
   можно не носить свои таблицы хэшей [Ф].

---

## 9. Что можно писать уже сейчас (по приоритету)

1. **Luau: проверка `SET_VEHICLE_LOD_MULTIPLIER` на сидящих** (открытый вопрос `vlod` из notes: люди в креслах
   клипов не рисуются). Скрипт: найти сидящих, включить множитель, смотреть. ~30 строк, без пересборки C++.
2. **Luau: скриншоты по клавише** (`vise.screen.capture_png`) — доказательства артефактов (пункты 11, 14)
   снимаем сами.
3. **Luau: диагностический HUD** (`vise.ui.on_hud`): тики/сек, кадры без тика, LOD ближайших тел — вместо
   раскопок лога (пункт 10).
4. **Инструменты:** вписать `natives.1.0.2.1.json` в `tools/names.py` / `exe_tool.py` (хэш → имя → RVA → дамп);
   назвать безымянные нативы в `docs/research/`.
5. **Пункт 9 (вылет):** разобрать ядро `TASK::IS_PED_IN_WRITHE` (rva `0x044C06E0`) — натив теперь именован.
6. **Пункт 8 (одежда):** эксперимент `_FETCH_OUTFIT_COLLECTION_KITS_ASYNC` / `_FILL_OUTFIT_COLLECTION_WITH_FILTER_ASYNC`
   в новой сессии игры (семантика не проверена [?]); опоры — `wardrobe_shop.luau`, `test_custom_clothing_mod.luau`.
7. **Пункт 7 (повреждения):** дамп всех параметров деталей (`VISEVPMC/VISEVPMI` или перебором part_id/param_id)
   на битой машине → найти параметры урона → запись/восстановление в клипе.
8. **Пункт 5 (двери):** door-нативы + `door_helpers.luau`; у нас уже есть адреса таблицы дверей (notes:
   game+0x7C22888) — сверить с именованными нативами.
9. **C++: пилот VISE-плагина** (`vise_plugin_init` + `register_hook` на pose pass): сначала офлайн через
   `vise-sdk-host.exe` (init/тики/shutdown без игры), потом в игре; заодно тест AVX-хуков (§8.2).
10. **Эксперимент FK-оверрайд для кистей/tilt** (§4.5) — после проверки, где стоит FK-хук VISE.

Пункты 17, 1, 15, 18 по-прежнему идут через исходники ViceEditor (пункт 19: `wheels.cpp`, `posematch.h`,
`climb.h`, `applyVehicleState`, хук ткани `0x048B0590`) — VISE их не заменяет, но каталог нативов и Luau-
диагностика там помогут.

---

## 10. Не проверено (открытые вопросы)

- На какой функции стоит AnimPose FK-хук VISE; как он Chain'ится с нашим `0x4DA5740` [?].
- Держит ли VISE `register_hook` AVX-начала (наш caso `0x55B53D0`) [?].
- Гарd'ятся ли вызовы `invoke_native` внутри (изоляция сбоев на нативах) — для пункта 9 важно [?].
- Механика hot reload нативных VISE-плагинов (перезагрузка без рестарта игры) [?].
- Семантика `_FETCH_OUTFIT_COLLECTION_KITS_ASYNC` / `_FILL_..._WITH_FILTER_ASYNC` (решает ли межсессионность) [?].
- Полное совпадение RVA каталога с нашим `src/sites.h` — проверены точечно (SET_GAME_PAUSED, FREEZE_ENTITY_POSITION) [Ф]; остальное не сверялось.
- `vise-mod-test.exe`: поведение поддельного ввода в офлайн-хосте [Д].