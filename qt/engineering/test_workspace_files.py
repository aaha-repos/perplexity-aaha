# SPDX-License-Identifier: Apache-2.0
"""Exercise the pipe protocol with temporary directories and no service or account."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import workspace_files as files


class Fixture:
    """Run the actual constant transfer scripts in a disposable local directory."""

    podman = "fixture"
    name = "container"

    class Problem(Exception):
        pass

    def __init__(self, temp):
        self.temp = temp
        self.argv = []
        self.payload = b"%PDF-1.7\n" + bytes(range(256)) * 1000
        self.alternate = None

    @staticmethod
    def cli(*args):
        return ["test-cli", *args]

    def local(self, path):
        if not path.startswith("/tmp/work/transfer-") or ".." in Path(path).parts:
            raise AssertionError("unexpected transfer folder")
        return self.temp / path.removeprefix("/tmp/work/")

    def _command(self, args):
        self.argv.append(args)
        if args[:4] != [self.podman, "exec", "-i", self.name]:
            raise AssertionError("unexpected container")
        return [str(self.local(a)) if a.startswith("/tmp/work/") else a for a in args[4:]]

    def checked(self, args, timeout, message):
        if args[0] == "test-cli":
            self.argv.append(args)
            if args[1:5] != ["computer", "artifacts", "save", "--to"]:
                raise AssertionError("unexpected CLI operation")
            output = self.local(args[5]) / "fixture.pdf"
            if self.alternate:
                self.alternate(output)
            else:
                output.write_bytes(self.payload)
            return b"{}"
        subprocess.run(self._command(args), check=True, timeout=timeout)

    def spawn(self, args, **streams):
        return subprocess.Popen(self._command(args), cwd=self.temp, stdout=subprocess.PIPE,
                                stderr=subprocess.DEVNULL, **streams)

    @staticmethod
    def chunks(fd, deadline, writer=None, data=b""):
        if writer:
            writer.write(data)
            writer.close()
        # Deliver a size header in pieces and then arbitrary binary data.
        first = os.read(fd, 1)
        if first:
            yield first
        while chunk := os.read(fd, 8192):
            yield chunk

    @staticmethod
    def stop(proc):
        if proc.poll() is None:
            proc.kill()
        proc.wait()
        proc.stdout.close()
        if proc.stdin:
            proc.stdin.close()


class WorkspaceFiles(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.host = Path(self.temp.name)
        staging = self.host / "staging"
        staging.mkdir()
        self.session = Fixture(staging)

    def assert_staging_empty(self):
        self.assertEqual(list(self.session.temp.iterdir()), [])
        self.assertEqual(list(self.host.glob("*.part")), [])

    def test_references_only_expose_web_sources_and_asset_ids(self):
        url = "https://docs.fedoraproject.org/a?query=1"
        items = [
            {"kind": "sources", "sources": [{"url": url, "number": 1}]},
            {"item": {"kind": "sources", "sources": [
                {"url": url, "title": "Updated", "number": 7, "token": "private"}]}},
            {"kind": "artifact", "link": {"to": "external", "url": url}},
            {"kind": "artifact", "link": {"to": "asset", "asset_id": "file-1"}},
            {"kind": "artifact", "link": {"to": "asset", "asset_id": "file-1",
                                            "file_name": "R&D.csv", "url": "private"}},
        ]
        self.assertEqual(files.resources(items), ([{"number": 7, "title": "Updated", "url": url}],
                                                  [{"id": "file-1", "name": "R&D.csv"}]))

    def test_reject_bad_sources(self):
        bad = ("file:///etc/passwd", "http://example.org", "https://user@example.org",
               "https://localhost/", "https://127.0.0.1/", "https://host.local/",
               "https://example.org:8443", "https://example.org/\nnext",
               "https://127.1/example", "https://a...b/", "https://example..org/",
               "https://exam\\ple.org", "https://[", 1, None)
        self.assertEqual(files.sources({"kind": "sources", "sources": [{"url": u} for u in bad]}), [])

    def test_source_position_does_not_assign_an_inline_number(self):
        entries = [dict(url="https://example.org/first"),
                   dict(url="https://example.org/third", number=3),
                   dict(url="https://example.org/last", number=True)]
        sources, _ = files.resources([dict(kind="sources", sources=entries)], ["Result.[3][1]"])
        self.assertEqual([s["url"] for s in sources], [item["url"] for item in entries])
        self.assertEqual([s["number"] for s in sources], [0, 3, 0])

    def test_numbered_markdown_fallback_without_sources_event(self):
        url = "https://docs.fedoraproject.org/en-US/packaging-guidelines/"
        answer = f"The `total.csv` points to [Fedora Packaging Guidelines ]({url}).[1]"
        self.assertEqual(files.resources([], [answer])[0], [
            {"title": "Fedora Packaging Guidelines", "url": url, "number": 1}])
        # Never manufacture a number for a link, nor replace the CLI's metadata.
        self.assertEqual(files.resources([], [f"[Read]({url})"])[0], [])
        official = {"kind":"sources", "sources":[dict(title="Ref", number=1, url="https://example.org/")]}
        self.assertEqual(files.resources([official], [answer])[0], official["sources"])

    def test_markdown_fallback_denies_unsafe_and_ambiguous_links(self):
        link = "[Example](https://example.org/).[3]"
        for sample in ("!" + link, "    " + link, "`" + link + "`", "```\n" + link + "\n```",
                       "~~~\n" + link, "<p>" + link + "</p>", link + "[another]",
                       link + " [Other](https://other.example.org/).[3]"):
            self.assertEqual(files.resources([], [sample])[0], [], sample)
        for url in ("file:///tmp/no", "https://user@example.com/",
                    "https://127.0.0.1/", "http://example.org/", "https://host.local/"):
            self.assertEqual(files.resources([], [f"[Ref]({url})[2]"])[0], [])

    def test_unsafe_names_and_ids(self):
        for hint in ("../output", "/etc/profile", ".hidden", "a\\b", "a\u202eb", "\n", None):
            self.assertEqual(files.artifacts({"kind": "artifact", "link": {
                "to": "asset", "asset_id": "abc-123", "file_name": hint}}),
                [{"id": "abc-123", "name": "download"}])
        for identifier in ("--help", "../asset", "f 1", "", None):
            self.assertEqual(files.artifacts({"kind": "artifact", "link": {
                "to": "asset", "asset_id": identifier}}), [])
            with self.assertRaises(files.FileProblem):
                files.save(self.session, identifier, str(self.host / "out"))
        self.assertFalse(self.session.argv)

    def test_selected_bytes_only_and_cleanup(self):
        names = ("R&D $(touch oops).csv", "résumé.txt")
        paths = [self.host / p for p in names]
        paths[0].write_bytes(self.session.payload)
        paths[1].write_bytes(b"")
        with files.attachments(self.session, list(map(str, paths))) as args:
            self.assertEqual(args[::2], ["--attach", "--attach"])
            for src, remote in zip(paths, args[1::2]):
                self.assertEqual(self.session.local(remote).read_bytes(), src.read_bytes())
                self.assertEqual(Path(remote).name, src.name)
                self.assertNotIn(str(self.host), remote)
        self.assert_staging_empty()
        self.assertTrue(all(path.exists() for path in paths))

    def test_cancel_drops_staged_files(self):
        src = self.host / "input.txt"
        src.write_text("sample")
        with self.assertRaises(InterruptedError):
            with files.attachments(self.session, [str(src)]):
                raise InterruptedError
        self.assert_staging_empty()

    def test_reject_symlink_directory_fifo_and_relative_paths(self):
        src = self.host / "file"
        src.write_bytes(b"hello")
        symlink = self.host / "symlink"
        symlink.symlink_to(src)
        fifo = self.host / "pipe"
        os.mkfifo(fifo)
        linked = self.host / "linked"
        linked.symlink_to(self.host)
        for path in (symlink, linked / "file", self.host, fifo, "relative.txt", "/dev/null"):
            with self.assertRaises(files.FileProblem):
                with files.attachments(self.session, [str(path)]):
                    self.fail("unsafe file staged")
            self.assert_staging_empty()

    def test_excess_or_ambiguous_batch(self):
        src, other = self.host / "sample1", self.host / "sample2"
        src.write_text("123")
        other.write_text("456")
        for paths, size, total in (([src] * 11, 50, 200), ([src], 2, 6),
                                   ([src, other], 4, 5), ([src, src], 4, 6)):
            with patch.multiple(files, MAX_FILE=size, MAX_BATCH=total), self.assertRaises(files.FileProblem):
                with files.attachments(self.session, list(map(str, paths))):
                    self.fail("excess or ambiguous batch")
            self.assert_staging_empty()

    def test_binary_download_to_user_choice(self):
        dest = self.host / "chosen.bin"
        files.save(self.session, "file-1", str(dest), name="../ignore-this")
        self.assertEqual(dest.read_bytes(), self.session.payload)
        self.assertEqual(dest.stat().st_mode & 0o777, 0o600)
        self.assertNotIn(str(dest), repr(self.session.argv))
        self.assert_staging_empty()

    def test_short_read_never_publishes_partial_file(self):
        def short_read(fd, deadline):
            os.read(fd, 1024)
            yield b"42\nshort"
            while os.read(fd, 8192):
                pass
        dest = self.host / "new-file"
        with patch.object(self.session, "chunks", short_read), self.assertRaises(files.FileProblem):
            files.save(self.session, "file-1", str(dest))
        self.assertFalse(dest.exists())
        self.assert_staging_empty()

    def test_existing_and_symlink_targets(self):
        existing = self.host / "existing"
        existing.write_text("keep")
        linked = self.host / "link"
        linked.symlink_to(self.host)
        dangling = self.host / "dangling"
        dangling.symlink_to("missing")
        for path in (existing, linked / "new", dangling):
            with self.assertRaises(files.FileProblem):
                files.save(self.session, "file-1", str(path))
        self.assertFalse(self.session.argv)
        self.assertEqual(existing.read_text(), "keep")

    def test_concurrent_file_is_preserved(self):
        dest = self.host / "output"
        def concurrent(output):
            output.write_text("incoming")
            dest.write_text("keep")
        self.session.alternate = concurrent
        with self.assertRaises(files.FileProblem):
            files.save(self.session, "abc", str(dest))
        self.assertEqual(dest.read_text(), "keep")
        self.assert_staging_empty()

    def test_unexpected_file_types_and_broken_save_leave_no_partial(self):
        dest = self.host / "out"
        for make in (lambda p: None, lambda p: p.mkdir(), lambda p: p.symlink_to("/etc/passwd"),
                     lambda p: (p.touch(), p.with_name("other").touch())):
            self.session.alternate = make
            with self.assertRaises(files.FileProblem):
                files.save(self.session, "abc", str(dest))
            self.assertFalse(dest.exists())
            self.assert_staging_empty()
        self.session.alternate = None
        with patch.object(files, "MAX_BATCH", 64), self.assertRaises(files.FileProblem):
            files.save(self.session, "abc", str(dest))
        self.assertFalse(dest.exists())
        self.assert_staging_empty()


if __name__ == "__main__":
    unittest.main()
