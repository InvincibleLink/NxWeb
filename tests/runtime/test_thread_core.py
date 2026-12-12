import json
from pathlib import Path
import subprocess
import tempfile
import unittest


class ThreadCoreTests(unittest.TestCase):
    # Test the policy called by CreateThread and the two affinity SVCs.
    # These are guest core ids; no assertion depends on host CPU placement.
    # Sanitizers cover shifts and mask handling for invalid/special ids.
    def test_affinity_masks_special_ids_and_failed_update_preservation(self):
        root = Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder) / 'thread-core-test'
            subprocess.run([
                'clang', '-std=c11', '-O1', '-fsanitize=address,undefined',
                str(root / 'tests/runtime/thread_core_fixture.c'),
                str(root / 'runtime/src/thread_core.c'), '-o', str(binary),
            ], capture_output=True, text=True, check=True)
            # Bad ids and masks must return real errors without changing state.
            # Normal cores start pinned; DontCare may retain an allowed core.
            # NoUpdate and UseProcessValue have distinct mask semantics.
            # Compare every field after failures, rather than just the Result.
            # Creation and mask changes use different accepted sentinel sets.
            result = subprocess.run([str(binary)], capture_output=True,
                                    text=True, timeout=20)
            # The fixture asserts every returned core as well as its mask.
            # Its bounded run cannot spin indefinitely on a malformed request.
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(json.loads(result.stdout), {
                'createIds': 8, 'invalidMasks': 6, 'specialIds': 3, 'atomicUpdates': True,
            })
