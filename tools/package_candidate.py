# SPDX-License-Identifier: GPL-3.0-or-later
"""Create private experimental candidate/source archives from a clean, recorded build."""
import argparse
import hashlib
import io
import json
from pathlib import Path, PurePosixPath
import re
import struct
import subprocess
import sys
import tarfile
import zipfile
from source_policy import ROOT, audit_archive, git, tracked_files

MODULES = ('OpenKenshiVR.dll', 'OpenKenshiVR_Game.dll')
GEAR = ('book.okg', 'bracer.okg', 'case.okg', 'map.okg', 'pack.okg', 'slate.okg')
PINS = {
    'OpenXR-SDK': 'f2448a8797c85814aa892efc1ab8707900fbcc78',
    'minhook': 'd94c64d32ea37bc4f5ee47d580709f70c6fb6080',
    '3Dmigoto': '8f329bd94fecc9bbcb9211ffd42a95dd7fe6b43e',
    'KenshiLib': '11cd65d557dea76c6540239acf467e0e06e09cf7',
}
ORIGINS = {
    'OpenXR-SDK': 'https://github.com/KhronosGroup/OpenXR-SDK',
    'minhook': 'https://github.com/TsudaKageyu/minhook',
    '3Dmigoto': 'https://github.com/bo3b/3Dmigoto',
    'KenshiLib': 'https://github.com/BFrizzleFoShizzle/KenshiLib',
}
BOOST_PACKAGE_HASH = '50e239981830ba7059cd54a5404e9be30c5e61c17fd569f5386184aa1215443d'
MIGOTO_FILES = {'COPYING.txt', 'LICENSE.GPL.txt', 'D3D_Shaders/Assembler.cpp',
                'D3D_Shaders/SignatureParser.cpp', 'D3D_Shaders/stdafx.h',
                'D3D_Shaders/targetver.h', 'log.h', 'shader.h'}
FORBIDDEN = {'.dll', '.exe', '.lib', '.exp', '.obj', '.pdb', '.mesh', '.skeleton',
             '.dds', '.png', '.jpg', '.bmp', '.mp4', '.wav', '.ogg', '.dmp'}


def digest(data):
    return hashlib.sha256(data).hexdigest()


def safe_name(name):
    if not isinstance(name, str):
        return False
    path = PurePosixPath(name)
    return (bool(path.parts) and name == path.as_posix()
            and not name.startswith('/') and not any(p in {'.', '..', '.git'} for p in path.parts)
            and not any(c in name for c in ('\\', ':', '\0')))


def regular_entry(info):
    """False for links and other special files recorded in a ZIP."""
    return (info.external_attr >> 16) & 0o170000 in {0, 0o100000}


def selected_dependency(name, path):
    if not safe_name(path) or PurePosixPath(path).suffix.lower() in FORBIDDEN:
        return False
    if name == '3Dmigoto':
        return path in MIGOTO_FILES
    if name == 'KenshiLib':
        return (path.startswith(('Include/', 'Source/'))
                or path in {'LICENSE', 'README.md', 'KenshiLib.vcxproj', 'KenshiLib.vcxproj.filters',
                            'Libraries/ogre/OgreMain_x64.def'})
    return name in {'OpenXR-SDK', 'minhook'}


def source_bytes(data):
    if data.startswith((b'MZ', b'PK\x03\x04')):
        return False
    if data.startswith((b'\xff\xfe', b'\xfe\xff')):
        # Public KenshiLib includes UTF-16 source headers. Preserve their exact
        # Git bytes, accepting only valid decoded text rather than treating every
        # zero byte as a compiled artifact.
        try:
            return '\0' not in data.decode('utf-16')
        except UnicodeDecodeError:
            return False
    return b'\0' not in data


def validate_pe(data):
    if len(data) < 256 or data[:2] != b'MZ':
        raise ValueError('Candidate module is not a PE DLL')
    offset = struct.unpack_from('<I', data, 60)[0]
    if offset > len(data) - 26 or data[offset:offset + 4] != b'PE\0\0':
        raise ValueError('Invalid candidate PE header')
    machine = struct.unpack_from('<H', data, offset + 4)[0]
    flags = struct.unpack_from('<H', data, offset + 22)[0]
    magic = struct.unpack_from('<H', data, offset + 24)[0]
    if machine != 0x8664 or magic != 0x20b or not flags & 0x2000:
        raise ValueError('Candidate must be an x64 PE32+ DLL')


def validate_gear(data):
    """Same bounds as the loader in src/gear_mesh.cpp, and no trailing bytes."""
    if len(data) < 20:
        raise ValueError('Gear model is truncated')
    magic, vertices, size, levels, reserved = struct.unpack_from('<4s4I', data)
    if (magic != b'OKG1' or reserved or not vertices or vertices % 3 or vertices > 300000
            or size not in {512, 1024, 2048} or levels != size.bit_length() - 2):
        raise ValueError('Gear model header is invalid')
    texture = sum((size >> level) ** 2 for level in range(levels))
    if len(data) != 20 + vertices * 32 + 2 * texture:
        raise ValueError('Gear model size does not match its header')


def game_abi():
    header = (ROOT / 'include/okvr/game_bridge.h').read_text(encoding='utf-8')
    definitions = re.findall(r'^\s*#define\s+OKVR_GAME_ABI\s+([1-9][0-9]*)u\s*$', header, re.M)
    if len(definitions) != 1:
        raise ValueError('Expected one OKVR_GAME_ABI definition in game_bridge.h')
    return int(definitions[0])


def validate_receipt(receipt, revision, modules, gear):
    if (not isinstance(receipt, dict) or receipt.get('schema') != 1
            or receipt.get('abi') != game_abi() or receipt.get('gitCommit') != revision):
        raise ValueError('Build receipt does not identify this source revision and ABI')
    records = receipt.get('modules')
    if not isinstance(records, list) or len(records) != 2:
        raise ValueError('Build receipt must contain exactly the paired modules')
    by_name = {}
    for record in records:
        if not isinstance(record, dict) or record.get('file') not in MODULES or record['file'] in by_name:
            raise ValueError('Invalid or duplicate build module record')
        by_name[record['file']] = record.get('sha256')
    for name in MODULES:
        validate_pe(modules[name])
        if by_name.get(name) != digest(modules[name]):
            raise ValueError('Candidate module differs from clean-build receipt: ' + name)
    models = receipt.get('gear')
    if (not isinstance(models, list) or len(models) != len(GEAR) or not all(isinstance(m, dict) for m in models)
            or {m.get('file') for m in models} != set(GEAR)):
        raise ValueError('Build receipt must contain exactly the modelled gear')
    for model in models:
        validate_gear(gear[model['file']])
        if model.get('sha256') != digest(gear[model['file']]):
            raise ValueError('Gear model differs from clean-build receipt: ' + model['file'])


def validate_configuration(data):
    text = data.decode('utf-8-sig')
    states = re.findall(r'^\s*experimental_stereo\s*=\s*(\d+)\s*$', text, re.M)
    if states != ['0'] or re.search(r'^\s*(?:hand_curl|OKVR_RIG_HAND_CURL)\s*=', text, re.M | re.I):
        raise ValueError('Candidate must preserve default-off stereo and no hand-curl enable')


def inventory(files):
    return [{'path': name, 'bytes': len(data), 'sha256': digest(data)} for name, data in sorted(files.items())]


def write_archive(path, files, metadata, manifest_name):
    if manifest_name in files or any(not safe_name(name) for name in files):
        raise ValueError('Invalid archive inventory')
    manifest = dict(metadata, files=inventory(files))
    with zipfile.ZipFile(path, 'x', compression=zipfile.ZIP_DEFLATED) as archive:
        for name, data in sorted(files.items()):
            archive.writestr(name, data)
        archive.writestr(manifest_name, json.dumps(manifest, indent=2) + '\n')
    verify_archive(path, files, metadata, manifest_name)
    return {'file': path.name, 'sha256': digest(path.read_bytes()), 'sourceFiles': len(files)}


def verify_archive(path, expected, metadata, manifest_name):
    with zipfile.ZipFile(path) as archive:
        names = archive.namelist()
        if len(set(names)) != len(names) or set(names) != set(expected) | {manifest_name}:
            raise ValueError('Candidate archive inventory mismatch')
        for info in archive.infolist():
            if not safe_name(info.filename) or info.flag_bits & 1 or not regular_entry(info):
                raise ValueError('Unsafe candidate archive entry')
        manifest = json.loads(archive.read(manifest_name))
        if any(manifest.get(key) != value for key, value in metadata.items()):
            raise ValueError('Candidate archive metadata mismatch')
        if manifest.get('files') != inventory(expected):
            raise ValueError('Candidate archive manifest inventory mismatch')
        for name, data in expected.items():
            if archive.read(name) != data:
                raise ValueError('Candidate archive content mismatch: ' + name)


def checked_source(name, read, size, regular):
    """The bytes of one dependency file, or an error for anything but plain source."""
    if not regular or size > 16 * 1024 * 1024:
        raise ValueError('Unsupported dependency source entry: ' + name)
    data = read()
    if not source_bytes(data):
        raise ValueError('Binary dependency source rejected: ' + name)
    return data


def git_dependency(name, revision, checkout=None):
    command = ['git', '-C', str(checkout or ROOT / '.deps' / name)]
    head = subprocess.check_output(command + ['rev-parse', 'HEAD']).decode().strip()
    dirty = subprocess.check_output(command + ['status', '--porcelain', '--untracked-files=all'])
    if head != revision or dirty:
        raise ValueError('Dependency is not clean at its exact pinned revision: ' + name)
    raw = subprocess.check_output(command + ['archive', '--format=tar', revision])
    with tarfile.open(fileobj=io.BytesIO(raw)) as archive:
        files = {name + '/' + item.name: checked_source(item.name, archive.extractfile(item).read if item.isfile() else None,
                                                        item.size, item.isfile())
                 for item in archive if not item.isdir() and selected_dependency(name, item.name)}
    if not files or (name == '3Dmigoto' and len(files) != len(MIGOTO_FILES)):
        raise ValueError('Incomplete selected dependency source: ' + name)
    return files


def boost_dependency():
    package = ROOT / '.deps' / 'downloads' / 'KenshiLib_Examples_deps.zip'
    if digest(package.read_bytes()) != BOOST_PACKAGE_HASH:
        raise ValueError('Boost dependency package differs from pinned release')
    with zipfile.ZipFile(package) as outer:
        packed = outer.read('boost_1_60_0/boost.zip')
    files = {'Boost-1.60.0/LICENSE_1_0.txt': (ROOT / 'licenses' / 'Boost.txt').read_bytes()}
    with zipfile.ZipFile(io.BytesIO(packed)) as archive:
        for item in archive.infolist():
            name = item.filename
            if item.is_dir() or not safe_name(name) or not name.startswith('boost/') or PurePosixPath(name).suffix.lower() in FORBIDDEN:
                continue
            files['Boost-1.60.0/' + name] = checked_source(name, lambda: archive.read(item), item.file_size, regular_entry(item))
    return files


def dependency_files():
    files, records = {}, []
    for name, revision in PINS.items():
        selected = git_dependency(name, revision)
        files.update(selected)
        records.append({'name': name, 'gitCommit': revision, 'source': ORIGINS[name], 'files': len(selected)})
    boost = boost_dependency()
    files.update(boost)
    records.append({'name': 'Boost-1.60.0', 'releaseArchiveSha256': BOOST_PACKAGE_HASH,
                    'source': 'https://github.com/BFrizzleFoShizzle/KenshiLib_Examples_deps/releases/tag/v0.1',
                    'files': len(boost), 'scope': 'header sources; packaged binary libraries excluded'})
    return files, records


def validate_build_sources(files):
    for name, expected in files.items():
        if name.startswith('Boost-1.60.0/boost/'):
            actual = ROOT / '.deps/KenshiLib_Examples_deps/boost_1_60_0' / name[len('Boost-1.60.0/'):]
            if actual.read_bytes() != expected:
                raise ValueError('Extracted Boost build header differs from pinned source: ' + name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output-directory', type=Path)
    parser.add_argument('--check-build-inputs', action='store_true')
    parser.add_argument('--build-receipt', type=Path, default=ROOT / 'build/Release/candidate-build.json')
    args = parser.parse_args()
    if git('status', '--porcelain', '--untracked-files=all').strip():
        raise ValueError('Candidate packaging requires a clean committed source tree')
    dependencies, provenance = dependency_files()
    validate_build_sources(dependencies)
    if args.check_build_inputs:
        print(json.dumps({'result': 'pass', 'dependencySourceFiles': len(dependencies), 'dependencies': provenance}))
        return
    if not args.output_directory:
        raise ValueError('--output-directory is required when packaging')
    revision = git('rev-parse', 'HEAD').decode().strip()
    project = tracked_files(revision)
    modules = {name: (ROOT / 'build' / 'Release' / name).read_bytes() for name in MODULES}
    receipt = json.loads(args.build_receipt.read_text(encoding='utf-8-sig'))
    gear = {name: (ROOT / 'build' / 'Release' / 'gear' / name).read_bytes() for name in GEAR}
    validate_receipt(receipt, revision, modules, gear)
    validate_configuration(project['config/OpenKenshiVR.ini'])
    out = args.output_directory.resolve()
    if out.exists():
        raise ValueError('Use a new candidate directory; existing output is never overwritten')
    out.mkdir(parents=True)
    source = out / 'OpenKenshiVR-source.zip'
    subprocess.run([sys.executable, str(ROOT / 'tools/package_source.py'), str(source)], check=True)
    audit_archive(source)
    source_record = {'file': source.name, 'sha256': digest(source.read_bytes())}
    dependency_record = write_archive(out / 'OpenKenshiVR-dependency-source.zip', dependencies,
                                      {'schema': 1, 'dependencies': provenance}, 'DEPENDENCY-SOURCE-MANIFEST.json')
    payload = dict(modules)
    payload.update(('OpenKenshiVR/gear/' + name, data) for name, data in gear.items())
    payload['OpenKenshiVR.ini'] = project['config/OpenKenshiVR.ini']
    payload['INSTALL.md'] = project['docs/experimental-install.md']
    for name, data in project.items():
        if name in {'LICENSE', 'THIRD_PARTY.md'} or name.startswith('licenses/'):
            payload[name] = data
    metadata = {'schema': 1, 'project': 'OpenKenshiVR', 'gitCommit': revision, 'abi': receipt['abi'],
                'status': 'experimental local candidate; not verified as a playable release',
                'stage': 'experimental-candidate', 'physical_headset': False, 'broad_gameplay': False,
                'turret_controller_aim_fire': False, 'grip_default': True,
                'build': receipt, 'sources': [source_record, dependency_record],
                'supportedGame': {'store': 'Steam', 'sourceVersion': '1.0.68',
                                  'sourceExeMd5': '8A03C256F0DA1555D9CCEB939B41530A',
                                  'compatibleExeMd5': 'DF4A5A7EF8A29DEB24B70E7B7F4A222A'},
                'runtimePrerequisites': ['Windows x64 D3D11', 'x64 OpenXR runtime on the same GPU',
                                        'Microsoft VC v14 x64 and Universal CRT', 'Microsoft VC100 x64',
                                        'Owned OGRE/MyGUI and separately acquired RE_Kenshi/KenshiLib'],
                'openxrLoader': 'statically linked; no separate loader DLL packaged'}
    candidate_record = write_archive(out / 'OpenKenshiVR-experimental.zip', payload, metadata, 'RELEASE-MANIFEST.json')
    result = {'gitCommit': revision, 'status': metadata['status'], 'artifacts': [candidate_record, source_record, dependency_record]}
    (out / 'candidate.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(result))


if __name__ == '__main__':
    try:
        main()
    except (ValueError, KeyError, OSError, subprocess.CalledProcessError, zipfile.BadZipFile, tarfile.TarError) as error:
        raise SystemExit('Candidate packaging failed: ' + str(error))
