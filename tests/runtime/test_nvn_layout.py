import json
from pathlib import Path
import random
import subprocess
import tempfile
import unittest


class NvnLayoutTests(unittest.TestCase):
    def test_allocator_and_decoder_agree_on_texture_footprints(self):
        root = Path(__file__).resolve().parents[2]
        fields = ['format', 'target', 'width', 'height', 'depth', 'levels', 'samples',
                  'flags', 'stride', 'pkg_block_h']
        def desc(format=0x25, target=1, width=1920, height=1080, depth=1,
                 levels=1, samples=1, flags=0, stride=0, pkg_block_h=0):
            return dict(zip(fields, [format,target,width,height,depth,levels,samples,flags,stride,pkg_block_h]))
        fixtures = [desc(), desc(width=1280,height=720), desc(format=1,target=2,width=32,height=32,depth=32)]
        fixtures += [desc(format=f,width=79,height=53,levels=6) for f in range(0x9d)]
        fixtures += [desc(target=t,width=64,height=32,depth=12,levels=5) for t in range(11)]
        fixtures += [desc(target=t,width=128,height=72,depth=6,samples=s)
                     for t in [5,6] for s in [2,4,8]]
        fixtures += [desc(format=f,width=80,height=17,flags=flags,stride=stride)
                     for f in [0x25,0x44] for flags in [0x10,0x40] for stride in [0,512]]
        fixtures += [desc(target=t,width=320,height=320,depth=12,levels=7,flags=0x200,pkg_block_h=pkg)
                     for t in [1,2,8,9] for pkg in [0,1,4,0x22]]
        rng = random.Random(20261129)
        fixtures += [desc(format=rng.choice([1,0x25,0x3d,0x44,0x79]),
                          width=rng.randrange(1,1025),height=rng.randrange(1,1025),levels=rng.randrange(1,12))
                     for _ in range(32)]
        script = 'import {texLayout} from ' + json.dumps((root/'runtime/web/nvn-texture.js').as_uri()) + ';' + """
          import fs from 'node:fs';
          console.log(JSON.stringify(JSON.parse(fs.readFileSync(0,'utf8')).map(d=>{
            const l=texLayout(d);return [l.size,l.layerSize,l.align,l.bpb];
          })));
        """
        expected = json.loads(subprocess.run(['node','--input-type=module','-e',script],
                              input=json.dumps(fixtures),capture_output=True,text=True,check=True).stdout)
        self.assertEqual(expected[0], [8847360,8847360,512,4])
        self.assertEqual(expected[1], [3932160,3932160,512,4])
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder)/'layout-test'
            subprocess.run(['clang','-std=c11','-Wall','-Wextra','-Werror',
                            '-fsanitize=address,undefined','-I',str(root/'runtime/include'),
                            str(root/'tests/runtime/nvn_layout_fixture.c'),'-o',str(binary)],
                           capture_output=True,text=True,check=True)
            for d, want in zip(fixtures,expected):
                with self.subTest(descriptor=d):
                    got = subprocess.run([str(binary),*[str(d[f]) for f in fields]],
                                         capture_output=True,text=True,check=True)
                    self.assertEqual(json.loads(got.stdout),want)

