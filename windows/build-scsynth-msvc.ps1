# Builds SuperCollider's sound server (scsynth, JACK) with Microsoft's compiler, to match the
# official sclang: with a MinGW build the two disagree about their shared memory.
# Needs Visual Studio Build Tools (C++), JACK2, an installed SuperCollider (its sndfile and
# FFTW DLLs), the SuperCollider sources in ..\deps-win\supercollider and, for two C headers,
# MSYS2's libsndfile and fftw packages.
param(
    [string]$SuperCollider = 'J:\SuperCollieder',
    [string]$Jack = 'C:\Program Files\JACK2',
    [string]$Msys = 'C:\msys64'
)
$ErrorActionPreference = 'Stop'
$deps = Join-Path (Split-Path (Split-Path $PSScriptRoot)) 'deps-win'
$libs = "$deps\msvc-libs"
$out = "$deps\build-msvc"

$env:PATH = "$env:PATH;${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer"
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -products * -latest -property installationPath
if (-not $vs) { throw 'Visual Studio Build Tools not found' }
# take over the compiler's environment
cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object {
    if ($_ -match '^([^=]+)=(.*)$') { Set-Item "env:$($matches[1])" $matches[2] }
}

# headers, and import libraries made from the DLLs that SuperCollider ships
New-Item -ItemType Directory -Force "$libs\include" | Out-Null
Copy-Item "$Msys\ucrt64\include\sndfile.h", "$Msys\ucrt64\include\sndfile.hh", "$Msys\ucrt64\include\fftw3.h" "$libs\include"
foreach ($name in 'sndfile', 'libfftw3f-3') {
    $names = dumpbin /nologo /exports "$SuperCollider\$name.dll" |
        ForEach-Object { if ($_ -match '^\s+\d+\s+[0-9A-F]+\s+[0-9A-F]{8}\s+(\S+)') { $matches[1] } }
    @("LIBRARY $name.dll", 'EXPORTS') + $names | Set-Content -Encoding ascii "$libs\$name.def"
    lib /nologo "/def:$libs\$name.def" /machine:x64 "/out:$libs\$name.lib" | Out-Null
}

# two Unix headers that SC_Jack.cpp includes without using them
$env:INCLUDE = "$env:INCLUDE;$PSScriptRoot\msvc-include"

$f = { param($p) $p -replace '\\', '/' }
cmake -S "$deps\supercollider" -B $out -G Ninja -DCMAKE_BUILD_TYPE=Release `
    -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl "-DCMAKE_POLICY_VERSION_MINIMUM=3.5" `
    -DAUDIOAPI=jack -DSC_QT=OFF -DSC_IDE=OFF -DSC_EL=OFF -DSC_ED=OFF -DSC_VIM=OFF -DSUPERNOVA=OFF `
    -DSNDFILE_INCLUDE_DIR="$(& $f $libs)/include" -DSNDFILE_LIBRARY="$(& $f $libs)/sndfile.lib" `
    -DSNDFILE_LIBRARY_DIR="$(& $f $SuperCollider)" `
    -DFFTW3F_INCLUDE_DIR="$(& $f $libs)/include" -DFFTW3F_LIBRARY_DIR="$(& $f $SuperCollider)" -DFFTW3F_LIBRARY="$(& $f $libs)/libfftw3f-3.lib" `
    -D_JACK_INCLUDE_DIRS="$(& $f $Jack)/include" -D_JACK_LINK_LIBRARIES="$(& $f $Jack)/lib/libjack64.lib"
if ($LASTEXITCODE) { throw 'cmake failed' }
cmake --build $out --target scsynth
if ($LASTEXITCODE) { throw 'build failed' }

$exe = Get-Item "$out\server\scsynth\scsynth.exe"
# beside the server, so that no other copy on the path is picked up
Copy-Item "$SuperCollider\sndfile.dll", "$SuperCollider\libfftw3f-3.dll" $exe.DirectoryName
"built: $($exe.FullName)"
