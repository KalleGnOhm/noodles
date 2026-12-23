# Noodles on Windows: starts JACK, the norns window (matron + crone), SuperCollider and,
# if it is installed in the norns home, maiden. Close the window (or Ctrl+C) to stop.
#
#   .\windows\run.ps1                                        default audio device
#   .\windows\run.ps1 -Device 'ASIO::ASIO Fireface USB'      a chosen one
#   .\windows\run.ps1 -Inputs 3,4                             live input from these inputs
#   .\windows\run.ps1 -Dummy                                 no sound, for testing
param(
    [string]$Device = '',
    [switch]$Dummy,
    [switch]$OutputOnly,   # -Device has no inputs
    [int]$Rate = 44100,
    [int]$Period = 256,
    [string[]]$Inputs = @(),
    [string]$NornsHome = '',
    [string]$SuperCollider = '',
    [string]$Scsynth = '',
    [string]$Jack = '',
    [string]$Msys = ''
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot
# a package (make-package.sh) brings these along in runtime\; otherwise the installed ones
$runtime = Join-Path (Split-Path $repo) 'runtime'
function Get-Part($own, $installed) { if (Test-Path "$runtime\$own") { "$runtime\$own" } else { $installed } }
if (-not $SuperCollider) { $SuperCollider = Get-Part 'supercollider' 'J:\SuperCollieder' }
if (-not $Jack) { $Jack = Get-Part 'jack' 'C:\Program Files\JACK2' }
if (-not $Msys) { $Msys = Get-Part 'msys' 'C:\msys64' }
if (-not $NornsHome) { $NornsHome = Join-Path (Split-Path $repo) 'norns-home' }
# the server built with Microsoft's compiler (build-scsynth-msvc.ps1) if there is one
$msvcServer = Join-Path (Split-Path $repo) 'deps-win\build-msvc\server\scsynth\scsynth.exe'
if (-not $Scsynth) { $Scsynth = if (Test-Path $msvcServer) { $msvcServer } else { Join-Path (Split-Path $repo) 'deps-win\build\server\scsynth\Release\scsynth.exe' } }
# any other build does not share sclang's memory layout: windows/sc turns that sharing off
foreach ($need in "$repo\build-windows\Noodles.exe", $Scsynth, "$SuperCollider\sclang.exe", "$Jack\jackd.exe") {
    if (-not (Test-Path $need)) { throw "missing: $need" }
}

# the norns home has the layout of /home/we on the device: norns (this repository) and dust
foreach ($d in 'dust\code', 'dust\audio', 'dust\data') { New-Item -ItemType Directory -Force "$NornsHome\$d" | Out-Null }
# a link left from before the folder was moved points at the old place: make it again. Delete()
# removes only the link, never what it points at
$link = Get-Item "$NornsHome\norns" -Force -ErrorAction SilentlyContinue
if ($link -and $link.LinkType -eq 'Junction' -and "$($link.Target)" -ne $repo) { $link.Delete() }
if (-not (Test-Path "$NornsHome\norns")) { New-Item -ItemType Junction -Path "$NornsHome\norns" -Target $repo | Out-Null }
$NornsHome = (Resolve-Path $NornsHome).Path
# the norns release this is: scripts check it, and take a missing file for 000000
Copy-Item "$repo\update\version.txt" "$NornsHome\version.txt" -Force
$h = $NornsHome -replace '\\', '/'
$noShm = if ($Scsynth -like '*\build-msvc\*') { '' } else { "`n    - `"$h/norns/windows/sc`"" }
function Write-Plain($path, $text) { [IO.File]::WriteAllText($path, $text) }
if (-not (Test-Path "$NornsHome\matronrc.lua")) { Write-Plain "$NornsHome\matronrc.lua" "_boot.add_io('screen:sdl', {})`n" }
Write-Plain "$NornsHome\sclang_conf.yaml" @"
includePaths:
    - "$h/norns/sc/core"
    - "$h/norns/sc/engines"
    - "$h/dust"
    - "$h/norns/windows/sc-always"$noShm
excludePaths:
    []
postInlineWarnings: false
"@

$env:HOME = $h
$env:NORNS_PLATFORM = 'windows'
$env:NORNS_ROOT_PID = $PID # SYS records every program but the ones started from here
$env:NORNS_MANUAL = "$repo\windows\guide\Getting started.html" # the MANUAL button
$env:NORNS_SH = "$Msys\usr\bin\bash.exe"
$env:NORNS_SCSYNTH = $Scsynth -replace '\\', '/'
$env:NORNS_SC_PLUGINS = "$SuperCollider\plugins" -replace '\\', '/'
# add-on units (.scx) are loaded from dust\plugins; their classes are found with the rest of dust
New-Item -ItemType Directory -Force "$NornsHome\dust\plugins" | Out-Null
$env:NORNS_DUST_PLUGINS = "$h/dust/plugins"
# some scripts look for their plugins only where a norns keeps them, and offer to fetch the Pi's:
# an empty file of the same name there answers them (SuperCollider does not read that folder)
$seen = "$NornsHome\.local\share\SuperCollider\Extensions\supercollider-plugins"
New-Item -ItemType Directory -Force $seen | Out-Null
foreach ($unit in Get-ChildItem "$NornsHome\dust\plugins" -Recurse -Filter *.scx) {
    if (-not (Test-Path "$seen\$($unit.Name)")) { New-Item -ItemType File "$seen\$($unit.Name)" | Out-Null }
}
# the server's block has to divide the buffer
$env:NORNS_SC_BLOCK = if ($Period % 64) { '32' } else { $null }
$env:JACK_NO_START_SERVER = '1'
# the interface inputs that the MIC button connects
$env:NORNS_CAPTURE = if ($Inputs) { ($Inputs -join ',') -replace '\s+', ',' } else { $null }
$env:PATH = "$(Split-Path $Scsynth);$Msys\ucrt64\bin;$Jack;$Jack\tools;$SuperCollider;$env:PATH"
# command line tools scripts call by name (paracosms draws waveforms with audiowaveform)
if (Test-Path "$repo\..\deps-win\audiowaveform") { $env:PATH = "$((Resolve-Path "$repo\..\deps-win\audiowaveform").Path);$env:PATH" }

# by path for norns: the starter is called Noodles.exe too
if (Get-Process jackd, Noodles -ErrorAction SilentlyContinue |
    Where-Object { -not $_.HasExited -and ($_.Name -eq 'jackd' -or $_.Path -like '*\build-windows\Noodles.exe') }) {
    throw 'JACK or Noodles is already running'
}

function Start-Logged($exe, $argList, $name, $dir) {
    $p = @{ FilePath = $exe; WorkingDirectory = $dir; PassThru = $true; WindowStyle = 'Hidden'
        RedirectStandardOutput = "$NornsHome\$name.log"; RedirectStandardError = "$NornsHome\$name.err.log" }
    if ($argList) { $p.ArgumentList = $argList }
    Start-Process @p
}
function Wait-For($test, $seconds) {
    foreach ($i in 1..($seconds * 5)) { if (& $test) { return $true }; Start-Sleep -Milliseconds 200 }
    $false
}

do {
    $restart = $false
    $started = @()
    Remove-Item "$NornsHome\.norns-restart", "$NornsHome\.norns-shutdown" -ErrorAction SilentlyContinue
    try {
        $jackArgs = if ($Dummy) { '-d', 'dummy' } elseif ($Device) { '-d', 'portaudio', $(if ($OutputOnly) { '-P' } else { '-d' }), "`"$Device`"" } else { '-d', 'portaudio' }
        $jackd = Start-Logged "$Jack\jackd.exe" ($jackArgs + @('-r', "$Rate", '-p', "$Period")) 'jackd' $NornsHome
        $started += $jackd
        Start-Sleep 3
        if ($jackd.HasExited) { throw "JACK did not start, see $NornsHome\jackd.err.log" }

        $norns = Start-Logged "$repo\build-windows\ws-wrapper.exe" @('ws://127.0.0.1:5555', "`"$repo\build-windows\Noodles.exe`"") 'norns' $NornsHome
        $started += $norns
        # sclang wires scsynth into crone's ports, so wait for crone
        if (-not (Wait-For { (& "$Jack\tools\jack_lsp.exe") -contains 'crone:input_5' } 20)) { throw "norns did not start, see $NornsHome\norns.log" }

        # the plugin's bridge. wait for it: two programs joining JACK at the same moment can fail
        if (Test-Path "$repo\build-windows\daw-bridge.exe") {
            $started += Start-Logged "$repo\build-windows\daw-bridge.exe" $null 'daw-bridge' $NornsHome
            if (-not (Wait-For { (& "$Jack\tools\jack_lsp.exe") -contains 'daw:out_1' } 10)) { "the plugin bridge did not start, see $NornsHome\daw-bridge.err.log" }
        }

        $started += Start-Logged "$repo\build-windows\ws-wrapper.exe" @('ws://127.0.0.1:5556', "`"$SuperCollider\sclang.exe`"", '-l', "`"$NornsHome\sclang_conf.yaml`"", '-i', 'maiden') 'sclang' $SuperCollider

        if (Test-Path "$NornsHome\maiden\maiden.exe") {
            $started += Start-Logged "$NornsHome\maiden\maiden.exe" @('server', '--host', '127.0.0.1', '--port', '5000',
                '--app', './app/build', '--data', "`"$h/dust`"", '--doc', "`"$h/norns/doc`"") 'maiden' "$NornsHome\maiden"
            'maiden: http://127.0.0.1:5000/maiden'
        }
        "running. logs in $NornsHome"
        # until the window is closed, or SYSTEM > RESTART or SLEEP leaves its marker
        while (-not $norns.WaitForExit(300)) {
            if (Test-Path "$NornsHome\.norns-restart") { $restart = $true; break }
            if (Test-Path "$NornsHome\.norns-shutdown") { break }
        }
    }
    finally {
        # asked to close, so that it shuts its MIDI ports; killed below only if it does not
        # ($norns is the wrapper round it: the window is its child's)
        $w = Get-Process Noodles -ErrorAction SilentlyContinue |
            Where-Object { $_.Path -eq (Resolve-Path "$repo\build-windows\Noodles.exe").Path }
        if ($w -and $w.CloseMainWindow()) { $null = $w.WaitForExit(5000) }
        # newest first, JACK last; taskkill /T takes sclang's scsynth along
        [array]::Reverse($started)
        foreach ($p in $started) { if (-not $p.HasExited) { taskkill /PID $p.Id /T /F | Out-Null } }
    }
    if ($restart) {
        'restarting ...'
        Start-Sleep 2 # for JACK and the ports to be free again
    }
} while ($restart)
