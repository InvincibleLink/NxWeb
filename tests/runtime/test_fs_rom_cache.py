import json
from pathlib import Path
import subprocess
import tempfile
import unittest


class FsRomCacheTests(unittest.TestCase):
    def test_host_mount_reads_without_reserving_unused_guest_cache(self):
        root = Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder) / 'rom-cache-test'
            subprocess.run([
                'clang', '-std=c11', '-O1', '-fsanitize=address,undefined',
                '-I', str(root / 'runtime/include'),
                str(root / 'tests/runtime/fs_rom_cache_fixture.c'),
                str(root / 'runtime/src/mem.c'),
                str(root / 'tests/differential/host_support.c'), '-o', str(binary),
            ], capture_output=True, text=True, check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=20)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(json.loads(result.stdout), {
                'cacheBytes': 0, 'read': True, 'missingRejected': True,
            })
