#!/usr/bin/env python3
"""Test actual address/byte validation, safe publication and DFU package isolation."""
import contextlib
import io
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/"scripts"))
import package_v22 as p

def image(size):
    return struct.pack("<II", 0x2003FFF0, p.APP_START+9) + b"\xA5"*(size-8)

def uf2(binary):
    count = (len(binary)+255)//256
    return b"".join(
        struct.pack("<8I", p.MAGIC[0], p.MAGIC[1], 0x2000,
                    p.APP_START+256*i, 256, i, count, p.FAMILY)
        + binary[256*i:256*(i+1)].ljust(256, b"\0")
        + b"\0"*220 + struct.pack("<I", p.MAGIC[2])
        for i in range(count))

def change(data, offset, value):
    b = bytearray(data)
    struct.pack_into("<I", b, offset, value)
    return bytes(b)

def mock_package(binary, out, manifest_add=None, extra=None, corrupt=False,
                 corrupt_packet=False):
    p.genpkg(binary, out)
    with zipfile.ZipFile(out) as z:
        members = {n:z.read(n) for n in z.namelist()}
    manifest = json.loads(members["manifest.json"])
    manifest["manifest"].update(manifest_add or {})
    members["manifest.json"] = json.dumps(manifest).encode()
    if corrupt:
        members["corne_application.bin"] += b"x"
    if corrupt_packet:
        members["corne_application.dat"] = members["corne_application.dat"][:-1]+b"x"
    if extra:
        members[extra] = b"x"
    with zipfile.ZipFile(out, "w") as z:
        for n, d in members.items():
            z.writestr(n,d)

class TestPackage(unittest.TestCase):
    def test_legacy_boundary(self):
        for n in (p.LEGACY_END-p.APP_START-1, p.LEGACY_END-p.APP_START,
                  p.LEGACY_END-p.APP_START+1, 606820):
            b=image(n)
            end=p.validate(uf2(b), b)
            self.assertEqual(end<=p.LEGACY_END, n<=p.LEGACY_END-p.APP_START)
        b=image(p.APP_END-p.APP_START)
        self.assertEqual(p.validate(uf2(b),b),p.APP_END)
        b=image(p.APP_END-p.APP_START+1)
        with self.assertRaises(ValueError):
            p.validate(uf2(b),b)

    def test_invalid_blocks(self):
        b=image(1024); u=uf2(b)
        for bad in (u[:-1],u[:-512],u[:512]+u[:512]+u[1024:],
                    change(u,0,0),change(u,8,0x2001),change(u,12,0x25000),
                    change(u,12,0xEC000),change(u,16,252),
                    change(u,20,5),change(u,24,9),change(u,28,0xd663823c),
                    change(u,32,0),change(u,508,0),u+b"\0"*512):
            with self.assertRaises(ValueError):
                p.validate(bad,b)
        self.assertEqual(p.validate(u[512:]+u[:512],b),p.APP_START+1024)
        with self.assertRaises(ValueError):
            p.validate(u,b[:-1]+b"x")

    def test_reset_vectors(self):
        for bad in (change(image(256),0,0),change(image(256),4,p.APP_START+8),
                    change(image(256),4,0xF4001)):
            with self.assertRaises(ValueError):
                p.validate(uf2(bad),bad)

    def test_dfu_packet(self):
        meta, packet = p.init_packet(b"123456789")
        self.assertEqual(meta["firmware_crc16"], 0x29B1)
        self.assertEqual(packet.hex(), "5200ffffffffffff0100b600b129")
        with tempfile.TemporaryDirectory() as td:
            dest = Path(td)/"app.zip"
            data = image(1025)
            p.genpkg(data, dest)
            with zipfile.ZipFile(dest) as z:
                self.assertEqual(z.read("corne_application.bin"), data+b"\\xff"*3)
            p.check_package(dest,data+b"\\xff"*3)
            mock_package(data,dest,corrupt_packet=True)
            with self.assertRaises(ValueError):
                p.check_package(dest,data+b"\\xff"*3)

    def test_publication(self):
        with tempfile.TemporaryDirectory() as td, contextlib.redirect_stdout(io.StringIO()):
            root=Path(td); u=root/"zmk.uf2"; b=root/"zmk.bin"
            def run(size,name,out,generator=p.genpkg):
                data=image(size); b.write_bytes(data);u.write_bytes(uf2(data))
                return p.publish(u,b,root/out,name,"a"*40,generator)
            small=run(300000,"eyelash_corne_right","right")
            self.assertEqual(small["method"],"UF2")
            self.assertTrue((root/"right/eyelash_corne_right.uf2").is_file())
            large=run(606820,"eyelash_corne_studio_left","left")
            self.assertEqual(large["method"],"SERIAL_DFU_APPLICATION_ONLY")
            self.assertFalse(list((root/"left").glob("*.uf2")))
            self.assertTrue((root/"left/eyelash_corne_studio_left_APP_ONLY_DFU.zip").is_file())
            self.assertFalse(large["hardware_tested"])
            with self.assertRaises(ValueError):
                run(606820,"settings_reset_left","reset")
            self.assertFalse((root/"reset").exists())
            with self.assertRaises(ValueError):
                run(606820,"eyelash_corne_studio_left","bad",
                    lambda a,z:mock_package(a,z,{"bootloader":{}}))
            self.assertFalse((root/"bad").exists())
            with self.assertRaises(ValueError):
                run(606820,"eyelash_corne_studio_left","corrupt",
                    lambda a,z:mock_package(a,z,corrupt=True))
            self.assertFalse((root/"corrupt").exists())
            with self.assertRaises(ValueError):
                run(606820,"eyelash_corne_studio_left","extra",
                    lambda a,z:mock_package(a,z,extra="bootloader.bin"))
            self.assertFalse((root/"extra").exists())
            with self.assertRaises(ValueError):
                run(20000,"eyelash_corne_right","right")
            self.assertTrue((root/"right/eyelash_corne_right.uf2").exists())

if __name__=="__main__":
    unittest.main()
