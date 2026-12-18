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
        & $gpp -std=c++17 -O2 -Wall -Wextra -Wno-misleading-indentation -shared -static -static-libgcc -static-libstdc++ '-Wl,--exclude-all-symbols' desktop_proxy.cpp exports.def -lbcrypt -lshell32 -o ps_pico_connect_external_sdk.dll
        if ($LASTEXITCODE -ne 0) { throw 'SDK proxy build failed' }
        foreach ($source in @('tests')) {
            & $gpp -std=c++17 -O2 -Wall -Wextra -Wno-misleading-indentation -static ($source+'.cpp') -o ($source+'.exe')
            if ($LASTEXITCODE -ne 0) { throw 'Protocol test build failed' }
            & (Join-Path $PSScriptRoot ($source+'.exe'))
            if ($LASTEXITCODE -ne 0) { throw 'Protocol tests failed' }
        }
    } else {
        $vcvars = Find-VcVars64
        if (-not $vcvars -and -not (Get-Command 'cl.exe' -ErrorAction SilentlyContinue)) {
            throw 'Neither MinGW-w64 g++ nor Visual C++ x64 Build Tools (cl.exe) was found.'
        }
        $prefix = if ($vcvars) { "call `"$vcvars`" >nul && " } else { "" }
        $sdkExport = '?Create@PICOConnectExternalInterface@ps_pico_connect@@SA?AV?$shared_ptr@VPICOConnectExternalInterface@ps_pico_connect@@@std@@PEAVPICOConnectExternalCallback@2@@Z'
        cmd.exe /c "${prefix}cl.exe /nologo /std:c++17 /EHsc /utf-8 /O2 /MT /LD desktop_proxy.cpp /Fe:ps_pico_connect_external_sdk.dll /link /INCREMENTAL:NO /EXPORT:${sdkExport}=ProxyCreate bcrypt.lib shell32.lib"
        if ($LASTEXITCODE -ne 0) { throw 'SDK proxy MSVC build failed' }
        foreach ($source in @('tests')) {
            cmd.exe /c "${prefix}cl.exe /nologo /std:c++17 /EHsc /utf-8 /O2 /MT ${source}.cpp /Fe:${source}.exe /link /INCREMENTAL:NO"
            if ($LASTEXITCODE -ne 0) { throw 'Protocol test MSVC build failed' }
            Remove-Item -Path *.obj, ps_pico_connect_external_sdk.exp, ps_pico_connect_external_sdk.lib -ErrorAction SilentlyContinue
            & (Join-Path $PSScriptRoot ($source+'.exe'))
            if ($LASTEXITCODE -ne 0) { throw 'Protocol tests failed' }
        }
    }
} finally { Pop-Location }
