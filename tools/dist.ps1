# Готовая карта для настоящего железа: обе игры + загрузчик WC + образ SD.
#   powershell -File tools\dist.ps1            # собрать обе игры и карту
#   powershell -File tools\dist.ps1 -NoBuild   # только разложить и собрать образ
#
# Что делает:
#   1. собирает UFO и TFTD (каждая игра — свой oxz.spg, данные RULES/PAL/LANG/GEO/MCD вшиты внутрь);
#   2. раскладывает distr\ в корне проекта — это ровно то, что копируется в корень карты:
#        OXZTFTD.SPG, OXZUFO.SPG        — сами игры, запускаются из WC по ENTER;
#        OXZ\TFTD\*.PAK, OXZ\UFO\*.PAK  — данные, которые игра читает с карты по ходу;
#        boot.$C, WC\, Help.txt         — загрузчик Wild Commander (unreal\soft\WC\exe);
#        README.TXT                     — инструкция (tools\dist_readme.txt);
#   3. делает из distr\ образ карты oxz_card.img в корне проекта — он же образ для
#      эмулятора (run.ps1 -> ZC.SDCARD), так что тесты идут ровно с той карты, что
#      поедет на железо. Образ — вне distr\: иначе robimg копирует образ внутрь самого себя.
# distr\ и образ — единственные артефакты вне tmp\ (просьба пользователя: дистрибутив под
# рукой, а не в мусоре tmp\); в git не попадают (.gitignore).
# С -NoBuild SPG берутся те, что уже лежат в distr\ (их там может не быть — на образ для
# тестов это не влияет, игру эмулятору даёт снапшот tmp\build\oxz.spg). Этот вызов делает
# сам build.ps1, когда данные конвертера новее образа.
# Сообщения — латиницей: PS 5.1 читает этот файл как ANSI и портит кириллицу в конвейере.
param([switch]$NoBuild)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $root 'distr'
$img = Join-Path $root 'oxz_card.img'
$sd = Join-Path $root 'tmp\sd\OXZ'
# эмулятор (загрузчик WC и robimg) — в основном дереве; полоса (tmp\lanes\N) берёт его оттуда
$shared = $root
if ($root -match '^(.*)\\tmp\\lanes\\[^\\]+$') { $shared = $Matches[1] }
$wc = Join-Path $shared 'unreal\soft\WC\exe'
$robimg = Join-Path $shared 'unreal\tools\robimg\robimg.exe'
# Пакеты, которые игра читает с карты (sdres.c pack_name + music.c + globe_view.s)
$packs = @('BACK', 'UFOP', 'ITEMS', 'CUTS', 'BATUI', 'BATTLE', 'MAPS', 'TILES', 'UNITS',
           'MUSIC', 'MUSICAY', 'MUSICFM', 'GVIEW', 'GEO')   # GEO.PAK вшит в SPG, на карте — копия: бой занимает его страницы, после боя он перечитывается (sdres.c sd_geo_reload)

function Build-Game($game, $out) {
    Write-Host "build $game ..."
    # -NoCard: не собирать образ на каждую игру — он собирается один раз в конце
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'tools\build.ps1') -Game $game -NoCard > $null
    if ($LASTEXITCODE -ne 0) { throw "build $game failed" }
    Copy-Item (Join-Path $root 'tmp\build\oxz.spg') $out -Force
}

New-Item -ItemType Directory -Force $dist | Out-Null
if (-not $NoBuild) {
    Build-Game 'UFO'  (Join-Path $dist 'OXZUFO.SPG')
    Build-Game 'TFTD' (Join-Path $dist 'OXZTFTD.SPG')   # TFTD последней: рабочее дерево остаётся на игре по умолчанию
} else {
    foreach ($n in @('OXZTFTD.SPG', 'OXZUFO.SPG')) {
        if (-not (Test-Path (Join-Path $dist $n))) { Write-Host "  no $n (run without -NoBuild)" }
    }
}

# Данные обеих игр (папка игры чистится: устаревших пакетов на карте быть не должно)
foreach ($g in @('TFTD', 'UFO')) {
    $to = Join-Path $dist "OXZ\$g"
    Remove-Item $to -Recurse -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force $to | Out-Null
    foreach ($p in $packs) {
        $f = Join-Path $sd "$g\$p.PAK"
        if (Test-Path $f) { Copy-Item $f $to -Force } else { Write-Host "  no $g\$p.PAK" }
    }
}

# Слоты сохранений (12 §3.1): файлы фиксированного размера, игра пишет их секторы на месте (src/kernel/bios.c),
# FAT не меняется. Слоты кампании 0..9 — по 64 КБ (страницы #06–#09), куски боя 100..139 — по 32 КБ
# (bsave.h BS_CHUNK). Уже лежащие файлы нужного размера не трогаются — в них могут быть сохранения.
function New-Slot($p, $n) {
    if (-not (Test-Path $p) -or (Get-Item $p).Length -ne $n) { [System.IO.File]::WriteAllBytes($p, (New-Object byte[] $n)) }
}
foreach ($g in @('TFTD', 'UFO')) {
    $sv = Join-Path $dist "OXZ\SAVES\$g"
    New-Item -ItemType Directory -Force $sv | Out-Null
    for ($s = 0; $s -lt 10; $s++) { New-Slot (Join-Path $sv ('S{0:D3}.SAV' -f $s)) 65536 }
    for ($s = 100; $s -lt 140; $s++) { New-Slot (Join-Path $sv ('S{0:D3}.SAV' -f $s)) 32768 }
}

# Загрузчик WC: без demo (44 МБ чужих демок) и без soft (текстовый процессор в SCL) — карте не нужны
foreach ($n in @('boot.$C', 'Help.txt')) { Copy-Item (Join-Path $wc $n) $dist -Force }
Copy-Item (Join-Path $wc 'WC') $dist -Recurse -Force
Copy-Item (Join-Path $root 'tools\dist_readme.txt') (Join-Path $dist 'README.TXT') -Force

$mb = [int]((Get-ChildItem $dist -Recurse -File | Measure-Object Length -Sum).Sum / 1MB)
Write-Host "distr: $mb MB"

# Образ карты: 256 МБ, кластер 2 КБ, раздел в MBR (-f=0, как на карте из Windows;
# по умолчанию robimg делает том с сектора 0 без MBR).
# ТОЛЬКО FAT32: TS-BIOS с FAT16 не грузится («System Meditation: FAT32 NOT FOUND!»).
# robimg сам выбирает тип по числу кластеров (FAT16, пока их <= 65525), поэтому FAT32
# получается только на объёме от 128 МБ при кластере 1 КБ или от 256 МБ при 2 КБ;
# 256 МБ при 4 КБ — ровно на границе: «Format ... Error e» и код возврата 0.
Remove-Item $img -ErrorAction SilentlyContinue
& $robimg "-p=$img" -s=262144 -o=2048 -f=0 | Out-Null
& $robimg "-p=$img" -a=1 "-C=$dist" | Out-Null
if (-not (Test-Path $img)) { throw 'robimg failed' }
Write-Host "card image: $img"
