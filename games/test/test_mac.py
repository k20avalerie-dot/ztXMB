#!/usr/bin/python3 -I
"""zrn-games on macOS against pretend emulator applications: test_mac.py ZRN_GAMES

Everything happens in a temporary home. test_games.py has the rest; it needs Linux."""
import json, os, plistlib, signal, subprocess, sys, tempfile, time, unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOOL = Path(sys.argv[1]).resolve()
source = (HERE / "test_games.py").read_text().split("\nFIRMWARE = ")[0]  # the makers of discs
exec(compile(source, "test_games.py", "exec"), globals())
FAKE = """#!/usr/bin/python3 -I
import json, os, sys, time
json.dump(sys.argv[1:], open(os.environ["SAID"], "w"))
if os.path.exists(os.environ["SAID"] + ".stay"): time.sleep(60)
"""


@unittest.skipUnless(sys.platform == "darwin", "for macOS")
class Mac(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.home = Path(self.tmp.name).resolve() / "home"
        self.apps, self.said = self.home / "Applications", self.home / "said"
        self.support = self.home / "Library/Application Support"
        for app, bundle, program in (("PCSX2-v2.4.0", "net.pcsx2.pcsx2", "PCSX2"),
                                     ("DuckStation", "com.github.stenzek.duckstation", "DuckStation"),
                                     ("Dolphin", "org.dolphin-emu.dolphin", "Dolphin"),
                                     ("RPCS3", "net.rpcs3.rpcs3", "rpcs3")):
            top = self.apps / f"{app}.app/Contents"
            (top / "MacOS").mkdir(parents=True)
            (top / "Info.plist").write_bytes(plistlib.dumps({"CFBundleIdentifier": bundle, "CFBundleExecutable": program}))
            (top / "MacOS" / program).write_text(FAKE)
            (top / "MacOS" / program).chmod(0o755)
        self.env = {"HOME": str(self.home), "PATH": "/usr/bin:/bin", "SAID": str(self.said),
                    "ZRN_APPS_DIRS": str(self.apps), "TMPDIR": self.tmp.name}

    def tearDown(self):
        self.tmp.cleanup()

    def game(self, path, data):
        p = self.home / "Games" / path
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data)

    def call(self, *a, ok=True):
        r = subprocess.run([str(TOOL), *a], env=self.env, capture_output=True, text=True, timeout=60)
        self.assertEqual(r.returncode == 0, ok, r.stdout + r.stderr)
        return r.stdout

    def lines(self, *a):
        return [json.loads(s) for s in self.call(*a).splitlines()]

    def bios(self):
        self.game("BIOS/one.bin", (b"Sony Computer Entertainment System ROM Version 3.0 09/09/96 A").ljust(512 << 10, b"\0"))
        rom = bytearray(1 << 20)
        entries = [(b"RESET", 64), (b"ROMVER", 16)]
        for i, (name, size) in enumerate(entries):
            rom[i * 16:i * 16 + 16] = name.ljust(10, b"\0") + b"\0\0" + size.to_bytes(4, "little")
        rom[64:78] = b"0160AC20020207"
        self.game("BIOS/two.bin", bytes(rom))

    def test_systems(self):
        found = {s["system"]: s for s in self.lines("systems")}
        self.assertEqual(set(found), {"ps3", "ps2", "ps1", "gc", "wii"})
        self.assertTrue(all(s["installed"] for s in found.values()))
        self.assertTrue(found["gc"]["ready"])
        self.assertIn("BIOS", found["ps2"]["why"])

    def test_nothing_installed(self):
        self.env["ZRN_APPS_DIRS"] = str(self.home / "none")
        self.assertFalse(any(s["installed"] for s in self.lines("systems")))

    def test_dolphin(self):
        self.game("GameCube/a.iso", nintendo(b"GAFE01", b"A Game", False))
        g, = self.lines("list")
        self.assertEqual((g["name"], g["ready"]), ("A Game", True))
        self.call("run", g["id"])
        self.assertEqual(json.loads(self.said.read_text()), ["-b", "-e", g["path"]])
        self.assertIn("Metal", (self.support / "Dolphin/Config/Dolphin.ini").read_text())
        self.assertFalse((self.home / ".config/dolphin-emu").exists())

    def test_playstation(self):
        self.bios()
        self.game("PS1/one.iso", iso({"SYSTEM.CNF": b"BOOT = cdrom:\\SLUS_000.01;1\r\n"}))
        self.game("PS2/two.iso", iso({"SYSTEM.CNF": b"BOOT2 = cdrom0:\\SLUS_200.01;1\r\n"}))
        for g in self.lines("list"):
            self.assertTrue(g["ready"], g)
            self.call("run", g["id"])
            said = json.loads(self.said.read_text())
            self.assertEqual(said[-2:], ["--", g["path"]])
        self.assertTrue((self.support / "PCSX2/inis/PCSX2.ini").is_file())
        self.assertTrue((self.support / "DuckStation/settings.ini").is_file())

    def test_settings_of_one_game(self):
        self.bios()
        self.game("PS1/one.iso", iso({"SYSTEM.CNF": b"BOOT = cdrom:\\SLUS_000.01;1\r\n"}))
        g, = self.lines("list")
        s = next(s for s in self.lines("settings", g["id"]) if s.get("choices"))
        self.call("set", g["id"], s["key"], s["choices"][-1]["id"])
        self.call("run", g["id"])
        said = json.loads(self.said.read_text())
        self.assertEqual(said[0], "-dataroot")
        self.assertFalse(Path(said[1]).exists(), "the private settings are gone afterwards")

    def test_kill(self):
        (self.home / "said.stay").touch()
        self.game("Wii/a.iso", nintendo(b"RAFE01", b"B Game", True))
        g, = self.lines("list")
        p = subprocess.Popen([str(TOOL), "run", g["id"]], env=self.env, stdout=subprocess.DEVNULL)
        end = time.monotonic() + 20
        while not self.said.exists() and time.monotonic() < end:
            time.sleep(0.05)
        self.call("run", g["id"], ok=False)  # it is running already
        self.call("kill", g["id"])
        p.wait(20)
        left = subprocess.run(["/bin/ps", "-axo", "command="], capture_output=True, text=True).stdout
        self.assertNotIn(str(self.apps), left)

    def test_no_windows(self):
        self.game("x.exe", b"MZ")
        self.assertIn("Windows", self.call("add", str(self.home / "Games/x.exe"), ok=False))


if __name__ == "__main__":
    unittest.main(argv=sys.argv[:1])
