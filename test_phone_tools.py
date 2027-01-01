"""Host-only tests. No device, progress, or game data required."""
import asyncio
import hashlib
import json
from pathlib import Path
import tempfile
import unittest
import zipfile

from phone_saves import ROOT, save_copy
from report import displayed


class Slots:
    def __init__(self):
        self.entries = {"BLJS10001GAME": {"GAME": b"progress", "PARAM.SFO": b"metadata"},
                        "BLJS10001GHOST00": {"GHOST": b"ghost"},
                        "BLJS10001REPLAY05": {"REPLAY": b"replay"},
                        "unrelated": {"ignore": b"private"}}
        self.changed = self.symlink = False
        self.stamp = 1

    async def listdir(self, directory):
        return list(self.entries if directory == ROOT else self.entries[directory.split("/")[-1]])

    async def stat(self, path):
        tail = path.removeprefix(ROOT + "/")
        if path == ROOT or ROOT.startswith(path + "/") or tail in self.entries:
            return {"st_ifmt": "S_IFDIR"}
        slot, part = tail.split("/")
        return {"st_ifmt": "S_IFLNK" if self.symlink else "S_IFREG", "st_mtime": self.stamp,
                "st_size": len(self.entries[slot][part])}

    async def get_file_contents(self, path):
        if self.changed:
            self.stamp += 1
        slot, part = path.split("/")[-2:]
        return self.entries[slot][part]


class Backup(unittest.IsolatedAsyncioTestCase):
    async def test_copy(self):
        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder)/"my-save.zip"
            self.assertEqual(await save_copy(Slots(), target), (3, 4))
            with zipfile.ZipFile(target) as z:
                hashes = json.loads(z.read("SHA256.json"))
                self.assertEqual(set(z.namelist()), set(hashes) | {"SHA256.json"})
                self.assertFalse(any("unrelated" in p for p in hashes))
                self.assertEqual(z.read("savedata/BLJS10001GAME/GAME"), b"progress")
                for name, value in hashes.items():
                    self.assertEqual(hashlib.sha256(z.read(name)).hexdigest(), value)
            prior = target.read_bytes()
            with self.assertRaises(FileExistsError):
                await save_copy(Slots(), target)
            self.assertEqual(prior, target.read_bytes())

    async def test_interrupted(self):
        class Interrupted(Slots):
            async def get_file_contents(self, path):
                if path.endswith("/REPLAY"):
                    raise asyncio.CancelledError()
                return await super().get_file_contents(path)

        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder)/"interrupted.zip"
            with self.assertRaises(asyncio.CancelledError):
                await save_copy(Interrupted(), target)
            self.assertFalse(target.exists())

    async def test_partial(self):
        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder)/"partial.zip"
            for condition in ["changed", "symlink", "unexpected", "missing", "empty", "no_saves"]:
                inputs = Slots()
                if condition == "unexpected":
                    inputs.entries["BLJS10001GAME"]["../unexpected"] = b"invalid"
                elif condition == "missing":
                    del inputs.entries["BLJS10001GAME"]["GAME"]
                elif condition == "empty":
                    inputs.entries["BLJS10001GAME"]["GAME"] = b""
                elif condition == "no_saves":
                    inputs.entries.clear()
                else:
                    setattr(inputs, condition, True)
                with self.assertRaises(ValueError):
                    await save_copy(inputs, target)
                self.assertFalse(target.exists())


class Timing(unittest.TestCase):
    def test_phases(self):
        row = ("screen phase={} intervals={} elapsedMs={} p95=17 p99=33 worst=50.01 "
               "over20=2 over40=1 dropped=1 unordered=0\n")
        report = displayed(row.format("menu", 120, "2000.00") + row.format("race", 120, "4000.00")
                           + row.format("menu", 30, "500.00"))
        self.assertEqual(report["menu"]["dropped"], 2)
        for name, expected in [("menu", 60), ("race", 30)]:
            self.assertEqual(report[name]["intervals"] * 1000 / report[name]["ms"], expected)
        self.assertFalse(displayed("frame intervals=300 over20ms=9 over40ms=4"))


if __name__ == "__main__":
    unittest.main()
