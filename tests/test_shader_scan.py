# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 WuwaTFR contributors

import contextlib
import hashlib
import io
import json
import struct
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from unittest.mock import Mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import shader_scan as scan


def archive():
    payload = bytes(256)
    entries = scan.ENTRY.pack(0, 128, 150, 5) + scan.ENTRY.pack(128, 128, 150, 0)
    content = (struct.pack("<II", 2, 1) + bytes(20) + struct.pack("<I", 2) +
               bytes(40) + struct.pack("<I", 1) + bytes(16) + struct.pack("<I", 2) +
               entries + bytes(8) + payload)
    return struct.pack("<QQQI", 0, len(content), len(content), 0) + bytes(25) + content


def container(stage=0):
    code = struct.pack("<II", stage << 16 | 0x50, 2)
    return b"DXBC" + bytes(16) + struct.pack("<IIII", 1, 52, 1, 36) + b"SHEX" + struct.pack("<I", 8) + code


class ScanTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.reviewer = scan.Reviewer(scan.DLL)

    def test_lz4(self):
        self.assertEqual(self.reviewer.unpack(b"\x14a\x01\x00\x50bcdef", 14),
                         b"aaaaaaaaabcdef")
        for block in (b"", b"\x10", b"\x10a\0\0", b"\x10a\2\0", b"\xf0\xff",
                      b"\x1fa\1\0\xff", b"\x14a\1\0\x50bcdef"):
            with self.assertRaises(ValueError):
                self.reviewer.unpack(block, 13)

    def test_table(self):
        data = archive()
        record, = scan.archives(data)
        self.assertEqual(record[1:], (2, len(data)-256, len(data)))
        self.assertEqual(len(list(scan.archives(data + data))), 2)
        for index in (8, 16, record[0]-4, record[0]+17, record[0]+16):
            bad = bytearray(data)
            bad[index] = 255
            self.assertFalse(list(scan.archives(bad)))
        self.assertFalse(list(scan.archives(data[:-1])))

    def test_container(self):
        data = container()
        self.assertEqual(scan.pixel_container(data), "dxbc")
        for invalid in (data[:-1], data+b"x", container(1), data[:32]+bytes(4)+data[36:]):
            self.assertIsNone(scan.pixel_container(invalid))
        with self.assertRaises(ValueError):
            self.reviewer.extract(data*2, len(data)*2)

    def test_uniform_names(self):
        payload = struct.pack("<II", 1, 9) + b"Material\0"
        tag = b"u" + struct.pack("<I", len(payload)) + payload
        trailer = tag + struct.pack("<I", len(tag)+4)
        self.assertEqual(scan.uniform_names(trailer), (b"Material",))
        self.assertFalse(scan.uniform_names(trailer[:-1]))
        self.assertFalse(scan.uniform_names(trailer.replace(b"Material\0", b"Materialx")))
        self.assertFalse(scan.uniform_names(trailer.replace(b"\x09", b"\xff")))

    def test_validation(self):
        ir = (scan.ROOT / "tests/fixtures/fade_primitive_validation.ll").read_bytes()
        self.assertEqual(self.reviewer.review(ir, "ll")[2:], ("patched", "1:0b0@4:0b0@8"))
        self.assertEqual(self.reviewer.review(b"unrecognized", "ll")[2], "rejected")
        self.assertEqual(self.reviewer.review(container(), "dxbc")[2], "unsupported")

    def test_rotated_log(self):
        encode = bytes(i ^ (239 if i % 2 else 165) for i in range(256))
        with tempfile.TemporaryDirectory() as directory:
            logs = Path(directory)
            startup = (b"Log file open, [2026.12.24-21.38.35]\r\n"
                       b"LogShaderLibrary: Display: Using ../../../Client/Content/"
                       b"ShaderArchive-Client-PCD3D_SM6.ushaderbytecode for material "
                       b"shader code. Total 5533 unique\r\n")
            continuation = (b"[2026.12.24-21.52.33:702][322][GameThread]"
                            b"Log file open, [2026.12.24-21.52.33]\r\n")
            (logs / "Client-backup-2026.12.24-21.38.35-2026.12.24-21.52.33.log").write_bytes(
                b"\x00TP" + startup.translate(encode))
            active = logs / "Client.log"
            active.write_bytes(b"\xa5\xf1\xf5" + continuation.translate(encode))
            self.assertEqual(scan.libraries(active), [
                {"archive": "ShaderArchive-Client-PCD3D_SM6.ushaderbytecode", "unique": 5533}])
            (logs / "Client-backup-2026.12.24-21.38.35-2026.12.24-21.52.33.log").unlink()
            with self.assertRaises(ValueError):
                scan.libraries(active)

    def test_worker_lifetime(self):
        ir = (scan.ROOT / "tests/fixtures/fade_primitive_validation.ll").read_bytes()
        expected = self.reviewer.review(ir, "ll")
        for _ in range(2):
            with ThreadPoolExecutor(3) as pool:
                results = list(pool.map(self.reviewer.review, [ir]*6, ["ll"]*6))
            self.assertEqual(results, [expected]*6)

    def test_current_scan(self):
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory)
            data = archive()
            record, = scan.archives(data)
            (out / "current.pak").write_bytes(data)
            reviewer = Mock()
            reviewer.extract.return_value = (b"current", "dxil")
            reviewer.runtime_hash.return_value = "identity"
            result = (hashlib.sha256(b"current").hexdigest(), "dxil", "patched", "1")
            reviewer.review.return_value = result
            report = out / "report.tsv"
            scan.run_table(data, record, reviewer, 1, report)
            summary, cases = scan.summarize(report, "current.pak", record)
            self.assertEqual(summary["outcomes"], {"patched": 1})
            self.assertEqual(cases, [("current.pak", record[0]-4, 0, result)])
            rejected = (*result[:2], "rejected", "unsupported")
            reviewer.review.return_value = rejected
            other = out / "other.tsv"
            scan.run_table(data, record, reviewer, 1, other)
            updated, current = scan.summarize(other, "current.pak", record)
            self.assertEqual(current[0][-1], rejected)
            with self.assertRaises(ValueError):
                scan.replay(out, reviewer, cases[0])
            scan.replay(out, reviewer, current[0])
            self.assertEqual(updated["outcomes"], {"rejected": 1})

    def test_same_scan_recheck(self):
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory)
            record, = scan.archives(archive())
            results = []
            for name, status in (("a", "patched"), ("b", "rejected")):
                (out / name).write_bytes(archive())
                results.append((hashlib.sha256(name.encode()).hexdigest(), "dxil", status, "detail"))
            cases = [(name, record[0]-4, 0, result) for name, result in zip("ab", results)]
            reviewer = Mock()
            reviewer.extract.side_effect = [(b"a", "dxil"), (b"b", "dxil"), (b"changed", "dxil")]
            reviewer.review.side_effect = results
            tables = [dict(records=2, pixel_rows=1, outcomes={r[2]: 1}) for r in results]
            args = (out, out, reviewer, tables, cases, [{"unique": 2}]*2, None)
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(scan.finish(*args), 0)
                self.assertEqual({p.name for p in out.iterdir()}, {"a", "b", "summary.json"})
                self.assertEqual(scan.finish(*args), 2)
            report = json.loads((out / "summary.json").read_text(encoding="utf8"))
            self.assertIn("sample verification failed", report["blockers"][0])

    def test_incomplete_scan(self):
        with tempfile.TemporaryDirectory() as directory, contextlib.redirect_stdout(io.StringIO()):
            out = Path(directory)
            table = dict(records=2, pixel_rows=2, outcomes={"patched": 1, "rejected": 1})
            log = [{"unique": 2}]
            cases = [("file", 0, i, ("sha", "dxil", status, "detail"))
                     for i, status in enumerate(table["outcomes"])]
            for reason, tables, samples, inventory, limit in (
                    ("partial scan", [table], cases, log, 1),
                    ("no active shader library", [table], cases, [], None),
                    ("unaccounted UE", [table], cases, log*2, None),
                    ("no dxil rejected", [table], cases[:1], log, None),
                    ("no dxil patched", [table], cases[1:], log, None),
                    ("invalid records", [dict(table, outcomes={"invalid": 1})], cases, log, None)):
                with self.subTest(reason=reason):
                    self.assertEqual(scan.finish(out, out, self.reviewer, tables, samples, inventory, limit), 2)
                    report = json.loads((out / "summary.json").read_text(encoding="utf8"))
                    self.assertIn(reason, report["blockers"][0])


if __name__ == "__main__":
    unittest.main()
