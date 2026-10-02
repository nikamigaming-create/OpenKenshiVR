# SPDX-License-Identifier: GPL-3.0-or-later
"""Regression checks for source publication and isolated launch workflows."""
import io
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from source_policy import LIMIT, audit_archive, inspect_file


class SourcePolicyTests(unittest.TestCase):
    def archive_fixture(self, files=None, manifest=None, include_manifest=True):
        files = files if files is not None else {
            'LICENSE': b'Synthetic license notice\n',
            'THIRD_PARTY.md': b'Synthetic dependency notice\n',
            'README.md': b'Synthetic project introduction\n',
            'src/example.cpp': b'// SPDX-License-Identifier: GPL-3.0-or-later\nint example = 0;\n',
        }
        if manifest is None:
            manifest = {'gitCommit': '1' * 40,
                        'files': [{'path': name, 'bytes': len(data),
                                   'sha256': hashlib.sha256(data).hexdigest()}
                                  for name, data in files.items()]}
        stream = io.BytesIO()
        with zipfile.ZipFile(stream, 'w') as archive:
            for name, data in files.items():
                archive.writestr(name, data)
            if include_manifest:
                archive.writestr('SOURCE-MANIFEST.json', json.dumps(manifest).encode())
        stream.seek(0)
        return stream, files, manifest

    def test_authored_source_is_accepted(self):
        inspect_file('src/example.cpp', b'// SPDX-License-Identifier: GPL-3.0-or-later\nint add(int a,int b){return a+b;}\n')

    def test_ignored_assets_cannot_be_reintroduced_by_force_add(self):
        for name in ('kenshi_x64.exe', 'src/reference.dll', 'local/save.txt', '.deps/header.h',
                     'docs/texture.dds', 'docs/../password.txt', 'docs//example.md',
                     'docs/./example.md', './README.md', 'docs/example.md/',
                     'docs\\example.md', '/README.md', 'docs/C:example.md'):
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, 'Unapproved'):
                inspect_file(name, b'synthetic data')

    def test_renamed_binary_is_rejected(self):
        for content in (b'MZsynthetic executable', b'PK\x03\x04zip', b'plain\0binary', b'\xff\xfe'):
            with self.subTest(content=content), self.assertRaises(ValueError):
                inspect_file('docs/renamed.txt', content)

    def test_credential_value_is_not_printed(self):
        credential = 'ghp_' + 'A' * 40
        with self.assertRaisesRegex(ValueError, 'value withheld') as error:
            inspect_file('docs/example.md', credential.encode())
        self.assertNotIn(credential, str(error.exception))

    def test_zip_symlink_is_rejected_before_it_can_be_followed(self):
        stream = io.BytesIO()
        with zipfile.ZipFile(stream, 'w') as archive:
            entry = zipfile.ZipInfo('docs/link.txt')
            entry.create_system = 3
            entry.external_attr = 0o120777 << 16
            archive.writestr(entry, '../../private')
        stream.seek(0)
        with self.assertRaisesRegex(ValueError, 'linked archive entry'):
            audit_archive(stream)

    def test_matching_archive_is_accepted(self):
        stream, files, manifest = self.archive_fixture()
        with patch('source_policy.tracked_files', return_value=files) as tracked:
            self.assertEqual(audit_archive(stream), len(files))
        tracked.assert_called_once_with(manifest['gitCommit'])

    def test_missing_manifest_has_an_actionable_error(self):
        stream, _, _ = self.archive_fixture(include_manifest=False)
        with self.assertRaisesRegex(ValueError, 'Missing source manifest'):
            audit_archive(stream)

    def test_manifest_shapes_are_rejected_without_type_errors(self):
        for manifest in ([], 'manifest', {'files': None}, {'files': {}},
                         {'files': [], 'gitCommit': 1}, {'files': [], 'gitCommit': 'HEAD'},
                         {'files': [None], 'gitCommit': '1' * 40},
                         {'files': [{'path': []}], 'gitCommit': '1' * 40}):
            stream, _, _ = self.archive_fixture(manifest=manifest)
            with self.subTest(manifest=manifest), self.assertRaisesRegex(ValueError, 'Invalid source'):
                audit_archive(stream)

    def test_manifest_entry_types_are_checked(self):
        _, files, manifest = self.archive_fixture()
        entry = manifest['files'][0]
        for field, value in (('bytes', True), ('bytes', '1'), ('bytes', -1),
                             ('bytes', LIMIT + 1), ('sha256', None), ('sha256', 'not-a-hash')):
            invalid = dict(manifest, files=[dict(entry, **{field: value})])
            stream, _, _ = self.archive_fixture(files=files, manifest=invalid)
            with self.subTest(field=field, value=value), self.assertRaisesRegex(ValueError, 'size or hash'):
                audit_archive(stream)

    def test_manifest_duplicate_inventory_is_rejected(self):
        _, files, manifest = self.archive_fixture()
        manifest['files'].append(dict(manifest['files'][0]))
        stream, _, _ = self.archive_fixture(files=files, manifest=manifest)
        with self.assertRaisesRegex(ValueError, 'Duplicate source manifest entry'):
            audit_archive(stream)

    def test_archive_hash_and_commit_must_both_match(self):
        _, files, manifest = self.archive_fixture()
        changed_files = dict(files, **{'README.md': b'Changed source\n'})
        stream, _, _ = self.archive_fixture(files=changed_files, manifest=manifest)
        with self.assertRaisesRegex(ValueError, 'hash or size mismatch'):
            audit_archive(stream)
        stream, _, _ = self.archive_fixture()
        with patch('source_policy.tracked_files', return_value=changed_files):
            with self.assertRaisesRegex(ValueError, 'recorded Git commit'):
                audit_archive(stream)

    def test_archive_inventory_must_match_manifest(self):
        _, files, manifest = self.archive_fixture()
        manifest['files'].pop()
        stream, _, _ = self.archive_fixture(files=files, manifest=manifest)
        with self.assertRaisesRegex(ValueError, 'inventory differs'):
            audit_archive(stream)

    def test_noncanonical_archive_path_is_rejected_before_read(self):
        stream = io.BytesIO()
        with zipfile.ZipFile(stream, 'w') as archive:
            archive.writestr('docs/./example.md', b'Synthetic source')
        stream.seek(0)
        with patch.object(zipfile.ZipFile, 'read', side_effect=AssertionError('entry was read')):
            with self.assertRaisesRegex(ValueError, 'Unapproved source path'):
                audit_archive(stream)


@unittest.skipUnless(os.name == 'nt' and (shutil.which('pwsh') or shutil.which('powershell')),
                     'launch workflow fixtures require Windows PowerShell')
class LaunchWorkflowTests(unittest.TestCase):
    """Run copied scripts with mock processes; never launch a game or XR runtime."""

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='okvr-workflow-test-')
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        scripts = self.root / 'scripts'
        scripts.mkdir()
        for name in ('run-game.ps1', 'run-simulator.ps1'):
            source = (ROOT / 'scripts' / name).read_text(encoding='utf-8-sig')
            if name == 'run-simulator.ps1':
                source = source.replace('build\\Release\\okvr_probe.exe', 'build\\Release\\mock-probe.ps1')
            (scripts / name).write_text(source, encoding='utf-8')
        game = self.root / 'local' / 'game-run'
        game.mkdir(parents=True)
        (game / 'kenshi_x64.exe').write_bytes(b'fixture: must never execute')
        (self.root / 'runtime.json').write_text('{}', encoding='utf-8')

    def run_fixture(self, script):
        harness = self.root / 'fixture.ps1'
        harness.write_text("$ErrorActionPreference='Stop'\n" + script, encoding='utf-8')
        result = subprocess.run([shutil.which('pwsh') or shutil.which('powershell'),
                                 '-NoLogo', '-NoProfile', '-NonInteractive', '-File', str(harness)],
                                cwd=self.root, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_game_test_overrides_are_explicit_and_parent_environment_is_restored(self):
        self.run_fixture("""
$env:OKVR_TEST_SAVE='okvr-test-inherited'
$env:OKVR_TEST_START='inherited-start'
$env:OKVR_RIG_DIAGNOSTIC_FILE='inherited-rig'
$env:OKVR_RIG_BONE_INVENTORY='1'
$env:OKVR_RIG_HAND_GEOMETRY='1'
$env:OKVR_TURRET_AUDIT='1'
$env:OKVR_FRAME_TIMING='1'
$env:XR_RUNTIME_JSON='parent-runtime'
$env:OPENXR_SIMULATOR_HEADLESS='1'
$env:OPENXR_SIMULATOR_DATA_DIR='parent-sim-data'
$env:OPENXR_SIMULATOR_LOG_PATH='parent-sim-log'
function Start-Process {
    param($FilePath,$ArgumentList,$WorkingDirectory,$WindowStyle,[switch]$PassThru)
    $global:child=@{save=$env:OKVR_TEST_SAVE;start=$env:OKVR_TEST_START;rig=$env:OKVR_RIG_DIAGNOSTIC_FILE;bones=$env:OKVR_RIG_BONE_INVENTORY;hands=$env:OKVR_RIG_HAND_GEOMETRY;turret=$env:OKVR_TURRET_AUDIT;timing=$env:OKVR_FRAME_TIMING;runtime=$env:XR_RUNTIME_JSON;headless=$env:OPENXR_SIMULATOR_HEADLESS;simData=$env:OPENXR_SIMULATOR_DATA_DIR;simLog=$env:OPENXR_SIMULATOR_LOG_PATH}
    [pscustomobject]@{Id=12345;StartTime=[DateTime]::UtcNow}
}
& ./scripts/run-game.ps1
if($child.save -or $child.start -or $child.rig -or $child.bones -ne '0' -or $child.hands -ne '0' -or $child.turret -ne '0' -or $child.timing -ne '0') { throw 'Inherited test automation reached the child.' }
& ./scripts/run-game.ps1 -TestSave 'okvr-test-explicit' -RigBoneInventory -RigHandGeometry -TurretAudit -FrameTiming
if($child.save -ne 'okvr-test-explicit' -or $child.start -or !$child.rig -or $child.bones -ne '1' -or $child.hands -ne '1' -or $child.turret -ne '1' -or $child.timing -ne '1') { throw 'Explicit test override was not isolated.' }
if($env:OKVR_TEST_SAVE -ne 'okvr-test-inherited' -or $env:OKVR_TEST_START -ne 'inherited-start' -or $env:OKVR_RIG_DIAGNOSTIC_FILE -ne 'inherited-rig') { throw 'Parent environment changed.' }
if($env:OKVR_RIG_BONE_INVENTORY -ne '1') { throw 'Bone diagnostic environment changed.' }
if($env:OKVR_RIG_HAND_GEOMETRY -ne '1') { throw 'Hand diagnostic environment changed.' }
if($env:OKVR_TURRET_AUDIT -ne '1') { throw 'Turret audit environment changed.' }
if($env:OKVR_FRAME_TIMING -ne '1') { throw 'Timing environment changed.' }
& ./scripts/run-game.ps1 -UseSystemRuntime
if($child.runtime -or $child.headless -or $child.simData -or $child.simLog) { throw 'System-runtime launch inherited simulator overrides.' }
if($child.hands -ne '0' -or $child.turret -ne '0' -or $child.timing -ne '0') { throw 'A later launch inherited the explicit diagnostic.' }
if($env:XR_RUNTIME_JSON -ne 'parent-runtime' -or $env:OPENXR_SIMULATOR_HEADLESS -ne '1' -or $env:OPENXR_SIMULATOR_DATA_DIR -ne 'parent-sim-data' -or $env:OPENXR_SIMULATOR_LOG_PATH -ne 'parent-sim-log') { throw 'System-runtime launch changed parent environment.' }
$env:OKVR_TURRET_AUDIT='0'
$env:OKVR_RIG_HAND_GEOMETRY='0'
function Start-Process {
    if($env:OKVR_TURRET_AUDIT -ne '1') { throw 'Failure fixture did not receive explicit turret audit.' }
    if($env:OKVR_RIG_HAND_GEOMETRY -ne '1') { throw 'Failure fixture did not receive explicit hand diagnostic.' }
    throw 'Synthetic process failure'
}
try { & ./scripts/run-game.ps1 -UseSystemRuntime -TurretAudit -RigHandGeometry; throw 'Expected launch failure.' }
catch { if($_.Exception.Message -ne 'Synthetic process failure') { throw } }
if($env:OKVR_TEST_SAVE -ne 'okvr-test-inherited' -or $env:OKVR_TEST_START -ne 'inherited-start' -or $env:OKVR_RIG_DIAGNOSTIC_FILE -ne 'inherited-rig') { throw 'Failure did not restore the parent environment.' }
if($env:OKVR_RIG_BONE_INVENTORY -ne '1') { throw 'Failure did not restore bone diagnostic environment.' }
if($env:OKVR_RIG_HAND_GEOMETRY -ne '0') { throw 'Failure did not restore hand diagnostic environment.' }
if($env:OKVR_TURRET_AUDIT -ne '0') { throw 'Failure did not restore turret audit environment.' }
if($env:XR_RUNTIME_JSON -ne 'parent-runtime' -or $env:OPENXR_SIMULATOR_HEADLESS -ne '1' -or $env:OPENXR_SIMULATOR_DATA_DIR -ne 'parent-sim-data' -or $env:OPENXR_SIMULATOR_LOG_PATH -ne 'parent-sim-log') { throw 'Failure did not restore simulator environment.' }
""")

    def test_game_save_and_start_cannot_both_be_requested(self):
        self.run_fixture("""
function Start-Process { throw 'A conflicting request attempted to launch.' }
try { & ./scripts/run-game.ps1 -TestSave 'okvr-test-explicit' -TestStart 'Wanderer'; throw 'Expected conflict failure.' }
catch { if($_.Exception.Message -notlike 'Choose either*') { throw } }
try { & ./scripts/run-game.ps1 -RuntimeManifest ./runtime.json -UseSystemRuntime; throw 'Expected runtime conflict failure.' }
catch { if($_.Exception.Message -notlike 'Choose either -RuntimeManifest*') { throw } }
if(Test-Path ./local/game-run/captures) { throw 'Conflict wrote run output.' }
""")

    def simulator_fixture(self, mode):
        release = self.root / 'build' / 'Release'
        release.mkdir(parents=True, exist_ok=True)
        (release / 'mock-probe.ps1').write_text("""
$out=$args[3]
$frames=[int]$args[1]
foreach($name in @('result.json','frames.csv','metrics.json','left.bmp','right.bmp')) {
    if(Test-Path -LiteralPath (Join-Path $out $name)) { throw 'Prior run evidence reached the mock probe.' }
}
foreach($name in @('head_pose_command.json','controller_pose_command.json','command_ack.json')) {
    if(Test-Path -LiteralPath (Join-Path $env:OPENXR_SIMULATOR_DATA_DIR $name)) { throw 'Prior command reached the mock probe.' }
}
if($env:OKVR_MOCK_MODE -eq 'failure') { $global:LASTEXITCODE=1; return }
$rows=@('frame') + @(0..($frames-1) | ForEach-Object { [string]$_ })
$rows | Set-Content -LiteralPath (Join-Path $out 'frames.csv')
$metrics=@{gpu_samples=1;last_vs_invocations=1;rendered_frames=$frames}
if($env:OKVR_MOCK_MODE -eq 'missing-metrics') { $metrics=@{} }
if($env:OKVR_MOCK_MODE -eq 'wrong-frames') { $metrics.rendered_frames=$frames-1 }
$metrics | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $out 'metrics.json')
[IO.File]::WriteAllBytes((Join-Path $out 'left.bmp'),(New-Object byte[] 55))
if($env:OKVR_MOCK_MODE -ne 'missing-eye') { [IO.File]::WriteAllBytes((Join-Path $out 'right.bmp'),(New-Object byte[] 55)) }
$global:LASTEXITCODE=0
""", encoding='utf-8')
        output = self.root / 'local' / 'sim-run'
        data = output / 'sim-data'
        data.mkdir(parents=True, exist_ok=True)
        for name in ('result.json', 'frames.csv', 'metrics.json', 'left.bmp', 'right.bmp'):
            (output / name).write_text('stale', encoding='utf-8')
        for name in ('head_pose_command.json', 'controller_pose_command.json', 'command_ack.json'):
            (data / name).write_text('stale', encoding='utf-8')
        return f"$env:OKVR_MOCK_MODE='{mode}'\n"

    def test_simulator_pass_requires_fresh_complete_evidence(self):
        self.run_fixture(self.simulator_fixture('pass') + """
$env:XR_RUNTIME_JSON='parent-runtime'
& ./scripts/run-simulator.ps1 -RuntimeManifest ./runtime.json -Frames 16
$result=Get-Content ./local/sim-run/result.json -Raw | ConvertFrom-Json
if(!$result.passed -or !$result.started_utc -or $result.frames -ne 16) { throw 'Fresh pass evidence was not recorded.' }
if($env:XR_RUNTIME_JSON -ne 'parent-runtime') { throw 'Simulator changed parent environment.' }
""")

    def test_failed_simulator_rerun_cannot_leave_a_pass(self):
        for mode, message in (('failure', 'Simulator probe failed*'),
                              ('missing-metrics', 'No GPU execution evidence*'),
                              ('wrong-frames', 'GPU metrics do not match*'),
                              ('missing-eye', 'Missing or incomplete right eye*')):
            with self.subTest(mode=mode):
                self.run_fixture(self.simulator_fixture(mode) + f"""
$env:XR_RUNTIME_JSON='parent-runtime'
try {{ & ./scripts/run-simulator.ps1 -RuntimeManifest ./runtime.json -Frames 16; throw 'Expected failure.' }}
catch {{ if($_.Exception.Message -notlike '{message}') {{ throw }} }}
if(Test-Path ./local/sim-run/result.json) {{ throw 'Failed rerun retained a pass.' }}
if($env:XR_RUNTIME_JSON -ne 'parent-runtime') {{ throw 'Failure changed parent environment.' }}
""")


if __name__ == '__main__':
    unittest.main()
