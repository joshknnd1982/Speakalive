# patch_pe.ps1 - force a PE32 image's OS and subsystem version down so the
# Windows loader will run it on an older OS (5.0 = Windows 2000, 4.0 = Windows
# 95/98/Me).  The VS linker ignores /SUBSYSTEM version numbers this low, so we
# patch the optional header directly.
param(
    [Parameter(Mandatory=$true)][string]$Path,
    [int]$Major = 5,
    [int]$Minor = 0
)

$bytes = [System.IO.File]::ReadAllBytes($Path)
$elfanew = [System.BitConverter]::ToInt32($bytes, 0x3C)
if ($bytes[$elfanew] -ne 0x50 -or $bytes[$elfanew+1] -ne 0x45) {
    Write-Error "Not a valid PE file"; exit 1
}
$opt = $elfanew + 24
$magic = [System.BitConverter]::ToUInt16($bytes, $opt)
if ($magic -ne 0x10B) { Write-Error "Not a PE32 (32-bit) image (magic=0x$($magic.ToString('X')))"; exit 1 }

function SetWord([int]$off, [int]$val) {
    $script:bytes[$off]   = [byte]($val -band 0xFF)
    $script:bytes[$off+1] = [byte](($val -shr 8) -band 0xFF)
}

SetWord ($opt + 40) $Major   # MajorOperatingSystemVersion
SetWord ($opt + 42) $Minor   # MinorOperatingSystemVersion
SetWord ($opt + 48) $Major   # MajorSubsystemVersion
SetWord ($opt + 50) $Minor   # MinorSubsystemVersion

[System.IO.File]::WriteAllBytes($Path, $bytes)
Write-Host "Patched OS/subsystem version to $Major.$Minor -> $Path"
