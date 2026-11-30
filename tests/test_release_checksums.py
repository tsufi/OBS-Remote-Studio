"""Exercise the real upload shell script with a local mock curl (no network)."""
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

SCRIPT = Path(__file__).resolve().parents[1] / 'ci' / 'upload-release.sh'

class ReleaseChecksums(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        (self.root / 'dist').mkdir()
        (self.root / 'bin').mkdir()
        mock = self.root / 'bin' / 'curl'
        mock.write_text('''#!/usr/bin/env bash
set -eu
printf '%s\\n' "${@: -1}" >> "$UPLOAD_LOG"
[[ "${FAIL_PACKAGE:-0}" != 1 || "${@: -1}" != *.zip ]]
''')
        mock.chmod(0o755)
        self.env = dict(os.environ, PATH=str(mock.parent)+os.pathsep+os.environ['PATH'],
                        API_URL='http://localhost/api/v1', REPOSITORY='owner/repo',
                        RELEASE_ID='123', RELEASE_TAG='v0.5.0-alpha.4',
                        RELEASE_TOKEN='test-only', UPLOAD_LOG=str(self.root/'uploads'))
        self.env.pop('FAIL_PACKAGE', None)

    def run_upload(self, platform, data=b'test archive bytes', fail=False):
        name = f'obs-remote-studio-v0.5.0-alpha.4-{platform}-x64.zip'
        package = self.root / 'dist' / name
        if data is not None:
            package.write_bytes(data)
        result = subprocess.run(['bash', str(SCRIPT)], cwd=self.root,
                                env=dict(self.env, PLATFORM=platform, FAIL_PACKAGE=str(int(fail))),
                                capture_output=True, text=True)
        return result, package

    def test_all_platforms(self):
        for platform in ('cachyos', 'ubuntu', 'windows'):
            with self.subTest(platform=platform):
                result, package = self.run_upload(platform)
                self.assertEqual(result.returncode, 0, result.stderr)
                expected = hashlib.sha256(package.read_bytes()).hexdigest() + '  ' + package.name + '\n'
                self.assertEqual(Path(str(package)+'.sha256').read_text(), expected)
                urls = (self.root/'uploads').read_text().splitlines()
                self.assertTrue(urls[-2].endswith('?name='+package.name))
                self.assertTrue(urls[-1].endswith('?name='+package.name+'.sha256'))

    def test_missing_package_no_upload(self):
        result, _ = self.run_upload('windows', None)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse((self.root/'uploads').exists())

    def test_failed_package_no_checksum_upload(self):
        result, _ = self.run_upload('ubuntu', fail=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(len((self.root/'uploads').read_text().splitlines()), 1)

    def test_invalid_platform_no_upload(self):
        result, _ = self.run_upload('unsupported')
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse((self.root/'uploads').exists())

if __name__ == '__main__':
    unittest.main()
