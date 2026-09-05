# SPDX-License-Identifier: GPL-3.0-or-later
[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$RuntimeManifest,
    [ValidateRange(16,10000)][int]$Frames=240,
    [string]$OutputDirectory='local\sim-run',
    [switch]$ExerciseInput
)
$ErrorActionPreference='Stop'
$projectRoot=Split-Path -Parent $PSScriptRoot
$runtimePath=(Resolve-Path -LiteralPath $RuntimeManifest).Path
$probePath=Join-Path $projectRoot 'build\Release\okvr_probe.exe'
if (-not (Test-Path -LiteralPath $probePath)) { throw 'Build okvr_probe in Release first.' }
if (-not [IO.Path]::IsPathRooted($OutputDirectory)) { $OutputDirectory=Join-Path $projectRoot $OutputDirectory }
New-Item -ItemType Directory -Force -Path $OutputDirectory | Out-Null
$outputPath=(Resolve-Path -LiteralPath $OutputDirectory).Path
$dataPath=Join-Path $outputPath 'sim-data'
New-Item -ItemType Directory -Force -Path $dataPath | Out-Null
$names=@('XR_RUNTIME_JSON','OPENXR_SIMULATOR_HEADLESS','OPENXR_SIMULATOR_DATA_DIR','OPENXR_SIMULATOR_LOG_PATH','OKVR_LOG')
$previous=@{}
foreach ($name in $names) { $previous[$name]=[Environment]::GetEnvironmentVariable($name,'Process') }
try {
    $env:XR_RUNTIME_JSON=$runtimePath
    $env:OPENXR_SIMULATOR_HEADLESS='1'
    $env:OPENXR_SIMULATOR_DATA_DIR=$dataPath
    $env:OPENXR_SIMULATOR_LOG_PATH=Join-Path $outputPath 'runtime.log'
    $env:OKVR_LOG=Join-Path $outputPath 'probe.log'
    if ($ExerciseInput) {
        $utf8=New-Object System.Text.UTF8Encoding($false)
        [IO.File]::WriteAllText((Join-Path $dataPath 'head_pose_command.json'),'{"x":0.25,"y":1.6,"z":-0.1,"yaw":0.26,"pitch":0.087,"roll":0.052}',$utf8)
        [IO.File]::WriteAllText((Join-Path $dataPath 'controller_pose_command.json'),'{"sequence":1,"hand":1,"trigger":1,"grip":0.65,"primary":1,"secondary":1,"menu":1,"thumbstickClick":1,"thumbstickX":0.6,"thumbstickY":-0.4,"space":"local","posX":0.3,"posY":1.1,"posZ":-0.45}',$utf8)
    }
    $arguments=@('--frames',[string]$Frames,'--out',$outputPath)
    if($ExerciseInput) { $arguments+='--exercise-haptics' }
    & $probePath @arguments
    if ($LASTEXITCODE -ne 0) { throw "Simulator probe failed with exit code $LASTEXITCODE" }
    $rows=Import-Csv -LiteralPath (Join-Path $outputPath 'frames.csv')
    if ($rows.Count -ne $Frames) { throw "Incomplete frame trace: $($rows.Count)" }
    if ($ExerciseInput) {
        if (-not ($rows | Where-Object { [Math]::Abs([double]$_.head_x-0.25) -lt 0.001 -and $_.right_select -eq '1' -and [double]$_.right_stick_x -gt 0.5 })) {
            throw 'The runtime did not deliver the requested pose, trigger and thumbstick through OpenXR actions.'
        }
        if (-not ($rows | Where-Object { $_.right_aim_tracked -eq '1' -and [double]$_.right_trigger -gt 0.99 -and [Math]::Abs([double]$_.right_squeeze-0.65) -lt 0.01 -and $_.right_primary -eq '1' -and $_.right_secondary -eq '1' -and $_.right_stick_click -eq '1' -and $_.right_menu -eq '1' -and $_.haptic_accepted -eq '1' })) {
            throw 'Expanded aim, analog, button or haptic-action evidence is missing.'
        }
    }
    $metrics=Get-Content -LiteralPath (Join-Path $outputPath 'metrics.json') -Raw | ConvertFrom-Json
    if ($metrics.gpu_samples -eq 0 -or $metrics.last_vs_invocations -eq 0) { throw 'No GPU execution evidence returned.' }
    [ordered]@{scope='simulator_only'; runtime_manifest=$runtimePath; frames=$Frames; input_exercised=$ExerciseInput.IsPresent; passed=$true} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $outputPath 'result.json') -Encoding utf8
    $metrics | Format-List
} finally {
    foreach ($name in $names) { [Environment]::SetEnvironmentVariable($name,$previous[$name],'Process') }
}
