#!/usr/bin/env python3
"""Host checks for the V28.3 32-layer Studio reservation."""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]

class V28_1LayerReservationTests(unittest.TestCase):
    def test_exactly_nine_reserved_layers_follow_the_23_stock_layers(self):
        text = (ROOT / "config/eyelash_corne.keymap").read_text(encoding="utf-8")
        self.assertIn("numbnolight_copy_2_layer {", text)
        reserved = re.findall(
            r"studio_extra_(\d+)\s*\{\s*status\s*=\s*\"reserved\";\s*\};",
            text,
            flags=re.S,
        )
        self.assertEqual(reserved, [str(n) for n in range(23, 32)])
        self.assertEqual(text.count('status = "reserved";'), 9)
        self.assertEqual(text.count('display-name ='), 23)

    def test_32_layer_boundary_is_explicitly_supported_by_runtime_encoder(self):
        source = (ROOT / "dya/v17/corne_encoder_rpc.c").read_text(encoding="utf-8")
        self.assertIn("BUILD_ASSERT(ZMK_KEYMAP_LAYERS_LEN<=32);", source)
        self.assertIn("overrides[ZMK_KEYMAP_LAYERS_LEN][2]", source)

    def test_existing_32_bit_combo_mask_handles_layer_31(self):
        source = (ROOT / "dya/v21/extended/static_combo.inc").read_text(encoding="utf-8")
        self.assertIn("uint32_t layers", source)
        self.assertIn("l<32", source)
        self.assertIn("1u<<l", source)

    def test_firmware_identity_and_release_budget_are_preserved(self):
        installer = (ROOT / "scripts/install_v18.py").read_text(encoding="utf-8")
        self.assertIn('CORNE_CONFIG_VERSION "Corne V28.3 ', installer)
        self.assertIn('CORNE_MODULE_VERSION "Corne V28.3"', installer)
        package = (ROOT / "scripts/package_v23.py").read_text(encoding="utf-8")
        self.assertIn("RELEASE_BUDGET = 500 * 1024", package)
        self.assertIn("V28.3 exceeds the 500 KiB release budget.", package)

    def test_ci_runs_this_suite(self):
        workflow = (ROOT / ".github/workflows/build.yml").read_text(encoding="utf-8")
        self.assertIn("name: Build Corne V28.3", workflow)
        self.assertIn("tests/test_v28_1_host.py", workflow)

if __name__ == "__main__":
    unittest.main()
