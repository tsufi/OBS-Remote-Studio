"""Cleanup is restricted to successful, complete, explicitly identified jobs."""
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


class Cleanup(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.helper = Path(os.environ['ORS_UPDATER']).resolve()
        self.job = self.root / 'ors-update-test'
        self.job.mkdir()
        self.runner = self.job / self.helper.name
        self.runner.write_bytes(b'disposable helper')
        self.log = self.job / 'result.log'
        self.log.write_bytes(b'READY\nRESULT=SUCCESS\nRESTART=LAUNCHED\nJOB=FINISHED\n')

    def clean(self, success, digest=None, root=None):
        if digest is None:
            digest = hashlib.sha256(self.log.read_bytes()).hexdigest()
        result = subprocess.run([str(self.helper), '--cleanup-finished-job',
                                 str(root or self.root), str(self.job), digest],
                                capture_output=True, text=True, timeout=5)
        self.assertEqual(result.returncode == 0, success, result.stdout + result.stderr)
        if success:
            self.assertIn('CLEANUP=SUCCESS', result.stdout)
            self.assertFalse(self.job.exists())
        else:
            self.assertTrue(self.log.exists())
            self.assertTrue(self.runner.exists())

    def test_completed(self):
        self.clean(True)

    def test_windows_line_endings(self):
        self.log.write_bytes(self.log.read_bytes().replace(b'\n', b'\r\n'))
        self.clean(True)

    def test_partial_cleanup_retry(self):
        self.runner.unlink()
        self.clean(True)

    def test_no_completion_marker(self):
        self.log.write_bytes(b'READY\nRESULT=SUCCESS\n')
        self.clean(False)

    def test_failed_job(self):
        self.log.write_bytes(b'Updater refused: failure\nJOB=FINISHED\n')
        self.clean(False)

    def test_cleanup_warning(self):
        self.log.write_bytes(b'READY\nRESULT=SUCCESS\nCLEANUP=WARNING\nJOB=FINISHED\n')
        self.clean(False)

    def test_unknown_file(self):
        extra = self.job / 'important.txt'
        extra.write_bytes(b'keep')
        self.clean(False)
        self.assertEqual(extra.read_bytes(), b'keep')

    def test_changed_log(self):
        self.clean(False, '0' * 64)

    def test_wrong_root(self):
        other = self.root / 'other'
        other.mkdir()
        self.clean(False, root=other)

    @unittest.skipIf(os.name == 'nt', 'Windows symlink creation may require privileges')
    def test_link_refused(self):
        other = self.root / 'other'
        other.write_bytes(b'keep')
        self.runner.unlink()
        self.runner.symlink_to(other)
        self.clean(False)
        self.assertEqual(other.read_bytes(), b'keep')
