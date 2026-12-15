import json
from pathlib import Path
import subprocess
import tempfile
import unittest


class NvnUniformUpdateTests(unittest.TestCase):
    def test_update_length_and_buffer_guards(self):
        root = Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder)/'uniform-update-test'
            subprocess.run(['clang','-std=c11','-O1','-fsanitize=address,undefined',
                            # Link the real watch callbacks used by NVN and
                            # mem.c. Discard unrelated browser-only SDK code.
                            '-ffunction-sections','-fdata-sections','-Wl,-dead_strip',
                            str(root/'runtime/src/overrides.c'),str(root/'tests/runtime/nvn_host.c'),
                            '-I',str(root/'runtime/include'),str(root/'tests/runtime/nvn_uniform_update_fixture.c'),
                            str(root/'runtime/src/mem.c'),str(root/'runtime/src/sha256.c'),
                            str(root/'tests/differential/host_support.c'),'-o',str(binary)],
                           capture_output=True,text=True,check=True)
            result = subprocess.run([str(binary)],capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stderr)
            self.assertEqual(json.loads(result.stdout),{'bytes':16,'bufferBytes':512,'guards':True})
