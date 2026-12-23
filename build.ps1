# Builds DINPUT8.dll (32-bit) with any MinGW-w64 GCC, including 64-bit-only ones (gcc, ld, dlltool, objcopy in PATH).
#   .\build.ps1                      build\DINPUT8.dll
#   .\build.ps1 -Install <game dir>  also copies it there (several folders: separate with commas)
#   .\build.ps1 -Package             also makes build\zemod-<version>.zip
#   .\build.ps1 -Test                adds the hidden test mode of testmode.h; never publish such a build
#   .\build.ps1 -Personal        includes your own src\personal.h, which git ignores; cannot be packaged
param([switch]$Test, [switch]$Personal, [switch]$Package, [string[]]$Install)
$ErrorActionPreference = 'Stop'
$src = Join-Path $PSScriptRoot 'src'; $o = Join-Path $PSScriptRoot 'build\obj'; $out = Join-Path $PSScriptRoot 'build\DINPUT8.dll'
New-Item -ItemType Directory -Force $o | Out-Null

# Import libraries for the functions used: name@argument bytes
$imports = @{
  kernel32 = 'CloseHandle@4','CreateDirectoryA@8','CreateFileA@28','DeleteFileA@4','FlushInstructionCache@12','GetCurrentProcess@0',
             'GetEnvironmentVariableA@12','GetFileSize@8','GetModuleFileNameA@12','GetModuleHandleA@4','GetPrivateProfileIntA@16',
             'GetProcAddress@8','GetSystemDirectoryA@8','IsBadReadPtr@8','LoadLibraryA@4','MulDiv@12','MultiByteToWideChar@24',
             'QueryPerformanceCounter@4','QueryPerformanceFrequency@4','ReadFile@20','SetFilePointer@16','SetUnhandledExceptionFilter@4',
             'Sleep@4','TerminateProcess@8','VirtualAlloc@16','VirtualFree@12','VirtualProtect@16','VirtualQuery@12','WriteFile@20',
             'WritePrivateProfileStringA@16','lstrcatA@8','lstrcmpiA@8','lstrcpynA@12','lstrlenA@4'
  user32   = 'CallWindowProcA@20','ClientToScreen@8','ClipCursor@4','CreateWindowExA@48','DrawTextA@20','FillRect@12','GetAsyncKeyState@4',
             'GetCursorPos@4','GetDC@4','GetForegroundWindow@0','GetKeyNameTextA@12','GetKeyboardLayout@4','GetMonitorInfoA@8','GetSystemMetrics@4','GetWindowRect@8',
             'MapVirtualKeyA@8','MonitorFromWindow@8','ReleaseDC@8','SendMessageA@16','SetCursorPos@8','SetProcessDPIAware@0','SetWindowLongA@12',
             'SetWindowPos@28','ShowWindow@8','wsprintfA'
  gdi32    = 'CreateCompatibleDC@4','CreateDIBSection@24','CreateFontA@56','CreateSolidBrush@4','DeleteDC@4','DeleteObject@4','GdiFlush@0',
             'GetDeviceCaps@8','SelectObject@8','SetBkMode@8','SetTextColor@8','TextOutW@20'
  winmm    = 'timeBeginPeriod@4','timeGetTime@0'
}
foreach ($d in $imports.Keys) {
  "LIBRARY $d.dll`nEXPORTS`n" + ($imports[$d] -join "`n") | Set-Content "$o\$d.def" -Encoding ascii
  dlltool -m i386 --as-flags=--32 -k -d "$o\$d.def" -l "$o\lib$d.a"
  if ($LASTEXITCODE) { throw "dlltool $d" }
}
"LIBRARY DINPUT8.dll`nEXPORTS`nDirectInput8Create=DirectInput8Create_@20" | Set-Content "$o\zemod.def" -Encoding ascii

$flags = '-m32','-Os','-Wall','-ffreestanding','-fno-builtin','-fno-stack-protector','-fno-asynchronous-unwind-tables','-fno-strict-aliasing','-mno-sse'
if ($Test) { $flags += '-DTESTMODE' }
if ($Personal) { $flags += '-DPERSONAL' }
gcc @flags -c "$src\main.c" -o "$o\main.o"
if ($LASTEXITCODE) { throw 'compile main.c' }

# The mod itself, once per supported game version
$objs = @()
foreach ($v in '121', '122') {
  $s = "$o\src_$v"; New-Item -ItemType Directory -Force $s | Out-Null
  $map = @{}
  if ($v -ne '121') { Get-Content "$src\addr_$v.txt" | Where-Object { $_ -notmatch '^#' } | ForEach-Object { $a, $b = $_ -split ' '; $map[$a] = $b } }
  $files = 'zemod.c', 'd3dhook.h', 'menu.h', 'fonts.h', 'polish.h', 'testmode.h'
  if ($Personal) { $files += 'personal.h' }
  foreach ($f in $files) {
    $c = [IO.File]::ReadAllText("$src\$f")
    if ($v -ne '121') {
      $c = [regex]::Replace($c, '0x([0-9a-fA-F]{6,8})\b', { param($m) $k = $m.Groups[1].Value.ToLower().TrimStart('0'); $n = [Convert]::ToInt64('0' + $k, 16)
        if ($map[$k]) { '0x' + $map[$k] } elseif ($n -gt 0x401000 -and $n -lt 0x1040000 -and $n -ne 0x1000000) { throw "addr_$v.txt has no $k (used in $f)" } else { $m.Value } })
    }
    [IO.File]::WriteAllText("$s\$f", $c)
  }
  gcc @flags "-Dzemod_init=zemod_init_$v" "-Dzemod_input=zemod_input_$v" -c "$s\zemod.c" -o "$o\zemod_$v.o"
  if ($LASTEXITCODE) { throw "compile zemod.c for $v" }
  objcopy "--keep-global-symbol=_zemod_init_$v" "--keep-global-symbol=_zemod_input_$v" "$o\zemod_$v.o"
  if ($LASTEXITCODE) { throw 'objcopy' }
  $objs += "$o\zemod_$v.o"
}
ld -m i386pe -shared --enable-stdcall-fixup -s -e _DllMain_@12 -o $out "$o\main.o" @objs "$o\zemod.def" -L"$o" -lkernel32 -luser32 -lgdi32 -lwinmm
if ($LASTEXITCODE) { throw 'link' }
foreach ($d in $Install) { Copy-Item $out $d -Force; if (!(Test-Path "$d\zemod.ini")) { Copy-Item "$PSScriptRoot\zemod.ini" $d } }
if ($Package) {
  if ($Test -or $Personal) { throw 'only plain builds can be packaged' }
  $ver = [regex]::Match([IO.File]::ReadAllText("$src\zemod.c"), '#define VERSION "([^"]+)"').Groups[1].Value
  Compress-Archive -Force -DestinationPath "$PSScriptRoot\build\zemod-$ver.zip" -Path $out, "$PSScriptRoot\zemod.ini", "$PSScriptRoot\README.md", "$PSScriptRoot\LICENSE"
}
"OK: $out"
