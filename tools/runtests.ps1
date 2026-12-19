# Прогон всех сценариев tests\*.oxs (кроме ufopaedia_ufo — после сборки -Game UFO).
#   powershell -File tools\runtests.ps1                  # все
#   powershell -File tools\runtests.ps1 campaign craft   # выбранные
# Итог: имя=код(кадров); код выхода — число не прошедших.
#
# Перед каждым сценарием журнал аварий эмулятора (tmp\oxz_crash.log) удаляется, а после —
# читается. Ловушки делятся на две части: аварийные валят сценарий (запись DMA в страницы
# ядра, потеря PC, переполнение стека, устаревшее чтение кэша, разбалансированный стек
# прерывания), предупреждающие только печатаются (просадка стека, запись выше SP). Без этой
# проверки ловушки писали в лог, а набор оставался зелёным (ревизия 2026-09-26).
# Сообщения — латиницей: PS 5.1 читает этот файл как ANSI и портит кириллицу в конвейере.
param([Parameter(ValueFromRemainingArguments = $true)][string[]]$Names)
$root = Split-Path -Parent $PSScriptRoot
# Сборка под UFO (tmp\build\game.txt пишет build.ps1): свой набор — сценарии, не привязанные к картам, предметам и
# спискам TFTD (прогон 2026-12-12: 46 из 120 обычного набора; остальные — 14_todo «Тесты на сборке UFO»), и UFO-варианты
# (*_ufo.oxs)
$gameFile = Join-Path $root "tmp\build\game.txt"
if (-not $Names -and (Test-Path $gameFile) -and ((Get-Content $gameFile -Raw).Trim() -eq "UFO")) { $Names = @('selftest', 'math', 'sfx', 'campaign', 'ui_geoscape', 'month', 'basedefense', 'ironman', 'transfer', 'craft', 'inventory', 'ufopaedia', 'ufopaedia_ufo', 'globe', 'globe_popup', 'intercept', 'bat_render', 'bat_cursor', 'bat_doors', 'bat_levels', 'bat_kneel', 'bat_exact_ufo', 'bat_walk_ufo', 'bat_fire_ufo', 'bat_gren_ufo', 'bat_hwp_ufo', 'bat_kill_ufo', 'bat_die_ufo', 'bat_xdie_ufo', 'bat_hands_ufo', 'bat_ai_ufo', 'bat_react_ufo', 'bat_scroll', 'bat_aliens', 'bat_menu', 'bat_info', 'bat_pause', 'bat_deb', 'bat_inv', 'bat_isel', 'bat_dark', 'bat_wound', 'bat_ufire', 'bat_objend', 'bat_acrash', 'bat_psiamp', 'bat_iprime', 'bat_ipile', 'bat_minv', 'bat_basedef_lost', 'sdinfo', 'sdinfo_dma', 'sdinfo_sdhc', 'sdinfo_nocard', 'sdinfo_grub', 'sdinfo_nofat', 'ufopaedia+nodma', 'bat_render+nodma') }
if (-not $Names) { $Names = @('selftest', 'math', 'sfx', 'sfx_depth', 'campaign', 'ui_geoscape','month', 'aliens', 'dogfight', 'dogfight2', 'basedefense', 'ironman', 'lab', 'transfer', 'craft', 'inventory', 'ufopaedia', 'globe', 'globe_popup', 'intercept', 'bat_render', 'bat_cursor', 'bat_doors', 'bat_levels', 'bat_kneel', 'bat_exact', 'bat_walk', 'bat_scroll', 'bat_aliens', 'bat_menu', 'bat_warn', 'bat_abort', 'bat_info', 'bat_pause', 'bat_save', 'bat_save_sd', 'bat_iron', 'bat_fire', 'bat_geo', 'bat_hwp', 'bat_hwp_lost', 'bat_hwp_solo', 'bat_kill', 'bat_die', 'bat_xdie', 'bat_hands', 'bat_ai', 'bat_deb', 'bat_geo_win', 'bat_live', 'bat_react', 'bat_inv', 'bat_isel', 'bat_gren', 'bat_fog', 'bat_eye', 'bat_dark', 'bat_night', 'bat_midstep', 'bat_breath', 'bat_reveal', 'bat_hide', 'bat_ship', 'bat_diagwall', 'bat_tlevel', 'bat_follow', 'bat_known', 'bat_spot', 'bat_hit', 'bat_aidoor', 'bat_agren', 'bat_agnode', 'bat_alaunch', 'bat_escape', 'bat_ambush', 'bat_melee', 'bat_mwound', 'bat_amelee', 'bat_rehit', 'bat_rmelee', 'bat_firept', 'bat_panic', 'bat_revive', 'bat_wound', 'bat_zombie', 'bat_boom', 'bat_smoke', 'bat_smokev', 'bat_ufire', 'bat_flee', 'bat_civ', 'bat_stage', 'bat_stciv', 'bat_obj', 'bat_objend', 'bat_objfail', 'bat_geo_lose', 'bat_final', 'geo_final', 'bat_terrain', 'bat_crash', 'bat_acrash', 'bat_medikit', 'bat_medrev', 'bat_minimap', 'bat_weight', 'bat_psi', 'bat_mc', 'bat_psiamp', 'bat_mcamp', 'bat_iprime', 'bat_ipile', 'bat_minv', 'bat_he', 'bat_prox', 'bat_launch', 'bat_expl', 'bat_basedef_lost', 'sdinfo', 'sdinfo_dma', 'sdinfo_sdhc', 'sdinfo_nocard', 'sdinfo_grub', 'sdinfo_nofat', 'intercept_live', 'ufopaedia+nodma', 'bat_render+nodma') }
# Варианты образа карты (MBR от GRUB и т.п.) — из oxz_card.img, если он новее
if ($Names | Where-Object { $_ -match '^(sdinfo_(grub|nofat)|bat_save_sd)' }) { & node (Join-Path $root 'tools\cardvariants.js') | Out-Null }
$log = Join-Path $root 'tmp\oxz_crash.log'
$bad = 'OXZ: (DMA INTO KERNEL|PC LOST|STACK OVERFLOW|CACHE STALE|ISR STACK|KERNEL CODE WRITE|IX SLOT|GFX_MAP RANGE|MUSIC RING WRITE|TEXT DOUBLE YB)'
$warn = 'OXZ: (STACK LOW|STACK WRITE|POP MISMATCH|POP PATH)'
$fail = 0
$sum = @()
foreach ($n in $Names) {
    Remove-Item $log -ErrorAction SilentlyContinue
    # «имя+nodma» — тот же сценарий на машине без канала DMA SPI (ZC.FaultDmaSpi=1): игра
    # сама переходит на посекторное чтение карты (fat.c dma_check, 23 §5)
    $script = $n; $extra = @()
    if ($n -match '^(.+)\+nodma$') { $script = $Matches[1]; $extra = @('-Set', 'ZC.FaultDmaSpi=1') }
    $o = & powershell -File (Join-Path $root 'tools\run.ps1') -Script "tests\$script.oxs" -Headless @extra 2>&1
    $code = $LASTEXITCODE
    $fr = '?'
    foreach ($l in $o) { if ("$l" -match 'exit code \S+ at frame (\d+)') { $fr = $Matches[1] } }
    $traps = @(); $warns = @()
    if (Test-Path $log) {
        $traps = @(Select-String -Path $log -Pattern $bad | ForEach-Object { $_.Line } | Select-Object -Unique)
        $warns = @(Select-String -Path $log -Pattern $warn | ForEach-Object { $_.Line } | Select-Object -Unique)
    }
    if ($code -ne 0 -or $traps.Count) {
        $fail++
        Write-Output "--- $n (exit $code, traps $($traps.Count)):"
        if ($code -ne 0) { $o | Select-Object -Last 15 | ForEach-Object { Write-Output "  $_" } }
        $traps | Select-Object -First 5 | ForEach-Object { Write-Output "  $_" }
        if ($traps.Count -and $code -eq 0) { $code = 'TRAP' }
    }
    elseif ($warns.Count) {
        Write-Output "--- $n : warnings $($warns.Count)"
        $warns | Select-Object -First 3 | ForEach-Object { Write-Output "  $_" }
    }
    $sum += "$n=$code($fr)"
}
Write-Output ($sum -join ' ')
exit $fail
