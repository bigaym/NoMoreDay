param(
    [string]$RepoRoot = (Get-Location).Path,
    [int]$MinAgeSeconds = 30
)

$ErrorActionPreference = "SilentlyContinue"

$targetNames = @(
    "cl.exe",
    "c1xx.exe",
    "link.exe",
    "mspdbsrv.exe",
    "MSBuild.exe",
    "cmake.exe",
    "ninja.exe",
    "ccache.exe"
)

$normalizedRoot = [System.IO.Path]::GetFullPath($RepoRoot).TrimEnd('\')
$now = Get-Date

# 先用轻量的 Get-Process 过滤目标进程，避免每次构建都加载 CIM 并枚举全部进程
$liveCandidates = @()
foreach ($name in $targetNames) {
    $processName = $name -replace '\.exe$', ''
    foreach ($proc in @(Get-Process -Name $processName -ErrorAction SilentlyContinue)) {
        if ($proc.Id -eq $PID) {
            continue
        }
        $startTime = $proc.StartTime
        if (-not $startTime) {
            continue
        }
        $ageSeconds = ($now - $startTime).TotalSeconds
        if ($ageSeconds -lt $MinAgeSeconds) {
            continue
        }
        $liveCandidates += [PSCustomObject]@{
            Id       = $proc.Id
            AgeSec   = $ageSeconds
            ExeName  = $name
        }
    }
}

if ($liveCandidates.Count -eq 0) {
    Write-Output "[Build] Stale process cleanup: no matching stale processes."
    exit 0
}

# 只有确实存在超龄目标进程时才读取命令行，按仓库路径匹配后清理
$idFilter = ($liveCandidates | ForEach-Object { "ProcessId = $($_.Id)" }) -join " OR "
$cimProcesses = @{}
foreach ($proc in @(Get-CimInstance Win32_Process -Filter $idFilter)) {
    $cimProcesses[[int]$proc.ProcessId] = $proc
}

$killed = @()
foreach ($candidate in $liveCandidates) {
    $proc = $cimProcesses[$candidate.Id]
    if (-not $proc) {
        continue
    }

    $cmd = [string]$proc.CommandLine
    if ([string]::IsNullOrWhiteSpace($cmd)) {
        continue
    }
    if ($cmd -notlike "*$normalizedRoot*") {
        continue
    }

    Stop-Process -Id $candidate.Id -Force
    $killed += [PSCustomObject]@{
        Pid    = $candidate.Id
        Name   = $candidate.ExeName
        AgeSec = [Math]::Round($candidate.AgeSec, 1)
    }
}

if ($killed.Count -gt 0) {
    Write-Output ("[Build] Stale process cleanup: killed {0} process(es)." -f $killed.Count)
    $killed | Sort-Object Name, Pid | Format-Table -AutoSize | Out-String | Write-Output
} else {
    Write-Output "[Build] Stale process cleanup: no matching stale processes."
}

exit 0
