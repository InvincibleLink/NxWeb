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
    def test_texture_slots_are_driver_word_offsets_not_binding_ranks(self):
        self.assertEqual(shader.texture_slot((0x20 + 8 * 5) // 4, 2), 5)
        self.assertEqual(shader.texture_slot(0x30000000 | ((0x168 + 8 * 7) // 4), 2), 7)
        self.assertIsNone(shader.texture_slot((0x20 + 8 * 5) // 4, 3))
        self.assertIsNone(shader.texture_slot(1, 2))
        r = shader.reflect_cbuf_slots([{"binding": 1, "old_binding": 8, "kind": "image"}],
          {"textures": [{"binding": 8, "handle": (0x20 + 8 * 5) // 4,
                         "cbuf_slot": 2, "type": 1}]})[0]
        self.assertEqual(r["texture_slot"], 5)
        self.assertEqual(r["binding"], 1)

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

    def test_c1_segment_is_extracted_and_refreshed_from_inventory(self):
        import struct
        control = bytearray(0x800)
        code = bytes((i * 7) & 0xff for i in range(512))
        struct.pack_into("<II", control, 0x700, 64, 320)
        self.assertEqual(shader.shader_c1(bytes(control), code), code[64:320])
        manifest = {"schema": 1, "shaders": {"synthetic": {"resources": []}}}
        meta = {"shaders": {"synthetic": ["ps", "source", 0, len(control),
                                          len(control), len(code)]}}
        blob = bytes(control) + code
        self.assertEqual(shader.refresh_c1(manifest, meta, blob), 1)
        self.assertEqual(manifest["shaders"]["synthetic"]["c1"], code[64:320].hex())
        self.assertEqual(shader.refresh_c1(manifest, meta, blob), 0)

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
