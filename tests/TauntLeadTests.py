import importlib.util
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location("taunt_leads", Path(__file__).resolve().parents[1] / "scripts" / "find-taunt-leads.py")
taunt = importlib.util.module_from_spec(spec)
spec.loader.exec_module(taunt)


def literal(value):
    return {"kind": 0x24, "raw": 0, "asFloat": float(value)}


def flag(n, kind=0x20):
    return {"kind": kind, "raw": 0, "asFloat": float(n)}


def variable(identifier):
    return {"kind": 1, "raw": identifier}


def observation(site, path, destination, left=None, comparison=False):
    zero = literal(0)
    return {"site": site, "path": path, "comparison": comparison, "opcode": 0x15 if comparison else 1,
            "left": left or literal(1), "right": zero, "destination": destination}


class TauntLeadTests(unittest.TestCase):
    def report(self):
        root = lambda index: [["animation", index]]
        child = [["animation", 3], ["child", 0], ["animation", 1]]
        return {"character": "bigband", "actorName": "BigBand", "foitSha256": "a" * 64,
                "rootAnimationNames": ["Idle", "s.Taunt", "Taunt_End", "s.Super1"],
                "observations": [
                    observation("Taunt_End[2]", root(2), flag(68)),                   # lingering buff
                    observation("s.Super1[3]", root(3), literal(0), left=flag(68), comparison=True),
                    observation("s.Super1[3]", root(3), flag(68), left=literal(0)),   # consumed
                    observation("Taunt_End[2]", root(2), flag(25)),                   # unread
                    observation("s.Taunt[1]", root(1), variable(0x70), left=literal(3)),
                    observation("Idle[0]", root(0), literal(0), left=variable(0x70), comparison=True),
                    observation("s.Taunt[1]", root(1), literal(5)),                   # literal destination: ignored
                    observation("s.Taunt[1]", root(1), {"kind": 2, "raw": 4}),        # global table: ignored
                    observation("s.Super1[3] / child#0 / Taunt_FX[1]", child, flag(68)),  # child storage is separate
                    observation("s.Salvo[4] / child#1 / Missile[0]", [["animation", 4], ["child", 1], ["animation", 0]],
                                literal(0), left=flag(68, 0x20 | 0x08), comparison=True),  # child reads the fighter's flag
                ]}

    def test_reports_taunt_writes_with_their_readers_rarest_first(self):
        summary = taunt.leads(self.report())
        self.assertEqual(summary["tauntAnimations"], ["s.Taunt", "Taunt_End"])
        leads = [(lead["table"], lead["class"], lead["id"]) for lead in summary["leads"]]
        self.assertEqual(leads, [("root", "flag", 68), ("root", "variable", "0x70"), ("root", "flag", 25),
                                 ("child#0", "flag", 68)])
        buff = summary["leads"][0]
        self.assertEqual(buff["readSitesOutsideTaunt"], ["s.Super1[3]"])
        self.assertEqual(buff["writeSitesOutsideTaunt"], ["s.Super1[3]"])
        self.assertEqual(buff["tauntWrites"], ["Taunt_End[2]"])
        self.assertEqual(buff["writtenConstants"], {"1.0": 1, "0.0": 1})
        self.assertEqual(buff["sameIdReadSitesInOtherTables"], ["s.Salvo[4] / child#1 / Missile[0] (child#1, kind 0x28)"])
        self.assertEqual(summary["leads"][2]["readCountOutsideTaunt"], 0)
        self.assertEqual(summary["leads"][2]["sameIdReadsInOtherTables"], 0)
        self.assertIn("flag 68", taunt.render(summary))

    def test_rejects_non_integral_flag_operands(self):
        self.assertIsNone(taunt.operand_key("root", flag(2.5)))
        self.assertIsNone(taunt.operand_key("root", literal(3)))
        self.assertEqual(taunt.operand_key("root", flag(7, 0x20 | 0x90)), ("root", "flag", 0xB0, 7))


if __name__ == "__main__":
    unittest.main()
