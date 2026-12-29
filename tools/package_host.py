# SPDX-License-Identifier: GPL-3.0-or-later
"""Bundle only the modern host, diagnostics and corresponding sources in CI."""
from package_candidate import ROOT, PINS, ORIGINS, git_dependency, validate_pe, write_archive
from source_policy import git, archive_manifest, tracked_files
from zipfile import ZipFile


def main():
    revision = git('rev-parse', 'HEAD').decode().strip()
    source = ROOT / 'dist/OpenKenshiVR-source.zip'
    with ZipFile(source) as archive:
        if archive_manifest(archive.read('SOURCE-MANIFEST.json'))[0] != revision:
            raise ValueError('Source package does not match the build revision')
    files = {source.name: source.read_bytes()}
    for name in ('OpenKenshiVR.dll', 'okvr_probe.exe', 'okvr_shader_audit.exe'):
        files[name] = (ROOT / 'build/Release' / name).read_bytes()
    validate_pe(files['OpenKenshiVR.dll'])
    for name, data in tracked_files(revision).items():
        if name.startswith('licenses/') or name in ('LICENSE', 'THIRD_PARTY.md', 'config/OpenKenshiVR.ini'):
            files[name] = data
    dependencies = {}
    for name, target in [('OpenXR-SDK', 'openxr'), ('minhook', 'minhook'), ('3Dmigoto', 'migoto')]:
        checkout = ROOT / 'build/_deps' / (target + '-src')
        files.update(git_dependency(name, PINS[name], checkout))
        dependencies[name] = {'source': ORIGINS[name], 'commit': PINS[name]}
    files['README.txt'] = (
        'Experimental Windows x64 developer build from ' + revision + '\n'
        'Use okvr_probe.exe with a D3D11 OpenXR runtime. See docs/development.md in the source ZIP.\n'
        'Game adapter and gear omitted. This build cannot be installed in Kenshi.\n'
    ).encode()
    output = ROOT / 'dist' / f'OpenKenshiVR-dev-win64-{revision}.zip'
    print(write_archive(output, files, {
        'gitCommit': revision, 'dependencies': dependencies,
        'scope': 'experimental modern Windows host only'
    }, 'MANIFEST.json'))


if __name__ == '__main__':
    main()
