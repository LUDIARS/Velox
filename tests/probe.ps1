param([string]$Exe)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
$root = Join-Path $env:RUNNER_TEMP 'probe'
New-Item -ItemType Directory -Force "$root\.git", "$root\docs" | Out-Null
New-Item -ItemType Directory -Force "$root\src", "$root\build\x64" | Out-Null
Get-Command clangd -ErrorAction SilentlyContinue | % { "clangd: $($_.Source)" }
Set-Content -Path "$root\src\a.h" -Encoding utf8NoBOM -Value "#pragma once`nint add(int a, int b);`ndouble add(double a, double b);`n"
Set-Content -Path "$root\src\a.cpp" -Encoding utf8NoBOM -Value "#include `"a.h`"`nint add(int a, int b) { return a + b; }`ndouble add(double a, double b) { return a + b; }`n"
Set-Content -Path "$root\src\main.cpp" -Encoding utf8NoBOM -Value "#include `"a.h`"`nint main() {`n    // add は使わない`n    const char* text = `"あいう`"; auto x = add(1.5, 2.5);`n    return static_cast<int>(x) + add(1, 2);`n}`n"
$list = 'a', 'main' | % { @{ directory = $root; file = "$root\src\$_.cpp"; arguments = @('clang++', '-std=c++20', '-c', "$root\src\$_.cpp") } }
ConvertTo-Json @($list) -Depth 5 | Set-Content -Path "$root\build\x64\compile_commands.json" -Encoding utf8NoBOM
Set-Content -Path "$root\settings.toml" -Encoding utf8 -Value "[theme]`nmode = `"dark`"`n"
function Shot($name) {
  $b = [System.Windows.Forms.SystemInformation]::VirtualScreen
  $image = New-Object System.Drawing.Bitmap $b.Width, $b.Height
  [System.Drawing.Graphics]::FromImage($image).CopyFromScreen($b.Location, [System.Drawing.Point]::Empty, $b.Size)
  $stream = New-Object IO.MemoryStream
  $codec = [System.Drawing.Imaging.ImageCodecInfo]::GetImageEncoders() | ? { $_.MimeType -eq 'image/jpeg' }
  $options = New-Object System.Drawing.Imaging.EncoderParameters 1
  $options.Param[0] = New-Object System.Drawing.Imaging.EncoderParameter ([System.Drawing.Imaging.Encoder]::Quality), ([long]70)
  $image.Save($stream, $codec, $options)
  [Convert]::ToBase64String($stream.ToArray(), 'InsertLineBreaks') -split "`r`n" | % { "$name $_" }
}
$log = "$root\log.txt"
$process = Start-Process -FilePath $Exe -ArgumentList "$root\src\main.cpp", '--settings', "$root\settings.toml", '--size', '980x660' -PassThru -RedirectStandardError $log
Start-Sleep -Seconds 4
Add-Type -Namespace U -Name M -MemberDefinition '[DllImport("user32.dll")] public static extern void mouse_event(uint f, uint x, uint y, uint d, IntPtr e); [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);'
[U.M]::SetCursorPos(500, 500) | Out-Null
[U.M]::mouse_event(2, 0, 0, 0, [IntPtr]::Zero); [U.M]::mouse_event(4, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Seconds 1
Start-Sleep -Seconds 3
[System.Windows.Forms.SendKeys]::SendWait('^{HOME}{DOWN}{DOWN}{DOWN}{END}{LEFT 12}%{F12}')
Start-Sleep -Seconds 2
Shot 'P1'
[System.Windows.Forms.SendKeys]::SendWait('{ESC}{F12}')
Start-Sleep -Seconds 2
Shot 'P2'
[System.Windows.Forms.SendKeys]::SendWait('%{LEFT}+{F12}')
Start-Sleep -Seconds 2
Shot 'P3'
Get-CimInstance Win32_Process -Filter "Name='clangd.exe'" | % { "running: $($_.CommandLine)" }
Get-Content $log -ErrorAction SilentlyContinue
if ($process.HasExited) { "exited $($process.ExitCode)"; exit 1 }
Stop-Process -Id $process.Id
Start-Sleep -Seconds 2
"left: " + @(Get-Process clangd -ErrorAction SilentlyContinue).Count
