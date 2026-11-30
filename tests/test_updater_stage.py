"""Test native updater staging. Set ORS_UPDATER to the compiled helper path."""
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

class UpdaterStage(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.helper = Path(os.environ['ORS_UPDATER']).resolve()
        if not cls.helper.is_file():
            raise RuntimeError(f'Missing helper: {cls.helper}')

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name).resolve()
        self.name = 'obs-remote-studio.dll' if os.name == 'nt' else 'obs-remote-studio.so'
        self.source = self.root / self.name
        self.payload = b'test-only, not a real plugin\0' * 9000
        self.source.write_bytes(self.payload)
        self.digest = hashlib.sha256(self.payload).hexdigest()
        self.stage = self.root / 'new stage'

    def run_stage(self, source=None, digest=None, stage=None):
        return subprocess.run([str(self.helper), '--stage', str(source or self.source),
                               self.digest if digest is None else digest, str(stage or self.stage)],
                              capture_output=True, text=True)

    def test_valid_candidate(self):
        result = self.run_stage(digest=self.digest.upper())
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((self.stage / self.name).read_bytes(), self.payload)
        self.assertEqual(self.source.read_bytes(), self.payload)
        self.assertEqual(list(self.stage.iterdir()), [self.stage / self.name])

    def test_bad_digest(self):
        self.assertNotEqual(self.run_stage(digest='0'*64).returncode, 0)
        self.assertFalse(self.stage.exists())
        self.assertEqual(self.source.read_bytes(), self.payload)

    def test_invalid_digest(self):
        self.assertNotEqual(self.run_stage(digest='invalid').returncode, 0)
        self.assertFalse(self.stage.exists())

    def test_existing_stage_untouched(self):
        self.stage.mkdir()
        existing = self.stage / self.name
        existing.write_bytes(b'known good')
        self.assertNotEqual(self.run_stage().returncode, 0)
        self.assertEqual(existing.read_bytes(), b'known good')

    def test_empty_input(self):
        self.source.write_bytes(b'')
        self.assertNotEqual(self.run_stage(digest=hashlib.sha256(b'').hexdigest()).returncode, 0)
        self.assertFalse(self.stage.exists())

    def test_oversize_input(self):
        with self.source.open('wb') as f:
            f.truncate(64 * 1024 * 1024 + 1)
        self.assertNotEqual(self.run_stage().returncode, 0)
        self.assertFalse(self.stage.exists())

    def test_wrong_filename(self):
        self.source.rename(self.root / 'wrong.dll')
        self.assertNotEqual(self.run_stage(source=self.root / 'wrong.dll').returncode, 0)
        self.assertFalse(self.stage.exists())

    def test_missing_input(self):
        self.source.unlink()
        self.assertNotEqual(self.run_stage().returncode, 0)
        self.assertFalse(self.stage.exists())

    def test_symlink_input(self):
        real = self.root / 'real'
        self.source.rename(real)
        try:
            self.source.symlink_to(real)
        except OSError as e:
            self.skipTest(f'Symlinks unavailable: {e}')
        self.assertNotEqual(self.run_stage().returncode, 0)
        self.assertFalse(self.stage.exists())

    def test_relative_path_refused(self):
        self.assertNotEqual(self.run_stage(source=Path(self.name)).returncode, 0)
        self.assertFalse(self.stage.exists())

    def test_version(self):
        result = subprocess.run([str(self.helper), '--version'], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0)
        self.assertIn('protocol 2', result.stdout)
