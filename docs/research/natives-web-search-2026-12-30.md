# Поиск в сети: нативы повреждений/деформации кузова (30.12.2026)

> Проверено по свежим источникам билда 1.0.2.1. Вопрос: есть ли нативы (или offset'ы) для попанельной
> деформации «вмятин», которых не хватает в задаче 7. Ответ: **нет ни в одном из публичных каталогов**;
> ограничение подтверждается сообществом, а не только нашим реверсом.

## Что проверено

1. **Kerosene Research hub** (`kerosene.gg/research`, JSON/md API для агентов: `/research/api?format=md`).
   Раздел `vehicles/known-limits` — таблица «чего не хватает» по машинам. Строка прямо про нас:
   - *Dents* — «None found that reads them» [evidence: code]; единственный наблюдаемый признак удара —
     потеря скорости («A hit seen by the speed lost», Auto Repair).
   - Там же полезно на будущее: чтение грязи — «unnamed natives read it, found for 0.15.0» [code];
     значения handling нет ни у кого (ViceHook читает/ставит их сам); `SET_VEHICLE_SIREN` — «not in this
     game build» [run]; grip/brake force — нет нативов, только handling-поля ViceHook.
2. **Каталог нативов Kerosene** (`kerosene.gg/research-db/natives.json`, 6829 записей билда 1.0.2.1:
   имя, namespace, Joaat-id, **handler RVA в game_scarlett_master.exe**, аргументы, confidence-теги
   verified/corroborated/inferred/guide). Это второй независимый каталог поверх нашего `game.h`.
   Проход по ключевым словам:
   - `deform`, `crush`, `flatten`, `dent` (в смысле вмятины), `fender`, `hood`, `bonnet`, `repair` — **ноль**
     подходящих записей. Деформации панелей в каталоге нет ни у кого.
   - Есть и совпадают с тем, что мы уже портировали из Vice Editor: `SET_VEHICLE_TYRE_BURST`
     `0x7EBEF0D1E7E88C8D` (RVA `0x4A94C70`), `IS_VEHICLE_TYRE_BURST`, `SET_VEHICLE_TYRE_FIXED`,
     `GET/SET_VEHICLE_TYRES_CAN_BURST`; `IS_VEHICLE_WINDOW_INTACT` (`0xC1FA4ED3F186EF59`, `0x4A8ABD0`),
     `REMOVE_VEHICLE_WINDOW`; `SET_VEHICLE_DIRT_LEVEL`; двери: `SET_DOOR_ALLOWED_TO_BE_BROKEN_OFF`,
     `IS_VEHICLE_DOOR_FULLY_OPEN`, `GET_NUMBER_OF_VEHICLE_DOORS`, `TASK_OPEN_VEHICLE_DOOR`.
   - **Расхождения с нашим `game.h`, которые стоит сверить** (отдельная мелкая правка, не спринт):
     - `SMASH_WINDOW` (`0x6E20D1C36CF323AE`, наш хэш из Vice Editor) в каталоге под словом smash не найдено
       — возможно, имя другое или его нет в билде; стёкла у пользователя бьются, но не факт что этим нативом;
     - `SET_SIREN` — по known-limits «not in this game build»; наш вызов под guard'ом, но хэш стоит перепроверить.
3. **awesome-gta6-reverse-engineering** (Ahmet-Dedeler) — индекс RPF9/форматов и хуков; раздела про нативы
   повреждений нет; полезен как карта инструментов форматов, не нативов.
4. Прямой `websearch` из среды отдал HTTP 403; всё получено прямыми fetch'ами по API-эндпоинтам источников.

## Вывод

- Нативов на попанельную деформацию **не существует ни в нашем каталоге, ни в свежем community-каталоге
  Kerosene**; даже чтение вмятин пока не найдено никем («None found that reads them»). Единственный
  observable-прокси — потеря скорости при ударе.
- Значит путь к «кузов деформируется в клипе» остаётся один: реверс образа (декомпилированный src, поиск
  структуры панелей по следам ударов) и/или хук движка обработки ударов — как мы делаем с позой и тканью.
  Это отдельный тред реверса; в задачах помечено как ограничение, не баг.
- Бонус: `natives.json` Kerosene — повод один раз сверить все хэши нашего `game.h` против него (verified/
  corroborated RVA + confidence-теги); расхождения (SMASH_WINDOW, SET_SIREN) проверить первыми.

## Ссылки

- https://kerosene.gg/research/api?format=md — хаб исследований (md для агентов).
- https://kerosene.gg/research/vehicles/known-limits/ — таблица лимитов по машинам (строка Dents).
- https://kerosene.gg/research-db/natives.json — каталог 6829 нативов с RVA обработчиков и confidence.
- https://github.com/Ahmet-Dedeler/awesome-gta6-reverse-engineering — индекс инструментов RPF9/форматов.