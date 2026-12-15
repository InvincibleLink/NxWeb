import json
from pathlib import Path
import subprocess
import tempfile
import unittest


class NvnWriteTests(unittest.TestCase):
    def test_deferred_write_freezes_descriptor_and_view_before_object_reuse(self):
        root = Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder)/'write-test'
            subprocess.run(['clang','-std=c11','-O1','-fsanitize=address,undefined',
                            # Link the real watch callbacks used by NVN and
                            # mem.c. Discard unrelated browser-only SDK code.
                            '-ffunction-sections','-fdata-sections','-Wl,-dead_strip',
                            str(root/'runtime/src/overrides.c'),str(root/'tests/runtime/nvn_host.c'),
                            '-I',str(root/'runtime/include'),str(root/'tests/runtime/nvn_write_fixture.c'),
                            str(root/'runtime/src/mem.c'),str(root/'runtime/src/sha256.c'),
                            str(root/'tests/differential/host_support.c'),'-o',str(binary)],
                           capture_output=True,text=True,check=True)
            result = subprocess.run([str(binary)],capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stderr)
            self.assertEqual(json.loads(result.stdout),
                             {'size':72,'level':2,'layer':3,'width':64,'published':1})
