# SPDX-License-Identifier: Apache-2.0
"""Private line-oriented helper. Only the native Engineering panel starts it."""

import argparse
from contextlib import nullcontext
import errno
from functools import partial
import hashlib
import json
import math
import os
from pathlib import Path
import re
import resource
import secrets
import select
import signal
import stat
import subprocess
import sys
import tarfile
import tempfile
import termios
import time
from urllib.parse import urlsplit

# The panel uses python3 -I. Load reviewed siblings, never the working directory.
sys.path.insert(0, str(Path(__file__).resolve().parent))
import history
import workspace_files

# Linux amd64 hashes verified against the vendor-signed bundles-v1 catalog.
VERSION = "2026.12.25.1798228360+59a020d"
URL = ("https://releases.perplexity.ai/artifacts/pplx-maven/com/perplexity/devx/"
       f"perplexity/{VERSION}/perplexity-{VERSION}-executable-linux-amd64.tar")
ARCHIVE = "01015a85d0efa82faf15ac6ed03b93533191fd46fe760cc2f2b8a14fef1566bf"
BINARY = "89af99cfcd7e4035878a409da9ccbf983619f6190d3bda86ba32d4f78e808b95"
SIZE = 100674732
IMAGE = ("registry.fedoraproject.org/fedora@sha256:"
         "4de6843a213aa8533d273f1de00ab7e71bec7d33c6481b810d63fc07efd3ca83")
PODMAN = "/usr/bin/podman"
CLI = "/usr/local/bin/perplexity"
MAX_LINE = 2 * 1024 * 1024
MAX_FRAME = 4 * 1024 * 1024
MAX_ACTIVITY = 128
VERIFY_ERROR = "CLI verification failed. Sign-in stopped."
UNCERTAIN = "Check the task in Perplexity before submitting it again."

# Never relay provider titles, commands, links, arguments or output to the activity feed.
TOOL_TITLES = {
    "web_search": "Web search", "search_web": "Web search", "search": "Search",
    "open_url": "Read a web page", "fetch_url": "Read a web page",
    "browse": "Web browsing", "browser": "Web browsing",
    "read_file": "Read a file", "write_file": "Write a file", "edit_file": "Edit a file",
    "list_files": "List files", "search_files": "File search",
    "python": "Run Python", "execute_python": "Run Python",
    "bash": "Cloud command", "shell": "Cloud command", "run_command": "Cloud command",
    "execute_command": "Cloud command", "execute_code": "Run code",
}
STEP_STATES = {
    "pending": "running", "running": "running", "waiting": "running", "parked": "running",
    "completed": "done", "failed": "failed", "cancelled": "failed",
}


class Closed(Exception):
    """The panel closed or its pipe disappeared."""


class Problem(Exception):
    """Only locally authored messages can reach the panel."""


class TimedOut(Problem):
    """A local timeout does not establish whether the cloud task finished."""


class InvalidRequest(Exception):
    """A local request can be corrected without losing the session."""


def emit(kind, **fields):
    payload = json.dumps({"type": kind, **fields}, ensure_ascii=False, allow_nan=False)
    if len(payload.encode()) >= MAX_FRAME:
        raise Problem("Response exceeded the display limit. " + UNCERTAIN)
    try:
        print(payload, flush=True)
    except BrokenPipeError:
        raise Closed from None


def status(text):
    emit("status", text=text)


def command(line):
    try:
        request = json.loads(line)
    except ValueError:
        raise InvalidRequest("Invalid Engineering request.") from None
    if request == {"op": "close"}:
        raise Closed
    if not isinstance(request, dict):
        raise InvalidRequest("Invalid Engineering request.")
    op = request.get("op")
    if op != "ask":
        commands = {"usage": set(), "history": set(), "createProject": {"title"},
                    "open": {"id"}, "save": {"id", "path"}}
        fields = commands.get(op) if isinstance(op, str) else None
        if fields is None or set(request) != fields | {"op"} or not all(
                isinstance(request[key], str) and request[key] for key in fields):
            raise InvalidRequest("Invalid workspace operation.")
        return request
    required = {"op", "new", "prompt"}
    allowed = required | {"files"}
    if request.get("new") is True:
        allowed.update(("model", "effort", "saved", "project"))
    if (not required <= set(request) <= allowed or type(request["new"]) is not bool
            or type(request.get("saved", False)) is not bool
            or not all(isinstance(request.get(key, ""), str)
                       for key in ("model", "effort", "project"))
            or not isinstance(request.get("files", []), list)
            or not all(isinstance(path, str) for path in request.get("files", []))):
        raise InvalidRequest("Invalid Engineering request.")
    prompt = request["prompt"]
    if (not isinstance(prompt, str) or not prompt.strip() or "\0" in prompt
            or len(prompt.encode("utf-16-le")) > 64000):
        raise InvalidRequest("Use a nonempty prompt of at most 32,000 characters.")
    return request


def identifier(value):
    return isinstance(value, str) and re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9_.-]{0,127}", value)


def catalog(data):
    """Only IDs returned for this account are selectable, plus the pinned Light mode."""
    choices = {"light": dict(id="light", label="Light", efforts=[], defaultEffort="")}
    for group, field in (("modes", "mode"), ("models", "model")):
        entries = data.get(group) if isinstance(data, dict) else None
        if not isinstance(entries, list):
            continue
        for entry in entries:
            if not isinstance(entry, dict) or not identifier(entry.get(field)):
                continue
            key = entry[field]
            if key in choices or len(choices) >= 250:
                continue
            label = entry.get("label")
            if not isinstance(label, str) or not label.isprintable() or len(label) > 128:
                label = key
            levels = entry.get("efforts")
            efforts = ([v for v in levels[:24] if identifier(v)]
                       if isinstance(levels, list) and field == "model" else [])
            default = entry.get("default_effort")
            choices[key] = dict(id=key, label=label, efforts=efforts,
                                defaultEffort=default if default in efforts else "")
    return choices


def usage_fields(account, receipt, thread):
    """Ordinary Computer credits are separate from the Engineering offer."""
    def number(value):
        return type(value) in (int, float) and abs(value) <= 1e15 and math.isfinite(value)

    result = {}
    if isinstance(account, dict):
        balance = account.get("balance")
        included = account.get("included")
        if (isinstance(balance, dict) and balance.get("kind") == "credits"
                and number(balance.get("credits"))):
            result["credits"] = balance["credits"]
        if (isinstance(included, dict) and included.get("kind") == "weekly"
                and number(included.get("percent_left")) and 0 <= included["percent_left"] <= 100):
            result["weekly"] = included["percent_left"]
    if thread and isinstance(receipt, dict) and receipt.get("id") == thread:
        if number(receipt.get("credits")):
            result["session"] = receipt["credits"]
        covered = receipt.get("covered_by")
        if isinstance(covered, str) and re.fullmatch(r"[A-Za-z][A-Za-z /-]{0,39}", covered):
            result["covered"] = covered
    return result


def approval(text):
    text = re.sub(r"\x1b\[[0-9;?]*[A-Za-z]", "", text)
    link = re.search(r"Open this link[^\n]*?\s+(https://\S+)(?=\s)", text)
    code = re.search(r"page shows the code ([A-Za-z0-9-]{4,24})(?=[^A-Za-z0-9-])", text)
    if not link or not code:
        return None
    url = link[1]
    # The signed Linux CLI includes its intent in the browser-only fragment.
    # Forward it intact exclusively to the official authorization endpoint.
    if (not re.fullmatch(r"https://www\.perplexity\.ai/api/oauth2/authorize\?[!-~]{1,8192}", url)
            or "\\" in url or not urlsplit(url).query
            or ("#" in url and not re.fullmatch(r"cli_intent=[a-zA-Z0-9_-]{1,64}", urlsplit(url).fragment))):
        raise Problem("Unexpected approval address. Sign-in stopped.")
    return url, code[1]


def launch_args(name, executable):
    return [PODMAN, "run", "--rm", "--interactive", "--name", name, "--pull=missing",
            "--read-only", "--log-driver=none", "--http-proxy=false", "--cap-drop=all",
            "--security-opt=no-new-privileges", "--no-hosts", "--user=65534:65534",
            "--tmpfs", "/run/secrets:ro,nosuid,nodev,noexec,size=1m",
            "--tmpfs", "/tmp:rw,nosuid,nodev,mode=1777,size=384m",
            "--memory=1g", "--pids-limit=64", "--workdir=/tmp", "--env", "HOME=/tmp",
            "--env", "PPLX_HOME=/tmp/pplx", "--env", "DO_NOT_TRACK=1",
            "--volume", f"{executable}:{CLI}:ro,Z", IMAGE, "/bin/sh", "-ec",
            "umask 077; mkdir /tmp/work; echo ready; exec cat >/dev/null"]


def task_args(thread, *, saved=False, project="", model="light", effort=""):
    args = ["computer", "exec", "--json", "--no-save-assets", "--on-interaction", "deny",
            "--timeout", "29m"]
    if thread:
        # The CLI inherits device, model and privacy settings when resuming.
        return args + ["--resume", thread]
    if project and (not saved or not history.PROJECT.fullmatch(project)):
        raise InvalidRequest("Projects require a saved cloud chat.")
    args += ["--device", "cloud", "--model", model, "--no-gpu"]
    if effort:
        args += ["--effort", effort]
    args += ["--project", project] if project else ["--no-project"]
    if not saved:
        args.append("--incognito")
    return args


class Turn:
    """Forward only answer snapshots and collect explicitly supported resources."""

    def __init__(self, previous, saved=False, remember=None):
        self.previous = previous
        self.private = not saved
        self.remember = remember
        self.indexed = False
        self.thread = None
        self.parts = {}
        self.items = []
        self.item_bytes = 0
        self.activity = {}
        self.complete = False
        self.failed = False

    def update_activity(self, event_type, item):
        """One anonymous row per CLI step, with at most one terminal update."""
        key = item.get("id")
        if (self.complete or self.failed or not isinstance(key, str)
                or not 0 < len(key) <= 256):
            return
        previous = self.activity.get(key)
        raw_state = item.get("status")
        if raw_state is None:
            # A subagent item tracks its launch, not the child session's outcome.
            raw_state = "completed" if event_type == "item.completed" else "running"
        state = STEP_STATES.get(raw_state) if isinstance(raw_state, str) else None
        if not state:
            return
        if previous:
            local_id, title, old_state = previous
            if old_state != "running" or old_state == state:
                return
        else:
            if len(self.activity) >= MAX_ACTIVITY:
                return
            local_id = f"step-{len(self.activity) + 1}"
            if item["kind"] == "subagent":
                title = "Start a subagent"
            else:
                tool = item.get("tool_name")
                name = tool.lower() if isinstance(tool, str) and len(tool) <= 64 else ""
                title = TOOL_TITLES.get(name, "Tool call")
        self.activity[key] = (local_id, title, state)
        emit("activity", id=local_id, state=state, title=title)

    def event(self, line):
        event = json.loads(line)
        kind = event.get("type")
        if kind in ("turn.completed", "turn.failed", "turn.cancelled"):
            # The server reports privacy at turn end. Don't guess at unknown formats.
            state = event.get("privacy_state")
            if isinstance(state, str):
                state = {"incognito": True, "regular": False}.get(state.lower())
            elif isinstance(state, dict):
                state = state.get("incognito")
            else:
                state = None
            if isinstance(state, bool) and state != self.private:
                raise Problem("The server reported different privacy settings. " + UNCERTAIN)
        if kind == "session.started":
            thread = event.get("thread_id")
            # On --resume the incognito flag describes this invocation, not the
            # inherited session. Resumed sessions commonly have a null target.
            if (self.thread or not isinstance(thread, str)
                    or not re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9_-]{7,127}", thread)
                    or event.get("resumed", bool(self.previous)) is not bool(self.previous)
                    or event.get("target_name") or event.get("working_directory")
                    or event.get("forked_from") or event.get("side_chat_of")
                    or (self.previous and (thread != self.previous
                                          or event.get("target") not in (None, "cloud")))
                    or (not self.previous and (event.get("target") != "cloud"
                                               or event.get("incognito") is not self.private))):
                raise Problem("Unexpected session target or privacy setting. " + UNCERTAIN)
            self.thread = thread
            status("Perplexity Cloud is working…")
            # Index the reference as soon as the confirmed cloud session exists.
            # A sign-out during streaming must not orphan a saved conversation.
            if self.remember:
                try:
                    self.remember(thread)
                    self.indexed = True
                except (Problem, history.HistoryProblem):
                    status("Could not index this cloud chat locally. Check it in Perplexity.")
        elif kind in ("error", "turn.failed", "turn.cancelled", "turn.awaiting_reply"):
            self.failed = True
        elif self.thread and kind in ("item.started", "item.updated", "item.completed"):
            item = event.get("item", {})
            if not isinstance(item, dict):
                return
            if item.get("kind") in ("step", "subagent"):
                self.update_activity(kind, item)
                return
            if (kind == "item.completed" and item.get("kind") in ("sources", "artifact")
                    and self.item_bytes + len(line) <= MAX_LINE):
                self.items.append(item)
                self.item_bytes += len(line)
            if item.get("kind") == "answer_markdown" and item.get("markdown"):
                markdown = item["markdown"]
                if not isinstance(markdown, str):
                    raise Problem("Unexpected response. " + UNCERTAIN)
                self.parts[item["id"]] = markdown
                answer = "\n\n".join(self.parts.values())
                if len(answer.encode()) > MAX_LINE:
                    raise Problem("Answer too long for this preview. " + UNCERTAIN)
                emit("answer", text=answer)
        elif self.thread and kind == "turn.completed":
            self.complete = True


def spawn(argv, **overrides):
    # No inherited terminal, diagnostics, proxy settings or remote Podman endpoint.
    env = {k: os.environ[k] for k in ("HOME", "XDG_RUNTIME_DIR", "DBUS_SESSION_BUS_ADDRESS")
           if k in os.environ}
    env.update(PATH="/usr/bin:/bin", LANG="C.UTF-8")
    streams = dict(stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    streams.update(overrides)
    return subprocess.Popen(argv, cwd="/", env=env, **streams)


def stop(proc):
    if proc.poll() is None:
        proc.send_signal(signal.SIGINT)
        try:
            proc.wait(1)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
    if proc.stdout:
        proc.stdout.close()
    if proc.stdin:
        proc.stdin.close()


def chunks(fd, deadline, writer=None, data=b""):
    """Panel input while busy can only be a close. Never queue a second submission."""
    if writer:
        os.set_blocking(writer.fileno(), False)
    while True:
        timeout = deadline - time.monotonic()
        if timeout <= 0:
            raise TimedOut("Engineering timed out. " + UNCERTAIN)
        readable, writable, _ = select.select([0, fd], [writer] if writer else [], [], timeout)
        if 0 in readable:
            raise Closed
        if writable:
            try:
                data = data[os.write(writer.fileno(), data):]
            except BrokenPipeError:
                data = b""
            if not data:
                writer.close()
                writer = None
        if fd in readable:
            try:
                chunk = os.read(fd, 65536)
            except OSError as exc:
                if exc.errno == errno.EIO and os.isatty(fd):
                    break
                raise
            if not chunk:
                break
            yield chunk


def checked(argv, timeout, message, **streams):
    proc = spawn(argv, **streams)
    try:
        output = bytearray()
        for chunk in chunks(proc.stdout.fileno(), time.monotonic() + timeout):
            if len(output) + len(chunk) > MAX_FRAME:
                raise Problem("CLI metadata exceeded the preview limit.")
            output.extend(chunk)
        if proc.wait(2):
            raise Problem(message)
        return bytes(output)
    finally:
        stop(proc)


def extract(archive, executable):
    if (os.fstat(archive.fileno()).st_size != SIZE
            or hashlib.file_digest(archive, "sha256").hexdigest() != ARCHIVE):
        raise Problem(VERIFY_ERROR)
    archive.seek(0)
    with tarfile.open(fileobj=archive, mode="r|*") as bundle:
        for member in bundle:
            if member.name == "perplexity" and member.isfile():
                with bundle.extractfile(member) as source, executable.open("xb") as target:
                    while block := source.read(1024 * 1024):
                        target.write(block)
                with executable.open("rb") as binary:
                    if hashlib.file_digest(binary, "sha256").hexdigest() == BINARY:
                        executable.chmod(0o555)
                        return
                break
    raise Problem(VERIFY_ERROR)


def stage(executable):
    cache = Path(os.environ.get("XDG_CACHE_HOME") or Path.home() / ".cache")
    cache = cache / "perplexity-aaha-qt-preview" / "engineering"
    cache.mkdir(mode=0o700, parents=True, exist_ok=True)
    info = cache.lstat()
    if not stat.S_ISDIR(info.st_mode) or info.st_uid != os.getuid() or info.st_mode & 0o077:
        raise Problem("Engineering needs a private cache directory.")
    archive = cache / (ARCHIVE + ".tar")
    if not archive.exists():
        status("Downloading the verified release of the Perplexity CLI…")
        with tempfile.NamedTemporaryFile(dir=cache, delete_on_close=False) as tmp:
            checked(["/usr/bin/curl", "--disable", "--fail", "--silent", "--location",
                     "--proto", "=https", "--max-filesize", str(SIZE), "--max-time", "150",
                     "--output", tmp.name, URL], 155, "Could not download the Perplexity CLI.")
            extract(tmp, executable)
            try:
                os.link(tmp.name, archive)
            except FileExistsError:
                pass  # Another instance finished staging its own verified copy.
    else:
        status("Verifying the Perplexity CLI…")
        fd = os.open(archive, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
        with os.fdopen(fd, "rb") as file:
            if not stat.S_ISREG(os.fstat(fd).st_mode):
                raise Problem(VERIFY_ERROR)
            extract(file, executable)


class Session:
    # Host-side helpers shared by the file and history adapters. No shell commands
    # or mount specifications are accepted from the panel.
    spawn = staticmethod(spawn)
    chunks = staticmethod(chunks)
    checked = staticmethod(checked)
    stop = staticmethod(stop)
    podman = PODMAN
    Problem = Problem

    def __init__(self):
        self.name = "aaha-engineering-" + secrets.token_hex(16)
        self.keeper = None
        self.thread = None
        self.saved = False
        self.models = catalog({})
        self.files = {}
        self.history = history.History(self)

    def start(self, executable):
        self.keeper = spawn(launch_args(self.name, executable), stdin=subprocess.PIPE)
        if next(chunks(self.keeper.stdout.fileno(), time.monotonic() + 180), b"") != b"ready\n":
            raise Problem("Could not start the isolated Fedora environment.")

    def cli(self, *args, tty=False):
        return [PODMAN, "exec", "-it" if tty else "-i", "-w", "/tmp/work",
                self.name, CLI, *args]

    def capture(self, *args, timeout=15):
        return checked(self.cli("computer", *args), timeout, "Could not read workspace data.")

    def metadata(self, *args, timeout=15):
        try:
            return json.loads(self.capture(*args, "--json", timeout=timeout))
        except ValueError:
            raise Problem("Unexpected workspace data.") from None

    def account_status(self):
        try:
            return json.loads(checked(self.cli("account", "status", "--json"),
                                      10, "Could not verify the current account."))
        except ValueError:
            raise Problem("Unexpected account metadata.") from None

    def optional(self, *args, timeout):
        try:
            return self.metadata(*args, timeout=timeout)
        except (Problem, OSError, subprocess.TimeoutExpired):
            return None

    def read_usage(self, timeout):
        account = self.optional("usage", timeout=timeout)
        receipt = (self.optional("session", "usage", self.thread, timeout=timeout)
                   if self.thread else None)
        return usage_fields(account, receipt, self.thread)

    def usage(self, timeout=5):
        emit("usage", **self.read_usage(timeout))

    def login(self):
        status("Requesting account-only sign-in…")
        master, slave = os.openpty()
        with os.fdopen(master, "rb"), os.fdopen(slave, "wb") as tty:
            termios.tcsetwinsize(slave, (48, 240))
            proc = spawn(self.cli("login", "--account-only", "--device-auth", tty=True),
                         stdin=slave, stdout=slave, stderr=slave)
            tty.close()
            sent = False
            buffer = b""
            try:
                for chunk in chunks(master, time.monotonic() + 600):
                    if not sent:
                        buffer += chunk
                        if len(buffer) > 65536:
                            raise Problem("Unexpected sign-in response.")
                        pair = approval(buffer.decode(errors="replace"))
                        if pair:
                            emit("approval", url=pair[0], code=pair[1])
                            buffer = b""
                            sent = True
                if proc.wait(2) or not sent:
                    raise Problem("Account sign-in failed, expired or was declined.")
            finally:
                stop(proc)
        self.load_account()

    def load_account(self):
        status("Loading your available models and usage…")
        self.models = catalog(self.optional("models", "--efforts", timeout=8))
        emit("catalog", models=list(self.models.values()))
        self.usage()
        emit("ready")

    def execute(self, prompt, turn, args):
        proc = spawn(self.cli(*args), stdin=subprocess.PIPE)
        try:
            buffer = b""
            for chunk in chunks(proc.stdout.fileno(), time.monotonic() + 1800, proc.stdin, prompt):
                buffer += chunk
                if len(buffer) > MAX_LINE:
                    raise Problem("Unexpectedly large CLI response. " + UNCERTAIN)
                lines = buffer.split(b"\n")
                buffer = lines.pop()
                for line in lines:
                    if line.strip():
                        turn.event(line)
            if buffer.strip():
                turn.event(buffer)
            return proc.wait(2)
        finally:
            stop(proc)

    def ask(self, prompt, fresh, *, saved=False, project="", model="light", effort="", files=None):
        if fresh:
            self.files.clear()
            self.thread = None
            self.saved = False
            if model not in self.models or (effort and effort not in self.models[model]["efforts"]):
                raise InvalidRequest("Choose a model and effort from this account’s list.")
            args = task_args(None, saved=saved, project=project, model=model, effort=effort)
            remember = None
            if saved:
                self.history.check_project(project)
                remember = partial(self.history.remember, project=project, model=model, effort=effort)
            turn = Turn(None, saved, remember)
        else:
            if not self.thread:
                raise InvalidRequest("Open a conversation or start a new chat first.")
            if self.saved:
                self.history.check_thread(self.thread)
            turn = Turn(self.thread, self.saved)
            args = task_args(self.thread)
        staging = workspace_files.attachments(self, files) if files else nullcontext([])
        with staging as attachments:
            status("Submitting to Perplexity Cloud…")
            try:
                result = self.execute(prompt, turn, args + attachments)
            except (TimedOut, subprocess.TimeoutExpired, OSError, json.JSONDecodeError):
                if not turn.thread:
                    raise
                result = 124
        if not turn.thread:
            if result in (3, 4, 6, 8):
                raise Problem("Sign-in, CLI access or version check failed. " + UNCERTAIN)
            emit("error", started=False, text="Could not confirm task startup. " + UNCERTAIN)
            return

        # Once session.started is verified the prompt may already be in progress.
        # Keep the session and completed files even if its result is incomplete.
        sources, assets = workspace_files.resources(turn.items, list(turn.parts.values()))
        self.saved = not turn.private
        self.thread = turn.thread
        self.files.update((file["id"], file["name"]) for file in assets)
        summary = {}
        if turn.indexed:
            row = self.history.rows.get(turn.thread)
            if isinstance(row, dict):
                summary["chat"] = history._display(row)
        failed = result or turn.failed or not turn.complete or not (turn.parts or sources or assets)
        if not failed and not turn.parts:
            emit("answer", text="Perplexity returned files or sources. See the results below.")
        emit("resources", sources=sources, files=assets)
        self.usage(timeout=1.5)
        if failed:
            reason = {5: "Perplexity needs more input.", 9: "Check your credit limits.",
                      124: "The task may still be running."}
            emit("error", started=True, **summary,
                 text="The cloud session started. " + reason.get(result, "No complete answer arrived.")
                      + " Check its status before following up. Nothing was resent.")
            return
        emit("done", **summary)

    def open_chat(self, thread):
        data = self.history.open_session(thread)
        answers = (msg.get("text") for msg in data["messages"] if msg.get("role") == "assistant")
        sources, assets = workspace_files.resources(data.get("items", []), answers)
        fields = {key: data[key] for key in ("id", "title", "project", "model", "effort", "messages")}
        if fields["id"] != thread:
            raise InvalidRequest("Could not verify this saved conversation.")
        self.thread = thread
        self.saved = True
        self.files = {file["id"]: file["name"] for file in assets}
        # Opening a chat clears the previous receipt in Qt. Finish both lookups
        # before enabling input, then deliver the receipt after that reset.
        usage = self.read_usage(timeout=1.5)
        emit("opened", **fields, sources=sources, files=assets)
        emit("usage", **usage)

    def dispatch(self, request):
        op = request["op"]
        if op == "ask":
            self.ask(request["prompt"].encode(), request["new"],
                     saved=request.get("saved", False), project=request.get("project", ""),
                     model=request.get("model", "light"), effort=request.get("effort", ""),
                     files=request.get("files"))
        elif op == "usage":
            self.usage()
        elif op == "save":
            key = request["id"]
            if not self.thread or key not in self.files:
                raise InvalidRequest("Choose a file from the current conversation.")
            workspace_files.save(self, key, request["path"], name=self.files[key])
            emit("downloaded")
        elif op == "open":
            self.open_chat(request["id"])
        elif op == "history":
            emit("history", **self.history.list())
        elif op == "createProject":
            created = self.history.create_project(request["title"])
            try:
                data = self.history.list()
            except (Problem, history.HistoryProblem):
                raise InvalidRequest("Project created. Refresh the list to see it.") from None
            emit("history", **data, created=created)

    def listen(self):
        while True:
            readable, _, _ = select.select([0, self.keeper.stdout], [], [])
            if self.keeper.stdout in readable:
                raise Problem("The isolated environment closed. " + UNCERTAIN)
            line = sys.stdin.buffer.readline(MAX_LINE + 1)
            if not line:
                raise Closed
            if not line.endswith(b"\n"):
                raise Problem("Invalid Engineering request.")
            try:
                self.dispatch(command(line))
            except (InvalidRequest, history.HistoryProblem, workspace_files.FileProblem) as exc:
                emit("error", text=str(exc))

    def close(self):
        if not self.keeper:
            return True
        # Keep the container alive only while this process holds the stdin pipe.
        # A local interrupt does not establish server-side cancellation.
        logout = False
        if self.keeper.poll() is None:
            logout = quiet(self.cli("logout", "--account-only", "--non-interactive"), 4)
            self.keeper.stdin.close()
        stop(self.keeper)
        removed = quiet([PODMAN, "rm", "--force", "--ignore", "--time=1", self.name], 3)
        return removed and logout


def quiet(args, timeout):
    proc = spawn(args, stdout=subprocess.DEVNULL)
    try:
        return proc.wait(timeout) == 0
    except subprocess.TimeoutExpired:
        return False
    finally:
        stop(proc)


def close_signal(*_):
    raise Closed


def main():
    argparse.ArgumentParser(description="AAHA Engineering private panel broker").parse_args()
    os.umask(0o077)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
        signal.signal(sig, close_signal)
    session = Session()
    clean = False
    try:
        with tempfile.TemporaryDirectory(dir="/tmp", prefix="aaha-engineering-") as work:
            try:
                if select.select([0], [], [], 0)[0]:
                    raise Closed
                needed = "Engineering requires rootless Podman on Fedora x86_64."
                if (os.geteuid() == 0 or os.uname().machine != "x86_64" or not os.access(PODMAN, os.X_OK)
                        or checked([PODMAN, "info", "--format", "{{.Host.Security.Rootless}}"],
                                   20, needed).strip() != b"true"):
                    raise Problem(needed)
                executable = Path(work) / "perplexity"
                stage(executable)
                status("Starting isolated Fedora…")
                session.start(executable)
                session.login()
                session.listen()
            finally:
                for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
                    signal.signal(sig, signal.SIG_IGN)
                clean = session.close()
    except Closed:
        pass
    except Problem as exc:
        emit("fatal", text=str(exc))
    except Exception:
        # Never expose CLI output, approval material, prompts or stack traces.
        emit("fatal", text="Engineering stopped unexpectedly. " + UNCERTAIN)
    emit("closed", clean=clean)


if __name__ == "__main__":
    try:
        main()
    except Closed:
        pass
