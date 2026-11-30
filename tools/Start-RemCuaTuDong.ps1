$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$profilePath = Join-Path $projectRoot '.node-red-remcua'
$flowSource = Join-Path $projectRoot 'nodered\RemCuaTuDong.json'
if (Get-NetTCPConnection -LocalPort 1880 -State Listen -ErrorAction SilentlyContinue) {
    throw 'Port 1880 is in use. Stop the old Node-RED terminal (Ctrl+C), then start this file again.'
}
if (-not (Get-Command node-red.cmd -ErrorAction SilentlyContinue)) {
    throw 'Install Node.js and Node-RED first: npm install -g node-red@5.0.7'
}
if (-not (Test-Path -LiteralPath $flowSource)) { throw 'Missing nodered\RemCuaTuDong.json' }
New-Item -ItemType Directory -Path $profilePath -Force | Out-Null
$packageSource = Join-Path $projectRoot 'nodered\package.json'
$packageTarget = Join-Path $profilePath 'package.json'
if (-not (Test-Path -LiteralPath $packageTarget)) { Copy-Item -LiteralPath $packageSource -Destination $packageTarget }
$lockSource = Join-Path $projectRoot 'nodered\package-lock.json'
$lockTarget = Join-Path $profilePath 'package-lock.json'
if ((Test-Path -LiteralPath $lockSource) -and -not (Test-Path -LiteralPath $lockTarget)) {
    Copy-Item -LiteralPath $lockSource -Destination $lockTarget
}
if (-not (Test-Path -LiteralPath (Join-Path $profilePath 'node_modules\node-red-contrib-blynk-iot\package.json')) -or
    -not (Test-Path -LiteralPath (Join-Path $profilePath 'node_modules\node-red-contrib-telegrambot\package.json'))) {
    Write-Host 'Installing Blynk 1.0.2 and Telegram 19.0.3 for this project...'
    if (Test-Path -LiteralPath $lockTarget) {
        & npm.cmd ci --prefix $profilePath --no-audit --no-fund
    } else {
        & npm.cmd install --prefix $profilePath --no-audit --no-fund
    }
    if ($LASTEXITCODE -ne 0) { throw 'Palette installation failed. Check Internet and npm output.' }
}
$activeFlow = Join-Path $profilePath 'flows.json'
if (-not (Test-Path -LiteralPath $activeFlow)) {
    Copy-Item -LiteralPath $flowSource -Destination $activeFlow
} else {
    Write-Host 'Using existing project flows; editor changes are preserved.'
    Write-Host 'To load a newer export, use Import > nodered\RemCuaTuDong.json in the editor.'
}
Write-Host 'Close other curtain controllers and the Python recording console.'
Write-Host 'Editor: http://127.0.0.1:1880   Voice: http://127.0.0.1:1880/smartcurtain-voice'
Write-Host 'Configure Blynk client token and enable it. Configure Telegram token + chat allow-list, then enable its tab.'
Write-Host 'Keep this terminal open. Stop Node-RED with Ctrl+C.'
& node-red.cmd --userDir $profilePath --settings (Join-Path $projectRoot 'nodered\settings-remcua.cjs') --port 1880
exit $LASTEXITCODE
