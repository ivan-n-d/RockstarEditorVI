# Поиск в сети: нативы повреждений/деформации кузова (30.12.2026, ред. 3)

> Проверено по всем доступным источникам билда 1.0.2.1. Вопрос: есть ли нативы (или offset'ы) для
> попанельной деформации «вмятин», которых не хватает в задаче 7. Ответ: **нет ни в одном из публичных
> каталогов**; ограничение подтверждается сообществом, а не только нашим реверсом.
> Редакция 2 — по слову пользователя: добавлена сверка со всеми каталогами (не только Kerosene),
> исправлены ложные «расхождения» первой редакции, найдены freshness-даты источников и один новый
> кандидат по колёсам.

## Что проверено (полный охват)

1. **Локальный `VISE-Runner-Bundle-1.1.0-windows-x64/profiles/natives.1.0.2.1.json`** — 6829 нативов,
   хэш + канон. имя + **бинарно сверенный RVA**; источник в шапке файла: `ragetools/vi-natives
   (rage.tools/#/gta6/natives)` + reditec/openrage + RVA-сверка по VISE handlers.tsv.
2. **Kerosene Research hub** (`kerosene.gg/research`, JSON/md API для агентов) + каталог
   `kerosene.gg/research-db/natives.json` — 6829 нативов билда 1.0.2.1: имя, namespace, Joaat-id,
   **handler RVA в game_scarlett_master.exe**, аргументы, confidence-теги (verified/corroborated/
   inferred/guide). Страница `vehicles/known-limits`:
   - *Dents* — «None found that reads them» [evidence: code]; единственный observable-прокси удара —
     потеря скорости («A hit seen by the speed lost», Auto Repair).
   - Прочее на будущее: чтение грязи — «unnamed natives read it, found for 0.15.0» [code]; handling-
     значения не читает никто (ViceHook читает/ставит их сам); `SET_VEHICLE_SIREN` — «not in this game
     build» [run]; grip/brake force — нет нативов.
3. **ViceHook** (`0x000NULL/vicehook`, pushed **2026-12-30** — самый свежий источник на сегодня):
   - `data/natives-1794606036.json` — та же таблица NativeDB: **6829 нативов**, build
     `game_scarlett_master.exe 1.0.2.1`, pe_timestamp 1794606036; формат «same as
     crossmap/gta6_xbox_1.0.2.1.json»; confidence: verified-* = проверено вручную по поведению,
     corroborated/inferred/guide/unnamed.
   - `data/native-names.json` — **2016 имён**, которые ViceHook дало нативам без имён (проверяются
     кодом/лейаутом; «No addresses»).
4. **ragetools/vi-natives** (канон, из которого собран наш локальный профиль) — pushed
   **2026-12-08**; в дереве репо нет natives-JSON (только `natives/`-доки, enums, game-events,
   structs) — генерируемый JSON выходит артефактом CI (`build-natives-json.yml`), не коммитом.
5. **awesome-gta6-reverse-engineering** (Ahmet-Dedeler) — индекс RPF9/форматов и хуков; раздела про
   нативы повреждений нет.
6. Прямой `websearch` из среды отдал HTTP 403; инструмента `webfetch` в каталоге сред нет
   (проверено поиском по каталогу) — всё получено прямыми fetch'ами по API/сырым URL источников.

## Сверка нашего `game.h` (161 хэш) со всеми тремя каталогами

- **Missing: 0** во всех трёх каталогах (локальный профиль, Kerosene, ViceHook-таблица): каждый
  хэш нашего `game.h` найден, RVA совпадают.
- **Исправление ложной тревоги редакции 1**: «расхождения» по `SMASH_WINDOW` и `SET_SIREN` —
  артефакт поиска по имени, а не отсутствие:
  - `SMASH_WINDOW 0x6E20D1C36CF323AE` (RVA `0x4A95660`, args entity,int) — есть во всех каталогах;
    канон. имя **SMASH_VEHICLE_WINDOW** (ViceHook name, inferred-medium). В Kerosene и в
    ViceHook-таблице он «unnamed» (`_0x…`), поэтому поиск по слову smash его не находил. Наш вызов
    (хэш + аргументы) корректен; стёкла у пользователя бьются именно им (плюс solid-collision +
    remove после 24 тиков).
  - `SET_SIREN 0xBF8DB1700AE93DC1` (RVA `0x4A94660`, args entity,bool) — хэш есть в таблице
    (VEHICLE, unnamed), но ViceHook дала имя inferred-high **другому** хэшу сирены:
    `SET_VEHICLE_SIREN 0x1B9107B9A2DDFF65`. Плюс known-limits говорит, что сирена в билде не
    работает [run]. Вывод: наш хэш сирены под вопросом — он под guard'ом, не критично; при
    интересе к сиренам перепроверить на `0x1B9107B9A2DDFF65`.
- Точечный повторный проход по таблице ViceHook на `DENT/DEFORM/CRUSH/PANEL` целыми токенами:
  **0 записей** (первичные «3 совпадения DENT» были артефактом фильтра по подстрокам).

## Новый кандидат по колёсам (к наблюдению S1.6.2 пользователя)

- **`SET_VEHICLE_CAN_DEFORM_WHEELS 0x62DC67671EB57C32`** [inferred-medium, ViceHook names] —
  единственный натив со словом DEFORM во всех каталогах; про деформацию **колёс** при столкновениях,
  не кузова. К «шуму/задвоению» колёс, которое пользователь видел в сборках 94+, прямого отношения
  может не быть (наше наблюдение — про рендер/компонент), но это единственная community-зацепка по
  deform-поведению транспорта; стоит попробовать на машинах клипа в следующей сборке (дёшево: один
  натив, guarded).

## Script Hook VI (по просьбе пользователя, ред. 3): не поможет — новых нативов нет

Пройшены все найденные проекты ScriptHook VI на GitHub:

- **jamubc/ScriptHookVI** (pushed 26.11) — только движок; README прямо говорит: «contains no data
  about any game: no addresses, no native function names and no build tables». Как источник
  нативов бесполезен.
- **nanoeray/ScriptHookVI** (pushed 15.12, ★5) — хук в духе ScriptHookV для Xbox title build
  930.048.020 под рантаймами darner/larp/VIctory Bogdy; `sdk/natives.h` — typed-обёртки,
  **6829 хэшей: набор побитово идентичен нашему VISE-профилю** (расхождений в обе стороны — 0).
  В шапке credits: «GTA VI NativeDB from ScriptHook VI (modpapi/scripthook-vi), CC BY 4.0».
  `IS_VEHICLE_WINDOW_INTACT 0xC1FA4ED3F186EF59` — тот же хэш, что у нас. DEFORM/CRUSH — нет.
- **GTAVIMod/Gloss-Hook-VI** (pushed 04.12) — `sdk/natives.h`: также ровно 6829 хэшей.
- **larpingvibecoder/gta-vi-scripthook** (pushed 23.11) — БД не распространяет: «ships the format
  and the tools; you build your database from your own copy of the game» (natives.tsv + генератор).
- **vi-city/vi-scripthook** (pushed 10.12) — только генератор (`types.tsv` = имена типов), хэш-данных нет.
- **Lechefdev/chiev-vi** (тренер, ★64, pushed 15.12) — распространяет полную NativeDB
  `nativedb/db/1794606036/` (natives.json 6.2 МБ, coverage.md, validation.md; NATIVEDB.md написан
  25.11): **6829 нативов = все обработчики в exe**, 6800 вызываются shipped-скриптами, 2258
  именованы (verified-high 20, verified-medium 18, verified-descriptive 22, **verified-deny 2 —
  «must never be called»**, corroborated 1165, inferred-high 41…). Валидация: layout-order naming
  95.2% консистентна (5 seeds × 300 held-out). Тот же pe_timestamp 1794606036 — та же таблица,
  что у ViceHook. Полезна как ссылка на статистику достоверности; deny-список — память на будущее
  (все ~160 нативов нашего `game.h` corroborated и работают в игре).
- **modpapi/scripthook-vi** — первоисточник NativeDB для ScriptHook VI: репо **404** (удалён/
  переименован); его БД живёт только в производных каталогах (nanoeray, ViceHook, chiev-vi).

Итог по Script Hook: все проекты сходятся на той же таблице NativeDB 6829 нативов билда 1.0.2.1;
ничего сверх уже проверенного Kerosene/ViceHook/локального профиля ни один из них не даёт, нативов
деформации кузова — ноль.

## Freshness: все каталоги — билд 1.0.2.1, ничего новее нет

| Источник | Записей | Дата/свежесть |
|---|---|---|
| локальный `natives.1.0.2.1.json` | 6829 | профиль VISE-бандла 1.1.0, RVA-сверка по handlers.tsv |
| Kerosene `research-db/natives.json` | 6829 | live API, билд 1.0.2.1 |
| ViceHook `data/natives-1794606036.json` | 6829 | репо pushed 2026-12-30; PE билда 1794606036 |
| ragetools/vi-natives (канон имён) | — (доки) | pushed 2026-12-08; JSON = CI-артефакт |
| ScriptHook VI-проекты (nanoeray, Gloss, chiev-vi) | 6829 каждый | pushed ноя–дек 2026; наборы идентичны |

Все источники сходятся на одном билде (`game_scarlett_master.exe` 1.0.2.1) и, по сути, на одной
линии NativeDB (6829); расхождения только в именах и confidence-тегах. Каталога под более новый
билд игры не существует.

## Вывод

- **Снято (ред. 3, после разбора словаря имён ViceHook):** утверждение «даже чтение вмятин не найдено
  никем» неверно — в `native-names.json` ViceHook есть полный API повреждений по частям
  (VI_GET/SET_VEHICLE_PART_DAMAGE[_RATIO] и др.), чтение уровня вмятин (VI_GET_VEHICLE_DEFORMATION_LEVEL,
  «среднее по dent-записям») и STORE/RESTORE_VEHICLE_CONDITION. Разбор с хэшами/RVA/evidence —
  `vicehook-038-natives-review.md`. Нативов именно на *визуальную* попанельную деформацию (отдельная
  вмятина как запись/рисуемая геометрия) по-прежнему нет, но damage-состояние частей и уровень вмятин
  читаются/пишутся — сначала диагностика в игре (сборка 99), RE образа только при мёртвых вызовах.
- Экосистема сошлась на одной таблице NativeDB: 6829 нативов билда 1.0.2.1 — все каталоги и все
  ScriptHook VI-проекты дают тот же набор (nanoeray — побитово идентичен нашему профилю). Новых
  хэшей/билдов не существует; первоисточник modpapi/scripthook-vi удалён с GitHub.
- Сверка хэшей `game.h` прошла чисто (161/161); ложные тревоги редакции 1 сняты, единственный
  открытый вопрос — хэш сирены (под guard'ом).
- Новая зацепка: `SET_VEHICLE_CAN_DEFORM_WHEELS` — попробовать на колёсах клипа (см. выше).

## Ссылки

- https://kerosene.gg/research/api?format=md — хаб исследований (md для агентов).
- https://kerosene.gg/research/vehicles/known-limits/ — таблица лимитов по машинам (строка Dents).
- https://kerosene.gg/research-db/natives.json — каталог 6829 нативов с RVA и confidence.
- https://github.com/0x000NULL/vicehook — `data/natives-1794606036.json`, `data/native-names.json`.
- https://github.com/ragetools/vi-natives — канон имён/хэшей (rage.tools/#/gta6/natives).
- https://github.com/Ahmet-Dedeler/awesome-gta6-reverse-engineering — индекс инструментов RPF9/форматов.
- https://github.com/Lechefdev/chiev-vi — тренер с полной NativeDB `nativedb/db/1794606036/`
  (coverage.md, validation.md); https://github.com/nanoeray/ScriptHookVI — `sdk/natives.h`
  (6829 обёрток, идентичны нашему профилю).
