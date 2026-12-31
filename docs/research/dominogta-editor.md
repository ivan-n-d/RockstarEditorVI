# DominoGTA's extended editor — поиск и анализ (31.12.2026)

> Запрос пользователя: найти редактор DominoGTA (хост Studio add-on'а), склонировать исходники в хаб,
> проанализировать, может ли он пофиксить наши T1/T2/T4 даже с переписыванием нашего кода.

## Что найдено

- **DominoGTA — это YouTube-канал** (GTA VI новости/трейлеры, фан-канал) + Discord-сообщество, не GitHub-аккаунт.
  Видео «GTA 6 Has No Rockstar Editor... So I Made AI Build One» (`watch?v=jVZdiWVxBdM`): редактор построен
  Claude за ~5.5 часов, «I take no credit for the code». Это демонстрация **оригинального** UnknownSheepTV
  редактора (AI-built 1.0).
- **Мод распространяется через Discord:** `https://discord.gg/nKnK3AKtcT` (сервер «DominoGTA», подтверждён
  через API invite). В описании видео: «GET THE MOD (free) Discord», «Fork the repo and help make it better».
- **Публичный GitHub — только оригинал:** `UnknownSheepTV/RockstarEditorVI` (единственный репозиторий по
  поиску `RockstarEditorVI`). Форки: `ADEMOLA200` (зеркало оригинала, те же коммиты), `ivan-n-d` (наш),
  `illwhyrin` (17.12, до add-on'а). **Расширенного «Remastered by DominoGTA» редактора в публичном GitHub нет.**
  Поиск по `DominoGTA`, `remastered`, `extended` — 0 релевантных репозиториев/пользователей.
- **Локально у пользователя расширенного редактора нет:** в `mods` только наш `RockstarEditor.dll` (+bak
  106/108/109/110). Ни DLL, ни исходников DominoGTA в хабе/игре.
- README оригинала: add-on «needs the extended editor by DominoGTA … **which is not included**». THIRD_PARTY:
  «Rockstar Editor VI by DominoGTA, itself based on RockstarEditorVI (GPL-3.0)».

## Вывод: склонировать нечего (исходники не публичны)

Расширенный редактор DominoGTA — отдельная сборка (PE stamp `0x6B336A02`, SizeOfImage `0x293000`, `fork.h:7`),
распространяется через Discord, **исходники в публичном доступе не найдены**. GPL-3.0 подразумевает доступность
исходников, но они, вероятно, в Discord (или приватный репозиторий). Клонировать/анализировать его физику
без исходников или DLL нельзя.

**Релизы GitHub проверены (31.12, API):** `v1.0.0` = только `RockstarEditor.dll` (оригинал 1.0, 1.47 МБ);
`v1.1.0`/`v1.1.1` = только `RockstarEditorStudio.dll` (add-on, 877 КБ) + LICENSES.txt. **Расширенного редактора
нет ни в одном релизе.** Тело релиза v1.1.1 прямо: «the extended Rockstar Editor VI by DominoGTA … **That editor
is not included here**». Пользователь проверил Discord-канал `github-repos` — там единственная ссылка на
v1.1.1 (add-on). Гипотеза пользователя «DominoGTA == UnknownSheepTV» правдоподобна (YouTube-канал демонстрирует
редактор UnknownSheepTV, Discord ссылается на его релизы), но расширенный хост всё равно не публичен — вероятно,
лежит в другом канале Discord (downloads/mods/pinned) или не распространяется вовсе.

## Что add-on УЖЕ раскрывает о хосте (из `fork.h` / `weapons.cpp` / `objects.cpp`)

Это структуры **оружейно-объектной** части, не физики удержания:
- `Actor` 0x320: `track`@0, `ent`@8, `Span<StandIn> standIns`@0x30, held-weapon `Ent`@0x120, «astray» int@0x160,
  «gave up bare model» byte@0x200. → хост имеет **систему weapon stand-ins** (серые болванки оружия, которые
  add-on заменяет реальными объектами).
- `StandIn` 0x38: weapon hash, birth, ent, gen, shown/plain/failed.
- `Track` 0x278: `held` span@0x78 (`Held{from,weapon,armed}`), **weapon PATH span@0x90** (`PathKey{t,p,q}` —
  записанный трансформ самого оружия), pose@0x198. → хост **записывает путь оружия** (чего наш v17 не делает).
- Функции: `kStandIn` (создать болванку), `kBegin/kPoll` (spawn), `kGive/kDraw` (оружие), `kTrack` (yaw-only
  позиция трека), `kPoseAt/kBoneIn` (поза/кость), `kPathAt/kPathBone` (путь оружия).

**Про T1/T2/T4 это почти ничего не говорит:** add-on не обращается к физике удержания педа, дверям или
повреждениям хоста. Подход DominoGTA к дёрганью (T1) / дверям (T2) / урону (T4) по add-on'у **не определить**.
Наш анализ physics hold'а (Vice Editor / Redemption) остаётся основным источником для T1.

## Может ли он пофиксить наши проблемы? (оценка без исходников)

- **Weapons:** да, у хоста есть weapon-path запись + grip — это то, чего нам не хватает для grip-learning
  (наш следующий шаг, клип v18). Но алгоритм grip-learning уже разобран в `weapons.cpp` add-on'а и переносим
  без хоста (нужна только наша weapon-path запись).
- **Objects/Studio:** уже портировано нами (build 111) — хост не нужен.
- **T1/T2/T4:** неизвестно без исходников/DLL хоста. Если в демо DominoGTA тела не дёргаются — их hold отличается,
  но увидеть это можно только получив исходники или DLL.

## Что нужно от пользователя / следующие шаги

1. **Получить исходники или DLL расширенного редактора из Discord** (`discord.gg/nKnK3AKtcT`, канал welcome /
   закреплённые сообщения / «Fork the repo» ссылка). Если там есть GitHub-ссылка на remaster — склонировать и
   проанализировать физику/двери/урон. Если только DLL — можно реверсить (наш `exe_tool`/декомпиляция), но это
   большой труд и DLL редактора, не игры.
2. Если пользователь даст ссылку на репозиторий remaster'а или положит DLL в хаб — продолжаю анализ.
3. Пока T1 исследуется нашим toolkit'ом (`t1-toolkit.md`) + модель Redemption; T2/T4 уже правлены в 111.