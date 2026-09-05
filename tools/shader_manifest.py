# SPDX-License-Identifier: GPL-3.0-or-later
#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Inventory HLSL program definitions from an owned install; no source extraction."""
import argparse
import json
from pathlib import Path
import re

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("materials", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    root = args.materials.resolve(strict=True)
    programs = []
    names = {}
    source_files = {}
    for path in sorted(root.rglob("*")):
        if path.is_file():
            source_files.setdefault(path.name, []).append(path)
        if path.suffix not in (".program", ".material"):
            continue
        text = path.read_text(errors="replace")
        text = re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)
        pattern = r"\b(vertex_program|fragment_program)\s+(\S+)\s+hlsl\s*(?::\s*(\S+)\s*)?\{"
        for match in re.finditer(pattern, text):
            depth, end = 1, match.end()
            while depth and end < len(text):
                depth += (text[end] == "{") - (text[end] == "}")
                end += 1
            if depth:
                raise ValueError(f"Unclosed program in {path}")
            body = text[match.end():end-1]
            props = dict(re.findall(r"^\s*(source|entry_point|target|preprocessor_defines|enable_backwards_compatibility|column_major_matrices)\s+([^\n\r{}]+)", body, re.M))
            name = match[2]
            program = {"name":name,"parent": match[3], "props": {k:v.strip() for k,v in props.items()}, "file": path}
            programs.append(program)
            names.setdefault(name, []).append(program)

    def resolve(program, stack=()):
        identity = (program["file"], program["name"])
        if identity in stack:
            raise ValueError(f"Inheritance cycle: {stack + (identity,)}")
        props = {}
        if program["parent"]:
            parents = names[program["parent"]]
            local = [p for p in parents if p["file"] == program["file"]]
            candidates = [resolve(p, stack+(identity,)) for p in (local or parents)]
            if any(p != candidates[0] for p in candidates):
                raise ValueError(f"Ambiguous inherited shader: {identity}")
            props = candidates[0]
        return dict(props, **program["props"])

    rows, skipped = [], []
    for program in programs:
        name = program["name"]
        if len(names[name]) > 1:
            name += "@" + program["file"].relative_to(root).as_posix()
        try:
            props = resolve(program)
        except (KeyError, ValueError) as error:
            skipped.append({"name":name,"reason":f"Unresolved HLSL inheritance: {error}"})
            continue
        profiles = re.findall(r"\b[vp]s_[45]_\d\b", props.get("target", ""))
        if not profiles:
            skipped.append({"name":name,"reason":"No D3D11 vertex/pixel target"})
            continue
        source = props.get("source")
        paths = source_files.get(source, [])
        if len(paths) != 1:
            skipped.append({"name":name,"reason":f"Missing/ambiguous source: {source}"})
            continue
        rows.append([name,props.get("entry_point","main"),profiles[0],str(paths[0]),props.get("preprocessor_defines","-").replace(" ",""),props.get("enable_backwards_compatibility","false"),props.get("column_major_matrices","true")])
    args.output.parent.mkdir(parents=True,exist_ok=True)
    args.output.write_text("".join("\t".join(row)+"\n" for row in rows),encoding="utf-8")
    args.output.with_suffix(".inventory.json").write_text(json.dumps({"root":str(root),"programs":len(rows),"skipped":skipped},indent=2))
    print(f"Inventoried {len(rows)} local HLSL programs; {len(skipped)} outside D3D11 VS/PS scope")

if __name__ == "__main__":
    main()
