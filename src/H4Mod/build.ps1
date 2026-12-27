param(
    [string]$ZigExe = "zig",
    [string]$OutDir = "..\..\dist\H4Mod_v1.0",
    [switch]$DebugLog
)
$ErrorActionPreference = "Stop"
$srcDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$outAbs = [System.IO.Path]::GetFullPath((Join-Path $srcDir $OutDir))
New-Item -ItemType Directory -Force $outAbs | Out-Null

$dbgDef = if ($DebugLog) { "-DH4MOD_DEFAULT_DEBUG_LOG=1" } else { "-DH4MOD_DEFAULT_DEBUG_LOG=0" }

& $ZigExe c++ -target x86-windows-gnu -O2 -shared `
    "$srcDir\version_proxy.cpp" "$srcDir\version_proxy.def" `
    -o "$outAbs\VERSION.dll" -lkernel32 -luser32

& $ZigExe c++ -target x86-windows-gnu -O2 -std=c++17 $dbgDef -shared `
    "$srcDir\dllmain.cpp" "$srcDir\h4mod_core.cpp" "$srcDir\combat_hooks.cpp" "$srcDir\qc_mechanics.cpp" "$srcDir\equi_ui.cpp" `
    "$srcDir\ai_combat.cpp" "$srcDir\ai_adventure.cpp" "$srcDir\skill_tree.cpp" "$srcDir\panel_menu.cpp" `
    -o "$outAbs\H4Mod.dll" -lkernel32 -luser32 -lgdi32

Remove-Item -ErrorAction SilentlyContinue "$outAbs\*.pdb", "$outAbs\*.lib"
Write-Host "Built H4Mod v1.4 (DebugLogDefault=$([int]$DebugLog.IsPresent)) -> $outAbs"
