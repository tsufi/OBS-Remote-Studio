"""Process-wait regression tests; never launch or stop the user's real OBS."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


class UpdaterWait(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.helper = Path(os.environ['ORS_UPDATER']).resolve()

    def run_helper(self, pid, timeout):
        return subprocess.run([str(self.helper), '--wait-for-obs', str(pid), str(timeout)],
                              capture_output=True, text=True, timeout=5)

    def fixture(self):
        if sys.platform != 'linux':
            self.skipTest('Linux process fixture; Windows requires native process testing')
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        image = Path(directory.name) / 'obs'
        # Native OBS process fixture
        subprocess.run(['c++', '-x', 'c++', '-', '-o', str(image)],
                       input='#include <unistd.h>\nint main() { for (;;) pause(); }\n',
                       text=True, check=True, capture_output=True)
        process = subprocess.Popen([str(image), '30'])
        def cleanup():
            if process.poll() is None:
                process.terminate()
            process.wait(timeout=5)
        self.addCleanup(cleanup)
        return process

    def test_non_obs_process_refused(self):
        result = self.run_helper(os.getpid(), 100)
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn('READY', result.stdout)

    def test_invalid_pid(self):
        for pid in ['0', '-1', '1x', '99999999999']:
            with self.subTest(pid=pid):
                self.assertNotEqual(self.run_helper(pid, 100).returncode, 0)

    def test_invalid_timeout(self):
        for timeout in ['0', '-1', '300001', 'foo']:
            with self.subTest(timeout=timeout):
                self.assertNotEqual(self.run_helper(os.getpid(), timeout).returncode, 0)

    def test_timeout_does_not_stop_obs(self):
        process = self.fixture()
        result = self.run_helper(process.pid, 100)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('READY', result.stdout)
        self.assertNotIn('OBS_EXITED', result.stdout)
        self.assertIsNone(process.poll())

    def test_wait_until_exit(self):
        process = self.fixture()
        helper = subprocess.Popen([str(self.helper), '--wait-for-obs', str(process.pid), '5000'],
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        try:
            # Fixture exits only after the helper has acquired the process.
            import select
            self.assertTrue(select.select([helper.stdout], [], [], 3)[0], 'No readiness response')
            self.assertEqual(helper.stdout.readline().strip(), 'READY')
            self.assertIsNone(helper.poll())
            self.assertIsNone(process.poll())
            process.terminate()
            process.wait(timeout=5)
            out, err = helper.communicate(timeout=5)
            self.assertEqual(helper.returncode, 0, err)
            self.assertIn('OBS_EXITED', out)
        finally:
            if helper.poll() is None:
                helper.kill()
            helper.communicate(timeout=5)

    def test_already_exited_refused(self):
        process = self.fixture()
        process.terminate()
        process.wait(timeout=5)
        result = self.run_helper(process.pid, 100)
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn('READY', result.stdout)
