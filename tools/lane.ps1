# Полосы параллельной работы: git worktree tmp\lanes\<N> на ветви lane<N>, своя сборка
# (tmp\lanes\<N>\tmp\build). Конвертер, данные, карта, Steam, эмулятор — из основного дерева
# (build.ps1 и run.ps1 узнают полосу по пути). Ссылок (junction) в полосе быть не должно:
# git и rm на Windows идут по ним и стирают цель (так однажды был стёрт REF).
#   powershell -File tools\lane.ps1 -N 1            # создать или сбросить на текущий main
#   powershell -File tools\lane.ps1 -N 1 -Remove    # убрать полосу (после проверки ссылок)
# Сообщения — латиницей: PS 5.1 читает этот файл как ANSI.
param([Parameter(Mandatory = $true)][int]$N, [switch]$Remove)
$ErrorActionPreference = 'Continue'   # git пишет ход дела в stderr — коды выхода проверяются сами
$root = Split-Path -Parent $PSScriptRoot
$lane = Join-Path $root "tmp\lanes\$N"
$branch = "lane$N"
function Check-Links {
    if (-not (Test-Path $lane)) { return }
    $links = Get-ChildItem $lane -Recurse -Force -Attributes ReparsePoint -ErrorAction SilentlyContinue
    if ($links) { throw ("reparse points in lane, remove them first (cmd /c rmdir): " + ($links.FullName -join ', ')) }
}
Push-Location $root
try {
    if ($Remove) {
        Check-Links
        if (Test-Path $lane) { git worktree remove --force $lane; if ($LASTEXITCODE) { throw 'worktree remove failed' } }
        git branch -D $branch 2>$null | Out-Null
        Write-Output "lane $N removed"
        return
    }
    $head = (git rev-parse main).Trim()
    if (-not (Test-Path $lane)) {
        New-Item -ItemType Directory -Force (Split-Path $lane) | Out-Null
        git worktree add -B $branch $lane main 2>&1 | Out-Null
        if ($LASTEXITCODE) { throw 'worktree add failed' }
    } else {
        Check-Links
        git -C $lane checkout -B $branch main 2>&1 | Out-Null
        git -C $lane reset --hard main 2>&1 | Out-Null
        git -C $lane clean -fdq -e tmp/ 2>&1 | Out-Null
        if ($LASTEXITCODE) { throw 'lane reset failed' }
    }
    Write-Output "lane $N at $lane, branch $branch = main $($head.Substring(0, 7))"
} finally { Pop-Location }
