"""Host-only tests. No device, progress, or game data required."""
import asyncio
import hashlib
import json
from pathlib import Path
import tempfile
import unittest
import zipfile

from phone_saves import ROOT, save_copy
from report import av_runs, diagnostic_windows, displayed, print_courses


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
    def test_av_runs(self):
        from contextlib import redirect_stdout
        from io import StringIO
        row = ("AV timing course={} visit={} complete={} intervals={} elapsedMs={} fps=60.000 "
               "p50=17 p95=33 p99=250 worst=355.0 over20=8 over40=2 dropped=1 unordered=0\n")
        log = (row.format(3, 1, 0, 40, 2000) + row.format(3, 2, 1, 3600, 60000)
               + row.format(5, 3, 1, 1800, 60002) + row.format(0, 4, 1, 99, 60004)
               + "body frame=600 course=5 submitted=78 visible=30 transforms=6 seen=4 cube=21 live=21 skipped=0")
        runs = list(av_runs(log))
        self.assertEqual([r["complete"] for r in runs], [False, True, True])
        self.assertEqual(runs[0]["fps"], 20)
        self.assertEqual(runs[1]["fps"], 60)
        self.assertEqual(runs[2]["course"], "Seaside Route 765")
        output = StringIO()
        with redirect_stdout(output):
            print_courses(log)
        self.assertIn("Mist Falls | 1 | partial", output.getvalue())
        self.assertIn("17/33/250+", output.getvalue())
        self.assertIn("live reflection draws 21/21", output.getvalue())

    def test_visit_diagnostics(self):
        log = """  0.000  audio blocks=10 gaps=2 queueFull=1
 10.400  audio blocks=375 gaps=10 queueFull=9
 10.400  effects jobs=365 mixUs=9000 over=200 worstUs=14000 longest=2
 10.500  ticks=6 thermal=1
 15.500  bank stream=6 visit=8 n=120 guest=5.00 wait=6.00 overCPU=6
 16.000  submit phase=3 course=5 visit=7 n=120 sync=1 encode=2 drawable=3 final=1 queue=0 gpu=8 overGPU=2
 17.000  submit phase=9 course=5 visit=8 n=120 sync=1 encode=2 drawable=3 final=1 queue=0 gpu=10 overGPU=3
 18.000  submit phase=0 course=5 visit=8 n=120 sync=1 encode=2 drawable=3 final=1 queue=0 gpu=90 overGPU=120
 20.400  audio blocks=2250 gaps=12 queueFull=11
 20.401  effects jobs=1873 mixUs=1200 over=9 worstUs=8100 longest=1
 20.500  ticks=7 thermal=2
 70.004  AV timing course=5 visit=8 complete=1 intervals=3477 elapsedMs=60000.0
 70.400  audio blocks=4125 gaps=92 queueFull=91"""
        name, visit, cpu, gpu, audio, effects, states = next(diagnostic_windows(log))
        self.assertEqual((name, visit), ("Seaside Route 765", 8))
        self.assertEqual((cpu["frames"], cpu["guest"], gpu["gpu"], gpu["over"]), (120,600,1200,3))
        self.assertEqual((audio["gaps"], audio["blocks"], audio["queueFull"]), (2,1875,2))
        self.assertEqual((effects["jobs"], effects["slow"], effects["longest"]), (1873,9,1))
        self.assertEqual(states, [1,2])
        self.assertEqual(cpu["samples"], 0)
        timed = log.replace("overCPU=6", "overCPU=6 cpuSamples=120 threadMs=2.50")
        split = next(diagnostic_windows(timed))[2]
        self.assertEqual((split["runTotal"], split["wallTotal"], split["samples"]), (300,600,120))
        incomplete = timed.replace("cpuSamples=120", "cpuSamples=119")
        self.assertFalse(next(diagnostic_windows(incomplete))[2]["samples"])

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
