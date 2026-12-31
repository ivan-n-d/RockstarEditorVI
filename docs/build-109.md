# Сборка 109 (31.12.2026): T1/T2/T4 — порядок переутверждения, повторный запрос дверей, задержка probehurt

> DLL `build\Release\RockstarEditor.dll` — MD5 `4eeba1759bf8186556d5528695480d8b` (собрана, rc 0),
> установлена в `D:\Games\GTA\vodka-amd\mods\RockstarEditor.dll` (старая 108-я — `RockstarEditor.dll.bak-108`).

## Что найдено по логу (субагент, `RockstarEditor.log`, 03:59:32 → 04:15:10)

- T1: `jsync` строк нет — только `synchronous give` (другой случай). `probehurt` ×2: 3 из 4 машин —
  `part none id 00000000`, ratio не меняется (0.000 → 0.000). `probe99`: одна машина с `bonnet`
  ratio 0.990 — SET его не меняет.
- T2: `dev: doors 1` — одна строка, дальше активности нет; `keepDoors` diagnostics затворены флагом `diagnostics`.

## Правки

### T1 — переутверждение ПОСЛЕ place/velocity
Было: `CAN_RAGDOLL=false`, `SET_ENTITY_HAS_GRAVITY=false`, `SET_ENTITY_COMPLETELY_DISABLE_COLLISION=(FALSE, TRUE)`
вызывались ДО `place` (setTransform) и ДО `SET_ENTITY_VELOCITY`. `SET_ENTITY_VELOCITY` после place
возвращала тело в физику — и velocity толкала его. Исправлено:
- после блока velocity добавлен повторный блок переутверждения флагов (каждый тик для «down»/рэгдолл,
  с фазовым сдвигом для остальных);
- «down»-тела (state kRagdoll/kDead или up.z < 0.5) не получают `SET_ENTITY_VELOCITY` вовсе.

### T2 — двери: повторный запрос, пока дверь не дойдёт до цели
Было: `doorAsk` переставал дёргать, как только `want` не менялся — если дверь не двигалась (замороженная
физика), повторного запроса не было. Исправлено:
- `keepDoors` читает фактический ratio через `game::doors` (readback) и повторяет
  `SET_VEHICLE_DOOR_CONTROL` каждый тик, пока `|want − have| > 0.02`;
- диагностика первого запроса больше не затворена флагом `diagnostics`.

### T4 — probehurt с задержкой
Было: `VI_SET_VEHICLE_PART_DAMAGE` + немедленное чтение в том же тике — ratio не менялся.
Исправлено: `Sleep(150)` между SET и readback, и перед повторным readback после restore.
Расширен `kPartWords` (39 слов вместо 22) для машин, у которых нет bonnet/hood.

## Проверка (ждёт игры)
1. T1: `jsync 10 9` на `2026-12-30 09.11.53` — лёжащее тело не дёргается на переходе и при контакте с ГГ.
2. T2: `doors 1` → клип с машиной: в логе `vehicle %d: door %d asked to move to %.3f` и
   `vehicle %d: door %d lagging … re-asked`; двери доходят до конца записи, машина не переворачивается.
3. T4: `probehurt` — `hurt 0.5 byMax: ratio` должен стать ~0.5, `restored` — вернуться к 0.
