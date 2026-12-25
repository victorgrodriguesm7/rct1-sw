"""Incrementally lift bounded, previously unreachable indirect entries.

Keep verified translation units intact. Rebuild the dispatch table with the
same toolkit writer as a clean lift. Numbered chunks may be regenerated
as complete units for local validation of a targeted lifter fix.
"""
import hashlib
import json
import re
import sys


def require(condition, message):
    if not condition:
        raise SystemExit(f"Incremental lift refused: {message}. Run a full regen.")


def add_seeds(toolkit, gen, xbe, digest, seeds_path, chunks):
    sys.path.insert(0, str(toolkit))
    from tools.recomp import config
    from tools.recomp.translator import BatchTranslator

    pipeline = gen / ".pipeline"
    seeds = json.loads(seeds_path.read_text(encoding="utf-8"))
    manifest = json.loads((gen / ".regen_manifest.json").read_text(encoding="utf-8"))
    require(manifest["xbe_sha256"] == digest == seeds["xbe_sha256"], "XBE mismatch")
    files = {p.relative_to(gen).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
             for p in gen.rglob("*") if p.suffix in (".c", ".h") and pipeline not in p.parents}
    require(files == manifest["files"], "generated files changed")
    base = json.loads((pipeline / "seeds.json").read_text(encoding="utf-8"))
    require([s for s in seeds["seeds"] if "end" not in s] == base, "base seed list changed")
    extra = [s for s in seeds["seeds"] if "end" in s]
    require(extra and all("end" in row and row.get("note") for row in extra),
            "expected appended seeds with exclusive ends and evidence")

    dispatch = gen / "recomp_dispatch.c"
    source = dispatch.read_text(encoding="utf-8")
    entries = re.findall(r"\{ 0x([A-F0-9]{8})u, \(recomp_func_t\)(\w+) \}", source)
    names = {int(va, 16): name for va, name in entries}
    require(f"g_recomp_table_size = {len(names)};" in source, "unexpected dispatch format")
    header = gen / "recomp_callbacks.h"
    if header.exists():
        for addr in re.findall(r"void sub_([A-F0-9]{8})\(void\);", header.read_text()):
            del names[int(addr, 16)]

    config.configure_from_xbe(str(xbe))
    config.set_game_name("RollerCoaster Tycoon (Xbox)")
    disasm = pipeline / "disasm"
    batch = BatchTranslator(str(xbe), disasm / "functions.json", disasm / "labels.json",
                            pipeline / "func_id/identified_functions.json",
                            pipeline / "abi/abi_functions.json")
    # A local instruction change can be tested by regenerating whole
    # affected chunks. Reject any change to their membership or symbols.
    refreshed = {}
    for index in sorted(set(chunks)):
        path = gen / f"recomp_{index:04d}.c"
        require(index >= 0 and path.name in files, "unknown chunk")
        old = path.read_text(encoding="utf-8")
        symbols = re.findall(r"^void (\w+)\(void\)$", old, re.M)
        selected = set(symbols)
        unit = []
        for va, info in batch.get_functions_by_category():
            if names.get(va) not in selected:
                continue
            code = batch.translator.translate_function(va, info)
            require(code and f"void {names[va]}(void)" in code, "translation failed")
            unit.append((va, names[va], code))
        require(unit and [name for _, name, _ in unit] == symbols, "chunk layout changed")
        refreshed[index] = (path, unit)

    added = {}
    for row in extra:
        va, end = int(row["start"], 16), int(row["end"], 16)
        require(va < end and config.is_code_address(va) and config.is_code_address(end - 1),
                "invalid code extent")
        # Shared tails and holes inside larger static ranges are normal.
        # Each entry gets its own lift. Never replace a dispatched entry.
        require(va not in names, "existing target")
        names[va] = f"sub_{va:08X}"
        added[va] = dict(name=names[va], end=end, size=end - va)
        batch.func_db[va] = added[va]

    # The base pass may have cached cross-function flag dependencies
    # before the bounded functions were known.
    batch.translator._flag_plan = None
    declarations = ['#include "recomp_funcs.h"']
    bodies = ['#define RECOMP_GENERATED_CODE', '#include "recomp_callbacks.h"', '#include <math.h>']
    for va, info in sorted(added.items()):
        insns, _ = batch.translator.decode_function(va, info["end"])
        gaps_ok = all(
            a.address + a.size == b.address or a.is_terminator
            for a, b in zip(insns, insns[1:])
        )
        require(insns and insns[0].address == va
                and insns[-1].address + insns[-1].size == info["end"]
                and gaps_ok
                and (insns[-1].is_terminator or info["end"] in names), f"incomplete decode at 0x{va:08X}")
        code = batch.translator.translate_function(va, info)
        require(code and "RECOMP_UNIMPL" not in code, f"unlifted code at 0x{va:08X}")
        declarations.append(f"void {names[va]}(void);")
        bodies.append(code)

    for index, (path, unit) in refreshed.items():
        batch.write_chunk(str(path), index, unit)
        print(f"[regen] Relifted {len(unit)} functions in {path.name}")
    header.write_text("\n".join(declarations) + "\n", encoding="utf-8")
    (gen / "recomp_callbacks.c").write_text("\n".join(bodies) + "\n", encoding="utf-8")
    batch._write_dispatch_table([(va, name, None) for va, name in sorted(names.items())],
                                str(dispatch), header.name)
    print(f"[regen] Lifted {len(added)} callbacks, {len(names)} dispatch entries")
