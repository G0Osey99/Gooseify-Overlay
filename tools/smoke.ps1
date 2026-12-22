# Runs the real Gooseify.exe and gooseify.dll against a stand-in for Minecraft (tests/fake_game.cpp): injecting by
# command, unloading, then the launcher's window injecting by itself. Takes about half a minute.
# It moves nothing of yours: run it on a PC without a Gooseify of its own (CI), or it refuses.
#
#   .\tools\smoke.ps1 -Dir build\Release -Out smoke
param([string]$Dir = 'build\Release', [string]$Out = 'smoke')

$ErrorActionPreference = 'Stop'
$data = Join-Path $env:LOCALAPPDATA 'Gooseify'
if (Test-Path $data) { throw "$data exists. This test writes its own settings there, so it only runs where Gooseify was never used." }
New-Item -ItemType Directory -Force $Out | Out-Null
$exe = Join-Path (Resolve-Path $Dir) 'Gooseify.exe'
$fake = Join-Path (Resolve-Path $Dir) 'javaw.exe'
$started = @()

function Loaded([int]$id) {
    $m = $null
    $there = [Threading.Mutex]::TryOpenExisting("Local\Gooseify.$id", [ref]$m)
    if ($m) { $m.Dispose() }
    $there
}
function WaitFor([string]$what, [int]$seconds, [scriptblock]$until) {
    for ($i = 0; $i -lt $seconds * 5; $i++) {
        if (& $until) { Write-Host "ok: $what"; return }
        Start-Sleep -Milliseconds 200
    }
    throw "not after $seconds s: $what"
}
function Launch([string]$arguments) {
    # Through cmd so its output lands in a file.
    $p = Start-Process $exe -ArgumentList $arguments -PassThru -Wait -RedirectStandardOutput "$Out\inject.txt"
    Write-Host (Get-Content "$Out\inject.txt" -Raw)
    $p.ExitCode
}

try {
    if ((Launch '--inject') -ne 1) { throw 'with no game open it should fail' }

    $left = Join-Path (Resolve-Path $Out) 'left.txt'
    $one = Start-Process $fake -ArgumentList $left -PassThru; $started += $one
    WaitFor 'the stand-in opened its window' 15 { $one.Refresh(); $one.MainWindowHandle -ne 0 }
    Start-Sleep 3  # it takes note of what it's like without Gooseify
    if ((Launch '--inject') -ne 0) { throw 'injecting failed' }
    if (-not (Loaded $one.Id)) { throw 'it says it is loaded, but it is not' }
    Start-Sleep 3  # some frames with Gooseify in them
    if ($one.HasExited) { throw 'the game went down with Gooseify in it, or its OpenGL settings were changed (code 3)' }

    $unload = [Threading.EventWaitHandle]::OpenExisting("Local\Gooseify.Unload.$($one.Id)")
    [void]$unload.Set(); $unload.Dispose()
    WaitFor 'unloaded' 20 { -not (Loaded $one.Id) }
    Start-Sleep 1
    if ($one.HasExited) { throw 'the game went down while unloading' }
    # What the game is like after unloading, compared with before.
    WaitFor 'the stand-in looked for what stayed behind' 20 { Test-Path $left }
    Start-Sleep 1
    $behind = Get-Content $left -Raw
    Write-Host $behind
    if ($behind -match 'wglSwapBuffers: changed|still loaded: (gooseify|xinput)') { throw 'something of Gooseify stayed in the game' }
    if ((Launch '--inject') -ne 0) { throw 'injecting again failed' }

    foreach ($f in $exe, (Join-Path (Resolve-Path $Dir) 'gooseify.dll')) {
        $v = (Get-Item $f).VersionInfo
        Write-Host "$($v.OriginalFilename): $($v.FileDescription), $($v.FileVersion), $($v.CompanyName)"
        if (-not $v.FileVersion -or $v.ProductName -ne 'Gooseify') { throw "$f has no version details" }
    }
    if (Get-ChildItem $env:TEMP -Filter 'gooseify_*.dll') { throw 'copies of the DLL were left in the temporary folder' }

    # The window, with auto-inject on, and a game that opens after it.
    '{"autoInject": true, "autoDelay": 1}' | Set-Content (Join-Path $data 'launcher.json')
    $window = Start-Process $exe -PassThru; $started += $window
    WaitFor 'the launcher opened its window' 15 { $window.Refresh(); $window.MainWindowHandle -ne 0 }
    $two = Start-Process $fake -ArgumentList (Join-Path (Resolve-Path $Out) 'left2.txt') -PassThru; $started += $two
    WaitFor 'injected by itself' 30 { Loaded $two.Id }
    if ((Start-Process $exe -PassThru -Wait).ExitCode -ne 0) { throw 'a second launcher should step aside' }
    Start-Sleep 2

    Add-Type -AssemblyName System.Windows.Forms, System.Drawing
    $b = [Windows.Forms.Screen]::PrimaryScreen.Bounds
    $shot = New-Object Drawing.Bitmap $b.Width, $b.Height
    [Drawing.Graphics]::FromImage($shot).CopyFromScreen($b.Location, [Drawing.Point]::Empty, $b.Size)
    $shot.Save((Join-Path (Resolve-Path $Out) 'screen.png'))

    if ($window.HasExited -or $two.HasExited) { throw 'the launcher or the game went down' }
    [void]$window.CloseMainWindow()
    if (-not $window.WaitForExit(20000)) { throw 'the launcher did not close' }
    if ($window.ExitCode -ne 0) { throw "the launcher ended with $($window.ExitCode)" }
    foreach ($g in $one, $two) {
        [void]$g.CloseMainWindow()
        if (-not $g.WaitForExit(20000)) { throw 'a game with Gooseify in it did not close' }
        if ($g.ExitCode -ne 0) { throw "a game with Gooseify in it ended with $($g.ExitCode)" }
    }

    $log = Get-Content (Join-Path $data 'gooseify.log') -Raw
    if ($log -notmatch 'Gooseify unloaded') { throw 'the log has no unload' }
    if ($log -match 'FATAL:|Native error|error in ') { throw 'the log has errors' }
    Write-Host 'All good.'
} finally {
    if (Test-Path "$data\gooseify.log") { Copy-Item "$data\gooseify.log" $Out; Get-Content "$data\gooseify.log" }
    $started | Where-Object { -not $_.HasExited } | Stop-Process -Force
}
