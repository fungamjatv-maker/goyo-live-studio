# 사용 설명서 PDF 만들기 (윈도우)
# 원본: docs/manual/source/manual.html (+ img/) → docs/manual/GOYO-Live-Studio-사용설명서.pdf
# Microsoft Edge의 헤드리스 인쇄를 쓴다. 다 만든 뒤 앱을 다시 빌드하면 배포 폴더에 복사된다.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$src = Join-Path $root 'docs\manual\source\manual.html'
$out = Join-Path $root 'docs\manual\GOYO-Live-Studio-사용설명서.pdf'
$edge = @("${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe",
          "$env:ProgramFiles\Microsoft\Edge\Application\msedge.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $edge) { throw 'Microsoft Edge를 찾지 못했습니다.' }
$profile = Join-Path $env:TEMP 'goyo-manual-edge'
$url = 'file:///' + ($src -replace '\\', '/')
$p = Start-Process $edge -PassThru -ArgumentList '--headless=new', '--disable-gpu', '--no-first-run',
    "--user-data-dir=`"$profile`"", '--no-pdf-header-footer', "--print-to-pdf=`"$out`"", "`"$url`""
if (-not $p.WaitForExit(120000)) { Stop-Process -Id $p.Id -Force; throw 'PDF 만들기가 끝나지 않았습니다.' }
Get-Item $out | ForEach-Object { '{0} ({1:N0} KB)' -f $_.FullName, ($_.Length / 1KB) }
