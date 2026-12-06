import json
from pathlib import Path
import subprocess
import tempfile
import unittest


class GuestLayoutTests(unittest.TestCase):
    def test_tls_slots_preserve_heap_and_each_other_across_reuse(self):
        root = Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder) / 'guest-layout-test'
            subprocess.run([
                'clang', '-std=c11', '-O1', '-fsanitize=address,undefined',
                '-I', str(root / 'runtime/include'),
                str(root / 'tests/runtime/guest_layout_fixture.c'), '-o', str(binary),
            ], capture_output=True, text=True, check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=20)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(json.loads(result.stdout), {
                'slots': 513, 'reuses': 10000, 'heapPreserved': True,
            })
