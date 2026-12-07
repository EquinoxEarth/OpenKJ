"""Exercise release integrity gates without downloading or publishing assets."""
import hashlib
import importlib.util
import json
import shutil
from pathlib import Path
import tarfile
import tempfile
import unittest
import xml.etree.ElementTree as ET
import zipfile

spec = importlib.util.spec_from_file_location('prepare_release', Path(__file__).parents[1] / 'prepare_release.py')
release = importlib.util.module_from_spec(spec)
spec.loader.exec_module(release)


class ReleaseIntegrityTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.inputs = self.root / 'inputs'
        self.output = self.root / 'output'
        self.commit = 'a' * 40
        self.checkout = self.root / 'checkout'
        for name in ('src/okjversion.h', 'src/org.openkj.OpenKJ.metainfo.xml',
                     'packaging/RELEASE_NOTES.md', 'packaging/WINDOWS_RELEASE_NOTES.md'):
            target = self.checkout / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(release.ROOT / name, target)
        self.version = release.release_version(root=self.checkout)
        self.tag = f'v{self.version}'
        for name in ('macos', 'windows-zip', 'windows-msi', 'linux', 'linux-portable'):
            (self.inputs / name).mkdir(parents=True)
        self.zip = self.inputs / f'windows-zip/openkj-{self.version}-windows-x86_64-portable.zip'
        with zipfile.ZipFile(self.zip, 'w') as archive:
            archive.writestr('OpenKJ-Windows-x64-portable/manifest.json', json.dumps({'commit': self.commit}))
        self.package = self.inputs / f'windows-msi/openkj-{self.version}-windows-x86_64-installer.msi'
        self.portable = self.inputs / f'linux-portable/openkj-{self.version}-linux-x86_64.tar.gz'
        self.write_portable(self.commit)
        self.files = [self.zip, self.package, self.portable,
                      self.inputs / f'macos/openkj-{self.version}-macos-applesilicon.dmg',
                      self.inputs / f'linux/openkj-{self.version}-linux-x86_64.flatpak']
        for path in self.files:
            if not path.exists():
                path.write_bytes(b'package fixture')
            Path(str(path) + '.sha256').write_text(f'{release.digest(path)}  {path.name}\n')
        (self.inputs / 'linux/build-manifest.json').write_text(json.dumps({'openkj-source-commit': self.commit}))
        self.branch = self.inputs / 'linux/branch.txt'
        self.branch.write_text('stable\n')
        for platform in ('macos', 'windows-msi'):
            (self.inputs / platform / 'source-commit.txt').write_text(self.commit + '\n')
        self.set_channel('stable')

    def set_channel(self, channel):
        header = self.checkout / 'src/okjversion.h'
        header.write_text(release.re.sub(r'OKJ_VERSION_BRANCH "[^"]+"',
                                         f'OKJ_VERSION_BRANCH "{channel}"', header.read_text()))
        appstream = self.checkout / 'src/org.openkj.OpenKJ.metainfo.xml'
        metadata = ET.parse(appstream)
        metadata.find('./releases/release').set('type', 'stable' if channel == 'stable' else 'development')
        metadata.write(appstream)

    def write_portable(self, commit):
        source_commit = self.root / 'source-commit.txt'
        source_commit.write_text(commit + '\n')
        with tarfile.open(self.portable, 'w:gz') as archive:
            archive.add(source_commit, arcname='./source-commit.txt')
        Path(str(self.portable) + '.sha256').write_text(
            f'{release.digest(self.portable)}  {self.portable.name}\n')

    def stage(self):
        release.prepare(self.inputs, self.output, self.tag, self.commit, self.checkout)

    def test_complete_release_checksums_and_versioned_names(self):
        self.stage()
        expected_names = {path.name for path in self.files}
        self.assertEqual({path.name for path in self.output.iterdir()}, expected_names | {'RELEASE_NOTES.md'})
        notes = (self.output / 'RELEASE_NOTES.md').read_text()
        self.assertIn('/commit/' + self.commit, notes)
        checksums = notes.split('```text\n', 1)[1].partition('```')[0].splitlines()
        self.assertEqual(len(checksums), 5)
        self.assertEqual({line.split()[1] for line in checksums}, expected_names)
        for line in checksums:
            expected, name = line.split()
            self.assertEqual(expected, hashlib.sha256((self.output / name).read_bytes()).hexdigest())

    def test_missing_package_never_staged(self):
        self.package.unlink()
        with self.assertRaisesRegex(ValueError, 'Missing or empty package'):
            self.stage()
        self.assertFalse(self.output.exists())

    def test_corrupted_package_never_staged(self):
        self.package.write_bytes(b'corrupted')
        with self.assertRaisesRegex(ValueError, 'Checksum mismatch'):
            self.stage()
        self.assertFalse(self.output.exists())

    def test_legacy_preview_tags_remain_supported(self):
        self.branch.write_text('preview\n')
        for channel in ('prerelease', 'preview', 'beta'):
            with self.subTest(channel=channel):
                self.set_channel('beta' if channel == 'beta' else 'prerelease')
                self.tag = f'v{self.version}-{channel}.1'
                self.output = self.root / channel
                self.stage()
                self.assertTrue((self.output / 'RELEASE_NOTES.md').exists())

    def test_invalid_beta_tags_never_staged(self):
        for suffix in ('beta', 'beta.x', 'stable.1'):
            with self.subTest(suffix=suffix):
                self.tag = f'v{self.version}-{suffix}'
                with self.assertRaisesRegex(ValueError, 'Expected a stable or prerelease version tag'):
                    self.stage()
                self.assertFalse(self.output.exists())

    def test_mixed_source_commits_never_staged(self):
        (self.inputs / 'linux/build-manifest.json').write_text(json.dumps({'openkj-source-commit': 'b' * 40}))
        with self.assertRaisesRegex(ValueError, 'source commit'):
            self.stage()
        self.assertFalse(self.output.exists())

    def test_mixed_portable_commit_never_staged(self):
        self.write_portable('b' * 40)
        with self.assertRaisesRegex(ValueError, 'Linux portable source commit'):
            self.stage()
        self.assertFalse(self.output.exists())

    def test_mixed_installer_commit_never_staged(self):
        (self.inputs / 'windows-msi/source-commit.txt').write_text('b' * 40)
        with self.assertRaisesRegex(ValueError, 'Windows installer source commit'):
            self.stage()
        self.assertFalse(self.output.exists())

    def test_platform_preview_accepts_existing_tag_format(self):
        self.assertEqual(release.release_version(f'refs/tags/windows-v{self.version}-beta.1',
                                                 'windows', self.checkout), self.version)

    def test_wrong_source_channel_never_staged(self):
        self.tag = f'v{self.version}-beta.1'
        with self.assertRaisesRegex(ValueError, 'source channel'):
            self.stage()
        self.assertFalse(self.output.exists())

    def test_stale_appstream_metadata_never_staged(self):
        appstream = self.checkout / 'src/org.openkj.OpenKJ.metainfo.xml'
        metadata = ET.parse(appstream)
        metadata.find('./releases/release').set('version', '0.0.1')
        metadata.write(appstream)
        with self.assertRaisesRegex(ValueError, 'AppStream'):
            self.stage()
        self.assertFalse(self.output.exists())

    def test_wrong_flatpak_branch_never_staged(self):
        self.branch.write_text('preview\n')
        with self.assertRaisesRegex(ValueError, 'Flatpak branch'):
            self.stage()
        self.assertFalse(self.output.exists())

    def test_wrong_tag_rejected(self):
        self.tag = 'v0.0.1-prerelease.1'
        with self.assertRaisesRegex(ValueError, 'source version'):
            self.stage()

    def test_existing_output_never_overwritten(self):
        self.stage()
        with self.assertRaises(FileExistsError):
            self.stage()


if __name__ == '__main__':
    unittest.main()
