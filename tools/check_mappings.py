#!/usr/bin/env python3
"""Checks core/game/mappings.h against MCP's public names for Minecraft 1.8.9.

Usage: python3 tools/check_mappings.py [FOLDER]

FOLDER keeps the two downloads (default: a temporary one). Every class, method and field must have the
Notch, SRG and MCP names MCP gives it, on the class it's looked up on, with the same descriptor. Exits 1
if one doesn't. authlib and java names aren't MCP's and are only counted.
"""
import csv
import hashlib
import io
import pathlib
import re
import sys
import tempfile
import urllib.request
import zipfile

MAVEN = "https://maven.minecraftforge.net/de/oceanlabs/mcp/"
SRG = (MAVEN + "mcp/1.8.9/mcp-1.8.9-srg.zip", "ea6fdd37e68569a378fd149b0ab7cfede1de7fa3e794f4ed81f9018366fbdc51")
NAMES = (MAVEN + "mcp_stable/22-1.8.9/mcp_stable-22-1.8.9.zip", "aeed0aaba9d159b7ce60a21e2dcc36adb249fade65ce2f76c730dd0ec7270763")
HEADER = pathlib.Path(__file__).resolve().parent.parent / "core/game/mappings.h"


def fetch(source, folder):
    url, sha = source
    file = folder / url.rsplit("/", 1)[1]
    if not file.exists():
        request = urllib.request.Request(url, headers={"User-Agent": "check_mappings"})
        with urllib.request.urlopen(request, timeout=60) as reply:
            file.write_bytes(reply.read())
    data = file.read_bytes()
    if hashlib.sha256(data).hexdigest() != sha:
        sys.exit(f"{file} isn't the file this was written for")
    return zipfile.ZipFile(io.BytesIO(data))


def main():
    folder = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else tempfile.mkdtemp())
    folder.mkdir(parents=True, exist_ok=True)
    classes, fields, methods, readable = {}, {}, {}, {}
    for line in fetch(SRG, folder).read("joined.srg").decode().splitlines():
        kind, *p = line.split()
        if kind == "CL:":
            classes[p[1]] = p[0]
        elif kind == "FD:":
            fields[p[1]] = p[0].rsplit("/", 1)[1]
        elif kind == "MD:":
            methods[(p[2], p[3])] = p[0].rsplit("/", 1)[1]
    names = fetch(NAMES, folder)
    for file in ("fields.csv", "methods.csv"):
        for row in csv.DictReader(io.StringIO(names.read(file).decode())):
            readable[row["searge"]] = row["name"]

    header = HEADER.read_text(encoding="utf-8")
    section = lambda a, b: header[header.index("#define " + a):header.index(b)]
    member = re.compile(r'X\((\w+), "([^"]+)", (\w+), "([^"]+)", "([^"]+)", "([^"]+)", "([^"]+)", (\w+)\)')
    problems, checked, skipped = [], 0, 0

    owners = {}
    for m in re.finditer(r'X\((\w+), "[^"]+", "([^"]+)", "([^"]+)"\)', section("GOOSE_CLASSES", "enum Cls")):
        owner = owners[m[1]] = m[2].replace(".", "/")
        if not owner.startswith("net/minecraft/"):
            skipped += 1
        elif classes.get(owner) != m[3]:
            problems.append(f"class {m[2]}: {m[3]}, should be {classes.get(owner)}")
        else:
            checked += 1

    for table, end in (("GOOSE_METHODS", "enum Meth"), ("GOOSE_FIELDS", "enum Fld")):
        for _, label, owner, mcp, srg, notch, desc, _ in member.findall(section(table, end)):
            if not srg.startswith(("func_", "field_")):
                skipped += 1  # authlib, java, constructors
                continue
            full = f"{owners[owner]}/{srg}"
            real = methods.get((full, desc)) if table == "GOOSE_METHODS" else fields.get(full)
            if real != notch:
                problems.append(f"{label}: Notch name {notch}, should be {real} ({full} {desc})")
            elif readable.get(srg) != mcp:
                problems.append(f"{label}: MCP name {mcp}, should be {readable.get(srg)}")
            else:
                checked += 1

    for mcp, notch in re.findall(r'\{"(net/[^"]+)", "([\w$]+)"\}', header):
        if classes.get(mcp) != notch:
            problems.append(f"descriptor class {mcp}: {notch}, should be {classes.get(mcp)}")
        else:
            checked += 1

    # Every row must have been read: a changed table would otherwise pass unchecked.
    rows = len(re.findall(r'^    X\(\w+, "', header, re.M)) + len(re.findall(r'^    \{"net/', header, re.M))
    if checked + skipped + len(problems) != rows:
        problems.append(f"read {checked + skipped + len(problems)} of {rows} rows; does the script still match the tables?")
    print("\n".join(problems) or f"{checked} names match MCP's; {skipped} aren't Minecraft's")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
