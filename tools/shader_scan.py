# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 WuwaTFR contributors

import argparse
import csv
import ctypes
import hashlib
import json
import mmap
import random
import re
import struct
import subprocess
import tempfile
import threading
import weakref
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

LIMIT = 16 << 20
ENTRY = struct.Struct("<QIIB")


def pixel_container(data):
    if not 44 <= len(data) <= LIMIT or data[:4] != b"DXBC":
        return
    version, size, count = struct.unpack_from("<III", data, 20)
    if version != 1 or size != len(data) or not 1 <= count <= 128:
        return
    cursor = 32 + count * 4
    if cursor > size:
        return
    kind = None
    for offset in struct.unpack_from(f"<{count}I", data, 32):
        if offset != cursor or offset + 8 > size:
            return
        tag, length = struct.unpack_from("<4sI", data, offset)
        cursor = offset + 8 + length
        if cursor > size:
            return
        if tag in (b"DXIL", b"SHEX", b"SHDR"):
            if kind or length < 8:
                return
            token, words = struct.unpack_from("<II", data, offset + 8)
            if token >> 16 or words * 4 != length:
                return
            kind = "dxil" if tag == b"DXIL" else "dxbc"
            if kind == "dxil" and (length < 24 or data[offset+16:offset+20] != b"DXIL"):
                return
    if cursor == size:
        return kind


def libraries(log):
    table = bytes(i ^ (165 if i % 2 else 239) for i in range(256))
    seen = set()
    current = log
    while True:
        resolved = current.resolve()
        if resolved in seen or len(seen) >= 32:
            raise ValueError("Unknown UE log format")
        seen.add(resolved)
        with current.open("rb") as stream:
            stream.read(3)
            data = stream.read().translate(table)
        if data.startswith(b"Log file open, "):
            return [{"archive": name.decode("utf8"), "unique": int(count)}
                    for name, count in re.findall(
                        rb"LogShaderLibrary: Display: Using [^\r\n]*?Content/([^\r\n]+?\.ushaderbytecode) for material shader code\. Total (\d+) unique", data)]
        rotated = re.match(
            rb"\[(\d{4}\.\d{2}\.\d{2}-\d{2}\.\d{2}\.\d{2}):\d+\]\[\d+\]\[[^\]]+\]Log file open, \[\1\]",
            data)
        if not rotated:
            raise ValueError("Unknown UE log format")
        stamp = rotated[1].decode("ascii")
        previous = list(current.parent.glob(f"Client-backup-*-{stamp}.log"))
        if len(previous) != 1:
            raise ValueError("Unknown UE log format")
        current = previous[0]



def number(data, pos):
    return struct.unpack_from("<I", data, pos)[0]


def table(data, pos, *, map_layout=None):
    count = number(data, pos)
    if not 2 <= count <= 2000000 or pos + 4 + ENTRY.size * count + 8 > len(data):
        return
    first = pos + 4
    if data[first:first+8] != bytes(8):
        return
    end = first + count * ENTRY.size
    indices = end + 4 + number(data, end) * 16
    if indices + 4 > len(data):
        return
    end = indices + 4 + number(data, indices) * 4
    if end + 4 > len(data):
        return
    for candidate in range(pos - 4, max(-1, pos - 16000004), -16):
        if number(data, candidate) != (pos - candidate - 4) // 16:
            continue
        hashes = candidate - 20 * count - 4
        if hashes < 0 or number(data, hashes) != count:
            continue
        maps = number(data, candidate)
        start = hashes - 20 * maps - 8
        if start < 53:
            continue
        zero, stored, size, method = struct.unpack_from("<QQQI", data, start - 53)
        if zero or method or stored != size or start + size > len(data):
            continue
        expected = 0
        for offset, packed, raw, stage in ENTRY.iter_unpack(data[first:first+count*ENTRY.size]):
            if offset != expected or not 0 < packed <= raw <= LIMIT or stage > 15:
                return
            expected += packed
        if end + expected == start + size:
            if map_layout is not None:
                map_layout.update(first=candidate+4, maps=maps, indices=indices+4, end=end)
            return first, count, end, start + size


def archives(data):
    pattern = re.compile(rb"\x00{8}(?!\x00{8})(.{8})\1\x00{4}.{20}[\x00\x09]\x00{4}", re.S)
    offsets = re.compile(rb"\x00{8}(?=(?!\x00{4})(.{4}).{5}\1\x00{4})", re.S)
    cursor = 0
    while match := pattern.search(data, cursor):
        length = int.from_bytes(match[1], "little")
        start = match.end()
        stop = start + length
        cursor = start
        if length < 256 or stop > len(data):
            continue
        for hit in offsets.finditer(data, start + 8, min(stop, start + (64 << 20))):
            record = next((r for shift in range(4)
                           if (r := table(data, hit.start() - 4 + shift))), None)
            if record and record[-1] == stop:
                yield record
                cursor = stop
                break


class Session:
    def __init__(self, lib, directory):
        self.handle = lib.OpenReview(directory)
        if not self.handle:
            raise RuntimeError("failed to initialize shader review")
        weakref.finalize(self, lib.CloseReview, self.handle)


class Reviewer:
    def __init__(self, dll):
        self.directory = str(dll.resolve().parent)
        self.local = threading.local()
        self.lib = lib = ctypes.CDLL(str(dll.resolve()))
        lib.OpenReview.argtypes = [ctypes.c_wchar_p]
        lib.OpenReview.restype = ctypes.c_void_p
        lib.CloseReview.argtypes = [ctypes.c_void_p]
        lib.CloseReview.restype = None
        lib.RuntimeIdentity.argtypes = [ctypes.c_char_p, ctypes.c_uint,
                                        ctypes.POINTER(ctypes.c_uint64)]
        lib.RuntimeIdentity.restype = ctypes.c_bool
        self.expand = lib.ExpandBlock
        self.expand.argtypes = [ctypes.c_char_p, ctypes.c_uint, ctypes.c_void_p, ctypes.c_uint]
        self.expand.restype = ctypes.c_bool
        self.audit = lib.AuditShader
        self.audit.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_uint, ctypes.c_int]
        self.audit.restype = ctypes.c_char_p

    def runtime_hash(self, blob):
        value = ctypes.c_uint64()
        if not self.lib.RuntimeIdentity(blob, len(blob), ctypes.byref(value)):
            raise ValueError("unrecognized runtime DXIL identity")
        return f"{value.value:016X}"

    def unpack(self, block, size):
        if not 0 < len(block) <= size <= LIMIT:
            raise ValueError("invalid size")
        if len(block) == size:
            return block
        buf = ctypes.create_string_buffer(size)
        if not self.expand(block, len(block), buf, size):
            raise ValueError("invalid LZ4")
        return buf.raw

    def review(self, blob, kind):
        if not hasattr(self.local, "session"):
            self.local.session = Session(self.lib, self.directory)
        result = self.audit(self.local.session.handle, blob, len(blob),
                            {"dxil": 0, "dxbc": 1, "ll": 2}[kind])
        status, detail = result.decode(errors="replace").split("\t", 1)
        return hashlib.sha256(blob).hexdigest(), kind, status, " ".join(detail.split())

    def extract(self, block, size):
        raw = self.unpack(block, size)
        pos = raw.find(b"DXBC")
        if pos < 0 or pos + 32 > size:
            raise ValueError("missing container")
        blob = raw[pos:pos+number(raw, pos+24)]
        kind = pixel_container(blob)
        if not kind or raw.find(b"DXBC", pos+len(blob)) >= 0:
            raise ValueError("unsupported container")
        return blob, kind


def uniform_names(trailer):
    if len(trailer) < 4 or number(trailer, len(trailer)-4) != len(trailer):
        return ()
    cursor = 0
    names = []
    while cursor < len(trailer)-4:
        if cursor + 5 > len(trailer)-4:
            return ()
        tag = trailer[cursor]
        end = cursor + 5 + number(trailer, cursor+1)
        cursor += 5
        if end > len(trailer)-4:
            return ()
        if tag == ord("u"):
            if names or cursor + 4 > end:
                return ()
            count = number(trailer, cursor)
            cursor += 4
            for _ in range(count):
                if cursor + 4 > end:
                    return ()
                size = number(trailer, cursor)
                cursor += 4
                if not size or cursor + size > end or trailer[cursor+size-1]:
                    return ()
                names.append(trailer[cursor:cursor+size-1])
                cursor += size
            if cursor != end:
                return ()
        cursor = end
    return tuple(names)


def material_groups(data, header, report, reviewer):
    sites = {}
    with report.open(encoding="utf8") as stream:
        for row in csv.DictReader(stream, delimiter="\t"):
            if row["kind"] == "dxil" and not row["detail"].startswith("no verified"):
                sites[int(row["index"])] = row
    if not sites:
        return {}
    layout = {}
    first, count, payload, _ = table(data, header, map_layout=layout)
    indices = memoryview(data[layout["indices"]:layout["end"]]).cast("I")
    if not indices or max(indices) >= count:
        raise ValueError("invalid ShaderMap indices")
    toon, shadow, accepted = set(), set(), set()
    for i, row in sites.items():
        offset, packed, raw, stage = ENTRY.unpack_from(data, first + ENTRY.size*i)
        pos = payload + offset
        block = reviewer.unpack(data[pos:pos+packed], raw)
        blob, kind = reviewer.extract(block, raw)
        if stage != 5 or kind != "dxil" or hashlib.sha256(blob).hexdigest() != row["sha256"]:
            raise ValueError("ShaderMap identity mismatch")
        names = uniform_names(block[block.index(blob)+len(blob):])
        if b"ToonShadowLightData" in names and b"Material" in names:
            toon.add(i)
        if b"ShadowDepthPass" in names:
            shadow.add(i)
        if row["status"] == "patched":
            accepted.add(i)
    group_file = report.with_suffix(".maps.tsv")
    with group_file.open("w", newline="", encoding="utf8") as stream:
        writer = csv.writer(stream, delimiter="\t")
        writer.writerow(["map", "toon_patched", "toon_rejected", "shadow_depth", "other"])
        for j in range(layout["maps"]):
            start, length = struct.unpack_from("<II", data, layout["first"] + j*16)
            if start + length > len(indices):
                raise ValueError("invalid ShaderMap range")
            active = sites.keys() & set(indices[start:start+length])
            if active:
                groups = [active & toon & accepted, active & toon - accepted,
                          active & shadow, active - toon - shadow]
                writer.writerow([j, *(",".join(map(str, sorted(s))) for s in groups)])
    return dict(map_report=group_file.name, shader_maps=layout["maps"],
                toon_patched=len(toon & accepted), toon_rejected=len(toon - accepted),
                shadow_depth=len(shadow))


def run_table(data, record, reviewer, jobs, output, limit=None):
    first, count, payload, _ = record

    def batch(start):
        rows = []
        for i in range(start, min(start+256, limit or count, count)):
            offset, packed, raw, stage = ENTRY.unpack_from(data, first + i * ENTRY.size)
            if stage != 5:
                continue
            pos = payload + offset
            try:
                blob, kind = reviewer.extract(data[pos:pos+packed], raw)
                if kind == "dxbc":
                    continue
                result = reviewer.review(blob, kind)
                identity = reviewer.runtime_hash(blob) if kind == "dxil" else "-"
            except ValueError as exc:
                result = ("-", "-", "invalid", str(exc))
                identity = "-"
            rows.append((i, pos, *result, identity))
        return rows

    stats = Counter()
    with ThreadPoolExecutor(jobs) as pool, output.open("x", encoding="utf8") as stream:
        print("index\toffset\tsha256\tkind\tstatus\tdetail\tpixel_shader_hash", file=stream)
        for rows in pool.map(batch, range(0, min(count, limit or count), 256)):
            for row in rows:
                stats[row[4]] += 1
                print(*row, sep="\t", file=stream)
    return stats


ROOT = Path(__file__).resolve().parents[1]
DLL = ROOT / "build/Release/shader_review.dll"


def packages(client):
    content = client / "Content/Paks"
    for i in (0, 1):
        pak = content / f"pakchunk{i}-WindowsNoEditor.pak"
        if not pak.is_file():
            raise FileNotFoundError(pak)
        yield pak
    resources = client / "Saved/Resources"
    for folder in ("Launcher", "Resource"):
        yield from sorted(resources.glob(f"[0-9]*/{folder}/*/pakchunk[01]-WindowsNoEditor*_P.pak"))


def read_case(client, reviewer, case):
    name, header, index, expected = case
    path = (client / name).resolve()
    if not path.is_relative_to(client.resolve()):
        raise ValueError("invalid fixture path")
    with path.open("rb") as stream, mmap.mmap(stream.fileno(), 0, access=mmap.ACCESS_READ) as data:
        record = table(data, header)
        if not record or not 0 <= index < record[1]:
            raise ValueError(f"archive changed: {name}")
        first, _, payload, _ = record
        offset, packed, raw, stage = ENTRY.unpack_from(data, first + index * ENTRY.size)
        if stage != 5:
            raise ValueError("fixture stage changed")
        pos = payload + offset
        blob, kind = reviewer.extract(data[pos:pos+packed], raw)
        if hashlib.sha256(blob).hexdigest() != expected[0] or kind != expected[1]:
            raise ValueError(f"fixture changed: {name} #{index}")
        return blob, kind


def replay(client, reviewer, case):
    actual = reviewer.review(*read_case(client, reviewer, case))
    if actual != case[-1]:
        raise ValueError(f"case {case[:3]}: expected {case[-1]}, got {actual}")


def explain(client, reviewer, out, summary):
    candidates = []
    with (out / summary["report"]).open(encoding="utf8") as stream:
        for row in csv.DictReader(stream, delimiter="\t"):
            if row["kind"] == "dxil" and row["status"] == "rejected" and (
                    "pre-Fade structure rejected" in row["detail"]):
                candidates.append((summary["file"], summary["table"], int(row["index"]),
                                   (row["sha256"], row["kind"])))
    if not candidates:
        return
    dxc = ROOT / "_deps/dxc-bin/bin/x64/dxc.exe"
    audit = DLL.with_name("pre_fade_fmin_audit.exe")
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        binary = Path(tmp) / "sample.dxil"
        for case in random.Random(40).sample(candidates, min(32, len(candidates))):
            binary.write_bytes(read_case(client, reviewer, case)[0])
            with (Path(tmp) / (case[-1][0] + ".original.ll")).open("wb") as ir:
                subprocess.run([dxc, "-dumpbin", binary], stdout=ir, check=True)
        result = subprocess.run([audit, ".", "--instances"], cwd=tmp, check=True,
                                capture_output=True, text=True, encoding="utf8")
    name = summary["report"].replace(".tsv", ".instances.tsv")
    (out / name).write_text(result.stdout.split("\ninstances\n", 1)[1], encoding="utf8")
    summary["instance_sample"] = name


def summarize(path, name, record):
    first, count, payload, end = record
    counts, reasons = Counter(), Counter()
    cases = {}
    digests = set()
    with path.open(encoding="utf8") as stream:
        for row in csv.DictReader(stream, delimiter="\t"):
            result = tuple(row[k] for k in ("sha256", "kind", "status", "detail"))
            sha, kind, status, detail = result
            counts[status] += 1
            if status not in ("patched", "rejected"):
                continue
            case = (name, first - 4, int(row["index"]), result)
            digests.add(sha)
            reason = detail if status == "rejected" else "patch sites " + detail.split(":")[0]
            reasons[reason] += 1
            cases.setdefault((kind, status, reason), case)
    return dict(file=name, table=first-4, records=count, payload=payload, end=end,
                pixel_rows=sum(counts.values()), unique_decisions=len(digests),
                outcomes=dict(counts), reasons=dict(reasons), report=path.name), list(cases.values())


def finish(client, out, reviewer, tables, cases, log, limited):
    issues = []
    if limited:
        issues.append("partial scan")
    if not log:
        issues.append("no active shader library inventory from UE")
    expected = Counter(item["unique"] for item in log)
    actual = Counter(t["records"] for t in tables)
    if expected - actual:
        issues.append(f"unaccounted UE library counts: {dict(expected - actual)}")
    if not tables or any(set(t["outcomes"]) - {"patched", "rejected"} for t in tables):
        issues.append("missing archives or invalid records")
    for status in ("patched", "rejected"):
        if not any(c[-1][1:3] == ("dxil", status) for c in cases):
            issues.append(f"no dxil {status} results")
    if not issues:
        try:
            for case in cases:
                replay(client, reviewer, case)
        except (OSError, ValueError) as exc:
            issues.append(f"sample verification failed: {exc}")
    report = dict(libraries=log, tables=tables, blockers=issues,
                  rows=sum(t["pixel_rows"] for t in tables),
                  patched=sum(t["outcomes"].get("patched", 0) for t in tables))
    (out / "summary.json").write_text(json.dumps(report, indent=2), encoding="utf8")
    if issues:
        print(*issues, sep="\n")
        return 2
    print(f"{len(cases)} current shader samples rechecked")
    return 0


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("game", type=Path)
    parser.add_argument("--jobs", type=int, default=6)
    parser.add_argument("--limit", type=int)
    args = parser.parse_args()
    if not 1 <= args.jobs <= 32 or (args.limit is not None and args.limit <= 0):
        parser.error("invalid jobs or limit")
    client = args.game.resolve() / "Client"
    reviewer = Reviewer(DLL)
    root = ROOT / "out"
    root.mkdir(exist_ok=True)
    out = Path(tempfile.mkdtemp(dir=root, prefix="shaders-"))
    print(out, flush=True)
    log_path = client / "Saved/Logs/Client.log"
    log = libraries(log_path) if log_path.exists() else []
    tables, cases = [], []
    paths = list(packages(client))
    stamps = [(p, p.stat().st_mtime_ns, p.stat().st_size) for p in paths]
    for path in paths:
        name = path.relative_to(client).as_posix()
        with path.open("rb") as stream, mmap.mmap(stream.fileno(), 0, access=mmap.ACCESS_READ) as data:
            records = list(archives(data))
            if not records:
                raise ValueError(f"no supported archive in {name}")
            for record in records:
                report = out / f"{len(tables):02d}.tsv"
                print(name, record[1], flush=True)
                stats = run_table(data, record, reviewer, args.jobs, report, args.limit)
                summary, selected = summarize(report, name, record)
                summary.update(material_groups(data, summary["table"], report, reviewer))
                explain(client, reviewer, out, summary)
                print(stats, flush=True)
                tables.append(summary)
                cases.extend(selected)
    if stamps != [(p, p.stat().st_mtime_ns, p.stat().st_size) for p in packages(client)]:
        raise RuntimeError("package set changed during scan")
    return finish(client, out, reviewer, tables, cases, log, args.limit)


if __name__ == "__main__":
    raise SystemExit(main())
