# SPDX-License-Identifier: GPL-3.0-or-later
"""Package only audited, committed source blobs; never traverse the game install."""
import argparse
import datetime
import hashlib
import json
from pathlib import Path
import zipfile
from source_policy import ROOT, allowed_path, audit_archive, audit_files, git, tracked_files

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('output', type=Path)
args = parser.parse_args()
if git('diff', '--name-only', 'HEAD', '--').strip():
    raise SystemExit('Commit source changes before packaging their exact revision.')
untracked_source = [name.decode('utf-8') for name in
                    git('ls-files', '--others', '--exclude-standard', '-z').split(b'\0')
                    if name and allowed_path(name.decode('utf-8'))]
if untracked_source:
    raise SystemExit('Add and commit intended source before packaging; untracked release paths: '
                     + ', '.join(sorted(untracked_source)))
revision = git('rev-parse', 'HEAD').decode().strip()
files = tracked_files(revision)
audit_files(files)
output = args.output if args.output.is_absolute() else ROOT / args.output
output.parent.mkdir(parents=True, exist_ok=True)
manifest = {'project': 'OpenKenshiVR', 'license': 'GPL-3.0-or-later', 'gitCommit': revision,
            'status': 'experimental; headset acceptance pending',
            'createdUtc': datetime.datetime.now(datetime.timezone.utc).isoformat(),
            'files': [{'path': name, 'bytes': len(data), 'sha256': hashlib.sha256(data).hexdigest()}
                      for name, data in sorted(files.items())]}
with zipfile.ZipFile(output, 'x', compression=zipfile.ZIP_DEFLATED) as archive:
    for name, data in sorted(files.items()):
        archive.writestr(name, data)
    archive.writestr('SOURCE-MANIFEST.json', json.dumps(manifest, indent=2) + '\n')
count = audit_archive(output)
print(json.dumps({'path': str(output.resolve()), 'source_files': count, 'git_commit': revision,
                  'sha256': hashlib.sha256(output.read_bytes()).hexdigest()}))
