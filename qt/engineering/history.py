# SPDX-License-Identifier: Apache-2.0
"""Saved cloud conversations. The local index has no transcript or credentials."""

from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import subprocess
import tempfile


class HistoryProblem(Exception):
    """Only these fixed messages may be displayed by the panel."""


INDEX_ERROR = "Could not access your private conversation index. Check the app data directory."
SESSION_ERROR = "This saved cloud conversation is unavailable. Check it in Perplexity."
PROJECT_ERROR = "Could not list Projects. Check account access and refresh."
THREAD = re.compile(r"[A-Za-z0-9][A-Za-z0-9_-]{7,127}")
PROJECT = re.compile(r"[A-Za-z0-9][A-Za-z0-9_.:-]{0,191}")


def _identity(status):
    """Use stable CLI account identifiers without persisting the supplied identity."""
    if not isinstance(status, dict):
        return None
    account = status.get("account")
    user = status.get("user")
    for record in [account, user, status]:
        if not isinstance(record, dict):
            continue
        for field in ("user_id", "account_id", "uuid", "id", "email", "email_address"):
            value = record.get(field)
            if isinstance(value, str) and value.strip():
                return value.strip()
    if isinstance(account, str) and "@" in account:
        return account
    return None


def _title(value):
    if not isinstance(value, str):
        return ""
    return " ".join(value.split())[:160]


def _project(record):
    if not isinstance(record, dict):
        raise HistoryProblem(PROJECT_ERROR)
    identifier = record.get("id") or record.get("project_id") or record.get("uuid")
    title = _title(record.get("title") or record.get("name"))
    if not isinstance(identifier, str) or not PROJECT.fullmatch(identifier) or not title:
        raise HistoryProblem(PROJECT_ERROR)
    return identifier, title


def _entry(row):
    """Reconstruct only permitted fields, including when reading an existing index."""
    if not isinstance(row, dict):
        raise HistoryProblem(INDEX_ERROR)
    thread, project, model, effort, date = (row.get(k) for k in ("id", "project", "model", "effort", "date"))
    if (not all(isinstance(v, str) for v in (thread, project, model, effort, date))
            or not THREAD.fullmatch(thread) or (project and not PROJECT.fullmatch(project))
            or len(model) > 200 or len(effort) > 100 or not re.fullmatch(r"\d{4}-\d\d-\d\d \d\d:\d\d", date)):
        raise HistoryProblem(INDEX_ERROR)
    return dict(id=thread, project=project, model=model, effort=effort, date=date)


def _display(row, title=""):
    return {**{k: row[k] for k in ("id", "project", "model", "effort")},
            "title": title or f"{row['date']} UTC · {row['id'][:8]}"}


def _check_reference(record, thread):
    # An item's "id" identifies that item, not its session. Reject conflicting
    # session identifiers even when another supplied identifier matches.
    if any(record.get(key, thread) != thread for key in ("task_id", "thread_id", "session_id")):
        raise HistoryProblem(SESSION_ERROR)


def _check_cloud(record):
    if (record.get("incognito") or record.get("archived")
            or record.get("side_chat") or record.get("side_chat_of")):
        raise HistoryProblem(SESSION_ERROR)
    # Session details can omit placement. Rely on the app's cloud provenance
    # only when no explicit device selection contradicts it.
    if (record.get("target") not in (None, "cloud") or record.get("target_name")
            or record.get("device_id") or record.get("device_name")
            or record.get("device") not in (None, "cloud") or record.get("working_directory")):
        raise HistoryProblem("This conversation may be on a connected device. Open it in Perplexity.")


def _transcript(raw, thread):
    """Only user questions, replies, sources and artifacts from one CLI JSONL export."""
    messages, resources = [], []
    task_export = False
    try:
        for line in raw.splitlines():
            if not line.strip():
                continue
            record = json.loads(line)
            if not isinstance(record, dict):
                raise ValueError
            _check_reference(record, thread)
            if record.get("type") == "task":
                _check_cloud(record)
                task_export = True
            if task_export and "task_id" not in record:
                raise HistoryProblem(SESSION_ERROR)
            item = record.get("item", record)
            if not isinstance(item, dict):
                continue
            if item is not record:
                _check_reference(item, thread)
            kind = item.get("kind")
            if kind in ("sources", "artifact"):
                resources.append(item)
            elif kind in ("user_message", "answer_markdown"):
                user = kind == "user_message"
                text = item.get("text" if user else "markdown")
                if isinstance(text, str) and text.strip():
                    messages.append(dict(role="user" if user else "assistant", text=text))
    except (ValueError, TypeError, RecursionError):
        raise HistoryProblem("Could not read this conversation export.") from None
    if not messages and not resources:
        raise HistoryProblem("This session has no readable conversation yet.")
    if len(json.dumps([messages, resources], ensure_ascii=False).encode()) > 3 * 1024 * 1024:
        raise HistoryProblem("This transcript is too large to display in the preview.")
    return messages, resources


class History:
    """One account per isolated helper process. Only user actions access saved data."""

    def __init__(self, session):
        self.session = session
        self.path = None
        self.projects = {}
        self.titles = {}
        self.rows = {}

    def _prepare(self):
        if self.path is not None:
            return
        account = None
        for query in [lambda: self.session.metadata("status"), self.session.account_status]:
            try:
                account = _identity(query())
            except self.session.Problem:
                continue
            if account:
                break
        if not account:
            raise HistoryProblem("Could not confirm your Perplexity account for saved chats.")
        root = Path(os.environ.get("XDG_DATA_HOME") or Path.home() / ".local/share")
        if not root.is_absolute():
            raise HistoryProblem(INDEX_ERROR)
        app = root / "perplexity-aaha-qt-preview"
        folder = app / "Engineering"
        path = folder / (hashlib.sha256(account.encode()).hexdigest() + ".json")
        try:
            for directory in (app, folder):
                directory.mkdir(mode=0o700, exist_ok=True, parents=True)
                meta = directory.lstat()
                if (not stat.S_ISDIR(meta.st_mode) or meta.st_uid != os.getuid()
                        or meta.st_mode & 0o077):
                    raise HistoryProblem(INDEX_ERROR)
            if not os.access(folder, os.W_OK):
                raise HistoryProblem(INDEX_ERROR)
            try:
                fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
            except FileNotFoundError:
                rows = []
            else:
                with os.fdopen(fd, "rb") as file:
                    meta = os.fstat(fd)
                    if (not stat.S_ISREG(meta.st_mode) or meta.st_uid != os.getuid()
                            or meta.st_mode & 0o077 or meta.st_size > 4 * 1024 * 1024):
                        raise HistoryProblem(INDEX_ERROR)
                    rows = json.load(file)
            if not isinstance(rows, list):
                raise HistoryProblem(INDEX_ERROR)
            self.rows = {row["id"]: row for row in map(_entry, rows)}
            self.path = path
        except (OSError, ValueError, TypeError, RecursionError):
            raise HistoryProblem(INDEX_ERROR) from None

    def remember(self, thread, project, model, effort):
        """Called after session.started confirms a fresh, regular cloud task."""
        self._prepare()
        entry = _entry(dict(id=thread, project=project, model=model, effort=effort,
                            date=datetime.now(timezone.utc).strftime("%Y-%m-%d %H:%M")))
        self.rows[thread] = entry
        try:
            with tempfile.NamedTemporaryFile(dir=self.path.parent, delete_on_close=False) as new:
                new.write(json.dumps(list(self.rows.values())).encode())
                new.flush()
                os.fsync(new.fileno())
                os.replace(new.name, self.path)
        except OSError:
            raise HistoryProblem("Cloud task started. Could not save its local reference. Check Perplexity.") from None

    def list(self):
        self._prepare()
        chats = [_display(row, self.titles.get(row["id"])) for row in reversed(self.rows.values())]
        try:
            payload = self.session.metadata("projects", "list")
            if isinstance(payload, dict):
                payload = payload.get("projects", payload.get("items"))
            if not isinstance(payload, list):
                raise HistoryProblem(PROJECT_ERROR)
            projects = dict(_project(p) for p in payload)
        except (self.session.Problem, HistoryProblem, OSError, subprocess.TimeoutExpired):
            # A failed refresh must not authorize selection of an old Project.
            self.projects.clear()
            return dict(chats=chats, projects=[], projectsUnavailable=True)
        self.projects = projects
        return dict(chats=chats, projects=[dict(id=k, title=v) for k, v in projects.items()])

    def create_project(self, title):
        self._prepare()
        if (not isinstance(title, str) or not title.strip() or title.strip().startswith("-")
                or len(title) > 128 or not title.isprintable()):
            raise HistoryProblem("Use a printable project title of 1–128 characters.")
        try:
            result = self.session.metadata("projects", "create", title.strip())
            if isinstance(result, dict):
                result = result.get("project", result)
            identifier, name = _project(result)
        except (self.session.Problem, HistoryProblem):
            raise HistoryProblem("Could not confirm creation. Refresh Projects before trying again.") from None
        self.projects[identifier] = name
        return identifier

    def check_project(self, project):
        self._prepare()
        if not isinstance(project, str) or (project and project not in self.projects):
            raise HistoryProblem("Select a Project from the current list or choose no Project.")

    def check_thread(self, thread):
        self._prepare()
        if not isinstance(thread, str) or thread not in self.rows:
            raise HistoryProblem(SESSION_ERROR)
        try:
            record = self.session.metadata("session", "show", thread)
        except self.session.Problem:
            raise HistoryProblem(SESSION_ERROR) from None
        if isinstance(record, dict) and "session" in record:
            _check_reference(record, thread)
            _check_cloud(record)
            record = record["session"]
        if not isinstance(record, dict):
            raise HistoryProblem(SESSION_ERROR)
        _check_reference(record, thread)
        actual = record.get("id") or record.get("thread_id") or record.get("session_id")
        if actual != thread:
            raise HistoryProblem(SESSION_ERROR)
        _check_cloud(record)
        self.titles[thread] = _title(record.get("title"))

    def open_session(self, thread):
        self.check_thread(thread)
        try:
            data = self.session.capture("session", "export", "--format", "jsonl", thread)
        except self.session.Problem:
            raise HistoryProblem(SESSION_ERROR) from None
        messages, items = _transcript(data, thread)
        return dict(**_display(self.rows[thread], self.titles.get(thread)), messages=messages, items=items)
