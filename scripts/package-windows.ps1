param([string]$Version = "0.2.0")

$ErrorActionPreference = "Stop"
if ($Version -notmatch '^[0-9A-Za-z.-]+$') { throw "版本号格式无效" }
Push-Location (Split-Path $PSScriptRoot -Parent)
try {
    cargo build --release --locked --target x86_64-pc-windows-msvc
    if ($LASTEXITCODE -ne 0) { throw "发布构建失败" }
    $output = Join-Path (Get-Location) "target\packages"
    New-Item -ItemType Directory -Force -Path $output | Out-Null
    $stage = Join-Path $output ("Aicraft-" + $Version + "-" + [guid]::NewGuid().ToString("N"))
    New-Item -ItemType Directory -Path $stage | Out-Null
    Copy-Item -LiteralPath "target\x86_64-pc-windows-msvc\release\Aicraft.exe" -Destination (Join-Path $stage "Aicraft.exe")
    Copy-Item -LiteralPath "scripts\使用说明.txt" -Destination $stage
    $archive = Join-Path $output ("Aicraft-" + $Version + "-windows-x64.zip")
    if (Test-Path -LiteralPath $archive) { throw "压缩包已存在，请更换版本号：$archive" }
    Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $archive
    Write-Output $archive
} finally {
    Pop-Location
}
