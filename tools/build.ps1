# Сборка OpenXComZX: SDCC -> Intel HEX -> проверка map -> SPG (+ пакеты данных) + метки.
# Раскладка — src/inc/memmap.h, project_docs/08_ui_port_plan.md §4.
# Все выходные файлы — в tmp\build (правило проекта: артефакты только в tmp\).
#   powershell -File tools\build.ps1 [-Game TFTD|UFO] [-NoCard] [-Full]
# Инкрементальная: компилируются только изменённые файлы (смена заголовков или игры — всё);
# -Full — всё заново.
# -NoCard — не трогать карту (oxz_card.img): так зовёт dist.ps1, он соберёт её сам.
param([string]$Game = 'TFTD', [switch]$NoCard, [switch]$Full)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$src  = Join-Path $root 'src'
$out  = Join-Path $root 'tmp\build'
New-Item -ItemType Directory -Force $out | Out-Null
# Полоса параллельной работы (tools\lane.ps1): корень — tmp\lanes\<N> основного дерева. Тяжёлые
# общие ресурсы (конвертер, данные, карта, Steam) — из основного дерева, если в полосе своих нет;
# общие из полосы не пересобираются (менять конвертер — скопировать tmp\oxzconv, tmp\sd, distr,
# oxz_card.img в полосу). Без ссылок (junction) — см. project_docs/07_debug_tools.md.
$shared = $root
if ($root -match '^(.*)\\tmp\\lanes\\[^\\]+$') { $shared = $Matches[1] }
function Res([string]$rel) {
    $l = Join-Path $root $rel
    if ($shared -eq $root -or (Test-Path $l)) { return $l }
    return (Join-Path $shared $rel)
}
function IsLocal([string]$rel) { return ($shared -eq $root -or (Test-Path (Join-Path $root $rel))) }

$KERNEL_PAGE = '0x04'; $DATA_PAGE = '0x05'
$CODE_LOC = '0x0100'; $CODE_END = '0x2200'   # общий код в Win0 (до #2000 было занято до #1FBE; +512 байт — проигрыватель эффектов sfx_s.s)
$DATA_LOC = '0x4000'; $DATA_END = '0x7C00'   # данные в Win1
$DMABUF_LOC = '0x7C00'; $DMABUF_END = '0x7FE0' # буферы DMA (чётная база); #7FE0-#7FF0 — заглушка входа
$ENTRY = '0x7FE0'; $STACK_TOP = '0x3EF0'   # впритык под векторы IM2 (#3EFB)
# Кольцо музыки и переменные плеера в Win0 (20 §4): прерывание не переключает окна, и
# читать кольцо ему неоткуда. Ниже #3010 — стек ядра: в геоскейпе он проседает на два
# килобайта, до кольца остаётся меньше полутора, поэтому в прерывании стоит сторож
# (crt0.s, STACK_GUARD). Вынести кольцо в свою страницу — 14 §todo.
$MUSIC_LOC = '0x2200'; $MUSIC_END = '0x3010'   # кольцо 3584 байта (было 4096 с #2000)
$RES_PAGE = 0x50; $RES_LAST = 0x8C          # пакеты данных (map.h RES_PAGE..RES_LAST; #8D — банк 39, #8E–#8F — банки кода 33–34, #90–#AF — холсты боя)

# Общий код (Win0): ассемблер ядра и C-модули без банка.
$asm_common = @('kernel\win0\crt0', 'kernel\win0\bank', 'kernel\dmabuf', 'kernel\win0\glyph', 'kernel\win0\mul32', 'kernel\win0\div32', 'kernel\sd', 'kernel\win0\pages', 'kernel\win0\far', 'kernel\win0\res', 'kernel\win0\dbg', 'kernel\win0\input', 'kernel\win0\music_s', 'kernel\win0\sfx_s','kernel\win0\scrutil', 'kernel\win0\text')   # crt0 — первым: порядок областей; kernel\win0 — код окна 0; dmabuf (буферы DMA в Win1) и sd (код в банке 12) — ассемблер ядра вне Win0
$c_common   = @()   # Win0 — только ассемблер (14_todo.md §1.3)

# Банки кода (Win2): номер -> физическая страница и файлы C.
# Страницы: резидентные #30-#3F, оверлей #40-#4F (08 §4.2, §4.3a).
$banks = @(
    @{ n = 1; page = 0x30; files = @('common\ui') }   # ядро интерфейса (диспетчер экранов screens.c — банк 15)
    @{ n = 2; page = 0x31; files = @('common\scr_menu', 'common\names', 'geoscape\scr_end', 'geoscape\earth\globe_ui', 'geoscape\earth\globe_ui_tab') }   # меню; имена объектов для всех окон; концовки; точки глобуса
    @{ n = 3; page = 0x32; files = @('geoscape\earth\scr_geo') }
    @{ n = 4; page = 0x33; files = @('geoscape\earth\scr_geo2', 'geoscape\earth\scr_graph') }
    @{ n = 5; page = 0x34; files = @('geoscape\base\scr_base') }
    @{ n = 6; page = 0x35; files = @('geoscape\base\scr_base2') }
    @{ n = 7; page = 0x36; files = @('geoscape\save', 'geoscape\newgame', 'geoscape\base\econ') }
    @{ n = 8; page = 0x37; files = @('geoscape\gtime', 'geoscape\base\lab') }
    @{ n = 9; page = 0x38; files = @('geoscape\base\scr_lab', 'battlescape\bsave', 'kernel\bios'); ram = 0xBF00 }   # исследования: окна; сохранение боя (bsave.c, 12 §3.2; с #BF00 — чем собрана карта); служба BIOS (bios.c) — для save.c и bsave.c
    @{ n = 10; page = 0x39; files = @('geoscape\base\scr_craft', 'geoscape\base\scr_inv2'); ram = 0xBF00 }   # корабль и снаряжение; инвентарь — вспомогательное (scr_inv2.c: банк 27 полон; с #BF00 — кадр значка гранаты)
    @{ n = 11; page = 0x3A; files = @('kernel\gfx', 'kernel\cursor', 'kernel\boot'); ram = 0xBC00 }   # графика, опрос ввода, запуск; с #BC00 — свободно (была палитра вспышки взрыва — теперь crt0.s), с #BF00 — фон под всплывающими окнами (gfx.c)
    @{ n = 12; page = 0x3B; files = @('kernel\fat', 'kernel\sdres', 'kernel\music', 'kernel\sfx'); ram = 0xBB00 }   # музыка и запуск звуковых эффектов (sfx.c): состояние плеера с #BF00, каталог и кэш SD (sdres.c) — с #BB00
    @{ n = 13; page = 0x3C; files = @('common\scr_ufop', 'battlescape\bscr', 'battlescape\bbreath'); ram = 0xBE00 }   # Уфопедия; описания окон боя (bscr.c: банк 31 полон); пузыри дыхания (bbreath.c, из банка 39; с #BE00 — его память)
    @{ n = 14; page = 0x3E; files = @('test\bank_a', 'test\mathtest', 'kernel\sddiag', 'battlescape\bbase', 'battlescape\bwaypt', 'battlescape\bhwp'); ram = 0xBC00 }   # служебный: самотест джампера, диагностика SD (с #B000 — её результаты); оборона базы X-COM — снаряжение со склада (bbase.c, 26 §5: банки боя полны)
    @{ n = 15; page = 0x3F; files = @('test\bank_b', 'common\screens', 'battlescape\bequip', 'battlescape\breact'); ram = 0xB300 }   # самотест джампера; диспетчер экранов (зовёт ui.c; банк 1 переполнился); снаряжение боя из груза корабля и пришельцам (bequip.c; с #B300 — его рабочая память); огонь в ответ и помощники ИИ (breact.c, из банка 36)
    @{ n = 16; page = 0x3D; files = @('geoscape\month', 'battlescape\bpsi', 'battlescape\bdie', 'battlescape\bthink'); ram = 0xBF00 }   # конец месяца; пси-атаки боя (bpsi.c: в банках боя места нет); гибель и падение юнита (bdie.c, UnitDieBState); режимы ИИ — патруль, засада, бегство (bthink.c; с #BF00 — режимы юнитов)
    @{ n = 17; page = 0x40; files = @('geoscape\earth\world', 'geoscape\earth\geo', 'battlescape\bspawn', 'battlescape\bsmoke'); ram = 0xB800 }   # ГСЧ, регионы, сфера, маска суши; бой: превращение в зомби (bspawn.c, с #BF00 — заражённые)
    @{ n = 18; page = 0x41; files = @('geoscape\earth\alien') }   # стратегия и миссии пришельцев
    @{ n = 19; page = 0x42; files = @('geoscape\earth\ufo', 'battlescape\bcover') }     # НЛО, обнаружение, места миссий, базы пришельцев; бой: укрытия, засады и точки выстрела ИИ (bcover.c, для bthink.c; банки 14, 15 и 41 полны)
    @{ n = 20; page = 0x43; files = @('geoscape\earth\craft', 'battlescape\bsprite'); ram = 0xB800 }   # полёты кораблей X-COM; бой: спрайт юнита по частям — оружие в руках, прицел (bsprite.c: в банках боя места нет; с #B800 — его память)
    @{ n = 21; page = 0x44; files = @('geoscape\earth\scr_fly', 'battlescape\bmmap'); ram = 0xB400 }   # окна полёта: перехват, корабль, цель; мини-карта боя (bmmap.c, с #B400 — ряд клеток, ScanG частей, юниты и предметы в окне)
    @{ n = 22; page = 0x45; files = @('geoscape\earth\dogfight') }   # воздушный бой: логика
    @{ n = 23; page = 0x46; files = @('geoscape\earth\scr_dogf', 'battlescape\breeq'); ram = 0xBF00 }     # воздушный бой: окна; перевооружение корабля после боя (breeq.c, с #BF00 — недостача)
    @{ n = 24; page = 0x47; files = @('geoscape\earth\globe', 'geoscape\earth\globe_s', 'geoscape\earth\globe_tab', 'geoscape\earth\globe_sq'); tab = 0xBC00 }   # глобус (globe.md): globe_s.s — асм, globe_sq.s — таблица _GTAB с #BC00
    @{ n = 25; page = 0x48; files = @('geoscape\earth\globe_sh', 'geoscape\earth\globe_sh_s', 'geoscape\earth\globe_view', 'geoscape\earth\globe_sh_tab'); ram = 0xB800 }   # глобус, банк 25 — ассемблер: тень (globe_sh.s — кадр, globe_sh_s.s — блоки и строки, globe_sh_tab.s — таблицы), предрасчитанные виды (globe_view.s); с #B800 — рабочие таблицы тени
    @{ n = 26; page = 0x49; files = @('geoscape\earth\globe_det', 'geoscape\earth\globe_det_s'); ram = 0xA800 }   # детали глобуса: линии, подписи, города (globe_det.c; точки и отрезки — globe_det_s.s); с #A800 — рабочая память
    @{ n = 27; page = 0xEF; files = @('geoscape\base\scr_inv'); ram = 0xB700 }   # инвентарь бойца (экипировка перед вылетом и в бою); страница #EF (банк вырос: прежняя #4A свободна); с #B700 — секции, предметы, точки под несомым
    @{ n = 28; page = 0x4B; files = @('battlescape\bview', 'battlescape\scr_battle_s'); ram = 0xB190 }   # наземный бой: вид (bview.c — карта, юниты, камера); scr_battle_s.s — команды списка DMA; с #B190 — юниты вида, с #B300 — рабочие таблицы
    @{ n = 29; page = 0x4C; files = @('battlescape\mapgen'); ram = 0xBC00 }   # генератор миссии: карта из блоков по mapScript (16 §3); с #BC00 — его состояние (gen_t)
    @{ n = 30; page = 0x4D; files = @('battlescape\pathfind', 'battlescape\pathfind_s', 'battlescape\units', 'battlescape\doors', 'battlescape\loader'); ram = 0xBF00 }   # поиск пути (16 §5.4; с #BF00 — его переменные; волна — pathfind_s.s), бойцы миссии, клетки карты (двери, цена прохода), загрузка графики и миссии (bload.c — для экрана боя)
    @{ n = 31; page = 0x4E; files = @('battlescape\scr_battle'); ram = 0xB800 }   # наземный бой: экран, события и логика бойцов (вид — банк 28); с #B800 — мелкие переменные, с #B880 — юниты миссии
    @{ n = 32; page = 0x4F; files = @('battlescape\bfx', 'battlescape\bwalk', 'battlescape\bstage') }   # бой: кадры пуль и вспышек, предметы на полу (bfx.c; полёт и взрыв — bfly.c, банк 42); ходьба по фазам (bwalk.c, вынесена из вида); фазы миссии (bstage.c)
    @{ n = 40; page = 0x0A; files = @('battlescape\vision', 'battlescape\vision_s', 'battlescape\bloot'); ram = 0xB800 }   # бой: видимость — линия взгляда по клеткам, сектор обзора, туман войны (vision.c; таблица линий — страницы #0B–#0C, gen_fog_tab.js); с #B800 — его таблицы
    @{ n = 42; page = 0x0E; files = @('battlescape\bproj', 'battlescape\bpanel', 'battlescape\bfly', 'battlescape\bfxv'); ram = 0xBC00 }   # бой: гранаты конца хода, снаряды со взрывчаткой, бесконтактные гранаты, ракеты по путевым точкам (bproj.c; с #BF00 — путевые точки); панель из юнита (bpanel.c, из банка 31); эффекты — пуля, вспышка, бросок, площадной взрыв, камера за снарядом (bfly.c, из bfx.c банка 32; с #BC00 — облака взрыва и камера) и их показ на чистом фоне (bfxv.c, с #BD60); страница — последняя свободная (map.h BANK42_PAGE)
    @{ n = 41; page = 0x0D; files = @('battlescape\blight', 'battlescape\blight_s'); ram = 0xA000 }   # бой: свет — тень миссии с глобуса или развёртывания, карта света местности, тень клеток и кэш затенённых кадров (blight.c, 25 §4); с #A000 — таблицы тени, с #B000 — очередь затенения, с #B800 — источники, с #BF00 — переменные
    @{ n = 33; page = 0x8E; files = @('battlescape\bitems', 'battlescape\bhud', 'battlescape\bspr', 'battlescape\bmenu'); ram = 0xB000 }   # бой: предметы (bitems.c), панель ICONS и показатели (bhud.c), значки замеченных — спрайты TSU (bspr.c), меню действий (bmenu.c); с #B000 — пункты меню
    @{ n = 34; page = 0x8F; files = @('battlescape\deploy'); ram = 0xA000 }   # бой: расстановка пришельцев (deploy.c); с #A000 — юниты, узлы появления, листы брони
    @{ n = 36; page = 0xED; files = @('battlescape\bact', 'battlescape\bai'); ram = 0xBF00 }   # бой: действия юнитов — выстрел (bact.c), общее для бойца и ИИ; ход пришельцев (bai.c, с #BF00 — его состояние); юниты — дальним доступом к памяти банка 31
    @{ n = 37; page = 0xEE; files = @('battlescape\bdeb', 'battlescape\bact2'); ram = 0xB800 }   # бой: разбор (DebriefingState, bdeb.c; с #B800 — строки очков, с #B900 — опыт бойцов); действие предметом в руке — выстрел, бросок, удар (bact2.c, из банка 36)
    @{ n = 39; page = 0x8D; files = @('battlescape\bexpl'); ram = 0xB400 }   # бой: взрывы — гранаты в конце хода, анимация X1.PCK, урон по площади (bexpl.c, с #B000 — его рабочая память); пузыри дыхания (bbreath.c, с #BE00); страница — хвост области пакетов (RES_LAST #8C)
    @{ n = 38; page = 0x4A; files = @('battlescape\bstats', 'battlescape\bgren', 'battlescape\bload'); ram = 0xB000 }   # бой: характеристики (bstats.c, из банка 33); загрузка миссии для экрана боя (bload.c, из банка 30); гранаты — таймер, бросок, взрыв (bgren.c, с #B000 — его рабочая память); страница освободилась от инвентаря (банк 27)
    @{ n = 35; page = 0xEC; files = @('battlescape\bfire', 'battlescape\bescape', 'battlescape\bmorale', 'battlescape\bmedi'); ram = 0xBC00 }   # бой: выстрел — траектория в вокселях, урон (bfire.c); с #B000 — таблицы z и маски юнитов; страница из бывшего пула (map.h BANK3_PAGE)
)

# Пакеты данных игры: выход конвертера OxzConv (tmp\sd\OXZ\<игра>), вшиваются в SPG.
# MCD — наборы частей карт, террейны и mapScripts для генератора миссий (16 §3)
$packs = @('PAL', 'LANG', 'RULES', 'MCD', 'SFX', 'GEO')   # SFX — звуковые эффекты, 2-3 страницы (sfx.c, голоса потоками); GEO — последним: в бою его страницы отданы бою, поиск ресурсов его пропускает (res.h GEO_PACK)

# Компиляция модулей — параллельно (Run-Queue): пока $defer, Invoke-Tool только ставит вызов в очередь
$defer = $false
$queue = New-Object System.Collections.ArrayList
function Invoke-Tool([string]$exe, [string[]]$argv) {
    if ($script:defer) { [void]$script:queue.Add(@($exe, $argv)); return }
    # Вывод перехватывается ради предупреждения SDCC 112 (неявное объявление функции): в банке
    # оно даёт прямой call по младшему слову адреса — внутрь своей же страницы вместо
    # трамплина ___sdcc_bcall_ehl, и игра молча уходит в перезапуск (нашлось на scr_dogf.c
    # без globe.h, findings_log 2026-09-17). Такое предупреждение валит сборку.
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $log = (& $exe @argv 2>&1 | Out-String)
    $ErrorActionPreference = $prev
    if ($log.Length) { Write-Host $log -NoNewline }
    if ($LASTEXITCODE -ne 0) { throw "$exe failed with code $LASTEXITCODE" }
    # сообщение — латиницей: файл в UTF-8 без BOM, PS 5.1 читает строки как ANSI
    if ($log -match 'warning 112') { throw "implicit function declaration (sdcc warning 112) - include the header" }
}

# Очередь Invoke-Tool — до $jobs процессов сразу (SDCC однопоточный, полная сборка по одному файлу — ~20 мин);
# те же проверки: код выхода и предупреждение 112
function Run-Queue {
    $jobs = [Math]::Max(1, [Math]::Min(4, [Environment]::ProcessorCount))
    $run = New-Object System.Collections.ArrayList
    $i = 0
    while ($i -lt $script:queue.Count -or $run.Count) {
        while ($run.Count -lt $jobs -and $i -lt $script:queue.Count) {
            $q = $script:queue[$i]; $i++
            $psi = New-Object System.Diagnostics.ProcessStartInfo
            $psi.FileName = (Get-Command $q[0]).Source
            $psi.Arguments = ($q[1] | ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } }) -join ' '
            $psi.UseShellExecute = $false; $psi.CreateNoWindow = $true
            $psi.RedirectStandardOutput = $true; $psi.RedirectStandardError = $true
            $p = [System.Diagnostics.Process]::Start($psi)
            [void]$run.Add(@($p, $p.StandardOutput.ReadToEndAsync(), $p.StandardError.ReadToEndAsync(), $q[0]))
        }
        Start-Sleep -Milliseconds 30
        foreach ($r in @($run)) {
            if (-not $r[0].HasExited) { continue }
            $r[0].WaitForExit()
            $log = $r[1].Result + $r[2].Result
            if ($log.Length) { Write-Host $log -NoNewline }
            if ($r[0].ExitCode -ne 0) { throw "$($r[3]) failed with code $($r[0].ExitCode)" }
            if ($log -match 'warning 112') { throw "implicit function declaration (sdcc warning 112) - include the header" }
            $run.Remove($r)
        }
    }
    $script:queue.Clear()
}

# Конвертер OxzConv (C#, OxzConv) пересобирается, если его исходники новее exe.
$conv = Res 'tmp\oxzconv\bin\Release\OxzConv.exe'
$convSrc = Get-ChildItem (Join-Path $root 'OxzConv') -Recurse -File -Include *.cs, *.csproj, *.txt, *.json, *.props
if ((IsLocal 'tmp\oxzconv') -and (-not (Test-Path $conv) -or ($convSrc | Where-Object { $_.LastWriteTime -gt (Get-Item $conv).LastWriteTime }))) {
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'tools\dotnet.ps1') build (Join-Path $root 'OxzConv\OxzConv.csproj') -c Release -v q
    if ($LASTEXITCODE -ne 0) { throw 'OxzConv build failed' }
}

# Данные игры: если нет или конвертер новее — сконвертировать копию из Steam\.
$gameDirs = @{ TFTD = 'Steam\X-COM Terror from the Deep\TFD'; UFO = 'Steam\XCom UFO Defense\XCOM' }
$data = Join-Path (Res 'tmp\sd') "OXZ\$Game"
$stamp = Join-Path $data 'RULES.PAK'
if ((IsLocal 'tmp\sd') -and (-not (Test-Path $stamp) -or (Get-Item $conv).LastWriteTime -gt (Get-Item $stamp).LastWriteTime)) {
    Invoke-Tool $conv @('--game', (Join-Path $shared $gameDirs[$Game]), '--out', (Join-Path $root 'tmp\sd'))
}

# Карта: distr\ (содержимое карты) + образ oxz_card.img в корне — одна и та же карта
# и для эмулятора, и для железа (23_distribution.md). Раскладку и образ делает
# dist.ps1 -NoBuild; зовём его, только если данные конвертера новее образа.
$img = Res 'oxz_card.img'
if (-not $NoCard -and (IsLocal 'oxz_card.img') -and (-not (Test-Path $img) -or (Get-Item $stamp).LastWriteTime -gt (Get-Item $img).LastWriteTime)) {
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'dist.ps1') -NoBuild
    if ($LASTEXITCODE -ne 0) { throw 'dist.ps1 failed' }
}

# Заголовки из реестров конвертера — в tmp\build\gen
$gen = Join-Path $out 'gen'
Invoke-Tool $conv @('headers', $gen)
# для какой игры сборка — runtests.ps1 берёт по ней свой набор тестов
[IO.File]::WriteAllText((Join-Path $out 'game.txt'), $Game)

# --debug: отладочные записи (.adb -> oxz.cdb) с адресами и статических функций —
# для меток отладчика и профилировщика эмулятора (tools/mklabels.js); код не меняется.
$cflags = @('-mz80', '--sdcccall', '1', '--opt-code-size', '--std-sdcc11', '--debug', '-I', (Join-Path $src 'inc'), '-I', (Join-Path $src 'common'), '-I', $gen)
$rels = @()
$utf8 = New-Object System.Text.UTF8Encoding $false

# Инкрементальная сборка: .rel пересобирается, если его нет, исходник новее, файл сменил банк
# (--codeseg) или изменилось общее — заголовки и включаемые файлы (по содержимому: заголовки
# конвертера переписываются каждый раз), флаги, игра. Состояние прошлой удачной сборки —
# tmp\build\inc_state.txt (пишется после компоновки). -Full — собрать всё заново.
$sha = [System.Security.Cryptography.SHA1]::Create()
# (заголовки конвертера — маской в пути: -Include без -Recurse не находит ничего, и смена rules.h
# раньше не пересобирала модули со старым размером записей)
$hdrs = @(Get-ChildItem $src -Recurse -File -Include *.h, *.inc) + @(Get-ChildItem (Join-Path $gen '*.h') -File -ErrorAction SilentlyContinue)
$hsb = New-Object System.Text.StringBuilder
[void]$hsb.Append($Game + '|' + ($cflags -join ' ') + '|')
foreach ($h in ($hdrs | Sort-Object FullName)) {
    [void]$hsb.Append($h.FullName.Substring($root.Length) + ':' + [BitConverter]::ToString($sha.ComputeHash([IO.File]::ReadAllBytes($h.FullName))) + ';')
}
$hdrHash = [BitConverter]::ToString($sha.ComputeHash($utf8.GetBytes($hsb.ToString()))).Replace('-', '')
$stateFile = Join-Path $out 'inc_state.txt'
$prevSeg = @{}; $allStale = $true
if (-not $Full -and (Test-Path $stateFile)) {
    $st = [IO.File]::ReadAllLines($stateFile, $utf8)
    if ($st.Count -gt 0 -and $st[0] -eq $hdrHash) {
        $allStale = $false
        foreach ($l in ($st | Select-Object -Skip 1)) { $kv = $l.Split('='); if ($kv.Count -eq 2) { $prevSeg[$kv[0]] = $kv[1] } }
    }
}
$newSeg = @{}; $nBuilt = 0; $nSkip = 0
function Stale([string]$srcFile, [string]$rel, [string]$seg) {
    $script:newSeg[$rel] = $seg
    if ($script:allStale -or -not (Test-Path $rel)) { return $true }
    if ($script:prevSeg[$rel] -ne $seg) { return $true }
    return ((Get-Item $srcFile).LastWriteTime -gt (Get-Item $rel).LastWriteTime)
}
function Compile([string]$srcFile, [string]$rel, [string]$seg, [scriptblock]$cmd) {
    if (Stale $srcFile $rel $seg) { & $cmd; $script:nBuilt++ } else { $script:nSkip++ }
}

# Таблица «банк -> страница» для set_bank (src/kernel/win0/bank.s)
$maxBank = ($banks | ForEach-Object { $_.n } | Measure-Object -Maximum).Maximum
$tbl = @("`t.module banks", "`t.area _CODE", '_bank_page::', "`t.db 0x02`t; bank 0: Win2 page at SPG start")
for ($n = 1; $n -le $maxBank; $n++) {
    $b = $banks | Where-Object { $_.n -eq $n }
    $p = if ($b) { $b.page } else { 0x02 }
    $tbl += ("`t.db 0x{0:X2}`t; bank {1}" -f $p, $n)
}
$banksAsm = Join-Path $out 'banks.s'
[System.IO.File]::WriteAllText($banksAsm, ($tbl -join "`r`n") + "`r`n", $utf8)

# Раскладка пакетов по страницам и таблица pack_page для src/kernel/win0/res.s
$page = $RES_PAGE
$dataArgs = @()
$ptbl = @("`t.module packs", "`t.area _CODE", '_pack_page::')
foreach ($p in $packs) {
    $f = Join-Path $data "$p.PAK"
    if (-not (Test-Path $f)) { throw "no data pack $f" }
    $pages = [int][Math]::Ceiling((Get-Item $f).Length / 16384)
    if ($page + $pages - 1 -gt $RES_LAST) { throw "packs do not fit into #$('{0:X2}' -f $RES_PAGE)-#$('{0:X2}' -f $RES_LAST)" }
    $dataArgs += @('--data', ('0x{0:X2}:{1}' -f $page, $f))
    $ptbl += ("`t.db 0x{0:X2}`t; {1}.PAK, {2} pages" -f $page, $p, $pages)
    $page += $pages
}
$ptbl += '_pack_total::', ("`t.db {0}" -f $packs.Count), "`t.area _DATA", '_pack_count::', "`t.ds 1`t; = _pack_total (crt0.s); в бою без GEO.PAK (res.h GEO_PACK)"
# Таблица линий тумана войны (vision.c, map.h FOGTAB_PAGE) — своя страница в SPG
$fogtab = Join-Path $out 'fogtab.bin'
Invoke-Tool node @((Join-Path $root 'tools\gen_fog_tab.js'), $fogtab)
$dataArgs += @('--data', ('0x0B:{0}' -f $fogtab))
$packsAsm = Join-Path $out 'packs.s'
[System.IO.File]::WriteAllText($packsAsm, ($ptbl -join "`r`n") + "`r`n", $utf8)

$defer = $true
foreach ($a in $asm_common) {
    $rel = Join-Path $out ((Split-Path $a -Leaf) + '.rel')
    $s = Join-Path $src "$a.s"
    Compile $s $rel 'asm' { Invoke-Tool sdasz80 @('-plosgff', '-o', $rel, $s) }
    $rels += $rel
}
foreach ($g in @($banksAsm, $packsAsm)) {   # создаются заново каждый раз — собираются всегда
    $rel = Join-Path $out ([System.IO.Path]::GetFileNameWithoutExtension($g) + '.rel')
    Invoke-Tool sdasz80 @('-plosgff', '-o', $rel, $g)
    $rels += $rel
}

foreach ($c in $c_common) {
    $rel = Join-Path $out ((Split-Path $c -Leaf) + '.rel')
    $cf = Join-Path $src "$c.c"
    Compile $cf $rel 'common' { Invoke-Tool sdcc ($cflags + @('-c', $cf, '-o', $rel)) }
    $rels += $rel
}

$bankLink = @(); $bankCheck = @(); $bankMap = @()
foreach ($b in $banks) {
    $n = $b.n
    $seg = "BANK$n"
    foreach ($c in $b.files) {
        $rel = Join-Path $out ((Split-Path $c -Leaf) + '.rel')
        $s = Join-Path $src "$c.s"               # ассемблер банка: область .area _BANKn в самом файле
        if (Test-Path $s) { Compile $s $rel $seg { Invoke-Tool sdasz80 @('-plosgff', '-o', $rel, $s) } }
        else {
            $cf = Join-Path $src "$c.c"
            Compile $cf $rel $seg { Invoke-Tool sdcc ($cflags + @('--codeseg', $seg, '--constseg', $seg, '-c', $cf, '-o', $rel)) }
        }
        $rels += $rel
    }
    $base = $n * 0x10000 + 0x8000
    # --codeseg BANKn даёт область _BANKn; tab — выровненная таблица _GTAB в конце банка
    $bankLink  += ('-Wl-b_{0}=0x{1:X}' -f $seg, $base)
    if ($b.tab) {
        $tabAt = $n * 0x10000 + $b.tab
        $bankLink  += ('-Wl-b_GTAB=0x{0:X}' -f $tabAt)
        $bankCheck += ('_{0}=0x{1:X}-0x{2:X}' -f $seg, $base, $tabAt)
        $bankCheck += ('_GTAB=0x{0:X}-0x{1:X}' -f $tabAt, ($base + 0x4000))
    } elseif ($b.ram) {   # хвост страницы с ram — рабочие таблицы банка (адреса в .s), код — до него
        $bankCheck += ('_{0}=0x{1:X}-0x{2:X}' -f $seg, $base, ($n * 0x10000 + $b.ram))
    } else {
        $bankCheck += ('_{0}=0x{1:X}-0x{2:X}' -f $seg, $base, ($base + 0x4000))
    }
    $bankMap   += @('--bank', ('{0}:0x{1:X2}' -f $n, $b.page))
}

$defer = $false
Run-Queue

# Ошибка кодогенерации SDCC 4.5 (сравнение с памятью через sub) — tools/checkasm.js
$asmFiles = $rels | ForEach-Object { [System.IO.Path]::ChangeExtension($_, '.asm') } | Where-Object { Test-Path $_ }
Invoke-Tool node (@((Join-Path $root 'tools\checkasm.js')) + $asmFiles)

$ihx = Join-Path $out 'oxz.ihx'
Invoke-Tool sdcc (@('-mz80', '--sdcccall', '1', '--no-std-crt0', '--debug',
    '--code-loc', $CODE_LOC, '--data-loc', $DATA_LOC, "-Wl-b_DMABUF=$DMABUF_LOC", "-Wl-b_MUSIC=$MUSIC_LOC") + $bankLink + @('-o', $ihx) + $rels)
# состояние для следующей инкрементальной сборки — только после удачной компоновки
$stl = @($hdrHash) + ($newSeg.Keys | Sort-Object | ForEach-Object { "$_=$($newSeg[$_])" })
[IO.File]::WriteAllLines($stateFile, $stl, $utf8)
Write-Host ("compiled {0}, up to date {1}" -f $nBuilt, $nSkip)

Invoke-Tool node (@((Join-Path $root 'tools\checkmap.js'), (Join-Path $out 'oxz.map'),
    "_CODE,_HOME,_INITIALIZER,_GSINIT,_GSFINAL=$CODE_LOC-$CODE_END",
    "_DATA,_INITIALIZED,_BSEG,_BSS,_HEAP,_KDATA=$DATA_LOC-$DATA_END",
    "_DMABUF=$DMABUF_LOC-$DMABUF_END", "_MUSIC=$MUSIC_LOC-$MUSIC_END") + $bankCheck)

$winmap = @('--win', "0:$KERNEL_PAGE", '--win', "1:$DATA_PAGE") + $bankMap
Invoke-Tool node (@((Join-Path $root 'tools\mkspg.js'), $ihx, (Join-Path $out 'oxz.spg'),
    '--pc', $ENTRY, '--sp', $STACK_TOP) + $winmap + $dataArgs)
Invoke-Tool node (@((Join-Path $root 'tools\mklabels.js'), (Join-Path $out 'oxz.noi'),
    (Join-Path $out 'oxz.labels'), '--cdb', (Join-Path $out 'oxz.cdb'), '--map', (Join-Path $out 'oxz.map')) + $winmap)
