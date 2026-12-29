# SPDX-License-Identifier: GPL-3.0-or-later
"""Synthetic candidate manifest and package-boundary checks; no game is read or run."""
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from package_candidate import (GEAR, MODULES, digest, game_abi, safe_name, selected_dependency, source_bytes,
                               validate_configuration, validate_gear, validate_pe, validate_receipt,
                               verify_archive, write_archive)


def pe_fixture(machine=0x8664, flags=0x2000):
    data = bytearray(256)
    data[:2] = b'MZ'
    struct.pack_into('<I', data, 60, 128)
    data[128:132] = b'PE\0\0'
    struct.pack_into('<H', data, 132, machine)
    struct.pack_into('<H', data, 150, flags)
    struct.pack_into('<H', data, 152, 0x20b)
    return bytes(data)


def gear_fixture(size=512, levels=8, vertices=3):
    texture = sum((size >> level) ** 2 for level in range(levels))
    return struct.pack('<4s4I', b'OKG1', vertices, size, levels, 0) + bytes(vertices * 32 + 2 * texture)


class CandidatePackageTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='okvr-candidate-test-')
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)

    def test_receipt_binds_both_modules_and_exact_commit(self):
        modules = {name: pe_fixture() for name in MODULES}
        receipt = {'schema': 1, 'abi': game_abi(), 'gitCommit': '1' * 40,
                   'modules': [{'file': name, 'sha256': digest(data)} for name, data in modules.items()]}
        gear = {name: gear_fixture() for name in GEAR}
        receipt['gear'] = [{'file': name, 'sha256': digest(data)} for name, data in gear.items()]
        validate_receipt(receipt, '1' * 40, modules, gear)
        with self.assertRaisesRegex(ValueError, 'ABI'):
            validate_receipt(dict(receipt, abi=game_abi() - 1), '1' * 40, modules, gear)
        with self.assertRaisesRegex(ValueError, 'Gear model differs'):
            validate_receipt(receipt, '1' * 40, modules, dict(gear, **{GEAR[0]: gear_fixture(vertices=6)}))
        with self.assertRaisesRegex(ValueError, 'exactly the modelled gear'):
            validate_receipt(dict(receipt, gear=receipt['gear'][1:]), '1' * 40, modules, gear)
        with self.assertRaisesRegex(ValueError, 'source revision'):
            validate_receipt(receipt, '2' * 40, modules, gear)
        modules[MODULES[1]] += b'changed'
        with self.assertRaisesRegex(ValueError, 'module differs'):
            validate_receipt(receipt, '1' * 40, modules, gear)
        receipt['modules'][1] = receipt['modules'][0]
        with self.assertRaisesRegex(ValueError, 'duplicate'):
            validate_receipt(receipt, '1' * 40, modules, gear)

    def test_non_x64_and_non_dll_inputs_are_rejected(self):
        validate_pe(pe_fixture())
        for data in (b'not PE', pe_fixture(0x14c), pe_fixture(flags=0)):
            with self.subTest(data=data[:2]), self.assertRaises(ValueError):
                validate_pe(data)

    def test_gear_models_match_the_loader_format(self):
        good = gear_fixture()
        validate_gear(good)
        for data in (b'', b'OKG2' + good[4:], good + b'x', good[:-1], gear_fixture(vertices=4), gear_fixture(levels=7)):
            with self.subTest(size=len(data)), self.assertRaises(ValueError):
                validate_gear(data)

    def test_upstream_utf16_headers_preserve_exact_text_without_accepting_binaries(self):
        self.assertTrue(source_bytes('#pragma once\n'.encode('utf-16')))
        for data in (b'MZbinary', b'PK\x03\x04zip', b'plain\0binary', b'\xff\xfeX'):
            self.assertFalse(source_bytes(data))

    def test_passive_configuration_is_required(self):
        validate_configuration(b'[renderer]\nexperimental_stereo=0\n')
        for data in (b'experimental_stereo=1\n', b'experimental_stereo=0\nexperimental_stereo=1\n',
                     b'experimental_stereo=0\nOKVR_RIG_HAND_CURL=1\n'):
            with self.subTest(data=data), self.assertRaises(ValueError):
                validate_configuration(data)

    def test_dependency_scope_excludes_binary_and_game_shader_collections(self):
        self.assertTrue(selected_dependency('3Dmigoto', 'D3D_Shaders/Assembler.cpp'))
        self.assertTrue(selected_dependency('KenshiLib', 'Include/ogre/OgreVector3.h'))
        for project, name in (('3Dmigoto', 'TestShaders/game-fix.txt'),
                              ('3Dmigoto', 'HLSLDecompiler/DecompileHLSL.cpp'),
                              ('KenshiLib', 'Libraries/ogre/OgreMain_x64.lib'),
                              ('KenshiLib', 'Reversing_notes.txt'), ('OpenXR-SDK', 'runtime.dll')):
            with self.subTest(project=project, name=name):
                self.assertFalse(selected_dependency(project, name))
        for name in ('../private', '/absolute', 'folder//file', 'C:/file', 'folder\\file', '.git/config', None):
            self.assertFalse(safe_name(name))

    def test_manifest_and_inventory_tampering_are_rejected(self):
        path = self.root / 'candidate.zip'
        files = {MODULES[0]: pe_fixture(), 'LICENSE': b'Synthetic license'}
        metadata = {'schema': 1, 'stage': 'experimental-candidate', 'physical_headset': False}
        write_archive(path, files, metadata, 'RELEASE-MANIFEST.json')
        with zipfile.ZipFile(path) as archive:
            original = {name: archive.read(name) for name in archive.namelist()}
        for mode in ('extra', 'hash', 'status', 'bytes'):
            modified = dict(original)
            manifest = json.loads(modified['RELEASE-MANIFEST.json'])
            if mode == 'extra':
                modified['kenshi_x64.exe'] = b'Synthetic forbidden extra'
            elif mode == 'hash':
                manifest['files'][0]['sha256'] = '0' * 64
            elif mode == 'status':
                manifest['physical_headset'] = True
            else:
                modified['LICENSE'] += b'changed'
            modified['RELEASE-MANIFEST.json'] = json.dumps(manifest).encode()
            bad = self.root / (mode + '.zip')
            with zipfile.ZipFile(bad, 'w') as archive:
                for name, data in modified.items():
                    archive.writestr(name, data)
            with self.subTest(mode=mode), self.assertRaises(ValueError):
                verify_archive(bad, files, metadata, 'RELEASE-MANIFEST.json')


if __name__ == '__main__':
    unittest.main()
