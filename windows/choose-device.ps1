# Asks for a soundcard, sample rate and buffer size and writes them to $File, which
# "Start SoftNorns.exe" reads: the device name, the rate, "buffer N", and "output-only" for a
# device without inputs.
param(
    [Parameter(Mandatory)][string]$File,
    [string]$Jack = ''
)
$ErrorActionPreference = 'Stop'
if (-not $Jack) {
    $Jack = Join-Path (Split-Path (Split-Path $PSScriptRoot)) 'runtime\jack'
    if (-not (Test-Path $Jack)) { $Jack = 'C:\Program Files\JACK2' }
}
if (-not (Test-Path "$Jack\jackd.exe")) { Write-Host "JACK2 is not installed ($Jack)."; exit 1 }

# jackd lists the devices and then exits with an error, as there is nothing to start. a name of
# its own, so that a running server is left alone. through cmd, which keeps its stderr plain
$lines = cmd /c "`"$Jack\jackd.exe`" -n verdandi-list -d portaudio -l 2>&1"
$devices = @()
foreach ($line in $lines) {
    if ($line -match '^Name\s+=\s(.*)$') { $devices += [pscustomobject]@{ Name = $matches[1]; In = 0; Out = 0; Rate = 44100 } }
    elseif ($devices -and $line -match '^Max inputs\s+=\s(\d+)') { $devices[-1].In = [int]$matches[1] }
    elseif ($devices -and $line -match '^Max outputs\s+=\s(\d+)') { $devices[-1].Out = [int]$matches[1] }
    elseif ($devices -and $line -match '^Default sample rate\s+=\s(\d+)') { $devices[-1].Rate = [int]$matches[1] }
}
# ASIO and WASAPI only: the older Windows drivers list the same cards again, with more delay
$usable = @($devices | Where-Object { $_.Out -ge 2 -and $_.Name -match '^(ASIO|Windows WASAPI)::' } |
    Sort-Object @{ Expression = { $_.Name -notmatch '^ASIO' } }, Name)
if (-not $usable) { Write-Host 'No soundcard found.'; exit 1 }

Write-Host "`nSoundcards (ASIO has the least delay):`n"
for ($i = 0; $i -lt $usable.Count; $i++) {
    $d = $usable[$i]
    $kind = if ($d.Name -match '^ASIO') { 'ASIO   ' } else { 'Windows' }
    $note = if ($d.In) { '' } else { '  (output only)' }
    Write-Host ('  {0,2}.  {1}  {2}{3}' -f ($i + 1), $kind, ($d.Name -replace '^[^:]+::', ''), $note)
}
do { $n = (Read-Host "`nNumber of your soundcard") -as [int] } until ($n -ge 1 -and $n -le $usable.Count)
$device = $usable[$n - 1]

$usual = if ($device.Rate -eq 48000) { 48000 } else { 44100 }
Write-Host "`nSample rate:  1. 44100 Hz    2. 48000 Hz"
Write-Host "This card is set to $($device.Rate) Hz. A DAW on the same card should use the same rate."
do { $r = Read-Host "1 or 2 (Enter for $usual)" } until ($r -in '', '1', '2')
$rate = @{ '' = $usual; '1' = 44100; '2' = 48000 }[$r]

Write-Host "`nBuffer size:  1. 64   2. 96   3. 128   4. 256   5. 512   6. 1024  (samples)"
Write-Host "Smaller is faster, bigger is safer against crackles. With ASIO, set your soundcard's own"
Write-Host "buffer (in its driver's settings) to the same number."
do { $b = Read-Host "1 to 6 (Enter for 256)" } until ($b -in '', '1', '2', '3', '4', '5', '6')
$buffer = @{ '' = 256; '1' = 64; '2' = 96; '3' = 128; '4' = 256; '5' = 512; '6' = 1024 }[$b]

$text = @($device.Name, $rate, "buffer $buffer")
if (-not $device.In) { $text += 'output-only' }
[IO.File]::WriteAllLines($File, [string[]]$text)
Write-Host "`nsaved: $($device.Name), $rate Hz, buffer $buffer`n"
