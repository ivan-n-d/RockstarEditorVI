# `TASK::IS_PED_IN_WRITHE` (0xD91829BF21492ADE) — разбор ядра

Сборка 69/70, задача 9 (`docs/tasks.md`). Натив назван в каталоге VISE
(`profiles/natives.1.0.2.1.json`: handler rva `0x044C06E0`, совпадает со сканом
`exe_tool.py verify` — 6820 совпадений, 0 расхождений). Дизам `tools/exe_tool.py`
на `game_scarlett_master.exe` (1.0.2.1, timestamp `0x6AF783D4`).

## Handler `0x44C06E0`

```
044C06E0  push rsi
044C06E1  sub rsp, 0x30
044C06E5  cmp dword ptr [rcx + 0x10], 0      ; argc
044C06E9  mov rsi, rcx
044C06EC  js 0x44C0744                      ; argc < 0: cold block (id)
044C06EE  lea rcx, [rip + ...]              ; struct {id, argc...}
044C06F5  call 0x4B40                      ; set the native's id in [rsi]
044C06FA  mov rax, [rsi]
044C06FD  mov rcx, [rax]                  ; cell 0 = ped handle
044C0700  mov rax, [rax + 8]
044C0704  mov [rsp+0x20], rcx             ; copy cell 0 (handle)
044C0709  mov [rsp+0x28], rax              ; copy cell 1
044C070E  test rcx, rcx
044C0711  je 0x44C0722                    ; handle == 0 -> ecx = 0
044C0713  lea rcx, [rsp + 0x20]
044C0718  call 0x526E340                  ; resolve handle -> entity*
044C071D  mov rcx, rax
044C0720  jmp 0x44C0724
044C0722  xor ecx, ecx                    ; null entity
044C0724  call 0x44F4190                 ; core (entity*)
044C0729  mov rcx, [rsi + 8]
044C072D  movzx eax, al
044C0730  mov [rcx], rax                 ; write return bool
044C0733  lea rcx, [rip + ...]
044C073A  add rsp, 0x30
044C073E  pop rsi
044C073F  jmp 0x4D9DAB0                 ; epilogue
```

Холодный блок `0x44C0744`: `movabs rcx, 0xD91829BF21492ADE`, пишет id в `[rax]`,
возвращается в `0x44C06EE`.

## Core `0x44F4190` — единственный путь

```
044F4190  sub rsp, 0x28
044F4194  test rcx, rcx                   ; entity* null?
044F4197  je 0x44F41B4                    ; -> return 0
044F4199  mov ecx, dword ptr [rcx + 0x9C] ; component id at entity+0x9C
044F419F  call 0x4FA1860                 ; component lookup (see below)
044F41A4  mov al, byte ptr [rax + 0xE5D] ; NO TEST of rax (component)
044F41AA  and al, 0x40
044F41AC  shr al, 6
044F41AF  add rsp, 0x28
044F41B3  ret
```

То есть: **ядро не проверяет результат `0x4FA1860`**. Если компонент по id не найден
(таблица возвращает `0xFFFF` → `0x4FA1860` прыгает на `0x4FA18A8` и возвращает `0`),
чтение `byte [rax+0xE5D]` идёт по адресу `0xE5D` → сбой `0xC0000005` (доступ к памяти).

## Lookup `0x4FA1860`

```
04FA1860  mov eax, ecx
04FA1862  and eax, 0x3E0000
04FA1867  cmp eax, 0x60000
04FA186C  jne 0x4FA18A8               ; not the component kind -> return 0
04FA186E  and ecx, 0x1FFFF
04FA1874  imul ecx, dword ptr [rip+...] ; table stride
04FA187B  mov rax, qword ptr [rip+...]  ; table base
04FA1882  add ecx, 0x25
04FA1885  movzx eax, word ptr [rax + rcx*2] ; slot index
04FA1889  cmp rax, 0xFFFF
04FA188F  je 0x4FA18A8                ; slot absent -> return 0
04FA1891  mov rcx, qword ptr [rip+...]
04FA1898  imul rax, qword ptr [rcx + 0x258]
04FA18A0  add rax, qword ptr [rcx + 0x250]
04FA18A7  ret
04FA18A8  xor eax, eax                 ; return 0
```

Это тот же паттерн, что в `docs/research/replay-natives.md` (253 функции, id `+0x9C`,
`0xFFFF` = none). Компонент, который ядро читает по `+0xE5D`, — «мозг» педа
(тот, что в `notes.md` про `FORCE_PED_AI_AND_ANIMATION_UPDATE`: для уличных людей
компонента нет).

## Почему сбой случался именно на только что созданных/переодевающихся дублёрах

- Handler сам по себе безопасен: `argc < 0` → холодный блок; handle `0` → `ecx = 0`;
  `0x526E340` (handle → entity через `0x4372D0`, проверка `test rax, rax`) → core с
  null-entity возвращает 0.
- **Единственная небезопасная точка — `byte [rax+0xE5D]` без проверки `rax`.**
- На только что созданном/переодевающимся педе компонент «мозга» ещё не создан
  (или был снят при переодевании), lookup возвращает 0 → сбой. Именно это видели
  в логе: `native 0xD91829BF21492ADE faulted (0xC0000005)`, затем конец лога —
  игра ушла без отчёта о сбое (сборка 69, 22 дублёра переодевались; повтор 02:51).

## Что это даёт

- **Не вызывать** `IS_PED_IN_WRITHE` на педах, у которых компонент ещё не создан:
  младше двух секунд, переодевающихся (сборка 70 уже делает это), и вообще —
  сборка 76 убрала вызов полностью: тело в корчах и так стоит на месте.
- Если когда-нибудь нужен «в корчах»: безопасный путь — читать `byte [comp+0xE5D]`
  самому, но только после проверки lookup `0x4FA1860` ≠ 0, либо использовать
  безопасный эквивалент `IS_PED_STILL` (`0x1070FE7F53D6DAC1`).
- Натив сам по себе не «ядро сломано» — это обычный небезопасный lookup,
  как и `FORCE_PED_AI_AND_ANIMATION_UPDATE` (тот же `+0xE5B`/`+0xE5D` класс).

## Проверка

- `exe_tool.py - disasm 044C06E0` / `044F4190` / `04FA1860` — дампы выше.
- `exe_tool.py dummy cat D91829BF21492ADE` — каталог: `TASK::IS_PED_IN_WRITHE`, rva `0x044C06E0`.
- `exe_tool.py - verify` — 6820 совпадений, 0 расхождений.
