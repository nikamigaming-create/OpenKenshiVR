# SPDX-License-Identifier: GPL-3.0-or-later
"""Inventory HLSL program definitions from an owned install; no source extraction."""
import argparse
from collections import defaultdict
import json
from pathlib import Path
import re

COMMENT = re.compile(r"/\*.*?\*/|//[^\n]*", re.S)
PROGRAM = re.compile(r"\b(?:vertex_program|fragment_program)\s+(\S+)\s+hlsl\s*(?::\s*(\S+)\s*)?\{")
PROPERTY = re.compile(r"^\s*(source|entry_point|target|preprocessor_defines|enable_backwards_compatibility|"
                      r"column_major_matrices)\s+([^\n\r{}]+)", re.M)
PROFILE = re.compile(r"\b[vp]s_[45]_\d\b")


def block_end(text, start):
    """Index just past the brace that closes a block whose content begins at start."""
    depth = 1
    for brace in re.compile(r"[{}]").finditer(text, start):
        depth += 1 if brace[0] == "{" else -1
        if not depth:
            return brace.end()
    raise ValueError("Unclosed program")


def read_programs(path):
    text = COMMENT.sub("", path.read_text(errors="replace"))
    for match in PROGRAM.finditer(text):
        body = text[match.end():block_end(text, match.end()) - 1]
        props = {key: value.strip() for key, value in PROPERTY.findall(body)}
        yield {"name": match[1], "parent": match[2], "props": props, "file": path}


def resolve(program, names, stack=()):
    """A program's properties, with those it inherits. The nearest definition wins."""
    identity = (program["file"], program["name"])
    if identity in stack:
        raise ValueError(f"Inheritance cycle: {stack + (identity,)}")
    if not program["parent"]:
        return program["props"]
    parents = names[program["parent"]]
    local = [p for p in parents if p["file"] == program["file"]]
    candidates = [resolve(p, names, stack + (identity,)) for p in local or parents]
    if any(p != candidates[0] for p in candidates):
        raise ValueError(f"Ambiguous inherited shader: {identity}")
    return {**candidates[0], **program["props"]}


def manifest_row(name, program, names, sources):
    """One line for the shader audit, or a ValueError that says why there is none."""
    try:
        props = resolve(program, names)
    except (KeyError, ValueError) as error:
        raise ValueError(f"Unresolved HLSL inheritance: {error}") from error
    profile = PROFILE.search(props.get("target", ""))
    if not profile:
        raise ValueError("No D3D11 vertex/pixel target")
    paths = sources.get(props.get("source"), [])
    if len(paths) != 1:
        raise ValueError(f"Missing/ambiguous source: {props.get('source')}")
    return [name, props.get("entry_point", "main"), profile[0], str(paths[0]),
            props.get("preprocessor_defines", "-").replace(" ", ""),
            props.get("enable_backwards_compatibility", "false"), props.get("column_major_matrices", "true")]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("materials", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    root = args.materials.resolve(strict=True)
    files = [path for path in sorted(root.rglob("*")) if path.is_file()]
    sources, names = defaultdict(list), defaultdict(list)
    for path in files:
        sources[path.name].append(path)
    programs = [program for path in files if path.suffix in (".program", ".material") for program in read_programs(path)]
    for program in programs:
        names[program["name"]].append(program)
    names.default_factory = None  # An unknown parent is an error, not an empty list.

    rows, skipped = [], []
    for program in programs:
        name = program["name"]
        if len(names[name]) > 1:
            name += "@" + program["file"].relative_to(root).as_posix()
        try:
            rows.append(manifest_row(name, program, names, sources))
        except ValueError as error:
            skipped.append({"name": name, "reason": str(error)})
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text("".join("\t".join(row) + "\n" for row in rows), encoding="utf-8")
    inventory = {"root": str(root), "programs": len(rows), "skipped": skipped}
    args.output.with_suffix(".inventory.json").write_text(json.dumps(inventory, indent=2))
    print(f"Inventoried {len(rows)} local HLSL programs; {len(skipped)} outside D3D11 VS/PS scope")


if __name__ == "__main__":
    main()
