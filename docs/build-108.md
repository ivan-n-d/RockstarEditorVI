# Сборка 108 (31.12.2026): T4 — probehurt по частям, ViceHook 0.38.1 / VISE 1.2.2

> DLL `build\Release\RockstarEditor.dll` — собрана (MSBuild Release, rc 0). В игру не ставилась.

## Обновления, зафиксированные 31.12

- **ViceHook 0.38.1** (`D:\Work\modding\ViceHook`, `git pull`, HEAD `f77563ec`).
  По release notes 0.38.1 это «0.38.0 + один crash fix + vicerpf 0.17.1 / loader 0.2.10» —
  новых нативов повреждений нет. Нативы `VI_GET/SET_VEHICLE_PART_DAMAGE[_RATIO]`,
  `VI_GET_VEHICLE_PART_MAX_DAMAGE`, `VI_STORE/RESTORE_VEHICLE_CONDITION` уже были в 0.38.0.
- **VISE-Runner-Bundle-1.2.2-windows-x64** (был 1.1.0), **VISE-Offline-Luau-0.1.0-windows-x64**.
- В корне лежат `ViceHook-loader-0.38.1-x64.zip`, `ViceHook-dotnet-0.38.1-x64.zip`,
  `ViceHook-conformance-0.38.1-x64.zip`, `garage-1.2.0.zip`, `vicehook-bundle.json` (0.38.1).
  Для нашего мода (MinHook, отдельный `RockstarEditor.dll`) бандлы/loader/dotnet не нужны —
  они для установки ViceHook в игру; `garage` — пример-мод ViceHook, не для нашего кода.

## T4: почему probehurt / probe99 давали нули

Разбор по словарю ViceHook (`data/native-names.json`):

- `VI_SET_VEHICLE_BODY_HEALTH` **не** двигает per-part damage — body health отдельное поле.
  `probehurt` ставил body health 0.25 и читал damage/cond/deform — все оставались 0.
- `VI_GET_VEHICLE_PART_DAMAGE_RATIO` (hash `0x5D3957FD8E8CFC2D`, тот же, что раньше
  назывался `VI_GET_VEHICLE_PART_RATIO`) — ratio 0..1; `VI_GET_VEHICLE_PART_DAMAGE`
  (`0x3AF90116C7183177`) — урон в пунктах. `VI_SET_VEHICLE_PART_DAMAGE` (hash
  `0x7D6D6C67FD875D32`, сигнатура `eifbbei`): `(vehicle, partId, amount, byMax, addSet, entity, int)`.

## Что исправлено

- `hurtOne` (`scene.cpp`): находит id части через `VI_GET_VEHICLE_PART_ID_FROM_NAME`
  (первое слово из `kPartWords`, которое отвечает), затем `VI_SET_VEHICLE_PART_DAMAGE`
  с amount 0.5, byMax=true, addSet=false, entity=машина, int=0. Читает
  `VI_GET_VEHICLE_PART_DAMAGE_RATIO` и `VI_GET_VEHICLE_PART_DAMAGE` до/после, затем
  восстанавливает (amount 0.0) и читает ещё раз. Если SET не берёт — лог покажет 0.
- `game.h`: добавлены константы `VI_GET_VEHICLE_PART_DAMAGE_RATIO` (бывшая `VI_GET_VEHICLE_PART_RATIO`)
  и `VI_GET_VEHICLE_PART_DAMAGE`; `kPPartDmg` в `scene.cpp`.
- `parts 1` ничего не давал, потому что запись не имела part-данных (машины в мире
  были целыми) — после того, как `probehurt` покажет, что SET работает, запись битой
  машины будет иметь `nParts > 0` и `keepDamage` применит их на дублёре.

## Проверка (ждёт игры)

1. `probehurt` на живой машине мира: в логе `ratio` должен подняться с 0 до ~0.5,
   а после restore — вернуться к 0.
2. `probe99` на той же машине: `part …: ratio 0.5…` (не «no part word … answered»).
3. Запись клипа с битой машиной (после аварии): `nParts > 0` в логе, `parts 1` на
   воспроизведении — вмятины/урон видны на дублёре.
