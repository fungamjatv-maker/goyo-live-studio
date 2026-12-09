# SPDX-License-Identifier: GPL-2.0-or-later
# GOYO LIVE STUDIO 윈도우 설치 파일 만들기 (Inno Setup 7 필요)
#   powershell -ExecutionPolicy Bypass -File scripts\make-installer-windows.ps1
# 먼저 앱을 Release로 빌드해 build\app\dist\Release 가 있어야 한다.
# 결과: dist\GOYO-Live-Studio-Setup-<버전>.exe
param(
  [string]$Build = "$PSScriptRoot\..\build\app",
  [string]$Out = "$PSScriptRoot\..\dist"
)
$ErrorActionPreference = 'Stop'
$Root = (Resolve-Path "$PSScriptRoot\..").Path

$Version = (Select-String -Path "$Root\CMakeLists.txt" -Pattern 'project\(GoyoLiveStudio VERSION ([0-9.]+)').Matches[0].Groups[1].Value
if (-not $Version) { throw 'CMakeLists.txt에서 버전을 찾지 못함' }

$Dist = (Resolve-Path "$Build\dist\Release").Path
if (-not (Test-Path "$Dist\bin\64bit\GoyoLiveStudio.exe")) { throw "앱이 없습니다: $Dist" }

$Iscc = @("$Root\tools\inno\ISCC.exe", "$env:ProgramFiles\Inno Setup 7\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $Iscc) { throw 'Inno Setup(ISCC.exe)이 없습니다' }

# VS 빌드 도구에 들어 있는 VC++ 런타임 설치 파일
$Vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -prerelease -products * -property installationPath
$Redist = Get-ChildItem "$Vs\VC\Redist\MSVC" -Directory | Where-Object { $_.Name -match '^\d' } | Sort-Object { [version]$_.Name } -Descending |
  ForEach-Object { "$($_.FullName)\vc_redist.x64.exe" } | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $Redist) { throw 'vc_redist.x64.exe를 찾지 못함' }

New-Item -ItemType Directory -Force $Out | Out-Null
$OutFull = (Resolve-Path $Out).Path
Write-Host "버전 $Version, 앱 $Dist, 런타임 $Redist"
& $Iscc "/DAppVersion=$Version" "/DDistDir=$Dist" "/DVcRedist=$Redist" "/DOutDir=$OutFull" "$Root\installer\windows\goyo.iss"
if ($LASTEXITCODE -ne 0) { throw "ISCC 실패 ($LASTEXITCODE)" }
Write-Host "완성: $OutFull\GOYO-Live-Studio-Setup-$Version.exe"
