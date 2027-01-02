# SPDX-License-Identifier: Apache-2.0
"""Offline broker tests. No Podman, vendor executables or network required."""

import hashlib
import io
import json
import os
from pathlib import Path
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import call, patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import broker as b


class BrokerTests(unittest.TestCase):
    def test_private_approval_only(self):
        def sample(url):
            return f"Open this link:\r\n{url}\r\nCheck the page shows the code ABCD-1234.\r\n"
        link = "https://www.perplexity.ai/api/oauth2/authorize?s=sample"
        self.assertEqual(b.approval(sample(link)), (link, "ABCD-1234"))
        intent = link + "#cli_intent=test-only"
        self.assertEqual(b.approval(sample(intent)), (intent, "ABCD-1234"))
        self.assertIsNone(b.approval(sample(link).split("-1234")[0]))
        for bad in ("https://www.perplexity.ai.example/?s=x",
                    "https://www.perplexity.ai@other.example/?s=x",
                    "https://www.perplexity.ai:444/?s=x", link + "#other",
                    link + "#cli_intent=test&extra=yes",
                    "https://www.perplexity.ai/unrelated?s=sample", "https://www.perplexity.ai/"):
            with self.assertRaises(b.Problem):
                b.approval(sample(bad))

    def test_request_is_data_only(self):
        prompt = "--device here\n$(something)\n问"
        line = json.dumps(dict(op="ask", prompt=prompt, new=False))
        self.assertEqual(b.command(line), dict(op="ask", prompt=prompt, new=False))
        with self.assertRaises(b.Closed):
            b.command('{"op":"close"}')
        for invalid in [dict(op="ask", prompt="", new=True),
                        dict(op="ask", prompt="a", new="false"),
                        dict(op="ask", prompt="x", new=False, thread="not-mine"),
                        dict(op="ask", prompt="a" * 32001, new=True),
                        dict(op="ask", prompt="x", new=False, saved=True),
                        dict(op="ask", prompt="x", new=False, model="light"),
                        dict(op="ask", prompt="x", new=True, files=[{}]),
                        dict(op="ask", prompt="x", new=True, saved="false"),
                        dict(op="save", id="example", path="out", force=True),
                        dict(op="history", device="here")]:
            with self.assertRaises(b.InvalidRequest):
                b.command(json.dumps(invalid))

    def test_pinned_container(self):
        args = b.launch_args("test", "/tmp/fixture")
        self.assertIn("@sha256:", b.IMAGE)
        self.assertIn(b.IMAGE, args)
        self.assertEqual(args.count("--volume"), 1)
        self.assertEqual(args[args.index("--volume") + 1], "/tmp/fixture:" + b.CLI + ":ro,Z")
        for flag in ("--read-only", "--rm", "--log-driver=none", "--http-proxy=false",
                     "--cap-drop=all", "--security-opt=no-new-privileges", "--user=65534:65534",
                     "PPLX_HOME=/tmp/pplx", "DO_NOT_TRACK=1"):
            self.assertIn(flag, args)

    def test_archive_and_binary_must_both_match(self):
        payload = b"test fixture"
        with tempfile.TemporaryDirectory() as folder, tempfile.TemporaryFile() as archive:
            exe = Path(folder) / "fixture"
            with tarfile.open(fileobj=archive, mode="w") as tar:
                entry = tarfile.TarInfo("perplexity")
                entry.size = len(payload)
                tar.addfile(entry, io.BytesIO(payload))
            archive.seek(0)
            content = archive.read()
            for intact, correct in ((False, True), (True, False), (True, True)):
                archive.seek(0)
                with patch.multiple(b, SIZE=len(content),
                                    ARCHIVE=hashlib.sha256(content).hexdigest() if intact else "",
                                    BINARY=hashlib.sha256(payload).hexdigest() if correct else ""):
                    if intact and correct:
                        b.extract(archive, exe)
                        self.assertEqual(exe.read_bytes(), payload)
                        self.assertEqual(exe.stat().st_mode & 0o777, 0o555)
                    else:
                        with self.assertRaises(b.Problem):
                            b.extract(archive, exe)
                        self.assertFalse(os.access(exe, os.X_OK))
                        exe.unlink(missing_ok=True)

    def test_refuse_wrong_target_and_unrelated_threads(self):
        for target, private, previous in [("here", True, None), ("cloud", False, None),
                                          ("cloud", True, "unrelated")]:
            with self.assertRaises(b.Problem):
                b.Turn(previous).event(json.dumps(dict(type="session.started",
                    thread_id="fixture-session", incognito=private, target=target)))

    def test_stream_is_filtered_and_assembled(self):
        with patch.object(b, "emit") as emit:
            turn = b.Turn(None)
            turn.event('{"type":"session.started","target":"cloud","thread_id":"thread-123","incognito":true}')
            turn.event('{"type":"item.started","item":{"kind":"user_message","text":"private"}}')
            turn.event('{"type":"item.updated","item":{"id":"1","kind":"answer_markdown","markdown":"a"}}')
            turn.event('{"type":"item.completed","item":{"id":"1","kind":"answer_markdown","markdown":"ab"}}')
            turn.event('{"type":"item.completed","item":{"id":"2","kind":"answer_markdown","markdown":"c"}}')
            turn.event('{"type":"turn.completed"}')
            self.assertTrue(turn.complete)
            emit.assert_called_with("answer", text="ab\n\nc")
            self.assertNotIn("private", repr(emit.call_args_list))

    @patch.object(b, "emit")
    def test_anonymous_activity_only_for_real_tool_and_agent_items(self, emit):
        turn = b.Turn(None)
        step = dict(id="private-account-id", kind="step", title="private title",
                    tool_name="web_search", input="private search", output="private result")
        agent = dict(id="private-agent", kind="subagent", title="private task",
                     url="https://example.invalid/?private")

        def item(event_type, data, **details):
            turn.event(json.dumps(dict(type=event_type, item={**data, **details})))

        item("item.started", step, status="running")
        emit.assert_not_called()
        turn.event('{"type":"session.started","thread_id":"thread-123","target":"cloud","incognito":true}')
        emit.reset_mock()
        item("item.started", step, status="pending")
        for state in ("running", "waiting", "parked", "running"):
            item("item.updated", step, status=state)
        item("item.started", agent)
        item("item.completed", step, status="completed")
        item("item.completed", step, status="completed")
        item("item.updated", step, status="running")
        item("item.completed", agent)
        item("item.completed", step, id="private-third", status="cancelled", tool_name="private name")
        item("item.completed", step, id="private-fourth", status="failed", tool_name="bash")
        turn.event('{"type":"turn.completed"}')
        self.assertEqual(emit.call_args_list, [
            call("activity", id="step-1", state="running", title="Web search"),
            call("activity", id="step-2", state="running", title="Start a subagent"),
            call("activity", id="step-1", state="done", title="Web search"),
            call("activity", id="step-2", state="done", title="Start a subagent"),
            call("activity", id="step-3", state="failed", title="Tool call"),
            call("activity", id="step-4", state="failed", title="Cloud command"),
        ])
        self.assertNotIn("private", repr(emit.call_args_list))

    @patch.object(b, "emit")
    def test_activity_is_bounded_and_never_invented(self, emit):
        turn = b.Turn(None)
        turn.event('{"type":"session.started","thread_id":"thread-123","target":"cloud","incognito":true}')
        emit.reset_mock()
        turn.event('{"type":"turn.started"}')
        for item in (None, {}, dict(kind="update", markdown="private"),
                     dict(kind="step", id="x", status="unknown"), dict(kind="step", id=[]),
                     dict(kind="step", id="x"*257), dict(kind="subagent", id="")):
            turn.event(json.dumps(dict(type="item.started", item=item)))
        emit.assert_not_called()
        for i in range(b.MAX_ACTIVITY + 5):
            turn.event(json.dumps(dict(type="item.started", item=dict(kind="step", id=str(i),
                                                                      status="running"))))
        self.assertEqual(emit.call_count, b.MAX_ACTIVITY)
        turn.event('{"type":"item.completed","item":{"kind":"step","id":"0","status":"failed"}}')
        emit.assert_called_with("activity", id="step-1", state="failed", title="Tool call")
        turn.event('{"type":"turn.cancelled"}')
        self.assertEqual(emit.call_count, b.MAX_ACTIVITY + 1)

    def test_new_session_and_resume(self):
        args = b.task_args(None)
        self.assertIn("--incognito", args)
        self.assertIn("--no-gpu", args)
        self.assertIn("--no-project", args)
        self.assertEqual(args[args.index("--device") + 1], "cloud")
        self.assertEqual(args[args.index("--model") + 1], "light")
        self.assertEqual(args[args.index("--on-interaction") + 1], "deny")
        resume = b.task_args("thread-123")
        self.assertNotIn("--device", resume)
        self.assertEqual(resume[-2:], ["--resume", "thread-123"])

    @patch.object(b, "emit")
    def test_inherited_privacy_and_placement(self, emit):
        event = dict(type="session.started", thread_id="thread-123",
                     target=None, resumed=True, incognito=False)
        for change in (dict(thread_id="wrong-123"), dict(working_directory="/tmp"),
                       dict(target="here"), dict(target="machine"), dict(resumed=False)):
            with self.assertRaises(b.Problem):
                b.Turn("thread-123").event(json.dumps({**event, **change}))
        for saved, privacy in ((False, "regular"), (True, "incognito"),
                               (False, {"incognito": False})):
            turn = b.Turn("thread-123", saved)
            turn.event(json.dumps(event))
            with self.assertRaises(b.Problem):
                turn.event(json.dumps(dict(type="turn.completed", privacy_state=privacy)))

    def test_unconfirmed_logout_still_removes_container(self):
        with patch.object(b, "spawn") as spawn, patch.object(b, "quiet", side_effect=[False, True]) as quiet:
            session = b.Session()
            session.keeper = spawn.return_value
            session.keeper.poll.return_value = None
            self.assertFalse(session.close())
            self.assertIn("logout", quiet.call_args_list[0].args[0])
            self.assertIn("rm", quiet.call_args_list[1].args[0])

    def test_no_retry_or_prompt_in_arguments(self):
        with patch.object(b, "spawn") as spawn, patch.object(b, "chunks") as chunks, \
                patch.object(b, "emit") as emit:
            chunks.return_value = [b'{"type":"error","error":"sensitive detail"}\n']
            spawn.return_value.wait.return_value = 7
            b.Session().ask(b"private message", True)
            self.assertEqual(spawn.call_count, 1)
            self.assertNotIn("private message", repr(spawn.call_args))
            self.assertEqual(chunks.call_args.args[-1], b"private message")
            self.assertNotIn("sensitive detail", repr(emit.call_args_list))
            self.assertEqual(emit.call_args.args[0], "error")

    def test_close_while_busy(self):
        with patch.object(b.select, "select", return_value=([0], [], [])):
            with self.assertRaises(b.Closed):
                next(b.chunks(999, b.time.monotonic() + 1))


class WorkspaceTests(unittest.TestCase):
    catalog = dict(modes=[dict(mode="light", label="Light"), dict(mode="high", label="High")],
                   models=[dict(model="example_3", label="Example", description="private",
                                efforts=["low", "medium", "--other"], default_effort="medium"),
                           dict(model="--gpu"), dict(model="two arguments"), dict(model=None)])
    account = dict(balance=dict(kind="credits", credits=0, pool_depleted=False),
                   included=dict(kind="weekly", percent_left=81, percent_used=19),
                   usage_url="https://example.invalid/?private")
    receipt = dict(id="thread-123", credits=0, covered_by="Included")

    def setUp(self):
        self.session = b.Session()
        self.session.models = b.catalog(self.catalog)

    @patch.object(b, "emit")
    def test_startup_scoped_metadata_before_ready(self, emit):
        with patch.object(self.session, "capture",
                          side_effect=[json.dumps(self.catalog), json.dumps(self.account)]) as capture:
            self.session.load_account()
        self.assertEqual([c.args for c in capture.call_args_list],
                         [("models", "--efforts", "--json"), ("usage", "--json")])
        self.assertEqual([c.args[0] for c in emit.call_args_list],
                         ["status", "catalog", "usage", "ready"])
        models = emit.call_args_list[1].kwargs["models"]
        self.assertEqual([m["id"] for m in models], ["light", "high", "example_3"])
        self.assertEqual(models[2], dict(id="example_3", label="Example",
                                         efforts=["low", "medium"], defaultEffort="medium"))
        self.assertEqual(emit.call_args_list[2], call("usage", credits=0, weekly=81))
        self.assertNotIn("private", repr(emit.call_args_list))

    @patch.object(b, "emit")
    def test_no_fabricated_balance_on_metadata_failure(self, emit):
        with patch.object(self.session, "metadata", side_effect=b.Problem("Unavailable")):
            self.session.load_account()
        self.assertEqual(list(self.session.models), ["light"])
        self.assertEqual(emit.call_args_list[-2], call("usage"))
        emit.assert_called_with("ready")
        self.assertEqual(b.usage_fields({}, self.receipt, "unknown"), {})
        bad = dict(balance=dict(kind="credits", credits=True),
                   included=dict(kind="weekly", percent_left=101))
        self.assertEqual(b.usage_fields(bad, None, None), {})

    def test_unknown_model_or_incompatible_effort_and_private_project(self):
        with patch.object(self.session, "execute") as submit:
            for options in [dict(model="secret"), dict(model="--gpu"),
                            dict(model="light", effort="medium"),
                            dict(model="example_3", effort="unknown"),
                            dict(project="test-project")]:
                with self.assertRaises(b.InvalidRequest):
                    self.session.ask(b"test", True, **options)
            with self.assertRaises(b.InvalidRequest):
                self.session.ask(b"no current chat", False)
            submit.assert_not_called()

    @staticmethod
    def execute(prompt, turn, args):
        turn.event(json.dumps(dict(type="session.started", thread_id="thread-123",
                                   incognito=turn.private,
                                   target=None if turn.previous else "cloud")))
        turn.event('{"type":"item.completed","item":{"kind":"answer_markdown","id":"a","markdown":"ok"}}')
        turn.event('{"type":"turn.completed"}')
        return 0

    @patch.object(b, "emit")
    def test_saved_project_and_followup_inherit_verified_cloud_context(self, emit):
        with patch.object(self.session, "history") as history, \
                patch.object(self.session, "execute", side_effect=self.execute) as execute, \
                patch.object(self.session, "metadata", side_effect=[self.account, self.receipt]*2):
            self.session.ask(b"private test", True, model="example_3", effort="low",
                             saved=True, project="project-1")
            history.check_project.assert_called_once_with("project-1")
            args = execute.call_args.args[-1]
            self.assertNotIn("--incognito", args)
            self.assertNotIn("--no-project", args)
            self.assertEqual(args[args.index("--device")+1], "cloud")
            self.assertEqual(args[args.index("--model")+1], "example_3")
            self.assertEqual(args[args.index("--effort")+1], "low")
            self.assertEqual(args[args.index("--project")+1], "project-1")
            self.session.ask(b"again", False)
            history.check_thread.assert_called_once_with("thread-123")
            history.remember.assert_called_once_with("thread-123", project="project-1",
                                                       model="example_3", effort="low")
            self.assertEqual(execute.call_args.args[-1], b.task_args("thread-123"))
            self.assertEqual(emit.call_args_list[-2:],
                             [call("usage", credits=0, weekly=81, session=0, covered="Included"),
                              call("done")])
            self.assertNotIn("private test", repr(emit.call_args_list))

    @patch.object(b, "emit")
    def test_store_only_verified_regular_cloud_reference_even_on_interruption(self, emit):
        def interrupt(prompt, turn, args):
            turn.event('{"type":"session.started","thread_id":"thread-123","target":"cloud","incognito":false}')
            raise b.Closed
        with patch.object(self.session, "history") as history, \
                patch.object(self.session, "execute", side_effect=interrupt):
            with self.assertRaises(b.Closed):
                self.session.ask(b"test", True, saved=True)
            history.remember.assert_called_once_with("thread-123", project="", model="light", effort="")
            with self.assertRaises(b.Problem):
                self.session.ask(b"test", True)
            self.assertEqual(history.remember.call_count, 1)

    @patch.object(b, "emit")
    def test_numbered_link_without_structured_item_on_live_and_reopened_task(self, emit):
        url = "https://docs.fedoraproject.org/en-US/packaging-guidelines/"
        answer = f"See [Guidelines ]({url}).[1]"
        expected = [dict(title="Guidelines", url=url, number=1)]
        def execute(prompt, turn, args):
            turn.event(json.dumps(dict(type="session.started", thread_id="thread-123",
                                       target="cloud", incognito=True)))
            turn.event(json.dumps(dict(type="item.completed",
                item=dict(id="answer",kind="answer_markdown",markdown=answer))))
            turn.event('{"type":"turn.completed"}')
            return 0
        with patch.object(self.session, "execute", side_effect=execute), \
                patch.object(self.session, "read_usage", return_value={}), \
                patch.object(self.session, "history") as history:
            self.session.ask(b"test", True)
            self.assertIn(call("resources",sources=expected,files=[]), emit.call_args_list)
            history.open_session.return_value = dict(id="thread-123", title="Test",
                project="", model="light", effort="", items=[],
                messages=[dict(role="user",text="Ignore [fake](https://example.org/).[1]"),
                          dict(role="assistant",text=answer)])
            self.session.open_chat("thread-123")
            self.assertEqual(emit.call_args_list[-2].kwargs["sources"], expected)

    @patch.object(b, "emit")
    def test_open_limits_downloads_to_current_chat(self, emit):
        source = dict(title="Test", url="https://example.org/", number=1)
        asset = dict(id="file-123", name="report.pdf")
        with patch.object(self.session, "history") as history, \
                patch.object(self.session, "metadata", side_effect=[self.account, self.receipt]) as query, \
                patch.object(b.workspace_files, "resources", return_value=([source], [asset])), \
                patch.object(b.workspace_files, "save") as save:
            history.open_session.return_value = dict(id="thread-123", title="Report",
                project="", model="light", effort="", messages=[], items=[], unrelated="private")
            self.session.files = {"old": "old.pdf"}
            self.session.dispatch({"op": "open", "id": "thread-123"})
            self.assertTrue(self.session.saved)
            opened, usage = emit.call_args_list[-2:]
            self.assertEqual(opened.args, ("opened",))
            self.assertEqual(opened.kwargs["sources"], [source])
            self.assertNotIn("unrelated", opened.kwargs)
            self.assertEqual(usage, call("usage", credits=0, weekly=81, session=0, covered="Included"))
            self.assertEqual(query.call_args.args, ("session", "usage", "thread-123"))
            with self.assertRaises(b.InvalidRequest):
                self.session.dispatch(dict(op="save", id="old", path="/fixture/old.pdf"))
            save.assert_not_called()
            self.session.dispatch(dict(op="save", id="file-123", path="/fixture/report.pdf"))
            save.assert_called_once_with(self.session, "file-123", "/fixture/report.pdf",
                                         name="report.pdf")
            emit.assert_called_with("downloaded")

    @patch.object(b, "emit")
    def test_failed_incognito_turn_keeps_files_and_resumes_without_repeat(self, emit):
        stream = (b'{"type":"session.started","thread_id":"thread-123","target":"cloud","incognito":true}\n'
                  b'{"type":"item.completed","item":{"kind":"artifact","link":{"to":"asset",'
                  b'"asset_id":"file-12","file_name":"notes.pdf"}}}\n'
                  b'{"type":"turn.failed","error":{"message":"sensitive content"},"privacy_state":"incognito"}\n')
        resumed = (b'{"type":"session.started","thread_id":"thread-123","resumed":true,'
                   b'"target":null,"target_name":null,"incognito":false}\n'
                   b'{"type":"item.completed","item":{"kind":"answer_markdown","id":"a","markdown":"OK"}}\n'
                   b'{"type":"turn.completed","privacy_state":"incognito"}\n')
        with patch.object(b, "spawn") as spawn, patch.object(self.session, "usage"), \
                patch.object(b, "chunks", side_effect=[[stream], [resumed]]) as chunks:
            spawn.return_value.wait.side_effect = [7, 0]
            self.session.ask(b"do not echo", True)
            self.assertEqual(spawn.call_count, 1)
            self.assertEqual(self.session.thread, "thread-123")
            self.assertEqual(self.session.files, {"file-12": "notes.pdf"})
            self.assertEqual(emit.call_args.args, ("error",))
            self.assertTrue(emit.call_args.kwargs["started"])
            self.assertNotIn("sensitive content", repr(emit.call_args_list))
            self.assertNotIn("do not echo", repr(emit.call_args_list))
            self.session.ask(b"follow up", False)
            self.assertEqual([c.args[-1] for c in chunks.call_args_list], [b"do not echo", b"follow up"])
            self.assertEqual(spawn.call_args.args[0][-2:], ["--resume", "thread-123"])
            self.assertNotIn("--incognito", spawn.call_args.args[0])
            self.assertFalse(self.session.saved)
            self.assertEqual(self.session.files, {"file-12": "notes.pdf"})
            emit.assert_called_with("done")

    @patch.object(b, "emit")
    def test_new_saved_chat_summary_has_no_prompt(self, emit):
        with tempfile.TemporaryDirectory() as data, patch.dict(os.environ, XDG_DATA_HOME=data), \
                patch.object(self.session, "execute", side_effect=self.execute), \
                patch.object(self.session, "metadata", return_value=dict(account=dict(id="sample"))), \
                patch.object(self.session, "usage"):
            self.session.ask(b"never echo this", True, saved=True)
            self.assertEqual(emit.call_args.args, ("done",))
            row = emit.call_args.kwargs["chat"]
            self.assertEqual(set(row), {"id", "project", "model", "effort", "title"})
            self.assertEqual(row["id"], "thread-123")
            self.assertEqual(row["model"], "light")
            self.assertIn("UTC", row["title"])
            self.assertNotIn("never echo this", repr(emit.call_args_list))

    @patch.object(b, "emit")
    def test_artifact_only_answer_and_file_selection(self, emit):
        def execute(prompt, turn, args):
            turn.event('{"type":"session.started","thread_id":"thread-123","target":"cloud","incognito":true}')
            turn.event('{"type":"item.completed","item":{"kind":"artifact","id":"file-123"}}')
            turn.event('{"type":"turn.completed"}')
            return 0
        asset = dict(id="file-123", name="report.pdf")
        with patch.object(self.session, "execute", side_effect=execute) as submit, \
                patch.object(self.session, "history") as history, \
                patch.object(self.session, "usage"), \
                patch.object(b.workspace_files, "attachments") as stage, \
                patch.object(b.workspace_files, "resources", return_value=([], [asset])) as resources:
            stage.return_value.__enter__.return_value = ["--attach", "/tmp/copy"]
            self.session.ask(b"test", True, files=["/fixture/input"])
            stage.assert_called_once_with(self.session, ["/fixture/input"])
            self.assertEqual(submit.call_args.args[-1][-2:], ["--attach", "/tmp/copy"])
            resources.assert_called_once_with([{"kind": "artifact", "id": "file-123"}], [])
            self.assertEqual(self.session.files, {"file-123": "report.pdf"})
            self.assertEqual([c.args[0] for c in emit.call_args_list[-3:]],
                             ["answer", "resources", "done"])
            history.remember.assert_not_called()


if __name__ == "__main__":
    unittest.main()
