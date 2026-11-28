import json
from pathlib import Path
import subprocess
import tempfile
import unittest


class NvnViewTests(unittest.TestCase):
    def test_copied_cube_faces_keep_mip_layer_format_and_swizzle(self):
        root = Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / 'view-test'
            subprocess.run(['clang', '-std=c11', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-I', str(root / 'runtime/include'),
                            str(root / 'tests/runtime/nvn_view_fixture.c'), '-o', str(binary)],
                           check=True, capture_output=True, text=True)
            result = subprocess.run([str(binary)], check=True, capture_output=True, text=True)
            self.assertEqual(json.loads(result.stdout),
                             [[2, 1, face, 1, 0x3f, 8, 0x2345] for face in range(6)])
