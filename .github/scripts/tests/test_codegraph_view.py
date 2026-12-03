"""The offline view joins existing tree/profile identities without inventing heat."""
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
SPEC = importlib.util.spec_from_file_location("codegraph", ROOT / "tools/scripts/codegraph.py")
view = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(view)


class CodegraphView(unittest.TestCase):
    def test_join_and_missing_observations(self):
        tree = {"status": "ok", "tree": {"id": 0, "type": "App", "children": [
            {"id": 9007199254740993, "type": "ns::Particle", "name": "play", "childCount": 4}]},
            "classes": [{"type": "App", "instances": 1, "bases": [], "inheritanceAvailable": False},
                        {"type": "ns::Particle", "instances": 340, "bases": ["Node"], "inheritanceAvailable": True}]}
        profile = {"status": "ok", "supported": True, "seconds": 10, "samples": 1000,
                   "nodes": [{"id": "0", "type": "App", "samples": 123},
                             {"id": "9007199254740993", "type": "ns::Particle", "samples": 81}],
                   "classes": [{"type": "ns::Particle", "samples": 81}, {"type": "Retired", "samples": 10}]}
        text = view.render(tree, profile)
        self.assertIn("App #0 12.3%", text)
        self.assertIn("ns::Particle (play) #9007199254740993 8.1%", text)
        self.assertIn("ns::Particle ×340 8.1% : Node", text)
        self.assertIn("App ×1 n/a : unavailable", text)
        self.assertIn("Retired ×? 1.0% : unavailable (profile only", text)
        self.assertIn("4 children omitted", text)
        profile["nodes"][0]["type"] = "DifferentGeneration"
        self.assertIn("App #0 n/a", view.render(tree, profile))
        self.assertIn("Heat unavailable: unsupported", view.render(tree, {"status": "error", "message": "unsupported"}))
        profile["samples"] = 0
        self.assertNotIn("12.3%", view.render(tree, profile))

    def test_payload_and_missing_classes(self):
        tree = {"status": "ok", "tree": {"id": 0, "type": "Node"}, "classes": []}
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "tree.json"
            for value in (tree, {"content": [{"type": "text", "text": json.dumps(tree)}]},
                          {"result": {"content": [{"type": "text", "text": json.dumps(tree)}]}}):
                path.write_text(json.dumps(value), encoding="utf-8")
                self.assertEqual(view.payload(path), tree)
        with self.assertRaisesRegex(ValueError, "includeClasses"):
            view.render({"status": "ok", "tree": tree["tree"]})


if __name__ == "__main__":
    unittest.main()
