"""Linux package/OBS handoff tests; only disposable processes and directories."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest
import zipfile


def digest(data):
    return hashlib.sha256(data).hexdigest()


@unittest.skipUnless(sys.platform == 'linux', 'Linux handoff only')
class UpdaterHandoff(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.helper = Path(os.environ['ORS_UPDATER']).resolve()
        subprocess.run([str(cls.helper), '--handoff-support'], check=True, capture_output=True)

    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name).resolve()
        self.target = self.root / 'obs-remote-studio/bin/64bit/obs-remote-studio.so'
        self.target.parent.mkdir(parents=True)
        self.old = b'old disposable binary'
        self.new = b'new disposable binary'
        self.target.write_bytes(self.old)
        self.backup = self.target.parent / '.obs-remote-studio-backup-handoff'
        self.stage = self.root / 'candidate'
        self.zip = self.root / 'package.zip'
        with zipfile.ZipFile(self.zip, 'w', compression=zipfile.ZIP_DEFLATED) as z:
            z.writestr('bin/64bit/obs-remote-studio.so', self.new)
        self.hash = digest(self.zip.read_bytes())
        self.image = self.root / 'obs'
        # Native OBS process fixture
        subprocess.run(['c++', '-x', 'c++', '-', '-o', str(self.image)],
                       input='#include <unistd.h>\nint main() { for (;;) pause(); }\n',
                       text=True, check=True, capture_output=True)
        self.settings = self.root / 'settings.conf'
        self.settings.write_bytes(b'preserve')
        self.addCleanup(lambda: self.assertEqual(self.settings.read_bytes(), b'preserve'))

    def obs(self):
        p = subprocess.Popen([str(self.image), '30'])
        self.addCleanup(self.stop, p)
        return p

    @staticmethod
    def stop(p):
        if p.poll() is None:
            p.terminate()
        p.wait(timeout=5)

    def args(self, pid, timeout='5000', hash_value=None):
        return ['--install-after-obs', str(pid), timeout, str(self.zip), hash_value or self.hash,
                str(self.target), str(self.backup), str(self.stage)]

    def run_sync(self, args):
        return subprocess.run([str(self.helper), *args], capture_output=True, text=True, timeout=8)

    def ready(self, args):
        log = self.root / ('log-' + str(time.monotonic_ns()))
        with log.open('wb') as out:
            p = subprocess.Popen([str(self.helper), *args], stdout=out, stderr=subprocess.STDOUT)
        self.addCleanup(self.stop, p)
        deadline = time.monotonic() + 4
        while time.monotonic() < deadline:
            if 'READY\n' in log.read_text():
                self.assertIsNone(p.poll())
                return p, log
            if p.poll() is not None:
                self.fail(log.read_text())
            time.sleep(.01)
        self.fail('No READY: ' + log.read_text())

    def finish(self, p, log, success):
        code = p.wait(timeout=8)
        text = log.read_text()
        self.assertEqual(code == 0, success, text)
        if success:
            self.assertIn('RESULT=SUCCESS', text)
        else:
            self.assertNotIn('RESULT=SUCCESS', text)
        return text

    def version_args(self, pid, timeout='5000', hash_value=None):
        job = self.root / 'ors-update-test'
        job.mkdir(exist_ok=True)
        z = job / 'package.zip'
        z.write_bytes(self.zip.read_bytes())
        return ['--install-version-after-obs', str(pid), timeout, str(z), hash_value or self.hash,
                str(self.target), str(self.backup), str(job / 'candidate')]

    def test_version_manager_capability(self):
        r = self.run_sync(['--version-manager-support'])
        self.assertEqual(r.returncode, 0, r.stderr)

    def test_version_manager_removes_verified_backups_and_download(self):
        # Seed one genuine legacy backup, then install a different version.
        first = self.root / 'seed' / self.target.name
        first.parent.mkdir()
        first.write_bytes(b'earlier installed version')
        legacy = self.target.parent / '.obs-remote-studio-backup-legacy'
        r = self.run_sync(['--install-offline', str(first), digest(first.read_bytes()), str(self.target), str(legacy), '--obs-closed'])
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertTrue(legacy.exists())
        unknown = self.target.parent / '.obs-remote-studio-backup-unknown'
        unknown.mkdir()
        (unknown / 'unrelated.txt').write_text('keep')
        obs = self.obs()
        p, log = self.ready(self.version_args(obs.pid))
        self.stop(obs)
        self.finish(p, log, True)
        self.assertEqual(self.target.read_bytes(), self.new)
        self.assertFalse(legacy.exists())
        self.assertFalse(self.backup.exists())
        self.assertFalse((self.root / 'ors-update-test/package.zip').exists())
        self.assertFalse((self.root / 'ors-update-test/candidate').exists())
        self.assertEqual((unknown / 'unrelated.txt').read_text(), 'keep')

    def test_version_manager_timeout_preserves_backup(self):
        first = self.root / 'seed' / self.target.name
        first.parent.mkdir()
        first.write_bytes(b'earlier installed version')
        legacy = self.target.parent / '.obs-remote-studio-backup-legacy'
        r = self.run_sync(['--install-offline', str(first), digest(first.read_bytes()), str(self.target), str(legacy), '--obs-closed'])
        self.assertEqual(r.returncode, 0, r.stderr)
        obs = self.obs()
        r = self.run_sync(self.version_args(obs.pid, timeout='100'))
        self.assertNotEqual(r.returncode, 0)
        self.assertEqual(self.target.read_bytes(), first.read_bytes())
        self.assertTrue(legacy.exists())
        self.assertIsNone(obs.poll())

    def test_version_manager_identical_is_noop(self):
        self.target.write_bytes(self.new)
        obs = self.obs()
        r = self.run_sync(self.version_args(obs.pid))
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn('RESULT=SUCCESS', r.stdout)
        self.assertNotIn('READY', r.stdout)
        self.assertIsNone(obs.poll())
        self.assertFalse(self.backup.exists())
        self.assertFalse((self.root / 'ors-update-test/package.zip').exists())

    def test_install_then_rollback_after_exit(self):
        obs = self.obs()
        p, log = self.ready(self.args(obs.pid))
        self.assertEqual(self.target.read_bytes(), self.old)
        self.assertFalse(self.backup.exists())
        self.stop(obs)
        self.finish(p, log, True)
        self.assertEqual(self.target.read_bytes(), self.new)
        self.assertEqual((self.backup / 'previous.bin').read_bytes(), self.old)
        obs = self.obs()
        p, log = self.ready(['--rollback-after-obs', str(obs.pid), '5000', str(self.target), '--latest'])
        self.assertEqual(self.target.read_bytes(), self.new)
        self.stop(obs)
        self.finish(p, log, True)
        self.assertEqual(self.target.read_bytes(), self.old)

    def test_wrong_digest_no_ready_or_replacement(self):
        obs = self.obs()
        r = self.run_sync(self.args(obs.pid, hash_value='0' * 64))
        self.assertNotEqual(r.returncode, 0)
        self.assertNotIn('READY', r.stdout)
        self.assertEqual(self.target.read_bytes(), self.old)
        self.assertFalse(self.backup.exists())
        self.assertIsNone(obs.poll())

    def test_timeout_preserves_plugin_and_obs(self):
        obs = self.obs()
        r = self.run_sync(self.args(obs.pid, timeout='100'))
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('READY', r.stdout)
        self.assertEqual(self.target.read_bytes(), self.old)
        self.assertFalse(self.backup.exists())
        self.assertIsNone(obs.poll())

    def test_non_obs_process_rejected(self):
        r = self.run_sync(self.args(os.getpid()))
        self.assertNotEqual(r.returncode, 0)
        self.assertNotIn('READY', r.stdout)
        self.assertEqual(self.target.read_bytes(), self.old)
        self.assertFalse(self.stage.exists())

    def test_other_obs_blocks_install(self):
        obs = self.obs()
        other = self.obs()
        p, log = self.ready(self.args(obs.pid))
        self.stop(obs)
        self.assertIn('Another OBS instance', self.finish(p, log, False))
        self.assertIsNone(other.poll())
        self.assertEqual(self.target.read_bytes(), self.old)
        self.assertFalse(self.backup.exists())

    def test_changed_target_while_waiting_refused(self):
        obs = self.obs()
        p, log = self.ready(self.args(obs.pid))
        self.target.write_bytes(b'changed elsewhere')
        self.stop(obs)
        self.assertIn('Installed binary changed', self.finish(p, log, False))
        self.assertEqual(self.target.read_bytes(), b'changed elsewhere')
        self.assertFalse(self.backup.exists())

    def restartable_obs(self):
        # A disposable native executable with no arguments, not real OBS. Its
        # first invocation blocks; its second records the installed bytes.
        fixture = self.root / 'fake.cpp'
        fixture.write_text(r'''#include <fstream>
#include <unistd.h>
int main() {
    std::ifstream marker("started");
    if (marker.good()) {
        std::ifstream in("obs-remote-studio/bin/64bit/obs-remote-studio.so", std::ios::binary);
        std::ofstream out("restarted", std::ios::binary);
        out << in.rdbuf();
        return 0;
    }
    std::ofstream("started") << "ready";
    for (;;) pause();
}
''')
        subprocess.run(['c++', str(fixture), '-o', str(self.image)], check=True, capture_output=True)
        p = subprocess.Popen([str(self.image)], cwd=self.root)
        self.addCleanup(self.stop, p)
        self.wait_file(self.root / 'started', b'ready')
        return p

    def wait_file(self, path, expected):
        deadline = time.monotonic() + 4
        while time.monotonic() < deadline:
            if path.exists() and path.read_bytes() == expected:
                return
            time.sleep(.01)
        self.fail(f'Missing expected content in {path}')

    def test_restart_after_successful_install(self):
        obs = self.restartable_obs()
        p, log = self.ready(self.args(obs.pid) + ['--restart'])
        self.assertFalse((self.root / 'restarted').exists())
        self.stop(obs)
        self.assertIn('RESTART=LAUNCHED', self.finish(p, log, True))
        self.wait_file(self.root / 'restarted', self.new)

    def test_restart_after_successful_rollback(self):
        obs = self.obs()
        p, log = self.ready(self.args(obs.pid))
        self.stop(obs)
        self.finish(p, log, True)
        obs = self.restartable_obs()
        p, log = self.ready(['--rollback-after-obs', str(obs.pid), '5000', str(self.target), str(self.backup), '--restart'])
        self.stop(obs)
        self.assertIn('RESTART=LAUNCHED', self.finish(p, log, True))
        self.wait_file(self.root / 'restarted', self.old)

    def test_restart_refuses_custom_arguments_before_ready(self):
        obs = self.obs()
        r = self.run_sync(self.args(obs.pid) + ['--restart'])
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('custom arguments', r.stderr)
        self.assertNotIn('READY', r.stdout)
        self.assertIsNone(obs.poll())
        self.assertEqual(self.target.read_bytes(), self.old)

    def test_restart_not_attempted_after_failed_transaction(self):
        obs = self.restartable_obs()
        p, log = self.ready(self.args(obs.pid) + ['--restart'])
        self.target.write_bytes(b'changed elsewhere')
        self.stop(obs)
        self.assertNotIn('RESTART=LAUNCHED', self.finish(p, log, False))
        self.assertFalse((self.root / 'restarted').exists())

    def test_restart_failure_keeps_successful_install(self):
        obs = self.restartable_obs()
        p, log = self.ready(self.args(obs.pid) + ['--restart'])
        self.image.unlink()
        self.stop(obs)
        self.assertIn('RESTART=FAILED', self.finish(p, log, True))
        self.assertEqual(self.target.read_bytes(), self.new)
