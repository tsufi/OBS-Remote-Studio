"""Offline updater transactions. All targets are disposable fixtures, never OBS."""
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


def digest(data):
    return hashlib.sha256(data).hexdigest()


class UpdaterTransaction(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.helper = Path(os.environ['ORS_UPDATER']).resolve()

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.name = 'obs-remote-studio.dll' if os.name == 'nt' else 'obs-remote-studio.so'
        plugin = self.root / 'obs-remote-studio'
        parent = plugin if os.name == 'nt' else plugin / 'bin' / '64bit'
        parent.mkdir(parents=True)
        self.target = parent / self.name
        self.old = b'known good binary fixture\0' * 100
        self.new = b'candidate binary fixture\0' * 100
        self.target.write_bytes(self.old)
        self.source = self.root / self.name
        self.source.write_bytes(self.new)
        self.backup = parent / '.obs-remote-studio-backup-test1'
        self.lock = parent / '.obs-remote-studio-update-lock'
        self.settings = self.root / 'settings.conf'
        self.settings.write_bytes(b'preserve settings')
        self.addCleanup(lambda: self.assertEqual(self.settings.read_bytes(), b'preserve settings'))

    def run_helper(self, *args):
        return subprocess.run([str(self.helper), *map(str, args)], capture_output=True, text=True)

    def install(self, expected=None, backup=None, source=None, target=None, confirm=True):
        args = ['--install-offline', source or self.source, expected or digest(self.new),
                target or self.target, backup or self.backup]
        if confirm:
            args.append('--obs-closed')
        return self.run_helper(*args)

    def rollback(self, confirm=True):
        args = ['--rollback-offline', self.target, self.backup]
        if confirm:
            args.append('--obs-closed')
        return self.run_helper(*args)

    def successful_install(self):
        result = self.install()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.target.read_bytes(), self.new)
        self.assertEqual((self.backup / 'previous.bin').read_bytes(), self.old)
        self.assertFalse(self.lock.exists())

    def test_install_and_rollback(self):
        self.successful_install()
        result = self.rollback()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.target.read_bytes(), self.old)
        self.assertEqual((self.backup / 'previous.bin').read_bytes(), self.old)
        self.assertFalse(self.lock.exists())
        self.assertNotEqual(self.rollback().returncode, 0)

    def test_incorrect_digest_preserves_original(self):
        self.assertNotEqual(self.install(expected='0'*64).returncode, 0)
        self.assertEqual(self.target.read_bytes(), self.old)
        self.assertFalse(self.backup.exists())
        self.assertFalse(self.lock.exists())

    def test_existing_backup_preserved(self):
        self.backup.mkdir()
        old = self.backup / 'previous.bin'
        old.write_bytes(b'older backup')
        self.assertNotEqual(self.install().returncode, 0)
        self.assertEqual(self.target.read_bytes(), self.old)
        self.assertEqual(old.read_bytes(), b'older backup')

    def test_existing_lock_preserved(self):
        self.lock.mkdir()
        self.assertNotEqual(self.install().returncode, 0)
        self.assertTrue(self.lock.is_dir())
        self.assertEqual(self.target.read_bytes(), self.old)

    def test_confirmation_required(self):
        self.assertNotEqual(self.install(confirm=False).returncode, 0)
        self.assertEqual(self.target.read_bytes(), self.old)
        self.successful_install()
        self.assertNotEqual(self.rollback(confirm=False).returncode, 0)
        self.assertEqual(self.target.read_bytes(), self.new)

    def test_corrupted_backup_refused(self):
        self.successful_install()
        (self.backup / 'previous.bin').write_bytes(b'corrupted')
        self.assertNotEqual(self.rollback().returncode, 0)
        self.assertEqual(self.target.read_bytes(), self.new)
        self.assertFalse(self.lock.exists())

    def test_changed_target_refused(self):
        self.successful_install()
        self.target.write_bytes(b'a different version')
        self.assertNotEqual(self.rollback().returncode, 0)
        self.assertEqual(self.target.read_bytes(), b'a different version')

    def test_corrupted_manifest_refused(self):
        self.successful_install()
        (self.backup / 'transaction.txt').write_bytes(b'invalid')
        self.assertNotEqual(self.rollback().returncode, 0)
        self.assertEqual(self.target.read_bytes(), self.new)

    def test_external_backup_refused(self):
        outside = self.root / '.obs-remote-studio-backup-other'
        self.assertNotEqual(self.install(backup=outside).returncode, 0)
        self.assertFalse(outside.exists())
        self.assertEqual(self.target.read_bytes(), self.old)

    def test_wrong_target_layout_refused(self):
        wrong = self.root / 'other' / self.name
        wrong.parent.mkdir()
        wrong.write_bytes(self.old)
        self.assertNotEqual(self.install(target=wrong).returncode, 0)
        self.assertEqual(wrong.read_bytes(), self.old)

    def test_target_symlink_refused(self):
        real = self.root / 'real'
        self.target.rename(real)
        try:
            self.target.symlink_to(real)
        except OSError as e:
            self.skipTest(str(e))
        self.assertNotEqual(self.install().returncode, 0)
        self.assertTrue(self.target.is_symlink())
        self.assertEqual(real.read_bytes(), self.old)

    def test_identical_binary_refused(self):
        self.source.write_bytes(self.old)
        self.assertNotEqual(self.install(expected=digest(self.old)).returncode, 0)
        self.assertFalse(self.backup.exists())
        self.assertEqual(self.target.read_bytes(), self.old)

    def test_two_updates_retain_only_previous(self):
        self.successful_install()
        first_backup = self.backup
        self.backup = self.target.parent / '.obs-remote-studio-backup-test2'
        newer = b'newer candidate'
        self.source.write_bytes(newer)
        result = self.install(expected=digest(newer))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.target.read_bytes(), newer)
        self.assertFalse(first_backup.exists())
        result = self.run_helper('--rollback-offline', self.target, '--latest', '--obs-closed')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.target.read_bytes(), self.new)
        self.assertNotEqual(self.run_helper('--rollback-offline', self.target, '--latest', '--obs-closed').returncode, 0)

    def test_failed_second_update_preserves_previous_backup(self):
        self.successful_install()
        first = self.backup
        self.backup = self.target.parent / '.obs-remote-studio-backup-test2'
        self.source.write_bytes(b'newer candidate')
        self.assertNotEqual(self.install(expected='0'*64).returncode, 0)
        self.assertEqual((first / 'previous.bin').read_bytes(), self.old)
        self.assertEqual(self.target.read_bytes(), self.new)
        self.assertEqual(self.run_helper('--rollback-offline', self.target, '--latest', '--obs-closed').returncode, 0)

    def test_unknown_backup_contents_preserved(self):
        self.successful_install()
        first = self.backup
        unrelated = first / 'user-file.txt'
        unrelated.write_bytes(b'do not delete')
        self.backup = self.target.parent / '.obs-remote-studio-backup-test2'
        self.source.write_bytes(b'newer candidate')
        result = self.install(expected=digest(b'newer candidate'))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('CLEANUP=WARNING', result.stdout)
        self.assertEqual(unrelated.read_bytes(), b'do not delete')
        self.assertEqual((first / 'previous.bin').read_bytes(), self.old)

    def test_latest_skips_corrupt_newer_backup(self):
        self.successful_install()
        invalid = self.target.parent / '.obs-remote-studio-backup-invalid'
        invalid.mkdir()
        (invalid / 'transaction.txt').write_bytes((self.backup / 'transaction.txt').read_bytes())
        (invalid / 'previous.bin').write_bytes(b'corrupt')
        result = self.run_helper('--rollback-offline', self.target, '--latest', '--obs-closed')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.target.read_bytes(), self.old)
        self.assertTrue(invalid.exists())

    def test_latest_without_backup_refused(self):
        result = self.run_helper('--rollback-offline', self.target, '--latest', '--obs-closed')
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(self.target.read_bytes(), self.old)
        self.assertFalse(self.lock.exists())

    def test_cleanup_refuses_symlink_backup(self):
        self.successful_install()
        first = self.backup
        outside = self.root / 'outside'
        first.rename(outside)
        try:
            first.symlink_to(outside, target_is_directory=True)
        except OSError as e:
            self.skipTest(str(e))
        self.backup = self.target.parent / '.obs-remote-studio-backup-test2'
        self.source.write_bytes(b'newer candidate')
        result = self.install(expected=digest(b'newer candidate'))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue(first.is_symlink())
        self.assertEqual((outside / 'previous.bin').read_bytes(), self.old)
