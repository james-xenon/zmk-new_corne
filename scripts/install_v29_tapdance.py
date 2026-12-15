"""V29: exact-source, additive Tap Dance interval extension."""
from pathlib import Path
import hashlib,json,subprocess
ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/'dya/v29/tapdance'
def digest(data):
    return hashlib.sha256(data.replace(b"\\r\\n",b"\\n")).hexdigest()
def extend_tapdance_plan(base,role,edits):
    if role!='left': return
    module=base/'modules/zmk-feature-runtime-tapdance'
    spec=json.loads((SRC/'manifest.json').read_text())
    revision=subprocess.check_output(['git','-c','safe.directory='+str(module.resolve()),'-C',str(module),'rev-parse','HEAD'],text=True).strip()
    if revision!=spec['commit']:raise RuntimeError('V29 unexpected Tap Dance revision: '+revision)
    for rel,hashes in spec['files'].items():
        p=module/rel
        data=edits[p] if p in edits else p.read_bytes()
        if digest(data)!=hashes['before']:raise RuntimeError('V29 unexpected Tap Dance source: '+rel)
        replacement=(SRC/rel).read_bytes().replace(b"\\r\\n",b"\\n")
        if digest(replacement)!=hashes['after']:raise RuntimeError('V29 damaged Tap Dance patch: '+rel)
        edits[p]=replacement
