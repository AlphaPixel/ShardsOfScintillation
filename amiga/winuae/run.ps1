# Walks the forest on an emulated Amiga. Uses Amiga Forever's WinUAE and Kickstart ROMs, which it never changes.
# The .cmd files beside this start it by double click: NAME.cmd [forest's arguments; 3 = 320x200]
param([Parameter(Mandatory)][ValidateSet('a1200','a4000-030','a4000-040')][string]$Machine,
      [string]$Arguments = '3',
      [string]$WinUAE = "${env:ProgramFiles(x86)}\Cloanto\Amiga Forever\WinUAE\WinUAE64.exe",
      [string]$Roms = "$env:PUBLIC\Documents\Amiga Files\Shared\rom")
$ErrorActionPreference = 'Stop'
trap { Write-Host $_ -ForegroundColor Red; exit 1 }
$build = Join-Path (Resolve-Path "$PSScriptRoot\..\..") 'build\amiga'
$rom = "$Roms\amiga-os-310-$($Machine.Substring(0,5)).rom"
foreach ($f in $WinUAE, $rom, "$build\forest") { if (-not (Test-Path -LiteralPath $f)) { throw "Missing: $f" } }
Get-Process WinUAE, WinUAE64 -ErrorAction SilentlyContinue | Wait-Process -Timeout 5 -ErrorAction SilentlyContinue   # one may still be closing
if (Get-Process WinUAE, WinUAE64 -ErrorAction SilentlyContinue) { throw 'WinUAE is already running. Close it first: two at once slow each other down.' }

# A private copy with its own winuae.ini keeps its settings out of the installed one's.
$dir = "$build\winuae"; $disk = "$dir\dh0"
New-Item -ItemType Directory -Force "$disk\s" | Out-Null
Copy-Item -LiteralPath $WinUAE "$dir\WinUAE64.exe"
# With an empty winuae.ini, WinUAE 6.0.1 stops at a message or crashes on its first start; PathMode avoids both.
if (-not (Test-Path "$dir\winuae.ini")) { [IO.File]::WriteAllText("$dir\winuae.ini", "[WinUAE]`r`nPathMode=WinUAE`r`n") }
Copy-Item "$build\forest" $disk
[IO.File]::WriteAllText("$disk\s\startup-sequence", "forest $Arguments`n")   # AmigaDOS wants LF

$cpu = switch ($Machine) {
    'a1200'     { 'chipset_compatible=A1200', 'cpu_model=68020', 'cpu_24bit_addressing=true', 'fastmem_size=8' }
    'a4000-030' { 'chipset_compatible=A4000', 'cpu_model=68030' }
    'a4000-040' { 'chipset_compatible=A4000', 'cpu_model=68040' }
}
if ($Machine -ne 'a1200') { $cpu += 'cpu_24bit_addressing=false', 'a3000mem_size=8', 'cpu_frequency=25000000', 'cpu_multiplier=0' }
$config = @('use_gui=no', "config_description=Shards of Scintillation on $Machine", 'chipset=aga', 'ntsc=false', 'chipmem_size=4',
    'bogomem_size=0', 'cachesize=0', 'cpu_speed=real', 'cpu_compatible=true', 'cpu_cycle_exact=true',
    'blitter_cycle_exact=true', 'cycle_exact=true', 'sound_output=interrupts', 'gfx_width_windowed=720',
    'gfx_height_windowed=568', 'gfx_fullscreen_amiga=false', 'gfx_linemode=double', 'gfx_center_horizontal=none',
    'floppy0type=-1', 'nr_floppies=0', 'win32.start_not_captured=true', "kickstart_rom_file=$rom") + $cpu +
    "filesystem2=rw,DH0:dh0:$disk,0"
[IO.File]::WriteAllLines("$dir\$Machine.uae", $config)
Start-Process "$dir\WinUAE64.exe" -ArgumentList '-f', "`"$dir\$Machine.uae`""
