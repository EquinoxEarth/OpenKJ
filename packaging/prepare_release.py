#!/usr/bin/env python3
"""Validate release metadata and stage verified packages for manual publishing."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
import xml.etree.ElementTree as ET
import zipfile


ROOT = Path(__file__).resolve().parents[1]
VERSION_TAG = r'v(\d+\.\d+\.\d+)(?:-(prerelease|preview|beta)\.\d+)?'
PACKAGES = (
    ('windows-msi', 'windows-x86_64-installer.msi'),
    ('windows-zip', 'windows-x86_64-portable.zip'),
    ('macos', 'macos-applesilicon.dmg'),
    ('linux-portable', 'linux-x86_64.tar.gz'),
    ('linux', 'linux-x86_64.flatpak'),
)


def release_version(ref='', platform=None, root=ROOT):
    header = (root / 'src/okjversion.h').read_text(encoding='utf-8')
    version = re.search(r'OKJ_VERSION_STRING "([^"\n]+)"', header)[1]
    parts = [re.search(r'OKJ_VERSION_' + part + r' (\d+)', header)[1]
             for part in ('MAJOR', 'MINOR', 'BUILD')]
    channel = re.search(r'OKJ_VERSION_BRANCH "([^"\n]+)"', header)[1]
    if '.'.join(parts) != version or channel not in ('stable', 'prerelease', 'beta'):
        raise ValueError('Source version and release channel metadata disagree')
    if not ref.startswith('refs/tags/'):
        return version

    tag = ref.removeprefix('refs/tags/')
    platform_tag = platform is not None and tag.startswith(f'{platform}-')
    match = re.fullmatch(VERSION_TAG, tag.removeprefix(f'{platform}-') if platform_tag else tag)
    if not match:
        raise ValueError('Expected a stable or prerelease version tag')
    if match[1] != version:
        raise ValueError('Release tag does not match source version')

    notes = ('RELEASE_NOTES.md', 'WINDOWS_RELEASE_NOTES.md')
    if platform_tag:
        # Platform-only previews have historically required only their own notes.
        notes = ('WINDOWS_RELEASE_NOTES.md' if platform == 'windows' else 'RELEASE_NOTES.md',)
    else:
        expected_channel = {None: 'stable', 'beta': 'beta'}.get(match[2], 'prerelease')
        if channel != expected_channel:
            raise ValueError('Release tag and source channel do not match')
        appstream = ET.parse(root / 'src/org.openkj.OpenKJ.metainfo.xml').find('./releases/release')
        expected_type = 'stable' if channel == 'stable' else 'development'
        if appstream is None or appstream.get('version') != version or appstream.get('type') != expected_type:
            raise ValueError('Update Linux AppStream release metadata')
    for name in notes:
        heading = (root / 'packaging' / name).read_text(encoding='utf-8').partition('\n')[0]
        if heading.split()[:3] != ['#', 'OpenKJ', version]:
            raise ValueError(f'Update {name} for version {version}')
    return version


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def prepare(artifacts, destination, tag, commit, root=ROOT):
    if not re.fullmatch(r'[0-9a-f]{40}', commit):
        raise ValueError('Expected a full source commit SHA')
    version = release_version(f'refs/tags/{tag}', root=root)
    files = {platform: artifacts / platform / f'openkj-{version}-{suffix}'
             for platform, suffix in PACKAGES}

    checksums = []
    for source in files.values():
        if not source.is_file() or source.stat().st_size == 0:
            raise ValueError(f'Missing or empty package: {source}')
        fields = source.with_name(source.name + '.sha256').read_text(encoding='utf-8-sig').split()
        if len(fields) != 2 or fields[1] != source.name or fields[0].lower() != digest(source):
            raise ValueError(f'Checksum mismatch: {source}')
        checksums.append(f'{fields[0].lower()}  {source.name}')

    with zipfile.ZipFile(files['windows-zip']) as archive:
        manifest = json.loads(archive.read('OpenKJ-Windows-x64-portable/manifest.json'))
        if manifest['commit'] != commit:
            raise ValueError('Windows portable source commit does not match release')
    if (artifacts / 'windows-msi/source-commit.txt').read_text().strip() != commit:
        raise ValueError('Windows installer source commit does not match release')
    linux = artifacts / 'linux'
    manifest = json.loads((linux / 'build-manifest.json').read_text())
    if manifest['openkj-source-commit'] != commit:
        raise ValueError('Flatpak source commit does not match release')
    branch = 'preview' if re.fullmatch(VERSION_TAG, tag)[2] else 'stable'
    if (linux / 'branch.txt').read_text().strip() != branch:
        raise ValueError('Flatpak branch does not match release')
    with tarfile.open(files['linux-portable'], 'r:gz') as archive:
        with archive.extractfile('./source-commit.txt') as source_commit:
            if source_commit.read().strip() != commit.encode('ascii'):
                raise ValueError('Linux portable source commit does not match release')
    if (artifacts / 'macos/source-commit.txt').read_text().strip() != commit:
        raise ValueError('macOS source commit does not match release')

    notes = (root / 'packaging/RELEASE_NOTES.md').read_text(encoding='utf-8').rstrip()
    notes += f'\n\n[Release source commit](https://github.com/EquinoxEarth/OpenKJ/commit/{commit}).\n'
    notes += '\n## SHA-256 checksums\n\n```text\n' + '\n'.join(checksums) + '\n```\n'
    destination.mkdir(parents=True, exist_ok=False)
    for source in files.values():
        shutil.copyfile(source, destination / source.name)
    (destination / 'RELEASE_NOTES.md').write_text(notes, encoding='utf-8')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command', required=True)
    version = commands.add_parser('version', help='Validate metadata and print the numeric version')
    version.add_argument('--ref', default='')
    version.add_argument('--platform', choices=('macos', 'windows'))
    stage = commands.add_parser('stage', help='Stage the five verified packages and release notes')
    stage.add_argument('--artifacts', type=Path, required=True)
    stage.add_argument('--output', type=Path, required=True)
    stage.add_argument('--tag', required=True)
    args = parser.parse_args()
    try:
        if args.command == 'version':
            print(release_version(args.ref, args.platform))
            return
        release_version(f'refs/tags/{args.tag}')
        commit = subprocess.check_output(
            ['git', 'rev-parse', '--verify', f'refs/tags/{args.tag}^{{commit}}'], cwd=ROOT, text=True
        ).strip()
        if subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip() != commit:
            raise ValueError('Check out the release tag before staging packages')
        prepare(args.artifacts, args.output, args.tag, commit)
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        parser.exit(1, f'{error}\n')


if __name__ == '__main__':
    main()
