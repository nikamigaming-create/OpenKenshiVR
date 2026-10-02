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
if (-not (Test-Path -LiteralPath $RuntimeManifest -PathType Leaf)) { throw 'RuntimeManifest must identify an OpenXR runtime JSON file.' }
$runtimePath=(Resolve-Path -LiteralPath $RuntimeManifest).Path
$probePath=Join-Path $projectRoot 'build\Release\okvr_probe.exe'
if (-not (Test-Path -LiteralPath $probePath)) { throw 'Build okvr_probe in Release first.' }
if (-not [IO.Path]::IsPathRooted($OutputDirectory)) { $OutputDirectory=Join-Path $projectRoot $OutputDirectory }
New-Item -ItemType Directory -Force -Path $OutputDirectory | Out-Null
$outputPath=(Resolve-Path -LiteralPath $OutputDirectory).Path
$dataPath=Join-Path $outputPath 'sim-data'
New-Item -ItemType Directory -Force -Path $dataPath | Out-Null
# A failed rerun must not retain a previous pass or consume queued test input.
foreach ($name in @('result.json','frames.csv','metrics.json','left.bmp','right.bmp')) {
    $previousFile=Join-Path $outputPath $name
    if (Test-Path -LiteralPath $previousFile -PathType Leaf) { Remove-Item -LiteralPath $previousFile -Force }
}
foreach ($name in @('head_pose_command.json','controller_pose_command.json','command_ack.json')) {
    $previousFile=Join-Path $dataPath $name
    if (Test-Path -LiteralPath $previousFile -PathType Leaf) { Remove-Item -LiteralPath $previousFile -Force }
}
$startedUtc=[DateTime]::UtcNow.ToString('o')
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
    $rows=@(Import-Csv -LiteralPath (Join-Path $outputPath 'frames.csv'))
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
    if ([long]$metrics.gpu_samples -le 0 -or [long]$metrics.last_vs_invocations -le 0) { throw 'No GPU execution evidence returned.' }
    if ([long]$metrics.rendered_frames -ne $Frames) { throw 'GPU metrics do not match the requested frame count.' }
    foreach ($eye in @('left','right')) {
        $eyePath=Join-Path $outputPath "$eye.bmp"
        if (-not (Test-Path -LiteralPath $eyePath -PathType Leaf) -or (Get-Item -LiteralPath $eyePath).Length -le 54) { throw "Missing or incomplete $eye eye capture." }
    }
    [ordered]@{scope='simulator_only'; started_utc=$startedUtc; runtime_manifest=$runtimePath; frames=$Frames; input_exercised=$ExerciseInput.IsPresent; passed=$true} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $outputPath 'result.json') -Encoding utf8
    $metrics | Format-List
} finally {
    foreach ($name in $names) { [Environment]::SetEnvironmentVariable($name,$previous[$name],'Process') }
}
