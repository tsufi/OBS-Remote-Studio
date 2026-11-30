"""Verified ZIP extraction only; never modify a real installation."""
import hashlib
import os
from pathlib import Path
import stat
import subprocess
import tempfile
import unittest
import zipfile


class UpdaterArchive(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.helper = Path(os.environ['ORS_UPDATER']).resolve()
        result = subprocess.run([str(cls.helper), '--archive-support'], capture_output=True, text=True)
        if result.returncode:
            raise RuntimeError(result.stderr.strip() or 'ZIP support required for archive tests')

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.archive = self.root / 'package.zip'
        self.stage = self.root / 'candidate'
        self.name = 'obs-remote-studio.dll' if os.name == 'nt' else 'obs-remote-studio.so'
        self.member = 'obs-remote-studio/' + self.name if os.name == 'nt' else 'bin/64bit/' + self.name
        self.payload = b'test candidate, not a real binary\0' * 4096

    def make(self, entries=None, compression=zipfile.ZIP_DEFLATED):
        with zipfile.ZipFile(self.archive, 'w', compression=compression) as z:
            for name, data in entries if entries is not None else [(self.member, self.payload), ('LICENSE', b'license')]:
                z.writestr(name, data)

    def extract(self, digest=None):
        if digest is None:
            digest = hashlib.sha256(self.archive.read_bytes()).hexdigest()
        return subprocess.run([str(self.helper), '--extract-package', str(self.archive), digest, str(self.stage)], capture_output=True, text=True, timeout=10)

    def success(self):
        r = self.extract()
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(list(self.stage.iterdir()), [self.stage / self.name])
        self.assertEqual((self.stage / self.name).read_bytes(), self.payload)
        self.assertIn('CANDIDATE_SHA256=' + hashlib.sha256(self.payload).hexdigest(), r.stdout)

    def failure(self, digest=None):
        r = self.extract(digest)
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertFalse(self.stage.exists())

    def test_deflated(self):
        self.make(); self.success()

    def test_stored(self):
        self.make(compression=zipfile.ZIP_STORED); self.success()

    def test_dot_prefix_and_directory(self):
        self.make([('./', b''), ('./' + self.member, self.payload)]); self.success()

    def test_backslash(self):
        self.make([(self.member.replace('/', '\\'), self.payload)]); self.success()

    def test_digest_mismatch(self):
        self.make(); self.failure('0' * 64)

    def test_missing_binary(self):
        self.make([('LICENSE', b'license')]); self.failure()

    def test_duplicate_normalized(self):
        self.make([(self.member, self.payload), ('./' + self.member, b'other')]); self.failure()

    def test_traversal(self):
        self.make([(self.member, self.payload), ('../escape', b'bad')]); self.failure()
        self.assertFalse((self.root.parent / 'escape').exists())

    def test_symlink(self):
        info = zipfile.ZipInfo('link')
        info.create_system = 3
        info.external_attr = (stat.S_IFLNK | 0o777) << 16
        self.make([(self.member, self.payload), (info, b'outside')]); self.failure()

    def test_wrong_layout(self):
        self.make([(self.name, self.payload)]); self.failure()

    def test_existing_stage_preserved(self):
        self.make(); self.stage.mkdir(); (self.stage / 'keep').write_bytes(b'old')
        self.assertNotEqual(self.extract().returncode, 0)
        self.assertEqual((self.stage / 'keep').read_bytes(), b'old')

    def test_invalid_archive(self):
        self.archive.write_bytes(b'not a zip'); self.failure()

    def test_corrupted_member(self):
        self.make(compression=zipfile.ZIP_STORED)
        data = bytearray(self.archive.read_bytes())
        index = data.index(self.payload)
        data[index] ^= 1
        self.archive.write_bytes(data); self.failure()

    def test_empty_binary(self):
        self.make([(self.member, b'')]); self.failure()

    def release_entries(self):
        name = 'obs-remote-studio-updater.exe' if os.name == 'nt' else 'obs-remote-studio-updater'
        return [(self.member, self.payload), ('updater/' + name, b'new helper fixture\0' * 64)]

    def extract_release(self, digest=None):
        if digest is None:
            digest = hashlib.sha256(self.archive.read_bytes()).hexdigest()
        return subprocess.run([str(self.helper), '--extract-release-package', str(self.archive), digest, str(self.stage)], capture_output=True, text=True, timeout=10)

    def release_failure(self):
        r = self.extract_release()
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertFalse(self.stage.exists())

    def test_release_extracts_both_verified_files(self):
        entries = self.release_entries()
        self.make(entries)
        r = self.extract_release()
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual({p.name for p in self.stage.iterdir()}, {Path(name).name for name, _ in entries})
        for name, payload in entries:
            self.assertEqual((self.stage / Path(name).name).read_bytes(), payload)
        self.assertIn('CANDIDATE_SHA256=' + hashlib.sha256(entries[0][1]).hexdigest(), r.stdout)
        self.assertIn('HELPER_SHA256=' + hashlib.sha256(entries[1][1]).hexdigest(), r.stdout)

    def test_release_missing_helper_refused(self):
        self.make(); self.release_failure()

    def test_release_empty_helper_refused(self):
        entries = self.release_entries()
        self.make([entries[0], (entries[1][0], b'')]); self.release_failure()

    def test_release_duplicate_helper_refused(self):
        entries = self.release_entries()
        self.make(entries + [('./' + entries[1][0].upper(), b'duplicate')]); self.release_failure()

    def test_release_corrupt_helper_refused(self):
        entries = self.release_entries()
        self.make(entries, compression=zipfile.ZIP_STORED)
        data = bytearray(self.archive.read_bytes())
        data[data.index(entries[1][1])] ^= 1
        self.archive.write_bytes(data); self.release_failure()

    def test_release_wrong_helper_layout_refused(self):
        entries = self.release_entries()
        self.make([entries[0], (Path(entries[1][0]).name, entries[1][1])]); self.release_failure()

    def test_release_existing_stage_preserved(self):
        self.make(self.release_entries()); self.stage.mkdir(); (self.stage / 'keep').write_bytes(b'old')
        self.assertNotEqual(self.extract_release().returncode, 0)
        self.assertEqual(list(self.stage.iterdir()), [self.stage / 'keep'])
        self.assertEqual((self.stage / 'keep').read_bytes(), b'old')
