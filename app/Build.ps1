param([string]$OutputDirectory)
$ErrorActionPreference='Stop'
if(-not $OutputDirectory){$OutputDirectory=Join-Path $PSScriptRoot 'build'}
New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null
$compiler=Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
$files=@('Program.cs','InstallerCore.cs','ControlPanel.cs','CalibHud.cs','PackageTests.cs','AssemblyInfo.cs','LegacyQuality.cs','PeImage.cs') | ForEach-Object {Join-Path $PSScriptRoot $_}
$notices=[IO.File]::ReadAllText((Join-Path $PSScriptRoot 'third-party-header.txt'))
foreach($name in @('OpenVR.txt','GCC-Runtime-Exception.txt','GCC-GPL3.txt','MinGW-w64.txt','Winpthreads.txt')){$notices+="`r`n`r`n"+$name+"`r`n"+[IO.File]::ReadAllText((Join-Path (Join-Path $PSScriptRoot 'licenses') $name))}
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'third-party.txt'),$notices,(New-Object Text.UTF8Encoding($true)))
& $compiler /nologo /target:winexe /optimize+ /debug- /platform:x64 /reference:System.Windows.Forms.dll /reference:System.Drawing.dll /reference:System.Core.dll /reference:System.Runtime.Serialization.dll (('/win32manifest:')+(Join-Path $PSScriptRoot 'app.manifest')) (('/win32icon:')+(Join-Path $PSScriptRoot 'app.ico')) (('/resource:')+(Join-Path $PSScriptRoot 'app.ico')+',app.ico') (('/resource:')+(Join-Path $PSScriptRoot 'hand-module.dll')+',hand-module.dll') (('/resource:')+(Join-Path $PSScriptRoot 'desktop-module.dll')+',desktop-module.dll') (('/resource:')+(Join-Path $PSScriptRoot 'release-readme.txt')+',release-readme.txt') (('/resource:')+(Join-Path $PSScriptRoot 'third-party.txt')+',third-party.txt') (('/out:')+(Join-Path $OutputDirectory 'PicoEnhancements.exe')) $files
if($LASTEXITCODE -ne 0){throw 'Application build failed'}
