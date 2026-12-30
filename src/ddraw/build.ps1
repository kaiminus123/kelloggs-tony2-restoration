# Builds ddraw.c into game\ddraw.dll (32-bit). Only LLVM is needed (https://llvm.org):
# neither Visual Studio nor the Windows SDK.
#
#   powershell -ExecutionPolicy Bypass -File src\ddraw\build.ps1 [-Llvm "C:\Program Files\LLVM\bin"]
param([string]$Llvm = 'C:\Program Files\LLVM\bin')
$ErrorActionPreference = 'Stop'

$tmp = Join-Path ([IO.Path]::GetTempPath()) ("tony2-ddraw-" + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory $tmp | Out-Null

function Invoke-Tool([string]$Name) {
    & (Join-Path $Llvm "$Name.exe") @args
    if ($LASTEXITCODE) { throw "$Name failed (exit code $LASTEXITCODE)" }
}

try {
    # Windows functions used (name@argument bytes) -> import libraries
    $imports = @{
        kernel32 = 'LoadLibraryA@4 GetProcAddress@8 GetModuleHandleA@4 GetSystemDirectoryA@8 QueryPerformanceCounter@4 QueryPerformanceFrequency@4 Sleep@4 CreateThread@24 SetThreadPriority@8 InitializeCriticalSection@4 EnterCriticalSection@4 LeaveCriticalSection@4'
        winmm    = 'timeBeginPeriod@4'
        user32   = 'GetDC@4 ReleaseDC@8 GetClientRect@8 SetWindowPos@28 MonitorFromWindow@8 GetMonitorInfoA@8 SetProcessDPIAware@0 EnumDisplayMonitors@16 GetAsyncKeyState@4 GetForegroundWindow@0'
        advapi32 = 'RegGetValueA@28 RegSetKeyValueA@24'
        gdi32    = 'CreateCompatibleDC@4 CreateDIBSection@24 SelectObject@8 GdiFlush@0 SetStretchBltMode@8 SetBrushOrgEx@16 PatBlt@24 BitBlt@36 StretchBlt@44 StretchDIBits@52'
    }
    $libs = foreach ($dll in $imports.Keys) {
        $def = "$tmp\$dll.def"
        "LIBRARY $dll.dll`nEXPORTS`n" + ($imports[$dll] -replace ' ', "`n") | Set-Content -Encoding ascii $def
        Invoke-Tool llvm-dlltool -m i386 -k -d $def -l "$tmp\$dll.lib"
        "$tmp\$dll.lib"
    }

    Invoke-Tool clang-cl --target=i686-pc-windows-msvc /nologo /c /O2 /GS- /W4 /X -fms-extensions `
        "/Fo$tmp\ddraw.obj" "$PSScriptRoot\ddraw.c"

    $exports = [ordered]@{
        DirectDrawCreate = '_My_DirectDrawCreate@12'; DirectDrawCreateEx = 'My_CreateEx'
        DirectDrawCreateClipper = 'My_CreateClipper'; DirectDrawEnumerateA = 'My_EnumerateA'
        DirectDrawEnumerateW = 'My_EnumerateW'; DirectDrawEnumerateExA = 'My_EnumerateExA'
        DirectDrawEnumerateExW = 'My_EnumerateExW'; DllGetClassObject = 'My_DllGetClassObject'
    }
    # Internal functions of the real DLL, needed by d3dim.dll and others
    foreach ($name in ('AcquireDDThreadLock ReleaseDDThreadLock CompleteCreateSysmemSurface D3DParseUnknownCommand DDGetAttachedSurfaceLcl DDInternalLock DDInternalUnlock ' +
                       'DSoundHelp DllCanUnloadNow GetDDSurfaceLocal GetOLEThunkData GetSurfaceFromDC RegisterSpecialCase SetAppCompatData' -split ' ')) {
        $exports[$name] = "My_$name"
    }
    $exportArgs = $exports.Keys | ForEach-Object { "/export:$_=$($exports[$_])" }
    $dllOut = Join-Path $PSScriptRoot '..\..\game\ddraw.dll'
    Invoke-Tool lld-link /nologo /dll /machine:x86 /nodefaultlib /safeseh:no /subsystem:windows /Brepro `
        '/entry:DllMain@12' "/out:$tmp\ddraw.dll" "/implib:$tmp\out.lib" @exportArgs "$tmp\ddraw.obj" @libs
    Copy-Item "$tmp\ddraw.dll" $dllOut -Force
    "OK: game\ddraw.dll ($((Get-Item $dllOut).Length) bytes)"
}
finally { Remove-Item -Recurse -Force $tmp }
