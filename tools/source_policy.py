# SPDX-License-Identifier: GPL-3.0-or-later
"""Audit Git source and release archives without reading ignored game data."""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parents[1]
TOP_FILES = {'.gitignore', '.gitattributes', 'CMakeLists.txt', 'LICENSE',
             'README.md', 'THIRD_PARTY.md', 'CONTRIBUTING.md'}
SOURCE_DIRS = {'src', 'include', 'tests', 'scripts', 'tools', 'docs', 'licenses', 'config'}
EXTENSIONS = {'.h', '.hpp', '.c', '.cpp', '.py', '.ps1', '.cmake', '.md', '.txt', '.adoc', '.json', '.ini'}
CODE_EXTENSIONS = {'.h', '.hpp', '.c', '.cpp', '.py', '.ps1', '.cmake', '.ini'}
LIMIT = 1024 * 1024
BLOBS = {}
SECRET_PATTERNS = [
    re.compile(r'-----BEGIN (?:RSA |EC |OPENSSH |DSA )?PRIVATE KEY-----'),
    re.compile(r'\bgh[pousr]_[A-Za-z0-9]{36,}\b'),
    re.compile(r'\bgithub_pat_[A-Za-z0-9_]{40,}\b'),
    re.compile(r'\bAKIA[0-9A-Z]{16}\b'),
]


def git(*args):
    return subprocess.run(['git', '-C', str(ROOT), *args], check=True,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE).stdout


def allowed_path(name):
    parts = PurePosixPath(name).parts
    if not parts or name.startswith('/') or '\\' in name or ':' in name or any(p in {'.', '..', '__pycache__'} for p in parts):
        return False
    if name in TOP_FILES or name == '.github/workflows/source.yml':
        return True
    return len(parts) > 1 and parts[0] in SOURCE_DIRS and PurePosixPath(name).suffix in EXTENSIONS


def inspect_file(name, data, require_spdx=True):
    if not allowed_path(name):
        raise ValueError('Unapproved source path: ' + name)
    if len(data) > LIMIT or b'\0' in data or data.startswith((b'MZ', b'PK\x03\x04', b'\x7fELF')):
        raise ValueError('Binary or oversized source file: ' + name)
    try:
        text = data.decode('utf-8-sig')
    except UnicodeDecodeError as exc:
        raise ValueError('Non-UTF-8 source file: ' + name) from exc
    if any(pattern.search(text) for pattern in SECRET_PATTERNS):
        raise ValueError('Credential-like material found in ' + name + ' (value withheld)')
    code = PurePosixPath(name).suffix in CODE_EXTENSIONS or name in {'CMakeLists.txt', '.github/workflows/source.yml'}
    if require_spdx and code and not text.startswith(('# SPDX-License-Identifier: GPL-3.0-or-later', '// SPDX-License-Identifier: GPL-3.0-or-later')):
        raise ValueError('Missing project SPDX notice: ' + name)


def tracked_files(ref=None):
    files = {}
    records = git('ls-tree', '-r', '-z', ref).split(b'\0') if ref else git('ls-files', '--stage', '-z').split(b'\0')
    for record in filter(None, records):
        meta, raw_name = record.split(b'\t', 1)
        fields = meta.decode().split()
        name = raw_name.decode('utf-8')
        mode, oid = (fields[0], fields[2]) if ref else fields[:2]
        if mode not in {'100644', '100755'}:
            raise ValueError('Links or submodules are forbidden: ' + name)
        if not ref and fields[2] != '0':
            raise ValueError('Unresolved index stage: ' + name)
        if not allowed_path(name):
            raise ValueError('Unapproved tracked path: ' + name)
        if oid not in BLOBS:
            BLOBS[oid] = git('cat-file', 'blob', oid)
        files[name] = BLOBS[oid]
    return files


def audit_files(files, require_spdx=True):
    if not files:
        raise ValueError('No source files were selected')
    for name, data in files.items():
        inspect_file(name, data, require_spdx)
    for required in {'LICENSE', 'THIRD_PARTY.md', 'README.md'}:
        if required not in files:
            raise ValueError('Missing release notice: ' + required)


def audit_archive(path):
    with zipfile.ZipFile(path) as archive:
        names = archive.namelist()
        if len(names) != len(set(names)):
            raise ValueError('Duplicate archive entries')
        files = {}
        for entry in archive.infolist():
            if entry.file_size > LIMIT or (entry.external_attr >> 16) & 0o170000 == 0o120000:
                raise ValueError('Oversized or linked archive entry: ' + entry.filename)
            files[entry.filename] = archive.read(entry)
    manifest = json.loads(files.pop('SOURCE-MANIFEST.json'))
    audit_files(files)
    expected = {entry['path']: entry for entry in manifest['files']}
    if len(expected) != len(manifest['files']) or set(expected) != set(files):
        raise ValueError('Archive inventory differs from its manifest')
    for name, data in files.items():
        if expected[name]['sha256'] != hashlib.sha256(data).hexdigest() or expected[name]['bytes'] != len(data):
            raise ValueError('Archive hash or size mismatch: ' + name)
    revision = manifest['gitCommit']
    if not re.fullmatch(r'[0-9a-f]{40}', revision):
        raise ValueError('Invalid source revision')
    if files != tracked_files(revision):
        raise ValueError('Archive does not match its recorded Git commit')
    return len(files)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--history', action='store_true', help='inspect every reachable commit for excluded files and credentials')
    parser.add_argument('--archive', type=Path, help='verify ZIP contents, hashes and recorded Git revision')
    args = parser.parse_args()
    files = tracked_files()
    audit_files(files)
    commits = []
    if args.history:
        commits = git('rev-list', '--all').decode().splitlines()
        for revision in commits:
            audit_files(tracked_files(revision), require_spdx=False)
    archive_count = audit_archive(args.archive) if args.archive else None
    print(json.dumps({'result': 'pass', 'tracked_source_files': len(files),
                      'history_commits_checked': len(commits), 'archive_source_files': archive_count,
                      'scope': 'path, type, SPDX, common credentials and archive integrity; manual provenance review remains required'}))


if __name__ == '__main__':
    try:
        main()
    except (ValueError, KeyError, subprocess.CalledProcessError, zipfile.BadZipFile) as error:
        raise SystemExit('Source audit failed: ' + str(error))
