# Прогон всех сценариев tests\*.oxs (кроме ufopaedia_ufo — после сборки -Game UFO).
#   powershell -File tools\runtests.ps1                  # все
#   powershell -File tools\runtests.ps1 campaign craft   # выбранные
#   powershell -File tools\runtests.ps1 -Jobs 1 …        # по одному эмулятору (по умолчанию — 3 сразу)
# Итог: имя=код(кадров); код выхода — число не прошедших.
#
# Перед каждым сценарием журнал аварий эмулятора (tmp\oxz_crash_L<полоса>.log) удаляется, а после —
# читается. Ловушки делятся на две части: аварийные валят сценарий (запись DMA в страницы
# ядра, потеря PC, переполнение стека, устаревшее чтение кэша, разбалансированный стек
# прерывания), предупреждающие только печатаются (просадка стека, запись выше SP). Без этой
# проверки ловушки писали в лог, а набор оставался зелёным (ревизия 2026-09-26).
# Сообщения — латиницей: PS 5.1 читает этот файл как ANSI и портит кириллицу в конвейере.
[CmdletBinding(PositionalBinding = $false)]
param([int]$Jobs = 3, [switch]$NoCkpt, [Parameter(ValueFromRemainingArguments = $true)][string[]]$Names)
$root = Split-Path -Parent $PSScriptRoot
# Сборка под UFO (tmp\build\game.txt пишет build.ps1): свой набор — сценарии, не привязанные к картам, предметам и
# спискам TFTD (прогон 2026-12-12: 46 из 120 обычного набора; остальные — 14_todo «Тесты на сборке UFO»), и UFO-варианты
# (*_ufo.oxs)
$gameFile = Join-Path $root "tmp\build\game.txt"
if (-not $Names -and (Test-Path $gameFile) -and ((Get-Content $gameFile -Raw).Trim() -eq "UFO")) { $Names = @('selftest', 'math', 'sfx', 'campaign', 'ui_geoscape', 'month', 'basedefense', 'ironman', 'transfer', 'craft', 'inventory', 'ufopaedia', 'ufopaedia_ufo', 'globe', 'globe_popup', 'intercept', 'bat_render', 'bat_cursor', 'bat_doors', 'bat_levels', 'bat_kneel', 'bat_exact_ufo', 'bat_walk_ufo', 'bat_fire_ufo', 'bat_gren_ufo', 'bat_hwp_ufo', 'bat_kill_ufo', 'bat_die_ufo', 'bat_xdie_ufo', 'bat_hands_ufo', 'bat_ai_ufo', 'bat_react_ufo', 'bat_scroll', 'bat_aliens', 'bat_menu', 'bat_info', 'bat_pause', 'bat_deb', 'bat_inv', 'bat_isel', 'bat_dark', 'bat_wound', 'bat_ufire', 'bat_objend', 'bat_acrash', 'bat_psiamp', 'bat_iprime', 'bat_ipile', 'bat_minv', 'bat_basedef_lost', 'sdinfo', 'sdinfo_dma', 'sdinfo_sdhc', 'sdinfo_nocard', 'sdinfo_grub', 'sdinfo_nofat', 'ufopaedia+nodma', 'bat_render+nodma') }
if (-not $Names) { $Names = @('selftest', 'math', 'sfx', 'sfx_depth', 'campaign', 'ui_geoscape','month', 'aliens', 'dogfight', 'dogfight2', 'basedefense', 'ironman', 'lab', 'transfer', 'craft', 'inventory', 'ufopaedia', 'globe', 'globe_popup', 'intercept', 'bat_render', 'bat_cursor', 'bat_doors', 'bat_levels', 'bat_kneel', 'bat_exact', 'bat_walk', 'bat_scroll', 'bat_aliens', 'bat_menu', 'bat_warn', 'bat_abort', 'bat_info', 'bat_pause', 'bat_save', 'bat_save_sd', 'bat_iron', 'bat_fire', 'bat_geo', 'bat_hwp', 'bat_hwp_lost', 'bat_hwp_solo', 'bat_kill', 'bat_die', 'bat_xdie', 'bat_hands', 'bat_ai', 'bat_deb', 'bat_geo_win', 'bat_live', 'bat_nocont', 'bat_react', 'bat_inv', 'bat_isel', 'bat_gren', 'bat_fog', 'bat_eye', 'bat_dark', 'bat_night', 'bat_midstep', 'bat_breath', 'bat_reveal', 'bat_hide', 'bat_ship', 'bat_diagwall', 'bat_tlevel', 'bat_follow', 'bat_known', 'bat_spot', 'bat_hit', 'bat_aidoor', 'bat_agren', 'bat_agnode', 'bat_alaunch', 'bat_escape', 'bat_ambush', 'bat_melee', 'bat_mwound', 'bat_amelee', 'bat_rehit', 'bat_rmelee', 'bat_firept', 'bat_panic', 'bat_revive', 'bat_wound', 'bat_zombie', 'bat_boom', 'bat_smoke', 'bat_smokev', 'bat_ufire', 'bat_flee', 'bat_civ', 'bat_stage', 'bat_stciv', 'bat_obj', 'bat_objend', 'bat_objfail', 'bat_geo_lose', 'bat_final', 'geo_final', 'bat_terrain', 'bat_crash', 'bat_acrash', 'bat_medikit', 'bat_medrev', 'bat_minimap', 'bat_weight', 'bat_psi', 'bat_mc', 'bat_psiamp', 'bat_mcamp', 'bat_iprime', 'bat_ipile', 'bat_minv', 'bat_he', 'bat_prox', 'bat_launch', 'bat_expl', 'bat_basedef_lost', 'sdinfo', 'sdinfo_dma', 'sdinfo_sdhc', 'sdinfo_nocard', 'sdinfo_grub', 'sdinfo_nofat', 'intercept_live', 'ufopaedia+nodma', 'bat_render+nodma') }
# Варианты образа карты (MBR от GRUB и т.п.) — из oxz_card.img, если он новее
if ($Names | Where-Object { $_ -match '^(sdinfo_(grub|nofat)|bat_save_sd)' }) { & node (Join-Path $root 'tools\cardvariants.js') | Out-Null }
$bad = 'OXZ: (DMA INTO KERNEL|PC LOST|STACK OVERFLOW|CACHE STALE|ISR STACK|KERNEL CODE WRITE|IX SLOT|GFX_MAP RANGE|MUSIC RING WRITE|TEXT DOUBLE YB)'
$warn = 'OXZ: (STACK LOW|STACK WRITE|POP MISMATCH|POP PATH)'
# Параллельно (2026-12-19): до $Jobs эмуляторов сразу, у каждого свои ini и журнал аварий (run.ps1 -Tag, переменная
# эмулятора OXZ_CRASH_LOG). Сценарии, которые пишут или читают общие слоты сохранений (tmp\saves) и проходят через окна
# сохранения и загрузки, — в полосе 0 по очереди: иначе список слотов у них меняется на ходу
$serial = @('bat_geo', 'bat_geo_lose', 'bat_geo_win', 'bat_hwp', 'bat_hwp_lost', 'bat_hwp_solo', 'bat_iron', 'bat_live',
    'bat_save', 'bat_save_sd', 'campaign', 'intercept_live', 'ironman', 'ui_geoscape', 'bat_nocont')
if ($Jobs -lt 1) { $Jobs = 1 }
$qs = New-Object System.Collections.ArrayList   # полоса 0: сначала свои (по очереди), потом общие
$qp = New-Object System.Collections.ArrayList   # общая очередь
foreach ($n in $Names) { if ($serial -contains ($n -replace '\+nodma$', '')) { [void]$qs.Add($n) } else { [void]$qp.Add($n) } }
$res = @{}
$lanes = @($null) * $Jobs
$fail = 0
function Start-Test([string]$n, [int]$k) {
    $script = $n; $extra = ''
    # «имя+nodma» — тот же сценарий на машине без канала DMA SPI (ZC.FaultDmaSpi=1): игра
    # сама переходит на посекторное чтение карты (fat.c dma_check, 23 §5)
    if ($n -match '^(.+)\+nodma$') { $script = $Matches[1]; $extra = ' -Set ZC.FaultDmaSpi=1' }
    $path = 'tests\' + $script + '.oxs'
    if ($script:ck.ContainsKey($n)) { $path = $script:ck[$n]; $extra = '' }   # с контрольной точки (настройки — в нём)
    if ($n -like 'ckpt:*') { $path = $n.Substring(5); $extra = '' }
    $log = Join-Path $root "tmp\oxz_crash_L$k.log"
    Remove-Item $log -ErrorAction SilentlyContinue
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = 'powershell'
    $psi.Arguments = '-NoProfile -ExecutionPolicy Bypass -File "' + (Join-Path $root 'tools\run.ps1') + '" -Script ' + $path + ' -Headless -Tag L' + $k + $extra
    $psi.UseShellExecute = $false; $psi.CreateNoWindow = $true
    $psi.RedirectStandardOutput = $true; $psi.RedirectStandardError = $true
    $psi.WorkingDirectory = $root
    $p = [System.Diagnostics.Process]::Start($psi)
    return @{ n = $n; p = $p; o = $p.StandardOutput.ReadToEndAsync(); e = $p.StandardError.ReadToEndAsync(); log = $log }
}
function Finish-Test($t) {
    $t.p.WaitForExit()
    $o = ($t.o.Result + $t.e.Result) -split "\r?\n"
    $code = $t.p.ExitCode
    $n = $t.n
    $fr = '?'
    foreach ($l in $o) { if ("$l" -match 'exit code \S+ at frame (\d+)') { $fr = $Matches[1] } }
    $traps = @(); $warns = @()
    if (Test-Path $t.log) {
        $traps = @(Select-String -Path $t.log -Pattern $bad | ForEach-Object { $_.Line } | Select-Object -Unique)
        $warns = @(Select-String -Path $t.log -Pattern $warn | ForEach-Object { $_.Line } | Select-Object -Unique)
    }
    if ($code -ne 0 -or $traps.Count) {
        $script:fail++
        Write-Output "--- $n (exit $code, traps $($traps.Count)):"
        if ($code -ne 0) { $o | Where-Object { $_ -ne '' } | Select-Object -Last 15 | ForEach-Object { Write-Output "  $_" } }
        $traps | Select-Object -First 5 | ForEach-Object { Write-Output "  $_" }
        if ($traps.Count -and $code -eq 0) { $code = 'TRAP' }
    }
    elseif ($warns.Count) {
        Write-Output "--- $n : warnings $($warns.Count)"
        $warns | Select-Object -First 3 | ForEach-Object { Write-Output "  $_" }
    }
    $script:res[$n] = "$n=$code($fr)"
}
# Контрольные точки (2026-12-19, tools/ckpt_plan.js): общее начало сценариев (загрузка отладочного боя, пролог геоскейпа)
# прогоняется раз и сохраняется снимком эмулятора, сценарии начинаются с load. Снимок привязан к сборке (oxz.spg, образ
# карты, эмулятор) и живёт в tmp\ckpt до следующей сборки. Сперва — недостающие точки (по уровням вложенности), потом сценарии
$ck = @{}
if (-not $NoCkpt) {
    $spg = Join-Path $root 'tmp\build\oxz.spg'
    $emuExe = Join-Path $root 'unreal\build\oxzrel\Unreal.exe'   # тот же выбор, что в run.ps1
    if ($env:OXZ_EMU -eq 'debug' -or -not (Test-Path $emuExe)) { $emuExe = Join-Path $root 'unreal\build\oxz\Unreal.exe' }
    $key = (Get-FileHash $spg -Algorithm SHA1).Hash + '|' + (Get-Item (Join-Path $root 'oxz_card.img')).LastWriteTimeUtc.Ticks + '|' + (Get-Item $emuExe).LastWriteTimeUtc.Ticks
    & node (Join-Path $root 'tools\ckpt_plan.js') $key @Names | Write-Output
    $plan = Get-Content (Join-Path $root 'tmp\ckpt\plan.json') -Raw | ConvertFrom-Json
    foreach ($p in $plan.tests.PSObject.Properties) { $ck[$p.Name] = $p.Value }
    $maxd = 0; foreach ($c in $plan.ckpt) { if ($c.depth -gt $maxd) { $maxd = $c.depth } }
    for ($d = 0; $d -le $maxd; $d++) {
        $cq = New-Object System.Collections.ArrayList
        foreach ($c in $plan.ckpt) { if ($c.depth -eq $d) { [void]$cq.Add($c) } }
        $cl = @($null) * $Jobs
        while ($cq.Count -or @($cl | Where-Object { $_ }).Count) {
            for ($k = 0; $k -lt $Jobs; $k++) {
                if ($cl[$k] -and $cl[$k].p.HasExited) {
                    $t = $cl[$k]; $t.p.WaitForExit(); $cl[$k] = $null
                    if ($t.p.ExitCode -ne 0) {   # точка не снялась — её сценарии идут как обычно
                        $id = [IO.Path]::GetFileNameWithoutExtension($t.n.Substring(5))
                        Write-Output "--- checkpoint $id failed (exit $($t.p.ExitCode))"
                        foreach ($nm in @($ck.Keys)) { if ((Get-Content (Join-Path $root $ck[$nm]) -Raw) -match $id) { $ck.Remove($nm) } }
                    }
                }
                if (-not $cl[$k] -and $cq.Count) { $c = $cq[0]; $cq.RemoveAt(0); $cl[$k] = Start-Test ('ckpt:' + $c.script) $k }
            }
            Start-Sleep -Milliseconds 200
        }
    }
}
while ($qs.Count -or $qp.Count -or @($lanes | Where-Object { $_ }).Count) {
    for ($k = 0; $k -lt $Jobs; $k++) {
        if ($lanes[$k] -and $lanes[$k].p.HasExited) { Finish-Test $lanes[$k]; $lanes[$k] = $null }
        if ($lanes[$k]) { continue }
        $n = $null
        if ($k -eq 0 -and $qs.Count) { $n = $qs[0]; $qs.RemoveAt(0) }
        elseif ($qp.Count) { $n = $qp[0]; $qp.RemoveAt(0) }
        if ($n) { $lanes[$k] = Start-Test $n $k }
    }
    Start-Sleep -Milliseconds 200
}
$sum = @($Names | ForEach-Object { $res[$_] })
Write-Output ($sum -join ' ')
exit $fail
