param(
    [string]$Serial = "2G0YC5ZF9L012K",
    [string]$Apk = "$PSScriptRoot\build\loki-kiss-quest.apk",
    [int]$TimeoutSec = 120
)
$ErrorActionPreference = 'Stop'
if (!(Test-Path -LiteralPath $Apk)) { throw "APK not found: $Apk  (run build.ps1 first)" }

function Get-QuestSerial {
    $lines = adb devices | Where-Object { $_ -match "device$" -and $_ -notmatch "List of devices" }
    foreach ($line in $lines) {
        $id = ($line -split "\s+")[0]
        if ($id -ne $Serial) { continue }
        $product = (adb -s $id shell getprop ro.product.device).Trim()
        $model = (adb -s $id shell getprop ro.product.model).Trim()
        if ($product -match "eureka|hollywood" -or $model -match "Quest") { return $id }
        throw "Serial $id is not a Quest device (product=$product model=$model)"
    }
    return $null
}

Write-Host "Waiting for Quest (ADB)..."
$deadline = (Get-Date).AddSeconds($TimeoutSec)
$dev = $null
while ((Get-Date) -lt $deadline) {
    $dev = Get-QuestSerial
    if ($dev) { break }
    Start-Sleep -Seconds 2
}
if (!$dev) { throw "Quest $Serial was not found within ${TimeoutSec}s." }

Write-Host "Installing Quest app to $dev ..."
adb -s $dev install -r $Apk
if ($LASTEXITCODE) { throw "adb install failed: $LASTEXITCODE" }
adb -s $dev shell pm grant jp.codex.lokikissquest android.permission.RECORD_AUDIO
adb -s $dev shell input keyevent KEYCODE_WAKEUP
adb -s $dev shell am force-stop jp.codex.lokikissquest
adb -s $dev shell am start -a android.intent.action.MAIN -c org.khronos.openxr.intent.category.IMMERSIVE_HMD -n jp.codex.lokikissquest/.Encounter
Write-Host "Done."
