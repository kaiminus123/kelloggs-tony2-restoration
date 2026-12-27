# Builds game\Tony2.exe (Windows 10/11 compatible) from the original executable on the CD.
# The original is never modified. Every byte is checked before it is replaced.
#
#   powershell -ExecutionPolicy Bypass -File tools\patch.ps1
param(
    [string]$Source      = (Join-Path $PSScriptRoot '..\original\Tony2.exe'),
    [string]$Destination = (Join-Path $PSScriptRoot '..\game\Tony2.exe')
)
$ErrorActionPreference = 'Stop'

$OriginalSha256 = '9B9F1D977FB4CA5F4A998A3930F70EBEB400C51B789B1B4F07E755C9B53B031C'

# File offset; memory address = offset + 0x400000
$Patches = @(
    # In 640x480, clearing the screen started at line 40 but covered 480 lines, so it wrote
    # 40 lines past the end of the image. Start at line 0 instead.
    #   lea edx,[ecx+eax*8]  ->  mov edx,ecx ; nop
    @{ Offset = 0x084EB; Before = '8D 14 C1'; After = '8B D1 90'; Name = 'Screen clearing (1/2)' }
    @{ Offset = 0x0866A; Before = '8D 14 C1'; After = '8B D1 90'; Name = 'Screen clearing (2/2)' }

    # Settings and saved games: HKEY_LOCAL_MACHINE (administrator) -> HKEY_CURRENT_USER.
    #   push 0x80000002  ->  push 0x80000001
    @{ Offset = 0x14125; Before = '68 02 00 00 80'; After = '68 01 00 00 80'; Name = 'Registry: read a number' }
    @{ Offset = 0x1416F; Before = '68 02 00 00 80'; After = '68 01 00 00 80'; Name = 'Registry: write a number' }
    @{ Offset = 0x14197; Before = '68 02 00 00 80'; After = '68 01 00 00 80'; Name = 'Registry: read a string' }
    @{ Offset = 0x1420E; Before = '68 02 00 00 80'; After = '68 01 00 00 80'; Name = 'Registry: write a string' }

    # The language was chosen by the 16-bit installer. Without it, use French (6), the only
    # language on this CD.   push 0  ->  push 6
    @{ Offset = 0x11477; Before = '6A 00'; After = '6A 06'; Name = 'Default language: French' }

    # "Intro" menu item: a pressed key stops the video. On a fast PC the video starts before
    # the Enter key is released, so it stopped at once. Wait for the key to be released.
    # The routine is placed in the empty space at the end of the code:
    #   push ecx ; L: call key_pressed ; cmp eax,1 ; jne F
    #   push 10 ; call [Sleep] ; jmp L ; F: pop ecx ; jmp play_intro
    @{ Offset = 0x001E8; Before = 'B2 4F 04 00'; After = '00 50 04 00'; Name = 'Declared code size' }
    @{ Offset = 0x45FB2; Before = '00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00'
                         After  = '51 E8 A8 82 FC FF 83 F8 01 75 0A 6A 0A FF 15 10 62 44 00 EB EC 59 E9 23 B2 FC FF'
                         Name = 'Routine: wait for key release' }
    @{ Offset = 0x0F6FF; Before = 'E8 EC 1A 00 00'; After = 'E8 AE 68 03 00'; Name = 'Intro menu item: call the routine' }
)

function ConvertFrom-Hex([string]$Hex) { , [byte[]]($Hex -split ' ' | ForEach-Object { [Convert]::ToByte($_, 16) }) }

$hash = (Get-FileHash -LiteralPath $Source -Algorithm SHA256).Hash
if ($hash -ne $OriginalSha256) { throw "This is not the expected original executable (SHA-256 $hash)." }

$bytes = [IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $Source).ProviderPath)
foreach ($p in $Patches) {
    $before = ConvertFrom-Hex $p.Before
    $after = ConvertFrom-Hex $p.After
    for ($i = 0; $i -lt $before.Length; $i++) {
        if ($bytes[$p.Offset + $i] -ne $before[$i]) { throw "Unexpected bytes at 0x$('{0:X}' -f $p.Offset) ($($p.Name))." }
        $bytes[$p.Offset + $i] = $after[$i]
    }
    "OK  0x{0:X5}  {1}" -f $p.Offset, $p.Name
}
$Destination = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Destination)
[IO.File]::WriteAllBytes($Destination, $bytes)
"Written: $Destination"
