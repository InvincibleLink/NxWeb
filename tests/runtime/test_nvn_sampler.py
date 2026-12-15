import json
from pathlib import Path
import subprocess
import tempfile
import unittest


class NvnSamplerTests(unittest.TestCase):
    def test_copied_builder_and_initialized_sampler_own_their_state(self):
        root = Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder)/'sampler-test'
            subprocess.run(['clang','-std=c11','-O1','-fsanitize=address,undefined',
                            # Link the real watch callbacks used by NVN and
                            # mem.c. Discard unrelated browser-only SDK code.
                            '-ffunction-sections','-fdata-sections','-Wl,-dead_strip',
                            str(root/'runtime/src/overrides.c'),str(root/'tests/runtime/nvn_host.c'),
                            '-I',str(root/'runtime/include'),str(root/'tests/runtime/nvn_sampler_fixture.c'),
                            str(root/'runtime/src/mem.c'),str(root/'runtime/src/sha256.c'),
                            str(root/'tests/differential/host_support.c'),'-o',str(binary)],
                           capture_output=True,text=True,check=True)
            result = subprocess.run([str(binary)],capture_output=True,text=True,timeout=20)
            self.assertEqual(result.returncode,0,result.stderr)
            self.assertEqual(json.loads(result.stdout),{'copiedBuilder':True,'lod':[2,3],'device':True,'getters':True})
