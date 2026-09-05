# SPDX-License-Identifier: GPL-3.0-or-later
"""Adversarial checks for accidental asset, binary and credential publication."""
import io
from pathlib import Path
import sys
import unittest
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from source_policy import audit_archive, inspect_file


class SourcePolicyTests(unittest.TestCase):
    def test_authored_source_is_accepted(self):
        inspect_file('src/example.cpp', b'// SPDX-License-Identifier: GPL-3.0-or-later\nint add(int a,int b){return a+b;}\n')

    def test_ignored_assets_cannot_be_reintroduced_by_force_add(self):
        for name in ('kenshi_x64.exe', 'src/reference.dll', 'local/save.txt', '.deps/header.h', 'docs/texture.dds', 'docs/../password.txt'):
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


if __name__ == '__main__':
    unittest.main()
