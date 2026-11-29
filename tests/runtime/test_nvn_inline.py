import json
from pathlib import Path
import subprocess
import tempfile
import unittest


class NvnInlineTests(unittest.TestCase):
    def test_draw_versions_share_unchanged_pages_and_survive_finalize(self):
        root = Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder)/'inline-test'
            subprocess.run(['clang','-std=c11','-O1','-fsanitize=address,undefined',
                            '-I',str(root/'runtime/include'),str(root/'tests/runtime/nvn_inline_fixture.c'),
                            str(root/'runtime/src/mem.c'),str(root/'runtime/src/sha256.c'),
                            str(root/'tests/differential/host_support.c'),'-o',str(binary)],
                           capture_output=True,text=True,check=True)
            result = subprocess.run([str(binary)],capture_output=True,text=True,timeout=20)
            self.assertEqual(result.returncode,0,result.stderr)
            self.assertEqual(json.loads(result.stdout),{'versions':2,'sharedPages':True,'subrange':True,'wrap':True})
