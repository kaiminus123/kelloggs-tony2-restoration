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

    # Ending video, after level 18: it had the same problem, because Enter closes the score
    # screen just before. Wait for the key there too, before the check that the file exists.
    # The routine uses the unused bytes after two functions:
    #   L: call key_pressed ; dec eax ; jz W ; jmp [PathFileExistsA]
    #   W: push 10 ; call [Sleep] ; jmp L
    @{ Offset = 0x13F61; Before = '90 90 90 90 90 90 90 90 90 90 90 90 90 90'; After = 'E8 FA A2 FF FF 48 74 48 FF 25 54 62 44 00'; Name = 'Routine: wait for key release, ending (1/2)' }
    @{ Offset = 0x13FB1; Before = '90 90 90 90 90 90 90 90 90 90'; After = '6A 0A FF 15 10 62 44 00 EB A6'; Name = 'Routine: wait for key release, ending (2/2)' }
    @{ Offset = 0x0F3DB; Before = 'FF 15 54 62 44 00'; After = 'E8 81 4B 00 00 90'; Name = 'Ending video: call the routine' }

    # Random crash while playing: each image is loaded into a large block, then shrunk with
    # realloc, but its table of row addresses is not updated. Windows 98 shrank blocks in place;
    # current Windows may move them, and drawing the image across the edge of the screen then
    # reads freed memory. Keep the block as it is.
    #   call realloc  ->  mov eax,[esp] ; nop ; nop   (returns the same block)
    @{ Offset = 0x0781F; Before = 'E8 A9 93 02 00'; After = '8B 04 24 90 90'; Name = 'Images: do not move loaded blocks' }

    # ZQSD keys (WASD on a QWERTY keyboard) in addition to the arrows. The game has a table of
    # 16 (scan code, action) pairs and uses 7; the routine fills 4 more, then continues to
    # DirectInputCreate, whose call it replaces.
    #   mov [esi+table+n],(scan code << 16 | action)  x4 ; jmp DirectInputCreate
    @{ Offset = 0x45FCD; Before = '00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00'
                         After  = 'C7 86 28 01 00 00 01 00 11 00 C7 86 2C 01 00 00 02 00 1F 00 C7 86 30 01 00 00 04 00 1E 00 C7 86 34 01 00 00 08 00 20 00 E9 04 50 FE FF'
                         Name = 'Routine: add the ZQSD keys' }
    @{ Offset = 0x05763; Before = 'E8 96 58 02 00'; After = 'E8 65 08 04 00'; Name = 'Keyboard setup: call the routine' }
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
