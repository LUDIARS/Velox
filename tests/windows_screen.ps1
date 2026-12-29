# velox を開いてキーを打ち、画面の写しを残す。落ちずに動き続けることを確かめる。
param([string]$Exe, [string]$Out)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
$file = Join-Path $env:RUNNER_TEMP 'screen.cpp'
Set-Content -Path $file -Encoding utf8 -Value "// 日本語の行`n#include <vector>`nint main() {`n    return 0;`n}`n"
$process = Start-Process -FilePath $Exe -ArgumentList $file -PassThru
Start-Sleep -Seconds 4
if ($process.HasExited) { Write-Error "velox が $($process.ExitCode) で終わりました"; exit 1 }
[System.Windows.Forms.SendKeys]::SendWait('^{END}typed line{ENTER}^+p')
Start-Sleep -Seconds 1
$bounds = [System.Windows.Forms.SystemInformation]::VirtualScreen
$image = New-Object System.Drawing.Bitmap $bounds.Width, $bounds.Height
[System.Drawing.Graphics]::FromImage($image).CopyFromScreen($bounds.Location, [System.Drawing.Point]::Empty, $bounds.Size)
$image.Save((Join-Path (Get-Location) $Out))
# 2 つ目の起動は、動いている方にファイルを渡してすぐに終わる。
$other = Join-Path $env:RUNNER_TEMP 'other.txt'
Set-Content -Path $other -Encoding utf8 -Value 'second'
$second = Start-Process -FilePath $Exe -ArgumentList $other -PassThru
$null = $second.Handle
if (-not $second.WaitForExit(10000)) { Write-Error '2 つ目の velox が終わりません'; exit 1 }
if ($second.ExitCode -ne 0) { Write-Error "2 つ目の velox が $($second.ExitCode) で終わりました"; exit 1 }
Start-Sleep -Seconds 1
$process.Refresh()
if ($process.MainWindowTitle -notlike 'other.txt*') { Write-Error "渡したファイルが開きません: $($process.MainWindowTitle)"; exit 1 }
"2 つ目の起動は $([int]($second.ExitTime - $second.StartTime).TotalMilliseconds) ms で終わった"
if ($process.HasExited) { Write-Error "velox が $($process.ExitCode) で終わりました"; exit 1 }
Stop-Process -Id $process.Id
