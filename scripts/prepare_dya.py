#!/usr/bin/env python3
"""Experimental central-only backport for the exact DYA client contract."""
import argparse
import hashlib
import json
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MESSAGES_SHA = "89b81d2e587fce807b668dff2a6967a40beef421"
RPC_BRANCH = "v0.3+custom-studio-protocol"
FAST_PREFIX = "575411d"
FAST_REVISION = "575411dccf20992e6f86a8b7de44ec38345ccb09"

def require(condition, message):
    if not condition:
        raise RuntimeError(message)

def git(directory, *args, binary=False):
    value = subprocess.check_output(["git", "-C", str(directory), *args])
    return value if binary else value.decode("utf-8").strip()

def digest(data):
    return hashlib.sha256(data).hexdigest()

def proto_contract(text):
    # The vendored contract has only top-level messages/enums, oneofs,
    # primitive fields and repeated fields. Reject anything unrecognized.
    text = re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)
    pattern = r'"[^"]*"|[A-Za-z_][A-Za-z_0-9.]*|-?\d+|[{};=]'
    require(not re.sub(pattern + r"|\s+", "", text),
            "Unsupported protobuf token")
    tokens = re.findall(pattern, text)
    scope, stmt, result = [], [], []
    for tok in tokens:
        if tok == "{":
            require(len(stmt) == 2 and stmt[0] in ("message", "enum", "oneof"),
                    "Unsupported protobuf block: " + " ".join(stmt))
            scope.append(tuple(stmt))
            result.append(("block", tuple(scope)))
            stmt = []
        elif tok == "}":
            require(scope and not stmt, "Malformed protobuf block")
            scope.pop()
        elif tok == ";":
            require(bool(stmt), "Empty protobuf declaration")
            result.append(("field", tuple(scope), tuple(stmt)))
            stmt = []
        else:
            stmt.append(tok)
    require(not scope and not stmt, "Incomplete protobuf declaration")
    return sorted(result)

# Paths from the actual failed Actions run #863. These changes are NOT
# applied. Keep the original split, event manager and BLE implementation.
EXCLUDED_DONOR_PATHS = frozenset({
    "app/include/zmk/ble.h",
    "app/include/zmk/event_manager.h",
    "app/include/zmk/split/bluetooth/uuid.h",
    "app/include/zmk/split/central.h",
    "app/include/zmk/split/transport/types.h",
    "app/src/ble.c",
    "app/src/event_manager.c",
    "app/src/split/Kconfig",
    "app/src/split/bluetooth/central.c",
    "app/src/split/bluetooth/service.c",
    "app/src/split/central.c",
    # Do not take donor transport, lock or standard subsystem changes.
    "app/src/studio/core.c",
    "app/include/zmk/studio/core.h",
    "app/src/studio/core_subsystem.c",
    "app/src/studio/gatt_rpc_transport.c",
    "app/src/studio/uart_rpc_transport.c",
    "app/src/studio/behavior_subsystem.c",
    "app/src/studio/keymap_subsystem.c",
    "app/src/studio/msg_framing.c",
    "app/src/studio/msg_framing.h",
    "app/src/studio/uuid.h",
})
STUDIO_KCONFIG = "app/src/studio/Kconfig"
CUSTOM_KCONFIG_SYMBOLS = frozenset({
    "ZMK_STUDIO_RPC_CUSTOM_SUBSYSTEM_PRINT_LIST_ON_START",
    "ZMK_STUDIO_RPC_CUSTOM_SUBSYSTEM_IDENTIFIER_MAX_LEN",
    "ZMK_STUDIO_RPC_CUSTOM_SUBSYSTEM_REQUEST_PAYLOAD_MAX_BYTES",
})

def studio_path(name):
    return (
        name in {
            "app/CMakeLists.txt",
            "app/src/studio/CMakeLists.txt",
            "app/src/studio/custom_subsystem.c",
            "app/src/studio/rpc.c",
            "app/include/zmk/studio/rpc.h",
            STUDIO_KCONFIG,
        }
        or (name.startswith("app/include/zmk/studio/")
            and Path(name).name.startswith("custom")
            and Path(name).suffix == ".h")
        or (name.startswith("app/include/linker/")
            and re.search(r"studio|rpc", Path(name).name, re.I))
    )

def classify_donor_paths(changed):
    selected = [n for n in changed if studio_path(n)]
    ignored = [n for n in changed if n in EXCLUDED_DONOR_PATHS
               or n == "app/west.yml" or n.startswith("app/tests/")]
    unexpected = [n for n in changed if n not in selected and n not in ignored]
    return selected, ignored, unexpected

def merge_custom_kconfig(stock, donor):
    """Import only the three observed custom-RPC options.
    Preserve all stock Studio transport and lock settings.
    """
    # Custom declarations are top-level within the existing RPC if-block.
    # Reject unknown config symbols or structural directives in that block.
    lines = donor.splitlines(keepends=True)
    matches = []
    for index, line in enumerate(lines):
        m = re.fullmatch(r"config (ZMK_STUDIO_RPC_CUSTOM_SUBSYSTEM_[A-Z_]+)\s*", line)
        if m:
            matches.append((index, m.group(1)))
    require({name for _, name in matches} == CUSTOM_KCONFIG_SYMBOLS
            and len(matches) == len(CUSTOM_KCONFIG_SYMBOLS),
            "Unexpected custom RPC Kconfig symbols; review donor")
    blocks = []
    for index, name in matches:
        end = index + 1
        while end < len(lines) and (not lines[end].strip() or lines[end][0].isspace()):
            end += 1
        block = "".join(lines[index:end]).rstrip()
        require(not re.search(r"(?m)^\s*(?:source|rsource|osource|orsource|select|imply|if|endif|menu|endmenu|choice|endchoice)\b", block),
                "Unexpected custom Kconfig directive in " + name)
        require(name not in stock, "Custom Kconfig already exists: " + name)
        blocks.append(block)
    # Exact v0.3.0 structure: end RPC, then end ZMK_STUDIO.
    match = re.search(r"(?m)^endif[ \t]*\n[ \t]*\nendif[ \t]*\n?\Z", stock)
    require(match is not None, "Stock Studio Kconfig ending changed")
    return stock[:match.start()] + "\n".join(blocks) + "\n\n" + stock[match.start():]

def insert_accessors(zmk):
    c = zmk / "app/src/keymap.c"
    h = zmk / "app/include/zmk/keymap.h"
    source, header = c.read_bytes(), h.read_bytes()
    # There are two tentative definitions of the pending array in v0.3.0.
    # Match the FIRST definition with the setter that follows it.
    anchor = (b"static uint8_t zmk_keymap_layer_pending_changes"
              b"[ZMK_KEYMAP_LAYERS_LEN][PENDING_ARRAY_SIZE];\n\n"
              b"int zmk_keymap_set_layer_binding_at_idx(")
    require(source.count(anchor) == 1, "Stock keymap pending/setter anchor changed")
    require(b"KEYMAP_VAR(zmk_stock_keymap, const, 0)" in source, "Stock keymap unavailable")
    require(b"zmk_keymap_layer_binding_at_idx_is_pending" not in source and
            b"zmk_stock_keymap_get_layer_binding_at_idx" not in source,
            "Read accessor already exists; review before applying")
    implementation = (ROOT / "dya/keymap_read_accessors.inc").read_bytes()
    header_anchor = b"int zmk_keymap_set_layer_binding_at_idx("
    require(header.count(header_anchor) == 1, "Stock keymap header anchor changed")
    decl = (b"#if IS_ENABLED(CONFIG_ZMK_KEYMAP_SETTINGS_STORAGE)\n"
            b"int zmk_keymap_layer_binding_at_idx_is_pending(zmk_keymap_layer_id_t layer_id, uint16_t binding_idx);\n"
            b"const struct zmk_behavior_binding *zmk_stock_keymap_get_layer_binding_at_idx("
            b"zmk_keymap_layer_id_t layer_id, uint16_t binding_idx);\n"
            b"#endif\n")
    c.write_bytes(source.replace(anchor, anchor.replace(b"\n\nint ", implementation+b"\nint "), 1))
    h.write_bytes(header.replace(header_anchor, decl+header_anchor, 1))

def snapshot(base):
    # All code that the backport must NOT change, including untracked V15
    # replacements. The scoped Studio files and two read accessors are the
    # only exemptions in the stock app tree.
    paths = {}
    for f in (base/"zmk/app").rglob("*"):
        if not f.is_file():
            continue
        rel = f.relative_to(base/"zmk").as_posix()
        if studio_path(rel) or rel in ("app/src/keymap.c", "app/include/zmk/keymap.h"):
            continue
        paths[rel] = digest(f.read_bytes())
    return paths


# Exact input hashes from Actions run 48861261109, dya-audit-v16.zip.
ZEPHYR35_LABEL_GENERATOR_SHA256 = "7571a4e6bacc8055444b8c430c787d4b0b23402e3ccf31ebf7fe24e10874c987"
FAST_ALIAS_SOURCE_SHA256 = "7bb2e9adc617eb5353fae2200000209844af924e3c3a9196c6d2a3ac0b2e08c6"

def adapt_behavior_aliases(base, fast, audit):
    """Backport first-node-label lookup to the audited Zephyr 3.5 generator.

    Both /behaviors and /macros are walked by the real Fast Keymap module.
    The alias is the actual first node label, never a guessed node name.
    All other code in the two dependencies stays unchanged.
    """
    generator = base / "zephyr/scripts/dts/gen_defines.py"
    alias_source = fast / "src/behavior_alias.c"
    old_gen = generator.read_bytes()
    old_alias = alias_source.read_bytes()
    require(digest(old_gen) == ZEPHYR35_LABEL_GENERATOR_SHA256,
            "Unreviewed Zephyr 3.5 generator (or already patched); refusing to change it")
    require(digest(old_alias) == FAST_ALIAS_SOURCE_SHA256,
            "Unreviewed Fast Keymap alias source (or already patched); refusing to change it")
    gen = old_gen.decode("utf-8")
    alias = old_alias.decode("utf-8")
    anchor = '    idents.extend(f"N_NODELABEL_{str2ident(label)}" for label in node.labels)\n'
    require(gen.count(anchor) == 1, "Zephyr 3.5 node label generator anchor changed")
    extra = (
        '    # CORNE_DYA_FIRST_LABEL: preserve actual label order and spelling.\n'
        '    if node.parent is not None and node.parent.path in ("/behaviors", "/macros"):\n'
        '        first_label = node.labels[0] if node.labels else None\n'
        '        first_value = quote_str(first_label) if first_label is not None else "NULL"\n'
        '        out_dt_define(node.z_path_id + "_CORNE_DYA_FIRST_LABEL", first_value)\n'
    )
    new_gen = gen.replace(anchor, anchor + extra, 1)
    compile(new_gen, str(generator), "exec")

    pattern = r"(?m)^#define[ \t]+FK_ALIAS_FIRST_LABEL_OR_NULL\(node_id\)[^\n]*"
    matches = list(re.finditer(pattern, alias))
    require(len(matches) == 1, "Fast Keymap alias macro anchor changed")
    start, end = matches[0].span()
    while alias[start:end].rstrip().endswith("\\"):
        require(end < len(alias) and alias[end] == "\n", "Malformed alias macro")
        next_end = alias.find("\n", end + 1)
        end = len(alias) if next_end < 0 else next_end
    old_macro = alias[start:end]
    for token in ("COND_CODE_0", "DT_NUM_NODELABELS", "DT_FOREACH_NODELABEL",
                  "GET_ARG_N", "DT_NODELABEL_STRING_ARRAY_ENTRY_INTERNAL"):
        require(token in old_macro, "Unexpected original Fast Keymap alias macro: " + token)
    # Replace the now obsolete macro explanation as well, leaving the actual
    # alias table and its two node walks and all runtime functions untouched.
    comment_start = alias.rfind("/*", 0, start)
    require(comment_start >= 0 and alias[comment_start:start].strip().endswith("*/")
            and "Expands to the node's first node label" in alias[comment_start:start],
            "Fast Keymap alias comment changed")
    replacement = (
        "/* CORNE_DYA_FIRST_LABEL: the actual first label (or NULL) generated by\n"
        " * the audited Zephyr 3.5 DTS generator for /behaviors and /macros. */\n"
        "#define FK_ALIAS_FIRST_LABEL_OR_NULL(node_id) DT_CAT(node_id, _CORNE_DYA_FIRST_LABEL)"
    )
    new_alias = alias[:comment_start] + replacement + alias[end:]
    # Fix the old description of label counts, and the original -Wcomment
    # warning caused by a wildcard path inside block comments.
    old_description = (
        " * A node can have zero, one, or several node labels\n"
        " * (DT_NUM_NODELABELS(node_id)); FK_ALIAS_FIRST_LABEL_OR_NULL() below picks\n"
        " * the first one (in devicetree source order) without ever indexing into a\n"
        " * possibly-empty array -- see its comment."
    )
    require(new_alias.count(old_description) == 1, "Fast Keymap label description changed")
    new_alias = new_alias.replace(old_description,
        " * A node can have zero, one, or several node labels. The build-time\n"
        " * constant below uses the first label in source order, or NULL.")
    # These are literal strings in comments, not paths used by the build.
    new_alias = new_alias.replace("dts/behaviors/*.dtsi", "dts/behaviors (DTSI files)")
    # Only actual code matters. V16.2 incorrectly treated prose in comments
    # as additional macro invocations. Hash pinning makes this scan narrow:
    # the original translation unit is known and reviewed.
    code = re.sub(r"/\*.*?\*/|//[^\n]*", "", new_alias, flags=re.S)
    for token in ("DT_FOREACH_NODELABEL", "DT_NUM_NODELABELS",
                  "DT_NODELABEL_STRING_ARRAY", "DT_NODELABEL_STRING_ARRAY_ENTRY_INTERNAL"):
        require(not re.search(r"\b" + token + r"\b", code),
                "Unsupported label macro remains in executable C: " + token)
    table_anchor = "#define FK_ALIAS_TABLE_ENTRY"
    original_tail = alias[alias.index(table_anchor):]
    patched_tail = new_alias[new_alias.index(table_anchor):]
    require(original_tail.replace("dts/behaviors/*.dtsi", "dts/behaviors (DTSI files)") == patched_tail,
            "Unexpected changes to alias table/runtime code")
    import difflib
    review = ""
    for before, after, name in (
        (gen, new_gen, "zephyr/scripts/dts/gen_defines.py"),
        (alias, new_alias, "fast-keymap/src/behavior_alias.c"),
    ):
        review += "".join(difflib.unified_diff(
            before.splitlines(keepends=True), after.splitlines(keepends=True),
            fromfile="a/" + name, tofile="b/" + name))
    (audit/"zephyr35-fast-keymap-labels.patch").write_text(review, encoding="utf-8")
    generator.write_bytes(new_gen.encode("utf-8"))
    alias_source.write_bytes(new_alias.encode("utf-8"))
    return {
        "generator_before": digest(old_gen),
        "generator_after": digest(generator.read_bytes()),
        "alias_before": digest(old_alias),
        "alias_after": digest(alias_source.read_bytes()),
        "node_scopes": ["/behaviors", "/macros"],
    }

def prepare(base, audit, ref):
    zmk = base/"zmk"
    fast = base/"modules/zmk-feature-fast-keymap"
    messages = base/"modules/msgs/zmk-studio-messages"
    audit.mkdir(parents=True, exist_ok=True)
    report = {"status": "preparing", "rpc_ref": ref, "fast_keymap_ref": FAST_PREFIX}
    def save():
        (audit/"dya-dependencies.json").write_text(json.dumps(report, indent=2)+"\n")
    save()
    try:
        require(ref == RPC_BRANCH or re.fullmatch(r"[0-9a-f]{40}", ref),
                "Use the audited narrow branch or an exact 40-character commit")
        stock = git(zmk, "rev-parse", "HEAD")
        require(stock == git(zmk, "rev-parse", "refs/tags/v0.3.0^{commit}"),
                "DYA must use stock ZMK v0.3.0")
        require(git(messages, "rev-parse", "HEAD") == MESSAGES_SHA,
                "Custom Studio message dependency was not resolved at pinned commit")
        # West fetches main only as a carrier. The client references a fixed
        # commit; do not substitute main if that commit is unavailable.
        try:
            fast_sha = git(fast, "rev-parse", "--verify", FAST_PREFIX+"^{commit}")
        except subprocess.CalledProcessError:
            git(fast, "fetch", "--no-tags",
                "https://github.com/cormoran/zmk-feature-fast-keymap.git", "refs/pull/5/head")
            fast_sha = git(fast, "rev-parse", "--verify", FAST_PREFIX+"^{commit}")
        require(fast_sha == FAST_REVISION, "Unexpected Fast Keymap commit")
        git(fast, "checkout", "--detach", fast_sha)
        schemas = list(fast.rglob("fast_keymap.proto"))
        require(len(schemas) == 1, "Ambiguous Fast Keymap schema")
        expected = (ROOT/"dya/fast_keymap_client.proto").read_text()
        require(proto_contract(schemas[0].read_text()) == proto_contract(expected),
                "Fast Keymap module schema differs from installed DYA client")
        report.update(zmk=stock, messages=MESSAGES_SHA, fast_keymap=fast_sha,
                      fast_keymap_proto_sha256=digest(schemas[0].read_bytes()))
        save()
        report["zephyr35_fast_keymap_labels"] = adapt_behavior_aliases(base, fast, audit)
        save()
        protected = snapshot(base)
        # Fetch only the narrow protocol donor; never checkout a different ZMK.
        git(zmk, "fetch", "--no-tags", "https://github.com/cormoran/zmk.git", ref)
        donor = git(zmk, "rev-parse", "FETCH_HEAD")
        if ref != RPC_BRANCH:
            require(donor == ref, "Donor did not resolve to requested commit")
        report["rpc_donor"] = donor
        changed = git(zmk, "diff", "--no-renames", "--name-only", "-z", stock, donor, "--", "app").split("\0")
        changed = [n for n in changed if n]
        report["donor_changed_paths"] = changed
        paths, ignored, other = classify_donor_paths(changed)
        report["selected_paths"] = paths
        report["deliberately_unported_paths"] = ignored
        report["unexpected_paths"] = other
        # Always retain the actual donor diff in the audit, even if a later
        # guard stops preparation. It is evidence, not an applied patch.
        (audit/"donor-app-review.patch").write_bytes(
            git(zmk, "diff", "--no-renames", "--binary", stock, donor, "--", "app", binary=True))
        save()
        require(not other, "Donor has new, unreviewed paths: " + ", ".join(other))
        print("Deliberately preserving stock/V15 versions of: " + ", ".join(ignored))
        require(STUDIO_KCONFIG in paths, "Expected custom RPC Kconfig additions not found")
        paths = [n for n in paths if n != STUDIO_KCONFIG]
        # Never import the donor's default directed advertising on unlock.
        kconfig_file = zmk/STUDIO_KCONFIG
        stock_kconfig = git(zmk, "show", stock+":"+STUDIO_KCONFIG, binary=True)
        require(kconfig_file.read_bytes() == stock_kconfig, "Stock Studio Kconfig changed")
        donor_kconfig = git(zmk, "show", donor+":"+STUDIO_KCONFIG)
        custom_kconfig = merge_custom_kconfig(stock_kconfig.decode(), donor_kconfig)
        (audit/"studio-kconfig-prepared.txt").write_text(custom_kconfig)
        require("app/CMakeLists.txt" in paths and any(n.startswith("app/src/studio/") for n in paths),
                "Expected custom RPC source changes not found")
        cmake_old = git(zmk, "show", stock+":app/CMakeLists.txt", binary=True)
        cmake_new = git(zmk, "show", donor+":app/CMakeLists.txt", binary=True)
        # The donor must only add custom.proto to the existing generator
        # (and optionally its APPEND_PATH setting). Do not import build flags.
        import difflib
        cmake_diff = list(difflib.unified_diff(cmake_old.decode().splitlines(),
                                             cmake_new.decode().splitlines()))
        edits = [l[1:].strip() for l in cmake_diff if l[:1] in ("+","-")
                 and not l.startswith(("+++","---")) and l[1:].strip()
                 and not l[1:].lstrip().startswith("#")]
        require(sorted(edits) == sorted([
                    "set(NANOPB_GENERATE_CPP_APPEND_PATH TRUE)",
                    "${ZEPHYR_ZMK_STUDIO_MESSAGES_MODULE_DIR}/proto/zmk/custom.proto",
                ]),
                "Unexpected donor CMake edits; manual review required")
        # Git diff on exact paths, applied onto the V15-patched tree. No
        # merge, no fuzzy patch, no replacement of power source files.
        patch = git(zmk, "diff", "--no-renames", "--binary", stock, donor, "--", *paths, binary=True)
        require(bool(patch), "Empty custom RPC patch")
        (audit/"studio-backport.patch").write_bytes(patch)
        for args in [("apply","--check","-"), ("apply","-")]:
            subprocess.run(["git","-C",str(zmk),*args], input=patch, check=True)
        kconfig_file.write_text(custom_kconfig)
        require(b"src/corne_battery_percent/battery_percent.c" in (zmk/"app/CMakeLists.txt").read_bytes(),
                "V15 battery target was lost")
        # Verify original keymap before adding only the two read-only getters.
        for rel in ("app/src/keymap.c", "app/include/zmk/keymap.h"):
            require((zmk/rel).read_bytes() == git(zmk,"show",stock+":"+rel,binary=True),
                    "Stock keymap is already modified: "+rel)
        insert_accessors(zmk)
        require(snapshot(base) == protected, "Protected V15 core source changed")
        # Candidate-specific configuration is applied only to isolated
        # central config; workflow passes DYA flags on CMake command line.
        report["protected_app_files"] = len(protected)
        report["protected_app_tree_sha256"] = digest(
            json.dumps(protected, sort_keys=True).encode("utf-8"))
        report["preserved_stock_studio_transport"] = True
        from install_v17_studio import install
        report["v17_studio_extensions"] = install(base, audit, stock)
        report["status"] = "prepared_not_compiled"
        save()
        print("DYA Custom RPC prepared with matching client schema; full ARM build required")
    except Exception as error:
        report["status"] = "failed"
        report["error"] = str(error)
        save()
        raise

if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--base", required=True, type=Path)
    parser.add_argument("--audit", required=True, type=Path)
    parser.add_argument("--rpc-ref", default=RPC_BRANCH)
    args = parser.parse_args()
    prepare(args.base, args.audit, args.rpc_ref)
