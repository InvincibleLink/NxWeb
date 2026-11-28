"""Synthetic reflection regressions; no shader corpus or translator required."""
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


TOOL = Path(__file__).resolve().parents[2] / "tools/shader/translate_wgsl.py"
spec = importlib.util.spec_from_file_location("translate_wgsl", TOOL)
shader = importlib.util.module_from_spec(spec)
spec.loader.exec_module(shader)


class CbufReflectionTests(unittest.TestCase):
    def test_sparse_banks_survive_binding_renumbering(self):
        resources = [
            {"binding": 0, "old_binding": 0, "kind": "other"},  # support buffer
            {"binding": 2, "old_binding": 9, "kind": "other"},
            {"binding": 4, "old_binding": 3, "kind": "other"},
            {"binding": 5, "old_binding": 9, "kind": "sampler"},
        ]
        res = {"cbufs": [{"binding": 9, "slot": 5}, {"binding": 3, "slot": 1}]}
        mapped = shader.reflect_cbuf_slots(resources, res)
        self.assertNotIn("cbuf_slot", mapped[0])
        self.assertEqual(mapped[1]["cbuf_slot"], 5)
        self.assertEqual(mapped[2]["cbuf_slot"], 1)
        self.assertNotIn("cbuf_slot", mapped[3])
        self.assertNotIn("cbuf_slot", resources[1])

    def test_refresh_existing_cache_without_inventory_or_translator(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            manifest = {"schema": 1, "shaders": {"synthetic": {
                "res": "synthetic.res.json", "wgsl": "synthetic.wgsl",
                "resources": [{"binding": 1, "old_binding": 7, "kind": "other"}],
            }}}
            path = folder / "manifest.json"
            path.write_text(json.dumps(manifest))
            (folder / "synthetic.res.json").write_text(json.dumps({
                "cbufs": [{"binding": 7, "slot": 3}],
            }))
            command = [sys.executable, str(TOOL), "--out", tmp, "--refresh-reflection",
                       "--inventory", str(folder / "absent"),
                       "--translator", str(folder / "absent-translator")]
            subprocess.run(command, check=True, capture_output=True, text=True)
            upgraded = path.read_text()
            self.assertEqual(json.loads(upgraded)["shaders"]["synthetic"]
                             ["resources"][0]["cbuf_slot"], 3)
            subprocess.run(command, check=True, capture_output=True, text=True)
            self.assertEqual(path.read_text(), upgraded)


if __name__ == "__main__":
    unittest.main()
