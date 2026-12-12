import json
from pathlib import Path
import subprocess
import tempfile
import unittest


class WriteTraceTests(unittest.TestCase):
    # Exercise actual lifted-store and exclusive helpers with ASan/UBSan.
    # This verifies opt-in provenance, not a model of the memory operations.
    # Dead stripping removes unrelated SDK imports from the native fixture.
    # The fixture retains one cell while another receives 10,000 writes.
    # A global log quota would lose the later partial-pointer mutation.
    # Alias and SIMD checks use actual guest memory translation helpers.
    def test_cell_history_survives_publications_and_tracks_aliases_and_bulk_writes(self):
        root = Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder) / 'write-trace-test'
            subprocess.run([
                'clang', '-std=c11', '-O1', '-fsanitize=address,undefined',
                '-ffunction-sections', '-fdata-sections', '-Wl,-dead_strip',
                '-I', str(root / 'runtime/include'),
                str(root / 'tests/runtime/write_trace_fixture.c'),
                str(root / 'runtime/src/mem.c'),
                str(root / 'tests/differential/host_support.c'),
                '-lm', '-o', str(binary),
            ], capture_output=True, text=True, check=True)
            # A fixed bound catches a broken diagnostic lock without hanging.
            # Any sanitizer failure or changed guest value fails the fixture.
            result = subprocess.run([str(binary)], capture_output=True,
                                    text=True, timeout=20)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(json.loads(result.stdout)['publishes'], 10000)
            # History must preserve both the byte mutation and original alias.
            # Failed CAS has no event, while successful CAS and bulk writes do.
            # Snapshot values include untouched bytes surrounding the mutation.
            # Event kind separates store intent from completed atomic/host writes.
            # Checking the failed CAS PC prevents reporting a writer that lost.
            self.assertIn('snapshot_u64=0x1234567801', result.stderr)
            self.assertIn('va=0xf0000002', result.stderr)
            # Spill bytes must describe the writer frame captured at the hook.
            self.assertIn('sp_va=0x9000 stack_off_u32=0x3c stack_word_u32=0x7', result.stderr)
            self.assertIn('snapshot_u64=0xaaaa', result.stderr)
            self.assertIn('snapshot_u64=0xbbbb', result.stderr)
            self.assertIn('kind_u32=1 pc_va=0x1150', result.stderr)
            self.assertNotIn('pc_va=0x1140', result.stderr)
            self.assertIn('snapshot_u64=0x5a5a5a5a5a5a5a5a kind_u32=2', result.stderr)
