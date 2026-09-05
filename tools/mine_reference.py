# SPDX-License-Identifier: GPL-3.0-or-later
"""Local-only PE evidence. Requires Ghidrust and pefile; never executes DLLs."""
import argparse
import datetime
import hashlib
import json
from pathlib import Path
import subprocess
import pefile

p = argparse.ArgumentParser()
p.add_argument("binaries", nargs="+", type=Path)
p.add_argument("--out", required=True, type=Path)
a = p.parse_args()
a.out.mkdir(parents=True, exist_ok=True)
(a.out / "raw").mkdir(exist_ok=True)
manifest = []
commands = []
for binary in a.binaries:
    binary = binary.resolve(strict=True)
    pe = pefile.PE(str(binary))
    exports = [
        {"name": s.name.decode("ascii", errors="replace") if s.name else None,
         "ordinal": s.ordinal, "rva": hex(s.address)}
        for s in getattr(getattr(pe, "DIRECTORY_ENTRY_EXPORT", None), "symbols", [])
    ]
    info = {"path": str(binary), "size": binary.stat().st_size,
            "sha256": hashlib.sha256(binary.read_bytes()).hexdigest(),
            "machine": hex(pe.FILE_HEADER.Machine), "image_base": hex(pe.OPTIONAL_HEADER.ImageBase),
            "exports": exports, "sections": [
                {"name": s.Name.rstrip(b"\0").decode(), "rva": hex(s.VirtualAddress),
                 "size": s.Misc_VirtualSize, "offset": s.PointerToRawData}
                for s in pe.sections]}
    manifest.append(info)
    for verb, extra in [("load", []), ("strings", ["--encoding", "all", "--min", "4", "--limit", "20000"]), ("imports", [])]:
        command = ["ghidrust", verb, str(binary), *extra, "--json"]
        commands.append({"utc": datetime.datetime.now(datetime.timezone.utc).isoformat(), "argv": command})
        result = subprocess.run(command, check=True, capture_output=True, text=True, encoding="utf-8")
        output = json.loads(result.stdout)
        (a.out / "raw" / f"{binary.stem}.{verb}.json").write_text(json.dumps(output, indent=2), encoding="utf-8")
    print(f"{binary.name}: x{64 if pe.FILE_HEADER.Machine == 0x8664 else 86}, {len(exports)} exports, SHA256 {info['sha256']}")
(a.out / "target-manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
(a.out / "commands.log").write_text("\n".join(json.dumps(c) for c in commands)+"\n", encoding="utf-8")
