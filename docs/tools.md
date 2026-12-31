# Офлайн-инструменты и справочники

> **Правило (AGENTS.md, 30.12.2026):** инструменты и скрипты хранятся в репозитории (`tools/`), а не в
> `Temp\opencode` — Temp затирается между сессиями, так уже потеряны часть скриптов (ниже, «Утрачено»).
> Temp — только черновики; всё ценное переносится в `tools/` до конца сессии.
> Клипы-источники: `D:\Games\GTA\vodka-amd\mods\RockstarEditor\Clips`.

## Текущие (в репозитории, `RockstarEditorVI/tools/`)

| Скрипт | Что делает |
|---|---|
| `clipinfo.py` | Сводка клипа: треки, эффекты, wrecked, двери. На version 16 рассинхронизировался (MemoryError) — для v16 см. `clip_tracks.py` |
| `person_track.py` | Дамп трека Person вокруг таймкода (места, состояния, время поз) на базе `clipinfo.load()` |
| `clip_tracks.py` | Собственный парсер клипа v16 (зеркалит `saveClip` в `src/clip.cpp`): дамп мест/состояний/poz ключей трека в окне времени, выбор трека по близости к точке (`-1257.5 7050.6 29.6`) или номеру (`track=7`), `ptimes=a,b` — числа самого `repairRebase` вокруг всплеска |
| `ragdoll_analyze.py` | Разбор `sync:`-строк лога (место записи vs тело по тикам) — использовался для дёрганья 24–34.5 с клипа 05:01 |
| `build.bat` | Release-сборка мода и офлайн-тестов (vcvars64 + cmake; цели RockstarEditor, selftest, exportsim, clipdump) |
| `test.bat` | Офлайн-тесты: ctest Release с выводом ошибок |
| `exe_tool.py`, `names.py` | Разбор образа игры: нативы и RVA; хэши моделей, имён и эффектов |
| `natives.py` | Запрос к базе нативов ViceHook (корень хаба `ViceHook/data`): `name <подстрока>`, `hash 0x…`, `cluster <слово>` (с evidence), `rva 0x…`. Сверка сигнатур/хэшей мода с базой (build 111, T4: id части = joaat имени) |
| `tests/objsetup.cpp` (цель CMake `objsetup`, ctest) | Офлайн-тест Objects/Studio: сериализатор `.studio`, modelHash-векторы, каталог 4773/19, matchSetups, pose-математика, 20k fuzz (build 111) |
| `flicker.py`, `gameconsole.py`, `gamekey.py` | Вспомогательные игровые/диагностические скрипты (мерцание, консоль, клавиши) |

В репозитории также `tests/clipdump.cpp` (цель CMake `clipdump`): дамп трека клипа **после** загрузочных
repair-проходов без игры — `clipdump "<clip id>" <трек> <t0> <t1>`; файл клипа должен лежать в
`<exe>\RockstarEditor\Clips`.

## Утрачено (жили в `Temp/opencode`, затёрты очисткой; описания — для истории)

| Скрипт | Что делал |
|---|---|
| `clipread.py` | Библиотека чтения клипов до версии 13: `load`, `decode(track, i)` → кости `[qx qy qz qw px py pz qs ps]`, `place_at(track, t)` |
| `preflight.py` … `preflight4.py` | Первые проходы по клипам: частота поз машин против расстояния; задачи 14/15/17/8; имена костей колёс по хешам; первый кадр игрока |
| `wheels17.py` | Вращение костей машины по ключам позы: поиск колёс через суммарный поворот |
| `junior_watch.py`, `jtrace.py`, `jpass.py` | Наблюдение за сессиями junior-агентов; разбор job-трека лога (`dev jtrace <n>`) |
| `dbg.exe` | Простейший отладчик: место исключения и стек падающего exe |

Если что-то из этого понадобится — писать заново по описаниям (форматы — в `src/clip.cpp`, `src/pose.cpp`).

## Справочники и декомпиляция (в Temp — НЕ сохраняются правилом; при утере восстановить)

| Что | Где |
|---|---|
| Redemption Editor (модель для подражания, RDR2) | `Temp/opencode/reference/redemption-editor-main` |
| Декомпиляция GTA 6 (этот билд, SHA-256 `e95020b2fa4a721d`) | `Temp/opencode/reference/gta-6-decompile/src` (978 МБ) |
| Инструменты декомпиляции | `Temp/opencode/tools`: `decompile.py -g\|-l N <rva>`, `x.py str\|callers\|callees\|fn\|find\|bytes\|c`, `ins.py <rva> <count> [<fault rva>]` |
| Таблица нативов ViceHook (имена и id) | `Temp/opencode/reference/vicehook-native_table.inc`; словарь имён 0.38 — `D:\Work\modding\ViceHook\data\native-names.json` (в репозитории ViceHook) |
| Исследования | `Temp/opencode/research2/FACE.md`, `DECALS.md`; копия в `docs/research/` — в репозитории |
| Знания мода | `RockstarEditorVI/docs/notes.md`, `RockstarEditorVI/docs/research/*.md` |

## Игровые dev-команды (вводятся в редакторе мода)

| Команда | Что даёт |
|---|---|
| `jsync <сек> [трек]` | Таймлайн одного тела: место записи vs место тела каждый тик, наклон, поза |
| `jrate` / `jslots` | Частота pose-job каждого тела в секунду и её ровность |
| `jcatch [сек]` | Ловец: где движок оставил тело и кости против записи |
| `skel [трек]` | Дамп скелета тела (имена костей, группы) |
| `wheels <имя>` | Дамп колёс ближайшей машины из памяти |
| `doors` | Двери машины игрока: состояние по памяти и нативам, группы скелета |
| `probe99 [0\|1]` | Диагностика нативов повреждений транспорта (сборка 99): прогон по машинам на сцене; см. `build-99.md` |
| `okeys 1` | Одежда дублёров по ключам вещи (клипы другой сессии) |
| `hands 1` | Кисти из скелета при воспроизведении |
| `tilt 1`, `seatpose 1`, `nospawn 1` | Тесты сборки 87 (см. `STATUS.md`) |
| `jtrace <n>` | Трек job-ов позы в лог |
