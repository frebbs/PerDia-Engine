#!/usr/bin/env python3
"""tests/check_glb.py: reads a glTF binary file (.glb) back and checks it, and runs perdia_gen.

A .glb is a 12-byte header ("glTF", version 2, the file's length), a JSON
chunk (padded with spaces to a multiple of 4) and a BIN chunk (padded with
zeros). This reads one with the standard library alone and checks what
systems/gltf_write.c promises: the lengths and the padding, valid JSON with
one scene and mesh (and one node, or one and a node a joint for a skinned
mesh), every accessor inside its buffer view, POSITION's min and max the true
ones, every vertex number below the vertex count, no NaN. With the writer's
extras: a material's picture a PNG inside the BIN chunk, every JOINTS_0 below
the skin's joints and every vertex's WEIGHTS_0 adding up to 1, the inverse bind
matrices one a joint, and each animation's times rising with the min and max
glTF requires and as many values as keys (three times as many on a cubic
spline).
For a planet it also checks every position's distance from the centre (the
radius, plus or minus the relief) and every normal's length (1).

    check_glb.py check FILE [--radius R --relief H] [--vertices N --triangles T]
    check_glb.py run PERDIA_GEN WORKDIR    ctest engine.gen_planet: a level-2 planet made and checked
                                         against the summary line; bad arguments refused
    check_glb.py same PERDIA_GEN WORKDIR   ctest engine.gen_planet_same: one seed with 0 and 4 workers
                                         gives the same bytes; another seed other bytes
    check_glb.py samples TOOL WORKDIR      ctest engine.gltf_samples: perdia_gltf_samples writes the box,
                                         the bar, the figure and the face (systems/gltf_samples.h), each checked

Exit code 0 when everything holds; otherwise every problem is printed and it is 1.
"""
import json
import math
import pathlib
import re
import struct
import subprocess
import sys

TOLERANCE = 0.01          # metres: positions are floats round a planet's centre
NORMAL_TOLERANCE = 1e-3   # a unit normal stored as three floats
SIZES = {5120: 1, 5121: 1, 5122: 2, 5123: 2, 5125: 4, 5126: 4}   # componentType: bytes
COMPONENTS = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
FORMATS = {5121: "B", 5125: "I", 5126: "f"}


class Glb:
    """A parsed file: its JSON (a dict) and its BIN chunk (bytes)."""

    def __init__(self, data, problems):
        self.json, self.bin = None, b""
        if len(data) < 28:
            problems.append("shorter than a header and a chunk")
            return
        magic, version, length = struct.unpack_from("<4sII", data, 0)
        if magic != b"glTF" or version != 2:
            problems.append(f"header: magic {magic!r}, version {version}")
        if length != len(data):
            problems.append(f"header length {length}, file {len(data)} bytes")
        at, chunks = 12, []
        while at + 8 <= len(data):
            size, kind = struct.unpack_from("<I4s", data, at)
            if size % 4 != 0:
                problems.append(f"chunk {kind!r} length {size} not a multiple of 4")
            chunks.append((kind, data[at + 8:at + 8 + size]))
            at += 8 + size
        if at != len(data):
            problems.append(f"chunks end at {at}, the file at {len(data)}")
        if len(chunks) != 2 or chunks[0][0] != b"JSON" or chunks[1][0] != b"BIN\0":
            problems.append(f"chunks {[k for k, _ in chunks]}: JSON then BIN wanted")
            return
        text = chunks[0][1]
        if text.rstrip(b" ") != text.rstrip(b" \t\r\n") or b"\0" in text:
            problems.append("the JSON chunk is padded with something other than spaces")
        try:
            self.json = json.loads(text.decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError) as e:
            problems.append(f"the JSON does not parse: {e}")
        self.bin = chunks[1][1]

    def accessor(self, index, problems):
        """Accessor 'index' as a list of tuples (or of numbers for SCALAR)."""
        a = self.json["accessors"][index]
        view = self.json["bufferViews"][a["bufferView"]]
        comps = COMPONENTS[a["type"]]
        size = SIZES[a["componentType"]] * comps
        stride = view.get("byteStride", size)
        start = view.get("byteOffset", 0) + a.get("byteOffset", 0)
        if a.get("byteOffset", 0) + stride * (a["count"] - 1) + size > view["byteLength"]:
            problems.append(f"accessor {index} reaches past its buffer view")
            return []
        if start % SIZES[a["componentType"]] != 0 or stride % 4 != 0 and "byteStride" in view:
            problems.append(f"accessor {index} is not aligned")
        fmt = "<" + FORMATS[a["componentType"]] * comps
        rows = [struct.unpack_from(fmt, self.bin, start + i * stride) for i in range(a["count"])]
        return [r[0] for r in rows] if comps == 1 else rows


def check_structure(g, problems):
    """One scene, node and mesh; buffers inside the BIN chunk. The mesh's primitives."""
    j = g.json
    if j.get("asset", {}).get("version") != "2.0" or "generator" not in j.get("asset", {}):
        problems.append("asset.version is not 2.0 or no generator")
    joints = len(j["skins"][0]["joints"]) if j.get("skins") else 0
    if len(j.get("scenes", [])) != 1 or len(j.get("nodes", [])) != 1 + joints or len(j.get("meshes", [])) != 1:
        problems.append("not one scene, one node (and a node a joint) and one mesh")
    buf = j["buffers"][0]["byteLength"]
    if buf > len(g.bin) or len(g.bin) - buf > 3:
        problems.append(f"buffer {buf} bytes, BIN chunk {len(g.bin)}")
    for v in j["bufferViews"]:
        if v.get("byteOffset", 0) + v["byteLength"] > buf:
            problems.append("a buffer view reaches past the buffer")
    return j["meshes"][0]["primitives"]


def check_primitive(g, prim, args, problems):
    """One primitive's data. Returns (vertices, triangles)."""
    pos = g.accessor(prim["attributes"]["POSITION"], problems)
    nor = g.accessor(prim["attributes"]["NORMAL"], problems)
    idx = g.accessor(prim["indices"], problems)
    meta = g.json["accessors"][prim["attributes"]["POSITION"]]
    if any(math.isnan(c) or math.isinf(c) for p in pos for c in p) or any(math.isnan(c) for n in nor for c in n):
        problems.append("a position or normal is not a number")
        return len(pos), len(idx) // 3
    for k in range(3):
        lo, hi = min(p[k] for p in pos), max(p[k] for p in pos)
        if struct.pack("<f", lo) != struct.pack("<f", meta["min"][k]) or struct.pack("<f", hi) != struct.pack("<f", meta["max"][k]):
            problems.append(f"POSITION min/max axis {k}: file {meta['min'][k]}..{meta['max'][k]}, data {lo}..{hi}")
    if any(i >= len(pos) for i in idx) or len(idx) % 3 != 0:
        problems.append("a vertex number past the vertices, or not whole triangles")
    if any(abs(math.sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) - 1.0) > NORMAL_TOLERANCE for n in nor):
        problems.append("a normal not of length 1")
    if args.get("radius") is not None:
        lo, hi = args["radius"] - args["relief"] - TOLERANCE, args["radius"] + args["relief"] + TOLERANCE
        far = [p for p in pos if not lo <= math.sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]) <= hi]
        if far:
            problems.append(f"{len(far)} positions outside radius +- relief, e.g. {far[0]}")
        check_outward(pos, idx, problems)
    return len(pos), len(idx) // 3


def check_materials(g, prims, problems):
    """The materials: every texture a material names is there, and so is its picture; an extension used is
    listed; a primitive's TANGENT is length 1, square to its normal, w +1 or -1."""
    j = g.json
    textures = len(j.get("textures", []))
    for mat in j.get("materials", []):
        pbr = mat.get("pbrMetallicRoughness", {})
        refs = [pbr.get("baseColorTexture"), pbr.get("metallicRoughnessTexture"), mat.get("normalTexture"),
                mat.get("occlusionTexture"), mat.get("emissiveTexture")]
        if any(r is not None and not 0 <= r["index"] < textures for r in refs):
            problems.append("a material names a texture that is not there")
        if "extensions" in mat and not set(mat["extensions"]) <= set(j.get("extensionsUsed", [])):
            problems.append("a material's extension is not in extensionsUsed")
        if mat.get("alphaMode", "OPAQUE") not in ("OPAQUE", "MASK", "BLEND"):
            problems.append("an alpha mode glTF does not have")
    if any(not 0 <= t["source"] < len(j.get("images", [])) for t in j.get("textures", [])):
        problems.append("a texture's picture is not there")
    for prim in prims:
        if "TANGENT" not in prim["attributes"]:
            continue
        tan, nor = g.accessor(prim["attributes"]["TANGENT"], problems), g.accessor(prim["attributes"]["NORMAL"], problems)
        for t, n in zip(tan, nor):
            if abs(math.sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]) - 1.0) > NORMAL_TOLERANCE or abs(abs(t[3]) - 1.0) > 0 or \
                    abs(t[0] * n[0] + t[1] * n[1] + t[2] * n[2]) > NORMAL_TOLERANCE:
                problems.append("a TANGENT not of length 1, not square to its normal, or w not +1 or -1")
                break


def check_extras(g, prims, problems):
    """The writer's extras: the picture, the skin's numbers, the animations' keys."""
    j = g.json
    check_materials(g, prims, problems)
    for image in j.get("images", []):
        v = j["bufferViews"][image["bufferView"]]
        start = v.get("byteOffset", 0)
        if g.bin[start:start + 8] != b"\x89PNG\r\n\x1a\n" or image.get("mimeType") != "image/png":
            problems.append("a picture that is not a PNG inside the BIN chunk")
    joints = len(j["skins"][0]["joints"]) if j.get("skins") else 0
    if joints:
        if len(g.accessor(j["skins"][0]["inverseBindMatrices"], problems)) != joints:
            problems.append("not one inverse bind matrix a joint")
        for prim in prims:
            js = g.accessor(prim["attributes"]["JOINTS_0"], problems)
            ws = g.accessor(prim["attributes"]["WEIGHTS_0"], problems)
            if any(k >= joints for row in js for k in row):
                problems.append("a vertex's joint past the skin's joints")
            if any(abs(sum(w) - 1.0) > 1e-4 for w in ws):
                problems.append("a vertex's weights do not add up to 1")
    targets = len(prims[0].get("targets", [])) if prims else 0
    for prim in prims:
        if len(prim.get("targets", [])) != targets:
            problems.append("primitives with different numbers of morph targets")
        count = j["accessors"][prim["attributes"]["POSITION"]]["count"]
        for target in prim.get("targets", []):
            pos, meta = g.accessor(target["POSITION"], problems), j["accessors"][target["POSITION"]]
            if len(pos) != count or len(g.accessor(target["NORMAL"], problems)) != count:
                problems.append("a morph target's deltas are not one a vertex")
                continue
            for k in range(3):
                lo, hi = min(q[k] for q in pos), max(q[k] for q in pos)
                if struct.pack("<f", lo) != struct.pack("<f", meta["min"][k]) or struct.pack("<f", hi) != struct.pack("<f", meta["max"][k]):
                    problems.append(f"a morph target's POSITION min/max axis {k} is not the true one")
    if targets and len(j["meshes"][0].get("weights", [])) != targets:
        problems.append("the mesh's default weights are not one a target")
    for anim in j.get("animations", []):
        weights = {c["sampler"] for c in anim["channels"] if c["target"]["path"] == "weights"}
        for at, sampler in enumerate(anim["samplers"]):
            times = g.accessor(sampler["input"], problems)
            meta = j["accessors"][sampler["input"]]
            if any(b <= a for a, b in zip(times, times[1:])) or not times:
                problems.append("an animation's times do not rise")
            elif struct.pack("<f", times[0]) != struct.pack("<f", meta["min"][0]) or \
                    struct.pack("<f", times[-1]) != struct.pack("<f", meta["max"][0]):
                problems.append("an animation's times' min or max is not the true one")
            per = (3 if sampler.get("interpolation") == "CUBICSPLINE" else 1) * (targets if at in weights else 1)
            if j["accessors"][sampler["output"]]["count"] != per * len(times):
                problems.append("an animation's values do not match its keys")


def check_outward(pos, idx, problems):
    """A planet's triangles face out: counter-clockwise seen from outside."""
    inward = 0
    for t in range(0, len(idx), 3):
        a, b, c = pos[idx[t]], pos[idx[t + 1]], pos[idx[t + 2]]
        u = (b[0] - a[0], b[1] - a[1], b[2] - a[2])
        v = (c[0] - a[0], c[1] - a[1], c[2] - a[2])
        n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        inward += 1 if n[0] * a[0] + n[1] * a[1] + n[2] * a[2] < 0 else 0
    if inward > len(idx) // 3 // 100:   # a cliff may lean over; more than 1 in 100 is a turned face
        problems.append(f"{inward} of {len(idx) // 3} triangles face inwards")


def check_file(path, args):
    """Every check on one file: the list of problems (empty: all holds)."""
    problems = []
    g = Glb(pathlib.Path(path).read_bytes(), problems)
    if g.json is None:
        return problems
    vertices = triangles = 0
    prims = check_structure(g, problems)
    for prim in prims:
        v, t = check_primitive(g, prim, args, problems)
        vertices, triangles = vertices + v, triangles + t
    check_extras(g, prims, problems)
    for key, have in (("vertices", vertices), ("triangles", triangles)):
        if args.get(key) is not None and args[key] != have:
            problems.append(f"{have} {key}, the summary said {args[key]}")
    return problems


def run_gen(gen, *words):
    return subprocess.run([gen, *words], capture_output=True, text=True, timeout=300)


def mode_run(gen, work):
    """engine.gen_planet."""
    work.mkdir(parents=True, exist_ok=True)
    out = work / "planet-run.glb"
    r = run_gen(gen, "planet", "--seed", "7", "--level", "2", "--workers", "4", "--out", str(out))
    if r.returncode != 0:
        return [f"perdia_gen failed ({r.returncode}): {r.stderr}"]
    m = re.search(r"seed 7, level 2, (\d+) patches, (\d+) vertices, (\d+) triangles, (\d+) bytes", r.stdout)
    if not m:
        return [f"no summary line in: {r.stdout!r}"]
    problems = check_file(out, {"radius": 1000.0, "relief": 60.0, "vertices": int(m[2]), "triangles": int(m[3])})
    if int(m[4]) != out.stat().st_size:
        problems.append(f"the summary says {m[4]} bytes, the file has {out.stat().st_size}")
    bad = [["planet", "--seed", "1"], ["planet", "--seed", "-1", "--out", str(work / "x.glb")],
           ["planet", "--seed", "1", "--level", "9", "--out", str(work / "x.glb")],
           ["planet", "--seed", "1", "--level", "7", "--out", str(work / "x.glb")],
           ["planet", "--seed", "1", "--workers", "9", "--out", str(work / "x.glb")],
           ["planet", "--seed", "1", "--bogus", "--out", str(work / "x.glb")], ["nothing"], []]
    for words in bad:
        if run_gen(gen, *words).returncode == 0:
            problems.append(f"perdia_gen {' '.join(words)} was not refused")
    r = run_gen(gen, "planet", "--seed", "1", "--level", "0", "--out", str(work / "no-such-folder" / "x.glb"))
    if r.returncode != 1:
        problems.append(f"a file that cannot be made gave exit code {r.returncode}, not 1")
    if run_gen(gen, "--help").returncode != 0 or "level" not in run_gen(gen, "planet", "--help").stdout:
        problems.append("--help failed or printed no table of levels")
    return problems


def mode_same(gen, work):
    """engine.gen_planet_same."""
    work.mkdir(parents=True, exist_ok=True)
    files = {}
    for name, seed, workers in (("w0", "1977", "0"), ("w4", "1977", "4"), ("other", "1978", "4")):
        files[name] = work / f"same-{name}.glb"
        r = run_gen(gen, "planet", "--seed", seed, "--level", "1", "--workers", workers, "--out", str(files[name]))
        if r.returncode != 0:
            return [f"perdia_gen failed ({r.returncode}): {r.stderr}"]
    data = {k: p.read_bytes() for k, p in files.items()}
    problems = []
    if data["w0"] != data["w4"]:
        problems.append("the same seed with 0 and 4 workers gave different files")
    if data["w0"] == data["other"]:
        problems.append("two seeds gave the same file")
    return problems


def mode_samples(tool, work):
    """engine.gltf_samples: the box (24 vertices, 12 triangles), the bar (20, 32), the figure (360, 180), the face
    (45, 26: four primitives with three morph targets) and the materials (8992, 16392: sixteen balls of 561 and
    1024, four quads; five pictures, the emissive strength extension), written and checked."""
    work.mkdir(parents=True, exist_ok=True)
    r = subprocess.run([tool, str(work)], capture_output=True, text=True, timeout=60)
    if r.returncode != 0:
        return [f"perdia_gltf_samples failed ({r.returncode}): {r.stderr}"]
    problems = check_file(work / "box.glb", {"vertices": 24, "triangles": 12})
    problems += check_file(work / "bar.glb", {"vertices": 20, "triangles": 32})
    problems += check_file(work / "figure.glb", {"vertices": 360, "triangles": 180})
    problems += check_file(work / "face.glb", {"vertices": 45, "triangles": 26})
    problems += check_file(work / "materials.glb", {"vertices": 16 * 561 + 16, "triangles": 16 * 1024 + 8})
    materials = Glb((work / "materials.glb").read_bytes(), problems).json or {}
    if len(materials.get("images", [])) != 5 or materials.get("extensionsUsed") != ["KHR_materials_emissive_strength"]:
        problems.append("the materials sample has not five pictures and the emissive strength extension")
    if subprocess.run([tool], capture_output=True, timeout=60).returncode == 0:
        problems.append("perdia_gltf_samples with no folder was not refused")
    return problems


def main(argv):
    if len(argv) >= 3 and argv[0] in ("run", "same", "samples"):
        mode = {"run": mode_run, "same": mode_same, "samples": mode_samples}[argv[0]]
        problems = mode(argv[1], pathlib.Path(argv[2]))
    elif len(argv) >= 2 and argv[0] == "check":
        args, words = {}, argv[2:]
        for k, v in zip(words[::2], words[1::2]):
            args[k.lstrip("-")] = float(v) if k in ("--radius", "--relief") else int(v)
        if "radius" in args:
            args.setdefault("relief", 0.0)
        problems = check_file(argv[1], args)
    else:
        print(__doc__)
        return 2
    for p in problems:
        print("FAIL:", p)
    print("check_glb:", "ok" if not problems else f"{len(problems)} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
