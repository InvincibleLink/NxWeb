import json
from pathlib import Path
import subprocess
import tempfile
import unittest


class TlsLifecycleTests(unittest.TestCase):
    # Compile the real override implementation; a model of the slot table would
    # miss the lifecycle gap between guest page reset and host TLS storage.
    # Dead stripping keeps unrelated HLE imports out of this native fixture.
    # Apple clang matches the local runtime toolchain used by the wasm build.
    # Keep sanitizers enabled for the real table lookup and slot clearing.
    # The native executable needs no game assets or browser process.
    def test_reused_pages_clear_sdk_slots_and_preserve_live_threads(self):
        root = Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder) / 'tls-lifecycle-test'
            subprocess.run([
                'clang', '-std=c11', '-O1', '-fsanitize=address,undefined',
                '-ffunction-sections', '-fdata-sections', '-Wl,-dead_strip',
                '-I', str(root / 'runtime/include'),
                str(root / 'tests/runtime/tls_lifecycle_fixture.c'),
                str(root / 'runtime/src/mem.c'),
                str(root / 'tests/differential/host_support.c'),
                '-lm', '-pthread', '-o', str(binary),
            ], capture_output=True, text=True, check=True)
            # The fixture checks all 256 slots over serial and concurrent reuse.
            # ASan/UBSan failures and incorrect inheritance both fail this test.
            # A live thread's slots must survive every other thread's reset.
            # A stale value or lost live slot makes the executable fail.
            # Bound execution so a broken table lock cannot hang the suite.
            # Keep stderr for sanitizer and bounded lifecycle log evidence.
            result = subprocess.run([str(binary)], capture_output=True,
                                    text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(json.loads(result.stdout), {
                'slots': 256, 'reuses': 2000, 'workers': 4, 'isolation': True,
            })
