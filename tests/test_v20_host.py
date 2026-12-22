#!/usr/bin/env python3
"""Corne V20 integration and CI regression checks, not an ARM build."""
import hashlib
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path
import yaml

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/"scripts"))
import install_v18 as install

# Frozen current output fingerprints. V27 intentionally changes only RGB
# and widget persistence; other outputs retain their V18.5 fingerprints.
# The historical V18.5 digests remain in firmware/sources.json.
EXPECTED = {
    "patches/activity_v8.c": "09d52a95a16f001e24c9ed4b944669d12f64be3b6c2b34da0300bc74a89d13e8",
    "patches/behavior_ws2812_activity_sync_v8.c": "2e3d7ffe90aa93e02d0b67dc5acd78aef3f0397768ec265cc0f518b7c977f29c",
    "patches/ws2812_widget.c": "362e52ee42cab35ff48a71c3bbccaf4a0272d238f5b4df9a47504272496f912b",
    "patches/rgb_underglow.c": "80d600465775400cce123663d610113aa7184af39e7b1c3772504c9804f02830",
    "dya/v18/corne_v18_activity.inc": "0201ad0c119cb55d4c9c17c79f83bcd460f577c3bb5374e1a1cf9d7de2e283e6",
    "dya/v18/corne_v18_limits.h": "1adc5e68d84db7e97e8d2d3820174ef86283c698395388ec1e1ab24298550406",
}
RIGHT_WIDGET = "9f48c5f91086566c24e7667a6d105b32a25f44c68bd55a3ac4b00f92b24837ff"
V15_ACTIVITY = "58965126689f100e031c3483779dfc67b4e0d57d708d9fffe25c374f7c0f262a"
REVISION = "0123456789abcdef0123456789abcdef01234567"

def digest(data):
    return hashlib.sha256(data.replace(b"\r\n", b"\n")).hexdigest()

def source_equivalence():
    for name, expected in EXPECTED.items():
        assert digest((ROOT/name).read_bytes()) == expected, name
    assert digest((ROOT/"tests/fixtures/v20/v15_activity.c").read_bytes()) == V15_ACTIVITY
    spec=json.loads((ROOT/"firmware/sources.json").read_text())
    for name,row in spec.items():
        final=b"".join((ROOT/part).read_bytes() for part in row["parts"])
        assert final==(ROOT/name).read_bytes(), name
        assert digest(final)==EXPECTED[name]
    # V18.5 inserted two lines only on left. V20 uses the final left file
    # for both, so prove that the only difference is compiled out on right.
    widget=(ROOT/"patches/ws2812_widget.c").read_bytes().replace(b"\r\n",b"\n")
    old=b"void corne_right_layers_resync(void);\nvoid corne_right_layers_resync(void) {"
    new=b"void corne_v18_schedule_sync(void);\n"+old+b"\n    corne_v18_schedule_sync();"
    assert widget.count(new)==1
    assert digest(widget.replace(new,old,1))==RIGHT_WIDGET
    guard="#if IS_ENABLED(CONFIG_ZMK_SPLIT) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)"
    stack=[]
    seen=[]
    for line in widget.decode().splitlines():
        if re.match(r"\s*#\s*(if|ifdef|ifndef)\b",line):
            stack.append(line.strip())
        elif re.match(r"\s*#\s*(else|elif)\b",line):
            assert stack
            stack[-1]=line.strip()
        elif re.match(r"\s*#\s*endif\b",line):
            assert stack
            stack.pop()
        if "corne_v18_schedule_sync" in line:
            seen.append(tuple(stack))
    assert not stack
    assert len(seen)==2 and all(guard in s for s in seen),seen
    # Actually preprocess the exact central-only hook with both role values.
    stub="#define IS_ENABLED(x) (x)\n#define CONFIG_ZMK_SPLIT 1\n"
    hook=guard+"\n"+new.decode()+"\n}\n#endif\n"
    for central in (0,1):
        result=subprocess.run(["cc","-E","-P","-x","c","-"],input=
            stub+f"#define CONFIG_ZMK_SPLIT_ROLE_CENTRAL {central}\n"+hook,
            text=True,capture_output=True,check=True).stdout
        assert ("corne_v18_schedule_sync" in result)==bool(central)
    print("PASS: current composed source equality; right widget hook excluded by actual central guard")

def installer_checks():
    with tempfile.TemporaryDirectory() as td:
        base=Path(td)/"base"; audit=Path(td)/"audit"
        power=install.power_sources(base)
        for p,data in power.items():
            p.parent.mkdir(parents=True,exist_ok=True)
            p.write_bytes(data)
        # Exact active files are checked in-place, not regenerated.
        for role in (False,True):
            install.verify(base,role)
        before={p:p.read_bytes() for p in power}
        install.install(base,audit,False,revision=REVISION)
        assert json.loads((audit/"v18-source-changes.json").read_text())==[]
        report=json.loads((audit/"v20-integrated-sources.json").read_text())
        assert report["role"]=="right" and report["config_revision"]==REVISION
        assert report["sources"]=={str(p.relative_to(base)):hashlib.sha256(b).hexdigest()
                                   for p,b in before.items()}
        assert all(p.read_bytes()==data for p,data in before.items())
        damaged=base/"zmk/app/src/activity.c"
        damaged.write_bytes(before[damaged]+b"\n/* damaged */\n")
        try:
            install.install(base,audit,False,revision=REVISION)
        except RuntimeError as exc:
            assert "V20 integrated power source mismatch" in str(exc)
        else:
            raise AssertionError("Changed activity source accepted")
        assert damaged.read_bytes()!=before[damaged]  # no silent rewrite
        assert all(p.read_bytes()==b for p,b in before.items() if p!=damaged)
        damaged.unlink()
        try:
            install.verify(base,True)
        except RuntimeError as exc:
            assert "V20 integrated power source mismatch" in str(exc)
        else:
            raise AssertionError("Missing activity source accepted")
    assert install.version_header(REVISION)==(
        b'#pragma once\n#define CORNE_CONFIG_VERSION "Corne V39.2 0123456789ab"\n'
        b'#define CORNE_MODULE_VERSION "Corne V39.2"\n')
    for value in (None,"","not-a-commit","1"*39,"f"*41,'a"*40'):
        try: install.version_header(value)
        except RuntimeError: pass
        else: raise AssertionError("Invalid revision accepted")
    print("PASS: integrated files checked before DYA install; right remains read-only; revision validation")

def container_revision_checks():
    import os
    import shutil
    from unittest.mock import patch

    with tempfile.TemporaryDirectory() as td:
        temp=Path(td)
        checkout=temp/"configuration checkout"
        checkout.mkdir()
        # Only the production inputs needed by the actual installer CLI.
        for directory in ("scripts","dya","patches"):
            shutil.copytree(ROOT/directory,checkout/directory,
                            ignore=shutil.ignore_patterns("__pycache__"))
        global_config=temp/"isolated.gitconfig"
        env={**os.environ,"GIT_CONFIG_NOSYSTEM":"1",
             "GIT_CONFIG_GLOBAL":str(global_config)}
        env.pop("GIT_TEST_ASSUME_DIFFERENT_OWNER",None)
        subprocess.run(["git","init","-q",str(checkout)],env=env,check=True)
        subprocess.run(["git","-C",str(checkout),"-c","user.name=Fixture",
            "-c","user.email=fixture@example.invalid","commit","--allow-empty",
            "-qm","configuration fixture"],env=env,check=True)
        expected=subprocess.check_output(["git","-C",str(checkout),"rev-parse","HEAD"],
                                         env=env,text=True).strip()
        # Exercise Git's own dubious-ownership check rather than mocking its
        # result or disabling its safety check globally.
        env["GIT_TEST_ASSUME_DIFFERENT_OWNER"]="1"
        old=subprocess.run(["git","-C",str(checkout),"rev-parse","HEAD"],
                           env=env,capture_output=True,text=True)
        assert old.returncode!=0 and "dubious ownership" in old.stderr
        with patch.dict(os.environ,env,clear=True):
            assert install.config_revision(checkout)==expected

        base=temp/"base"
        audit=temp/"audit"
        for path,data in install.power_sources(base).items():
            path.parent.mkdir(parents=True,exist_ok=True)
            path.write_bytes(data)
        command=[sys.executable,str(checkout/"scripts/install_v18.py"),
                 "--base",str(base),"--audit",str(audit),"--role","right"]
        subprocess.run(command,env=env,check=True)
        subprocess.run(command+["--verify"],env=env,check=True)
        actual=json.loads((audit/"v20-integrated-sources.json").read_text())
        assert actual["config_revision"]==expected
        assert json.loads((audit/"v18-source-changes.json").read_text())==[]
        # The scoped exception must not modify global Git configuration.
        assert not global_config.exists()
        still_denied=subprocess.run(["git","-C",str(checkout),"rev-parse","HEAD"],
                                     env=env,capture_output=True,text=True)
        assert still_denied.returncode!=0
    print("PASS: real Git dubious-ownership reproduction, scoped revision lookup and production installer CLI")


def workflow_checks():
    workflow=yaml.safe_load((ROOT/".github/workflows/build.yml").read_text())
    assert workflow["name"]=="Build Corne V39.2"
    steps=workflow["jobs"]["build"]["steps"]
    by_name={s["name"]:s for s in steps}
    restore=by_name["Cache west modules"]
    save=by_name["Save clean stock west modules"]
    verify=by_name["Verify clean stock dependencies"]
    west=by_name["West Update"]
    hardware=by_name["Install integrated Corne sources and hardware fixes"]
    dya=by_name["Install DYA runtime features and verify integrated sources"]
    assert restore["uses"]=="actions/cache/restore@v4"
    assert save["uses"]=="actions/cache/save@v4"
    assert restore["with"]==save["with"] and "restore-keys" not in restore["with"]
    assert "v20-clean-stock" in restore["with"]["key"]
    assert steps.index(restore)<steps.index(west)<steps.index(verify)<steps.index(save)<steps.index(hardware)<steps.index(dya)
    assert all("!contains(matrix.shield, 'eyelash_corne_left')" in s["if"] for s in (restore,verify,save))
    assert "steps.west_cache.outputs.cache-hit != 'true'" in save["if"]
    assert restore["continue-on-error"] and save["continue-on-error"]
    assert not next(s for s in steps if s.get("id")=="west_build").get("continue-on-error",False)
    assert by_name["Archive DYA build audit"]["with"]["name"]=="dya-audit-v21"
    assert len(yaml.safe_load((ROOT/"build.yaml").read_text())["include"])==4
    # Run the actual stock-cleanliness shell check on real temporary Git
    # repositories. Verify dirty/untracked states are rejected, not cached.
    import os
    with tempfile.TemporaryDirectory() as td:
        base=Path(td)
        for rel in ("zmk","zephyr","modules/hal/nordic"):
            p=base/rel;p.mkdir(parents=True)
            subprocess.run(["git","init","-q",str(p)],check=True)
            (p/"driver.c").write_text("/* stock */\n")
            subprocess.run(["git","-C",str(p),"add","driver.c"],check=True)
            subprocess.run(["git","-C",str(p),"-c","user.name=Fixture",
                "-c","user.email=fixture@example.invalid","commit","-qm","stock"],check=True)
        def run():
            return subprocess.run(["sh","-e","-c",verify["run"]],
                env={**os.environ,"BASE_DIR":str(base)},capture_output=True,text=True)
        assert run().returncode==0
        f=base/"zephyr/driver.c"
        f.write_text("/* modified */\n")
        assert run().returncode!=0
        f.write_text("/* stock */\n")
        f=base/"zmk/extra.c";f.write_text("/* unexpected source */\n")
        assert run().returncode!=0
        f.unlink()
        assert run().returncode==0
    print("PASS: clean stock cache saved before patches; dirty and untracked sources rejected")

if __name__=="__main__":
    source_equivalence()
    installer_checks()
    container_revision_checks()
    workflow_checks()
