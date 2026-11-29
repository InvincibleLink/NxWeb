"""Exercise build-script cache selection without game assets or a real compiler."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


class BuildCacheTests(unittest.TestCase):
    def test_optimization_toolchain_and_headers_select_valid_objects(self):
        source = Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            for directory in ['tools/lifter','.venv/bin','bin','runtime/include',
                              'data/botw160/raw','data/botw160/native-reference/build-game-data-botw160']:
                (root/directory).mkdir(parents=True)
            shutil.copyfile(source/'tools/build-botw-wasm.sh',root/'tools/build-botw-wasm.sh')
            (root/'.venv/bin/python').symlink_to(sys.executable)
            (root/'tools/env.sh').write_text('export PATH="$PWD/bin:$PATH"\n')
            for name in ['extract_pack_overlay.py','make_romfs_index.py']:
                (root/'tools'/name).write_text('pass\n')
            for module in ['main','sdk','subsdk0']:
                (root/'data/botw160/raw'/f'{module}.img').write_bytes(b'fixture')
            (root/'data/botw160/native-reference/build-game-data-botw160/runtime-tables.bin').write_bytes(b'fixture')
            for name in ['cpu.h','nx_ops.h','nx_fp.h']:
                (root/'runtime/include'/name).write_text('// fixture\n')
            (root/'tools/lifter/probes.json').write_text('{}\n')
            (root/'tools/lifter/lift_nso.py').write_text('''
from pathlib import Path
import sys
p=Path(sys.argv[sys.argv.index('--out-dir')+1]);p.mkdir(parents=True,exist_ok=True)
(p/'manifest.json').write_text('{}');(p/'part_0000.c').write_text('void fixture(void){}')
''')
            (root/'tools/lifter/make_dispatch.py').write_text('''
from pathlib import Path
import sys
Path(sys.argv[sys.argv.index('--out')+1]).write_text('void dispatch(void){}')
''')
            compiler = root/'bin/emcc'
            compiler.write_text(f'#!{sys.executable}\n'+'''
import json,os,sys
from pathlib import Path
if '--version' in sys.argv:
 print('fixture compiler '+os.environ.get('FIXTURE_COMPILER_VERSION','1'));sys.exit(0)
with open(os.environ['FIXTURE_COMPILER_LOG'],'a') as f:f.write(json.dumps(sys.argv[1:])+'\\n')
p=Path(sys.argv[sys.argv.index('-o')+1]);p.parent.mkdir(parents=True,exist_ok=True)
p.write_text('fixture output')
''')
            compiler.chmod(0o755)
            log = root/'compiler.jsonl'
            env = {**os.environ,'EM_CACHE':str(root/'compiler-cache'),'EMCC_CFLAGS':'',
                   'FIXTURE_COMPILER_LOG':str(log),'JOBS':'2'}

            def build(opt, version='1'):
                previous = log.read_text().splitlines() if log.exists() else []
                result = subprocess.run(['bash','tools/build-botw-wasm.sh'],cwd=root,
                                        env={**env,'OPT':opt,'FIXTURE_COMPILER_VERSION':version},
                                        capture_output=True,text=True,timeout=30)
                self.assertEqual(result.returncode,0,result.stderr+'\n'+result.stdout)
                calls = [json.loads(line) for line in log.read_text().splitlines()[len(previous):]]
                return [args for args in calls if '-c' in args]

            first = build('-O0')
            self.assertEqual(len(first),3)
            first_paths = [args[args.index('-o')+1] for args in first]
            optimized = build('-O1')
            self.assertEqual(len(optimized),3,'an optimization change must rebuild all parts')
            self.assertTrue(all('-O1' in args for args in optimized))
            self.assertTrue(set(first_paths).isdisjoint(args[args.index('-o')+1] for args in optimized))
            self.assertTrue(all((root/path).exists() for path in first_paths),'preserve prior objects')
            self.assertEqual(build('-O0'),[],'switching back must reuse the matching cache')
            self.assertEqual(len(build('-O1','2')),3,'a compiler change must rebuild all parts')
            (root/'runtime/include/cpu.h').write_text('// updated header\n')
            self.assertEqual(len(build('-O1','2')),3,'changed shared headers must invalidate objects')
            (root/'runtime/include/cpu.h').write_text('// fixture\n')
            self.assertEqual(build('-O0'),[],'restored header contents must reuse the original objects')
