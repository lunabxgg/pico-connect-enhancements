param([string]$Compiler = 'g++.exe')
$ErrorActionPreference = 'Stop'

function Find-VcVars64 {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path -LiteralPath $vswhere) {
        $installPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($installPath) {
            $candidate = Join-Path $installPath 'VC\Auxiliary\Build\vcvars64.bat'
            if (Test-Path -LiteralPath $candidate) { return $candidate }
        }
    }
    foreach ($edition in @('BuildTools','Community','Professional','Enterprise')) {
        $candidate = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022\$edition\VC\Auxiliary\Build\vcvars64.bat"
        if (Test-Path -LiteralPath $candidate) { return $candidate }
    }
    return $null
}

$compilerCommand = Get-Command $Compiler -ErrorAction SilentlyContinue
Push-Location -LiteralPath $PSScriptRoot
try {
    if ($compilerCommand -and $compilerCommand.Name -notlike 'cl*') {
        $gpp = $compilerCommand.Source
        & $gpp -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter -shared -static -static-libgcc -static-libstdc++ '-Wl,--exclude-all-symbols' driver_proxy.cpp -o driver_pico.dll
        if ($LASTEXITCODE -ne 0) { throw 'Driver build failed.' }
        & $gpp -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter -static -static-libgcc -static-libstdc++ -municode tests.cpp -o gesture-tests.exe
        if ($LASTEXITCODE -ne 0) { throw 'Test build failed.' }
    } else {
        $vcvars = Find-VcVars64
        if (-not $vcvars -and -not (Get-Command 'cl.exe' -ErrorAction SilentlyContinue)) {
            throw 'Neither MinGW-w64 g++ nor Visual C++ x64 Build Tools (cl.exe) was found.'
        }
        $prefix = if ($vcvars) { "call `"$vcvars`" >nul && " } else { "" }
        cmd.exe /c "${prefix}cl.exe /nologo /std:c++17 /EHsc /utf-8 /O2 /MT /LD driver_proxy.cpp /Fe:driver_pico.dll /link /INCREMENTAL:NO"
        if ($LASTEXITCODE -ne 0) { throw 'Driver MSVC build failed.' }
        cmd.exe /c "${prefix}cl.exe /nologo /std:c++17 /EHsc /utf-8 /O2 /MT tests.cpp /Fe:gesture-tests.exe /link /INCREMENTAL:NO"
        if ($LASTEXITCODE -ne 0) { throw 'Test MSVC build failed.' }
        Remove-Item -Path *.obj, driver_pico.exp, driver_pico.lib, gesture-tests.exp, gesture-tests.lib -ErrorAction SilentlyContinue
    }
    & .\gesture-tests.exe
    if ($LASTEXITCODE -ne 0) { throw 'Tests failed.' }
} finally { Pop-Location }
