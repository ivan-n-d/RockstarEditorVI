# Поиск в сети: нативы повреждений/деформации кузова (30.12.2026, ред. 2)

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

## Freshness: все каталоги — билд 1.0.2.1, ничего новее нет

| Источник | Записей | Дата/свежесть |
|---|---|---|
| локальный `natives.1.0.2.1.json` | 6829 | профиль VISE-бандла 1.1.0, RVA-сверка по handlers.tsv |
| Kerosene `research-db/natives.json` | 6829 | live API, билд 1.0.2.1 |
| ViceHook `data/natives-1794606036.json` | 6829 | репо pushed 2026-12-30; PE билда 1794606036 |
| ragetools/vi-natives (канон имён) | — (доки) | pushed 2026-12-08; JSON = CI-артефакт |

Все источники сходятся на одном билде (`game_scarlett_master.exe` 1.0.2.1) и, по сути, на одной
линии NativeDB (6829); расхождения только в именах и confidence-тегах. Каталога под более новый
билд игры не существует.

## Вывод

- Нативов на попанельную деформацию кузова **не существует ни в одном каталоге** (наш локальный,
  Kerosene, ViceHook/NativeDB, канон ragetools); даже чтение вмятин не найдено никем
  («None found that reads them»). Путь к «кузов деформируется» — только реверс образа (структура
  панелей по следам ударов) и/или хук движка обработки ударов; в задачах помечено как ограничение.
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
