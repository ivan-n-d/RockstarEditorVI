# Офлайн-инструменты и справочники

> Всё лежит вне репозитория, в `C:\Users\kreux\AppData\Local\Temp\opencode` (рабочий каталог агента).
> Клипы-источники: `D:\Games\GTA\vodka-amd\mods\RockstarEditor\Clips` (12 клипов, 24–25.12.2026).

## Скрипты чтения клипов (Python, в `Temp/opencode`)

| Скрипт | Что делает |
|---|---|
| `clipread.py` | Библиотека: читает клипы до версии 13. `load(path)` → словарь; `decode(track, i)` → строки костей `[qx qy qz qw px py pz qs ps]`; `place_at(track, t)` → место/поворот. Форматы: место — 8 float (время, xyz,quat); поза — на кость 6 байт поворот + 12 место, маски «unset» |
| `tools/clipinfo.py` (в репозитории) | Сводка клипа: треки, эффекты, wrecked, двери |
| `person_track.py`, `clip_tracks.py` | Дамп трека Person вокруг таймкода: места, состояния, время поз; выбор трека по координатам или номеру. `clip_tracks.py` — собственный парсер v16 (зеркалит `saveClip`); `clipinfo.load()` на version 16 рассинхронизировался (MemoryError) |
| `preflight.py` | Первый проход по всем клипам: частота ключей позы машин против расстояния |
| `preflight2.py` | Задачи 14/15/17/8: смещение игрока от машины, треки подъёмника 04:16, частота захвата машин, категории вещей |
| `preflight3.py` | Имена костей колёс по хешам (не найдено); наборы вещей одной модели по клипам |
| `preflight4.py` | Первый кадр игрока (первые 30 ключей мест); скорости подъёмника |
| `wheels17.py` | Вращение костей машины по ключам позы: поиск колёс через суммарный поворот |
| `junior_watch.py <session id>` | Наблюдение за сессией junior-агента во время его работы |
| `jtrace.py`, `jpass.py` | Разбор job-трека лога мода (`dev jtrace <n>`) |
| `dbg.exe` | простейший отладчик: место исключения и стек падающего exe |

## Справочники и декомпиляция

| Что | Где |
|---|---|
| Redemption Editor (модель для подражания, RDR2) | `Temp/opencode/reference/redemption-editor-main` — `docs/architecture.md`, `docs/research/*.md` |
| Декомпиляция GTA 6 (этот билд, SHA-256 `e95020b2fa4a721d`) | `Temp/opencode/reference/gta-6-decompile/src` (978 МБ) |
| Инструменты декомпиляции | `Temp/opencode/tools`: `decompile.py -g\|-l N <rva>`, `x.py str\|callers\|callees\|fn\|find\|bytes\|c`, `ins.py <rva> <count> [<fault rva>]` |
| Таблица нативов ViceHook (имена и id) | `Temp/opencode/reference/vicehook-native_table.inc` |
| Исследования | `Temp/opencode/research2/FACE.md` (лицо, эксперименты E1–E5), `DECALS.md` |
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
| `okeys 1` | Одежда дублёров по ключам вещи (клипы другой сессии) |
| `hands 1` | Кисти из скелета при воспроизведении |
| `tilt 1`, `seatpose 1`, `nospawn 1` | Тесты сборки 87 (см. `STATUS.md`) |
| `jtrace <n>` | Трек job-ов позы в лог (разбор: `jtrace.py`) |