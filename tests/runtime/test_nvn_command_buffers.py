import json
from pathlib import Path
import subprocess
import tempfile
import unittest


class NvnCommandBufferTests(unittest.TestCase):
    def test_independent_states_beyond_64_and_finalize_reuse(self):
        root = Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder)/'command-buffers-test'
            subprocess.run(['clang','-std=c11','-O1','-pthread','-fsanitize=address,undefined',
                            # Link the production memory watch helpers. Strip
                            # unused SDK routines from this standalone fixture.
                            '-ffunction-sections','-fdata-sections','-Wl,-dead_strip',
                            str(root/'runtime/src/overrides.c'),str(root/'tests/runtime/nvn_host.c'),
                            '-I',str(root/'runtime/include'),str(root/'tests/runtime/nvn_command_buffers_fixture.c'),
                            str(root/'runtime/src/mem.c'),str(root/'runtime/src/sha256.c'),
                            str(root/'tests/differential/host_support.c'),'-o',str(binary)],
                           capture_output=True,text=True,check=True)
            result = subprocess.run([str(binary)],capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stderr)
            self.assertEqual(json.loads(result.stdout),{'buffers':1024,'threads':4,'reused':True})
