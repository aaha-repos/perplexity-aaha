# SPDX-License-Identifier: Apache-2.0
"""Offline tests for durable cloud references. No Podman or real account."""

import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import history


THREAD = "fixture-thread-1"
PROJECT = "fixture-project-1"


class FakeCLI:
    class Problem(Exception):
        pass

    def __init__(self, account="private@example.org"):
        self.user = account
        self.calls = []
        self.projects = []
        self.detail = dict(id=THREAD, title="Fixture", incognito=False, target="cloud")
        self.items = [
            dict(kind="user_message", text="private question"),
            dict(kind="step", title="hidden command"),
            dict(kind="answer_markdown", markdown="private reply"),
            dict(kind="sources", sources=[]),
            dict(kind="artifact", title="Report", link={"to": "asset", "asset_id": "test"}),
        ]

    def metadata(self, *args):
        self.calls.append(args)
        if args == ("status",):
            return dict(account={"email": self.user})
        if args == ("projects", "list"):
            return dict(projects=self.projects)
        if args[:2] == ("projects", "create"):
            self.projects.append(dict(id=PROJECT, title=args[2]))
            return self.projects[-1]
        if args == ("session", "show", THREAD):
            return self.detail
        raise AssertionError(args)

    def account_status(self):
        return dict(email=self.user)

    def capture(self, *args):
        self.calls.append(args)
        if args != ("session", "export", "--format", "jsonl", THREAD):
            raise AssertionError(args)
        return b"".join(json.dumps(dict(type="item", item=item)).encode() + b"\n" for item in self.items)


class HistoryTests(unittest.TestCase):
    def setUp(self):
        self.home = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.enterContext(patch.dict(os.environ, XDG_DATA_HOME=str(self.home)))
        self.cli = FakeCLI()
        self.history = history.History(self.cli)

    def save(self):
        self.history.check_project("")
        self.history.remember(THREAD, "", "light", "")

    def test_startup_is_inert(self):
        self.assertEqual(self.cli.calls, [])
        self.assertEqual(list(self.home.iterdir()), [])

    def test_project_and_saved_conversation_survive_new_broker(self):
        self.assertEqual(self.history.create_project("Fedora notes"), PROJECT)
        self.history.check_project(PROJECT)
        self.history.remember(THREAD, PROJECT, "example", "low")
        restarted = history.History(self.cli)
        data = restarted.list()
        self.assertEqual(data["projects"], [dict(id=PROJECT, title="Fedora notes")])
        self.assertEqual(data["chats"][0]["project"], PROJECT)
        self.assertEqual(data["chats"][0]["model"], "example")
        self.assertEqual(data["chats"][0]["effort"], "low")
        self.assertFalse(any(args[:1] == ("session",) for args in self.cli.calls))
        record = restarted.open_session(THREAD)
        self.assertEqual(record["title"], "Fixture")
        self.assertEqual(record["messages"], [dict(role="user", text="private question"),
                                               dict(role="assistant", text="private reply")])
        self.assertEqual([r["kind"] for r in record["items"]], ["sources", "artifact"])
        self.assertNotIn("hidden command", repr(record))
        self.assertEqual(restarted.path.stat().st_mode & 0o777, 0o600)
        self.assertEqual(restarted.path.parent.stat().st_mode & 0o777, 0o700)
        index = restarted.path.read_text()
        for value in ("private", self.cli.user, "Fedora notes", "Report", "Fixture"):
            self.assertNotIn(value, index)

    def test_account_change_cannot_reopen_saved_thread(self):
        self.save()
        other = FakeCLI("other@example.org")
        second = history.History(other)
        self.assertEqual(second.list()["chats"], [])
        with self.assertRaises(history.HistoryProblem):
            second.open_session(THREAD)
        self.assertFalse(any(args[:1] == ("session",) for args in other.calls))

    def test_no_account_no_index(self):
        self.cli.user = None
        with self.assertRaises(history.HistoryProblem):
            self.history.check_project("")
        with self.assertRaises(history.HistoryProblem):
            self.history.list()
        self.assertEqual(list(self.home.iterdir()), [])

    def test_project_error_preserves_chats_and_clears_stale_project_ids(self):
        self.save()
        self.history.create_project("Example")
        before = self.history.list()
        self.assertNotIn("projectsUnavailable", before)
        with patch.object(self.cli, "metadata", side_effect=self.cli.Problem("private")):
            data = self.history.list()
        self.assertEqual(data, dict(chats=before["chats"], projects=[], projectsUnavailable=True))
        self.history.check_project("")
        with self.assertRaises(history.HistoryProblem):
            self.history.check_project(PROJECT)
        self.assertEqual(self.history.list(), before)
        self.history.check_project(PROJECT)

    def test_malformed_project_list_preserves_saved_chats(self):
        self.save()
        before = self.history.list()
        self.assertEqual(before["projects"], [])
        self.assertNotIn("projectsUnavailable", before)
        for response in (None, {}, [dict(id=PROJECT, title="Valid"), dict(title="No ID")]):
            with self.subTest(response=response), patch.object(self.cli, "metadata", return_value=response):
                self.assertEqual(self.history.list(),
                                 dict(chats=before["chats"], projects=[], projectsUnavailable=True))

    def test_only_known_ids_and_titles(self):
        for title in ("", " ", "--help", "-other", "ab\ncd", "x" * 129):
            with self.assertRaises(history.HistoryProblem):
                self.history.create_project(title)
        with self.assertRaises(history.HistoryProblem):
            self.history.check_project(PROJECT)
        with self.assertRaises(history.HistoryProblem):
            self.history.check_thread("last")
        self.assertFalse(any(args[0] in ("session", "projects") for args in self.cli.calls))

    def test_recheck_placement_before_export_or_resume(self):
        self.save()
        self.history.open_session(THREAD)
        for extra in (dict(id="different"), dict(target="here"), dict(target="machine"),
                      dict(task_id="different"), dict(thread_id="different"), dict(session_id="different"),
                      dict(target_name="some-machine"), dict(device_name="some-machine"),
                      dict(side_chat=True), dict(side_chat_of="other-thread"),
                      dict(device_id="some-machine"), dict(incognito=True), dict(archived=True),
                      dict(working_directory="/home/user"), dict(device="another-device")):
            with self.subTest(extra=extra), patch.dict(self.cli.detail, **extra):
                with self.assertRaises(history.HistoryProblem):
                    self.history.check_thread(THREAD)
                with self.assertRaises(history.HistoryProblem):
                    self.history.open_session(THREAD)
        self.assertEqual(len([args for args in self.cli.calls if args[1:2] == ("export",)]), 1)

    def test_flat_cli_task_export_and_session_without_placement(self):
        project = dict(id=PROJECT, title="Fixture project")
        self.cli.projects = [project]
        self.history.list()
        self.history.check_project(PROJECT)
        self.history.remember(THREAD, PROJECT, "light", "")
        self.cli.detail = dict(id=THREAD, title="Fixture", project=project, side_chat=False,
                               incognito=False, archived=False, model="light", effort=None)
        rows = [
            dict(type="task", task_id=THREAD, title="Fixture", status="completed", archived=False,
                 project=project, model="light", effort=None, side_chat=False),
            dict(type="turn", task_id=THREAD, turn=1, at="2026-01-01T12:00:00Z"),
            dict(type="item", task_id=THREAD, turn=1, id="q1", kind="user_message", text="Two plus two?"),
            dict(type="item", task_id=THREAD, turn=1, id="a1", kind="answer_markdown", markdown="Four."),
            dict(type="item", task_id=THREAD, turn=1, id="s1", kind="sources", sources=[]),
        ]

        def read(records):
            payload = b"\n".join(json.dumps(row).encode() for row in records)
            with patch.object(self.cli, "capture", return_value=payload):
                return self.history.open_session(THREAD)

        result = read(rows)
        self.assertEqual(result["project"], PROJECT)
        self.assertEqual(result["messages"], [dict(role="user", text="Two plus two?"),
                                              dict(role="assistant", text="Four.")])
        self.assertEqual(result["items"], [rows[-1]])
        for index, row in enumerate(rows):
            for bad in (dict(row, task_id="different"), {k: v for k, v in row.items() if k != "task_id"}):
                with self.subTest(index=index, row=bad), self.assertRaises(history.HistoryProblem):
                    read(rows[:index] + [bad] + rows[index + 1:])
        for change in (dict(side_chat=True), dict(target_name="machine"), dict(device_id="machine")):
            with self.subTest(change=change), self.assertRaises(history.HistoryProblem):
                read([dict(rows[0], **change), *rows[1:]])

    def test_nested_item_references_must_also_match(self):
        self.save()
        item = dict(kind="answer_markdown", markdown="Four.", id="a1", task_id=THREAD)

        def read(nested):
            payload = json.dumps(dict(type="item", task_id=THREAD, item=nested)).encode()
            with patch.object(self.cli, "capture", return_value=payload):
                return self.history.open_session(THREAD)

        self.assertEqual(read(item)["messages"], [dict(role="assistant", text="Four.")])
        for field in ("task_id", "thread_id", "session_id"):
            with self.subTest(field=field), self.assertRaises(history.HistoryProblem):
                read({**item, field: "unrelated"})

    def test_broken_export_and_unrelated_record(self):
        self.save()
        for payload in (b"not-json", b"{}", b'{"thread_id":"other","kind":"user_message","text":"secret"}'):
            with self.subTest(payload=payload), patch.object(self.cli, "capture", return_value=payload):
                with self.assertRaises(history.HistoryProblem):
                    self.history.open_session(THREAD)

    def test_reject_untrusted_data_directory(self):
        app = self.home / "perplexity-aaha-qt-preview"
        app.mkdir(mode=0o700)
        (app / "Engineering").symlink_to(self.home, target_is_directory=True)
        with self.assertRaises(history.HistoryProblem):
            self.history.check_project("")
        self.assertListEqual(list(self.home.iterdir()), [app])

    def test_reject_symlinked_or_widely_readable_index(self):
        self.save()
        path = self.history.path
        path.chmod(0o644)
        with self.assertRaises(history.HistoryProblem):
            history.History(self.cli).list()
        path.unlink()
        path.symlink_to(self.home / "outside.json")
        with self.assertRaises(history.HistoryProblem):
            history.History(self.cli).check_project("")
        self.assertFalse((self.home / "outside.json").exists())

    def test_cli_error_does_not_expose_details(self):
        self.save()
        with patch.object(self.cli, "metadata", side_effect=self.cli.Problem("private")):
            with self.assertRaises(history.HistoryProblem) as failure:
                self.history.check_thread(THREAD)
            self.assertNotIn("private", str(failure.exception))


if __name__ == "__main__":
    unittest.main()
