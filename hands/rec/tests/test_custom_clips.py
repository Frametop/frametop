"""Custom training clips, per-take descriptions and their public export. No headset or network."""
import json
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from hands.rec import hub, session, takes, validate
from hands.rec.tests.test_validate import SESSION, make_session


class ClipTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.base = tmp.name
        make_session(self.base)
        self.store = takes.Store(self.base)

    def test_custom_round(self):
        description = "Left hand | <spread> and close"
        runner = session.Session(self.base, self.store.profile(), {"description": description},
                                 "room", session.CUSTOM_SCRIPT, dry_run=True, button=False,
                                 speed=100, next_after=0.01)
        panel = []
        runner.print = panel.append
        with mock.patch.object(session, "host_path", return_value=None):
            runner.start()
            runner.join(15)
        self.assertEqual(runner.state, "done")
        sid = Path(runner.session_dir).name
        meta = takes.read_json(hub.meta_path(self.store, sid))
        self.assertTrue(meta["custom"])
        self.assertNotIn("bounty", meta)
        self.assertNotIn("debug", meta)
        self.assertEqual(meta["consent"]["kind"], "public")
        self.assertEqual(meta["record_hz"], 30)
        self.assertNotIn(description, json.dumps(meta))
        self.assertNotIn(description, str(panel))
        size, clip = self.store.takes(sid)
        self.assertEqual(size["section"], "hand-size")
        self.assertEqual(size["description"], "")
        self.assertEqual(clip["description"], description)
        with self.assertRaises(ValueError):
            self.store.describe_take(sid, clip["id"], "   ")
        self.store.describe_take(sid, clip["id"], "Now the right hand")
        self.assertEqual(self.store.take_meta(sid, clip["id"])["description"], "Now the right hand")
        self.store.delete_take(sid, clip["id"])
        with self.assertRaises(ValueError):
            self.store.describe_take(sid, clip["id"], "stale edit")

    def test_required(self):
        for value in ("  ", "x" * (takes.DESCRIPTION_LIMIT + 1), "bad\x00text", None):
            with self.assertRaises(ValueError):
                session.Session(self.base, {}, {"description": value}, "auto", session.CUSTOM_SCRIPT, dry_run=True)

    def test_edit_in_review(self):
        try:
            from hands.rec import ft_handrec
        except ImportError as e:
            self.skipTest(f"no PySide6: {e}")
        backend = ft_handrec.Backend(self.store, {"dry_run": True}, hub_dry_run=True)
        row = backend.takeList(SESSION)[0]
        self.assertTrue(row["canDescribe"])
        self.assertTrue(backend.describeTake(SESSION, row["id"], "Hands crossed"))
        backend._upload_queue.append(SESSION)
        self.assertFalse(backend.describeTake(SESSION, row["id"], "changed during upload"))
        self.assertEqual(backend.takeList(SESSION)[0]["description"], "Hands crossed")

    def test_testing_excluded(self):
        path = hub.meta_path(self.store, SESSION)
        meta = takes.read_json(path)
        meta["consent"] = {"kind": "testing"}
        takes.write_json(path, meta)
        with self.assertRaises(ValueError):
            self.store.describe_take(SESSION, "01-hand-size", "Private session")

    @unittest.skipUnless(takes.find_zstd(), "no zstd")
    def test_custom_upload(self):
        # Reuse the synthetic camera frames, with the free take in place of the second step.
        path = hub.meta_path(self.store, SESSION)
        meta = takes.read_json(path)
        meta["custom"] = True
        takes.write_json(path, meta)
        tid = meta["takes"][1]
        take = self.store.take_meta(SESSION, tid)
        take.update(section="custom-clip", title="Custom clip")
        takes.write_json(str(Path(self.store.take_dir(SESSION, tid)) / "take.json"), take)
        self.store.describe_take(SESSION, tid, "Two pinches")
        self.store.export(SESSION, low_priority=False)
        plan = hub.upload(self.store, SESSION, dry_run=True)
        self.assertEqual(plan["repo"], hub.dataset_id("public"))
        self.assertIn("Custom training clip", plan["commit_description"])
        self.assertNotIn("Two pinches", plan["commit_description"])

    @unittest.skipUnless(takes.find_zstd(), "no zstd")
    def test_description_export_and_upload(self):
        tid = "02-no-hands"
        self.store.describe_take(SESSION, tid, "old description")
        self.store.export(SESSION, low_priority=False)
        self.store.describe_take(SESSION, tid, "  Closed fist\nthen open  ")
        self.assertTrue(self.store.sessions()[0]["export_stale"])
        root = Path(self.store.export(SESSION, low_priority=False))
        manifest = takes.read_json(root / "manifest.json")
        self.assertNotIn("description", manifest["takes"][0])
        self.assertEqual(manifest["takes"][1]["description"], "Closed fist then open")
        self.assertEqual(takes.read_json(root / "takes" / tid / "take.json")["description"], "Closed fist then open")
        self.assertTrue(validate.validate(root).ok)
        plan = hub.upload(self.store, SESSION, dry_run=True)
        self.assertNotIn("Closed fist", plan["commit_description"])
        self.assertNotIn("Closed fist", plan["commit_message"])
        self.store.delete_range(SESSION, tid, 0, 10**15)
        self.store.export(SESSION, low_priority=False)
        for file in (root / "manifest.json", root / "takes" / tid / "take.json"):
            self.assertNotIn("Closed fist", file.read_text())
        self.store.describe_take(SESSION, tid, "")
        self.assertNotIn("description", self.store.take_meta(SESSION, tid))


if __name__ == "__main__":
    unittest.main()
