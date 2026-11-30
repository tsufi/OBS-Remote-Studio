"""Paired live handoff with a real copied helper and disposable OBS fixture."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
import zipfile


def digest(data):
    return hashlib.sha256(data).hexdigest()


@unittest.skipUnless(sys.platform == 'linux', 'Linux paired handoff fixture')
class PairHandoff(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.helper = Path(os.environ['ORS_UPDATER']).resolve()
        subprocess.run([str(cls.helper), '--paired-release-support'], check=True, capture_output=True)
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.fixture = Path(tmp.name) / 'obs'
        subprocess.run(['c++', '-x', 'c++', '-', '-o', str(cls.fixture)], input=r'''
#include <fstream>
#include <unistd.h>
int main() {
    if (std::ifstream("started").good()) {
        std::ifstream in("obs-remote-studio/bin/64bit/obs-remote-studio.so", std::ios::binary);
        std::ofstream out("restarted", std::ios::binary);
        out << in.rdbuf();
        return 0;
    }
    std::ofstream("started") << "ready";
    for (;;) pause();
}
''', text=True, check=True, capture_output=True)

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.target = self.root / 'obs-remote-studio/bin/64bit/obs-remote-studio.so'
        self.target.parent.mkdir(parents=True)
        self.installed = self.root / 'obs-remote-studio/updater/obs-remote-studio-updater'
        self.installed.parent.mkdir()
        shutil.copy2(self.helper, self.installed)
        self.original_helper = self.installed.read_bytes()
        self.target.write_bytes(b'old plugin')
        self.job = self.root / 'ors-update-test'
        self.job.mkdir()
        self.runner = self.job / self.installed.name
        shutil.copy2(self.installed, self.runner)
        self.zip = self.job / 'package.zip'
        self.log = self.job / 'result.log'
        self.lock = self.target.parent / '.obs-remote-studio-update-lock'
        self.package()
        self.image = self.root / 'obs'
        shutil.copy2(self.fixture, self.image)

    def package(self, plugin=b'new plugin', helper=b'new helper'):
        with zipfile.ZipFile(self.zip, 'w', compression=zipfile.ZIP_DEFLATED) as z:
            z.writestr('bin/64bit/obs-remote-studio.so', plugin)
            if helper is not None:
                z.writestr('updater/obs-remote-studio-updater', helper)

    def wait_file(self, path, value):
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            if path.exists() and path.read_bytes() == value:
                return
            time.sleep(.01)
        self.fail(f'Missing expected content in {path}')

    def obs(self, cwd=None):
        cwd = cwd or self.root
        p = subprocess.Popen([str(self.image)], cwd=cwd)
        self.addCleanup(self.stop, p)
        self.wait_file(cwd / 'started', b'ready')
        return p

    @staticmethod
    def stop(p):
        if p.poll() is None:
            p.terminate()
        p.wait(timeout=5)

    def args(self, obs, timeout='5000', checksum=None, restart=False, runner=None):
        args = [str(runner or self.runner), '--install-release-after-obs', str(obs.pid), timeout,
                str(self.zip), checksum or digest(self.zip.read_bytes()), str(self.target)]
        if restart:
            args.append('--restart')
        return args

    def run_sync(self, obs, **kwargs):
        return subprocess.run(self.args(obs, **kwargs), capture_output=True, text=True, timeout=10)

    def ready(self, obs, **kwargs):
        with self.log.open('wb') as log:
            p = subprocess.Popen(self.args(obs, **kwargs), stdout=log, stderr=subprocess.STDOUT)
        self.addCleanup(self.stop, p)
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            text = self.log.read_text()
            if 'READY\n' in text:
                self.assertIsNone(p.poll(), text)
                return p
            if p.poll() is not None:
                self.fail(text)
            time.sleep(.01)
        self.fail('No READY: ' + self.log.read_text())

    def finish(self, p, success):
        code = p.wait(timeout=10)
        text = self.log.read_text()
        self.assertEqual(code == 0, success, text)
        self.assertEqual('RESULT=SUCCESS' in text, success, text)
        return text

    def original(self):
        self.assertEqual(self.target.read_bytes(), b'old plugin')
        self.assertEqual(self.installed.read_bytes(), self.original_helper)
        self.assertFalse(self.lock.exists())

    def test_pair_handoff_wait_and_install(self):
        obs = self.obs()
        p = self.ready(obs)
        self.assertEqual(self.target.read_bytes(), b'old plugin')
        self.assertEqual(self.installed.read_bytes(), self.original_helper)
        self.assertTrue(self.lock.exists())
        self.stop(obs)
        self.assertTrue(self.finish(p, True).endswith("JOB=FINISHED\n"))
        self.assertEqual(self.target.read_bytes(), b'new plugin')
        self.assertEqual(self.installed.read_bytes(), b'new helper')
        self.assertFalse(self.lock.exists())
        self.assertFalse(self.zip.exists())

    def test_pair_handoff_restart(self):
        obs = self.obs()
        p = self.ready(obs, restart=True)
        self.stop(obs)
        self.assertIn('RESTART=LAUNCHED', self.finish(p, True))
        self.wait_file(self.root / 'restarted', b'new plugin')
        self.assertEqual(self.installed.read_bytes(), b'new helper')

    def test_pair_handoff_bad_digest(self):
        obs = self.obs()
        r = self.run_sync(obs, checksum='0' * 64)
        self.assertNotEqual(r.returncode, 0)
        self.assertNotIn('READY', r.stdout)
        self.assertIsNone(obs.poll())
        self.original()

    def test_pair_handoff_missing_helper(self):
        self.package(helper=None)
        obs = self.obs()
        r = self.run_sync(obs)
        self.assertNotEqual(r.returncode, 0)
        self.assertNotIn('READY', r.stdout)
        self.original()

    def test_pair_handoff_timeout(self):
        obs = self.obs()
        r = self.run_sync(obs, timeout='100')
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('READY', r.stdout)
        self.assertIsNone(obs.poll())
        self.original()

    def test_pair_handoff_installed_executable_refused(self):
        obs = self.obs()
        r = self.run_sync(obs, runner=self.installed)
        self.assertNotEqual(r.returncode, 0)
        self.assertNotIn('READY', r.stdout)
        self.original()

    def test_pair_handoff_changed_helper_refused(self):
        obs = self.obs()
        p = self.ready(obs)
        self.installed.write_bytes(b'changed elsewhere')
        self.stop(obs)
        self.assertIn('Paired files changed', self.finish(p, False))
        self.assertEqual(self.target.read_bytes(), b'old plugin')
        self.assertEqual(self.installed.read_bytes(), b'changed elsewhere')
        self.assertFalse(self.lock.exists())

    def test_pair_handoff_other_obs_refused(self):
        obs = self.obs()
        otherdir = self.root / 'other'
        otherdir.mkdir()
        other = self.obs(otherdir)
        p = self.ready(obs)
        self.stop(obs)
        self.assertIn('Another OBS instance', self.finish(p, False))
        self.assertIsNone(other.poll())
        self.original()

    def test_pair_handoff_identical_no_shutdown(self):
        self.package(b'old plugin', self.original_helper)
        obs = self.obs()
        r = self.run_sync(obs)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertNotIn('READY', r.stdout)
        self.assertIn('already installed', r.stdout)
        self.assertIsNone(obs.poll())
        self.assertFalse(self.zip.exists())
        self.original()
