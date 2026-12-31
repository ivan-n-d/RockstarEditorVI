# Сборка 110 (31.12.2026): T1/T2 — находки эксперта (Qwen4-Max, второй круг)

> DLL `build\Release\RockstarEditor.dll` — MD5 `443640c9c1a139088df07aa3ebcdf2fb` (собрана, rc 0),
> установлена в `D:\Games\GTA\vodka-amd\mods\RockstarEditor.dll` (старая 109-я — `RockstarEditor.dll.bak-109`).

## T1 — `CAN_RAGDOLL_FROM_PLAYER_IMPACT` + отмена per-tick переключения коллизии

Корень: мод глушил рэгдолл только одним флагом (`CAN_RAGDOLL`), а отдельный флаг
`SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT` (0x16F545DA2066C11A) никогда не вызывался — рэгдолл от
касаний игрока (нога/рука ГГ) оставался разрешённым.

Правки:
- `game.h`: добавлена константа `CAN_RAGDOLL_FROM_PLAYER_IMPACT = 0x16F545DA2066C11A`.
- `hold()` ставит `CAN_RAGDOLL_FROM_PLAYER_IMPACT=false` при создании дублёя.
- Оба per-tick блока переутверждения (до и после `place`) теперь зовут `CAN_RAGDOLL_FROM_PLAYER_IMPACT=false`.
- **Убрано** per-tick переключение `SET_ENTITY_COMPLETELY_DISABLE_COLLISION` (каждый тик для «down»-тел):
  оно коррупило физику (как предупреждал Vice Editor: «set once»).

## T2 — `speed=0` + fallback `SET_VEHICLE_DOOR_OPEN`

Корень: `SET_VEHICLE_DOOR_CONTROL` с `speed=1` пропускает шаг разблокировки (unlatch) и упирается
в ворота, которые abort'ят движение. `speed=0` включает разблокировку.

Правки:
- `keepDoors`: `SET_VEHICLE_DOOR_CONTROL(h, i, 0, want)` вместо `(…, 1, want)` (оба места).
- После 5 тиков отставания (`doorLag >= 5`) — fallback `SET_VEHICLE_DOOR_OPEN(h, i, false, true)`.
- Добавлено поле `doorLag[8]` в `Actor`.

## T4 — отложено до диагностики

`VI_SET_VEHICLE_PART_DAMAGE` — это event, а не прямая запись: на «инертном» дублёе (held out of
physics) dispatch идёт в никуда. Прямой write в damage record требует нового Site (damage-component
getter, другой пул, чем `S_VEHICLE_COMPONENT`). Сначала проверить активную vs инертную машину
(`probehurt` на движущейся/взаимодействующей машине) — если на активной работает, значит причина в
listener-gate; тогда писать напрямую в damage record.
