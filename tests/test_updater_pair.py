"""Matched plugin/helper replacement; all installed files here are dummy fixtures."""
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
import zipfile


def digest(data):
    return hashlib.sha256(data).hexdigest()


class UpdaterPair(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.helper = Path(os.environ['ORS_UPDATER']).resolve()

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.plugin = self.root / 'obs-remote-studio'
        self.name = 'obs-remote-studio.dll' if os.name == 'nt' else 'obs-remote-studio.so'
        self.helper_name = 'obs-remote-studio-updater.exe' if os.name == 'nt' else 'obs-remote-studio-updater'
        parent = self.plugin if os.name == 'nt' else self.plugin / 'bin' / '64bit'
        parent.mkdir(parents=True)
        self.target = parent / self.name
        self.installed_helper = self.plugin / 'updater' / self.helper_name
        self.installed_helper.parent.mkdir()
        self.old = b'old plugin\0' * 100
        self.old_helper = b'old helper\0' * 100
        self.new = b'new plugin\0' * 100
        self.new_helper = b'new helper\0' * 100
        self.target.write_bytes(self.old)
        self.installed_helper.write_bytes(self.old_helper)
        if os.name != 'nt':
            self.installed_helper.chmod(0o755)
        self.zip = self.root / 'package.zip'
        self.lock = parent / '.obs-remote-studio-update-lock'
        self.settings = self.root / 'settings.conf'
        self.settings.write_bytes(b'preserve settings')
        self.addCleanup(lambda: self.assertEqual(self.settings.read_bytes(), b'preserve settings'))

    def package(self, plugin=None, helper=None, omit_helper=False):
        member = ('obs-remote-studio/' if os.name == 'nt' else 'bin/64bit/') + self.name
        with zipfile.ZipFile(self.zip, 'w', compression=zipfile.ZIP_DEFLATED) as z:
            z.writestr(member, self.new if plugin is None else plugin)
            if not omit_helper:
                z.writestr('updater/' + self.helper_name, self.new_helper if helper is None else helper)

    def run_pair(self, checksum=None, confirm=True, env=None):
        args = [str(self.helper), '--install-release-offline', str(self.zip),
                checksum or digest(self.zip.read_bytes()), str(self.target)]
        if confirm:
            args.append('--obs-closed')
        return subprocess.run(args, capture_output=True, text=True, timeout=15, env=env)

    def assert_original(self):
        self.assertEqual(self.target.read_bytes(), self.old)
        self.assertEqual(self.installed_helper.read_bytes(), self.old_helper)

    def assert_installed(self, plugin=None, helper=None):
        self.assertEqual(self.target.read_bytes(), self.new if plugin is None else plugin)
        self.assertEqual(self.installed_helper.read_bytes(), self.new_helper if helper is None else helper)
        self.assertFalse(self.lock.exists())

    def test_pair_upgrade_and_downgrade(self):
        self.package()
        r = self.run_pair(); self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn('RESULT=SUCCESS', r.stdout)
        self.assert_installed()
        if os.name != 'nt':
            self.assertEqual(self.installed_helper.stat().st_mode & 0o777, 0o755)
        self.package(self.old, self.old_helper)
        r = self.run_pair(); self.assertEqual(r.returncode, 0, r.stderr)
        self.assert_original(); self.assertFalse(self.lock.exists())

    def test_pair_helper_only_change(self):
        self.package(plugin=self.old)
        r = self.run_pair(); self.assertEqual(r.returncode, 0, r.stderr)
        self.assert_installed(plugin=self.old)

    def test_pair_identical(self):
        self.package(self.old, self.old_helper)
        r = self.run_pair(); self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn('already installed', r.stdout)
        self.assert_original(); self.assertFalse(self.lock.exists())

    def test_pair_bad_digest(self):
        self.package()
        self.assertNotEqual(self.run_pair('0' * 64).returncode, 0)
        self.assert_original(); self.assertFalse(self.lock.exists())

    def test_pair_missing_helper(self):
        self.package(omit_helper=True)
        self.assertNotEqual(self.run_pair().returncode, 0)
        self.assert_original(); self.assertFalse(self.lock.exists())

    def test_pair_existing_lock(self):
        self.package(); self.lock.mkdir(); (self.lock / 'keep').write_bytes(b'recovery')
        self.assertNotEqual(self.run_pair().returncode, 0)
        self.assert_original(); self.assertEqual((self.lock / 'keep').read_bytes(), b'recovery')

    def test_pair_confirmation_required(self):
        self.package()
        self.assertNotEqual(self.run_pair(confirm=False).returncode, 0)
        self.assert_original(); self.assertFalse(self.lock.exists())

    def test_pair_second_replacement_fails_and_restores_helper(self):
        self.package()
        if os.name == 'nt':
            # Hold the dummy plugin open without FILE_SHARE_DELETE so MoveFileExW fails.
            import ctypes
            from ctypes import wintypes
            k = ctypes.WinDLL('kernel32', use_last_error=True)
            k.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD,
                                     wintypes.LPVOID, wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
            k.CreateFileW.restype = wintypes.HANDLE
            k.CloseHandle.argtypes = [wintypes.HANDLE]
            handle = k.CreateFileW(str(self.target), 0x80000000, 3, None, 3, 0x80, None)
            self.assertNotEqual(handle, ctypes.c_void_p(-1).value)
            try:
                r = self.run_pair()
            finally:
                k.CloseHandle(handle)
        else:
            # Test-only syscall failure injection, not a feature in the updater.
            c = self.root / 'fail.c'; lib = self.root / 'fail.so'
            c.write_text('''#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <string.h>
int rename(const char *from, const char *to) {
    if (strstr(from, "/release/obs-remote-studio.so")) { errno=EACCES; return -1; }
    int (*real)(const char*,const char*)=dlsym(RTLD_NEXT,"rename");
    return real(from,to);
}
''')
            subprocess.run(['cc', '-shared', '-fPIC', str(c), '-o', str(lib), '-ldl'], check=True, capture_output=True)
            r = self.run_pair(env=dict(os.environ, LD_PRELOAD=str(lib)))
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertNotIn('RESULT=SUCCESS', r.stdout)
        self.assertIn('Windows replacement failed' if os.name == 'nt' else 'rename', r.stderr)
        self.assert_original(); self.assertFalse(self.lock.exists(), r.stderr)

    @unittest.skipIf(os.name == 'nt', 'Linux syscall fault injection')
    def test_pair_failed_recovery_retains_originals_and_lock(self):
        self.package()
        c = self.root / 'fail.c'; lib = self.root / 'fail.so'
        c.write_text('''#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <string.h>
int rename(const char *from, const char *to) {
    if (strstr(from, "/release/obs-remote-studio.so") || strstr(from, ".restore")) {
        errno=EACCES; return -1;
    }
    int (*real)(const char*,const char*)=dlsym(RTLD_NEXT,"rename");
    return real(from,to);
}
''')
        subprocess.run(['cc', '-shared', '-fPIC', str(c), '-o', str(lib), '-ldl'], check=True, capture_output=True)
        r = self.run_pair(env=dict(os.environ, LD_PRELOAD=str(lib)))
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('recovery is incomplete', r.stderr)
        self.assertEqual(self.target.read_bytes(), self.old)
        self.assertEqual(self.installed_helper.read_bytes(), self.new_helper)
        self.assertEqual((self.lock / 'previous-plugin.bin').read_bytes(), self.old)
        self.assertEqual((self.lock / 'previous-helper.bin').read_bytes(), self.old_helper)
        self.assertTrue((self.lock / 'pair-transaction.txt').is_file())
        self.assertNotEqual(self.run_pair().returncode, 0)
