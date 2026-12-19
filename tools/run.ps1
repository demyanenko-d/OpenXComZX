# Запуск tmp\build\oxz.spg в эмуляторе unreal\build\oxz\Unreal.exe.
#   powershell -File tools\run.ps1                                   # интерактивно
#   powershell -File tools\run.ps1 -Frames 200 -Shot tmp\shot.png    # N кадров, снимок, выход
#   powershell -File tools\run.ps1 -Script tests\ui_geoscape.oxs -Headless   # сценарий без окна
#   powershell -File tools\run.ps1 -Script tests\ui_geoscape.oxs          # сценарий в окне, потом — руками
#   powershell -File tools\run.ps1 -Boot                             # как на железе: без снапшота,
#       TS-BIOS грузится с карты oxz_card.img (boot.$C -> Wild Commander -> ENTER на OXZTFTD.SPG)
#   powershell -File tools\run.ps1 -Cmd tmp\oxz_cmd.txt                   # окно + канал управления:
#       строки, дописанные в этот файл, эмулятор исполняет на лету и после них не выходит —
#       так ведётся живая игра снаружи: мышь, клавиши, снимки, save/load состояния (07 §…)
# Эмулятор запускается из корня проекта: относительные пути в сценариях — от него.
# Код выхода в тестовом режиме: код программы (#FAAF) / сценария (exit),
# #FD — не прошёл expect, #FE — таймаут waitmark, #EE — авария (RST 0).
# -Tag L0 — свои ini и журнал аварий (параллельный прогон). -Set 'ZC.SDHC=1','ZC.SDCARD=' — свои ключи ini эмулятора поверх стандартных; сценарий
# может объявить их сам строками «#@set ZC.SDHC=1» (так их видит и runtests.ps1).
param([int]$Frames = 0, [string]$Shot = '', [string]$Script = '', [string]$Wav = '', [string]$Cmd = '', [switch]$Headless, [switch]$Boot, [string[]]$Set = @(), [string]$Tag = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$out  = Join-Path $root 'tmp\build'
# Полоса (tools\lane.ps1, корень — tmp\lanes\<N>): эмулятор и карта — из основного дерева,
# если в полосе своей карты нет (как в build.ps1)
$shared = $root
if ($root -match '^(.*)\\tmp\\lanes\\[^\\]+$') { $shared = $Matches[1] }
$card = Join-Path $root 'oxz_card.img'
if (-not (Test-Path $card)) { $card = Join-Path $shared 'oxz_card.img' }
$emu  = Join-Path $shared 'unreal\build\oxz'
# Release-сборка эмулятора (unreal\build\oxzrel, draw.cpp без оптимизации — clang 18) в разы быстрее Debug; OXZ_EMU=debug — Debug
if ($env:OXZ_EMU -ne 'debug' -and (Test-Path (Join-Path $shared 'unreal\build\oxzrel\Unreal.exe'))) { $emu = Join-Path $shared 'unreal\build\oxzrel' }
# -Tag — несколько эмуляторов сразу (runtests.ps1 -Jobs): у каждого свой ini и журнал аварий (tmp\oxz_crash_<Tag>.log)
$ini  = Join-Path $out $(if ($Tag) { "oxz_$Tag.ini" } else { 'oxz.ini' })
if ($Tag) { $env:OXZ_CRASH_LOG = "tmp/oxz_crash_$Tag.log" }
New-Item -ItemType Directory -Force (Join-Path $root 'tmp\shots') | Out-Null

# Просто окно (без сценария/кадров/снимка): консоль эмулятора закрывается
# (MISC.HideConsole) — запись Win+G (Game Bar) видит только окно игры.
$interactive = -not ($Frames -gt 0 -or $Shot -or $Script -or $Cmd -or $Headless)
if ($Script) {
    foreach ($l in [System.IO.File]::ReadAllLines((Join-Path $root $Script))) {
        if ($l -match '^#@set\s+(\S+=\S*)') { $Set += $Matches[1] }
    }
}
# Образ карты относительным путём (#@set ZC.SDCARD=tmp/sdtest/...) — от корня проекта:
# эмулятор сам дописал бы к нему свой каталог
$Set = @($Set | ForEach-Object {
    if ($_ -match '^ZC\.SDCARD=(.+)$' -and -not [System.IO.Path]::IsPathRooted($Matches[1])) { 'ZC.SDCARD=' + (Join-Path $root $Matches[1]) } else { $_ }
})
# -Boot: снапшот не грузим — машина стартует с карты через TS-BIOS, как настоящая
# (карта должна быть FAT32, иначе TS-BIOS пишет «System Meditation: FAT32 NOT FOUND!»)
& node (Join-Path $root 'tools\mkini.js') (Join-Path $emu 'Unreal.ini') $ini `
    'AUTOLOAD.diskA=' `
    "AUTOLOAD.snapshot=$(if ($Boot) { '' } else { Join-Path $out 'oxz.spg' })" `
    "ZC.SDCARD=$card" `
    'INPUT.Wheel=KEMPSTON' `
    "MISC.HideConsole=$(if ($interactive) { 1 } else { 0 })" `
    "SOUND.SoundDrv=$(if ($Headless -and -not $Wav) { 'none' } else { 'sdl' })" `
    @Set
if ($LASTEXITCODE -ne 0) { throw 'mkini failed' }

$argv = @('-c', $ini, '-l', (Join-Path $out 'oxz.labels'))
if ($Frames -gt 0) { $argv += @('-t', "$Frames") }
if ($Shot) { $argv += @('-o', [System.IO.Path]::GetFullPath((Join-Path $root $Shot))) }
if ($Script) { $argv += @('-s', [System.IO.Path]::GetFullPath((Join-Path $root $Script))) }
# -Wav: запись микшированного звука эмулятора в WAV (разбор музыки, 07 §…)
if ($Wav) { $argv += @('-a', [System.IO.Path]::GetFullPath((Join-Path $root $Wav))) }
# Канал управления: файл команд создаётся заранее, эмулятор дочитывает его на ходу
if ($Cmd) {
    $cmdFull = [System.IO.Path]::GetFullPath((Join-Path $root $Cmd))
    New-Item -ItemType Directory -Force (Split-Path $cmdFull) | Out-Null
    if (-not (Test-Path $cmdFull)) { [IO.File]::WriteAllText($cmdFull, '') }
    $argv += @('-p', $cmdFull)
}
if ($Headless) { $argv += '-H' }

Push-Location $root
try { & (Join-Path $emu 'Unreal.exe') @argv; $code = $LASTEXITCODE }
finally { Pop-Location }
exit $code
