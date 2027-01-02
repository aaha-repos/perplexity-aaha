# SPDX-License-Identifier: Apache-2.0
"""Translate CLI resources and transfer selected files without mounting host folders."""

from contextlib import contextmanager
import os
from pathlib import PurePosixPath
import re
import secrets
import stat
import subprocess
import time
from urllib.parse import urlsplit


MIB = 1024 * 1024
MAX_FILE = 50 * MIB
MAX_BATCH = 200 * MIB
MAX_COUNT = 10
MAX_RESOURCES = 128
ASSET_ID = re.compile(r"[a-zA-Z0-9][a-zA-Z0-9_.-]{0,199}")


class FileProblem(Exception):
    """Only locally authored file messages are suitable for display."""


def _name(value):
    if (not isinstance(value, str) or not value or value.startswith(".")
            or len(value) > 180 or value != value.strip() or not value.isprintable()
            or "/" in value or "\\" in value or len(value.encode()) > 255):
        return "download"
    return value


def _host(url):
    if (not isinstance(url, str) or len(url) > 4096 or not url.isprintable()
            or any(c.isspace() for c in url) or "\\" in url):
        return None
    try:
        parsed = urlsplit(url)
        host = parsed.hostname
        if (parsed.scheme != "https" or not host or "." not in host or parsed.username is not None
                or parsed.port not in (None, 443) or host.endswith((".", ".local", ".localhost"))
                or "%" in host or ":" in host):
            return None
        ascii_host = host.encode("idna").decode("ascii")
        parts = ascii_host.split(".")
        # Require a DNS name, including against shortened numeric IP forms.
        if (len(ascii_host) > 253 or not parts[-1][0:1].isalpha()
                or any(not re.fullmatch(r"[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?", label)
                       for label in parts)):
            return None
    except ValueError:
        return None
    return ascii_host


def sources(item):
    """Keep safe HTTPS sources. Only an explicit number can bind an inline reference."""
    if not isinstance(item, dict) or item.get("kind") != "sources":
        return []
    entries = item.get("sources")
    if not isinstance(entries, list):
        return []
    result = []
    for entry in entries[:MAX_RESOURCES]:
        if not isinstance(entry, dict):
            continue
        url = entry.get("url")
        host = _host(url)
        if host:
            title = entry.get("title")
            if not isinstance(title, str) or not title.isprintable() or not title.strip():
                title = host
            number = entry.get("number")
            if type(number) is not int or not 1 <= number <= 1000000:
                number = 0  # The panel can show this source without an inline link.
            result.append(dict(number=number, title=title.strip()[:240], url=url))
    return result


def artifacts(item):
    """Never turn arbitrary action links or service-supplied paths into downloads."""
    if not isinstance(item, dict) or item.get("kind") != "artifact":
        return []
    link = item.get("link")
    if not isinstance(link, dict) or link.get("to") != "asset":
        return []
    identifier = link.get("asset_id")
    if not isinstance(identifier, str) or not ASSET_ID.fullmatch(identifier):
        return []
    return [dict(id=identifier, name=_name(link.get("file_name") or item.get("title")
                                            or item.get("label")))]


# Some CLI answers contain [title](url).[n] but no structured sources item.
# Only unambiguous adjacent numbers qualify. Never infer order from bare links.
_REFERENCE = re.compile(
    r"(?<![!\\\]])\[([^\[\]<>\\`]{1,240})\]\((https://[^\s()<>\\`]{1,4088})\)"
    r"[.,;:]?[ \t]{0,4}\[([1-9][0-9]{0,5})\](?![\[(:])"
)


def _numbered_links(text):
    if not isinstance(text, str):
        return
    fenced = ""
    for line in text[:262144].splitlines()[:4096]:
        stripped = line.lstrip()
        if fenced:
            if stripped.startswith(fenced):
                fenced = ""
            continue
        if stripped.startswith(("```", "~~~")):
            fenced = stripped[:3]
            continue
        if (line.startswith(("    ", "\t")) or "<" in line or ">" in line
                or "``" in line or line.count("`") % 2):
            continue
        # Exclude inline code, keeping other references on the same line.
        for prose in line.split("`")[::2]:
            for match in _REFERENCE.finditer(prose):
                label, url, number = match.groups()
                if label.strip() and label.isprintable() and _host(url):
                    yield dict(title=label.strip(), url=url, number=int(number))


def resources(items, answers=()):
    """Collapse repeated stream snapshots by link or asset id, keeping their order."""
    urls, assets = {}, {}
    for record in items:
        if not isinstance(record, dict):
            continue
        item = record.get("item", record)
        for source in sources(item):
            if len(urls) < MAX_RESOURCES or source["url"] in urls:
                urls[source["url"]] = source
        for asset in artifacts(item):
            if len(assets) < MAX_RESOURCES or asset["id"] in assets:
                assets[asset["id"]] = asset
    if not urls:
        candidates = {}
        for answer in answers:
            for source in _numbered_links(answer):
                number = source["number"]
                if number in candidates:
                    old = candidates[number]
                    if old and old["url"] != source["url"]:
                        candidates[number] = None
                elif len(candidates) < MAX_RESOURCES:
                    candidates[number] = source
        for source in candidates.values():
            if source:
                urls.setdefault(source["url"], source)
    return list(urls.values()), list(assets.values())


@contextmanager
def _parent(path):
    """Pin the user-selected parent by descriptor and reject symlink traversal."""
    if (not isinstance(path, str) or not path.isprintable() or not path.startswith("/")
            or path.startswith("//") or path.endswith(("/", "/.")) or ".." in path.split("/")):
        raise FileProblem("Choose a local file with an absolute path.")
    parts = PurePosixPath(path).parts
    if len(parts) < 2 or parts[1] in ("proc", "sys", "dev"):
        raise FileProblem("Choose an ordinary local file.")
    flags = os.O_DIRECTORY | os.O_PATH | os.O_NOFOLLOW
    fd = os.open("/", flags)
    try:
        for part in parts[1:-1]:
            child = os.open(part, flags, dir_fd=fd)
            os.close(fd)
            fd = child
        yield fd, parts[-1]
    finally:
        os.close(fd)


def _exec(session, *args):
    return [session.podman, "exec", "-i", session.name, *args]


@contextmanager
def _scratch(session):
    # Only a locally generated path is ever removed. No user input is joined to it for cleanup.
    directory = "/tmp/work/transfer-" + secrets.token_hex(16)
    session.checked(_exec(session, "/usr/bin/mkdir", "-m", "700", "--", directory),
                    15, "Could not prepare the temporary transfer directory.")
    try:
        yield directory
    finally:
        session.checked(_exec(session, "/usr/bin/rm", "-r", "--", directory),
                        15, "Temporary transfer cleanup failed. Sign out before continuing.")


def _read_attachment(path, remaining):
    with _parent(path) as (parent, name):
        if _name(name) != name:
            raise FileProblem("Choose an attachment with a visible, ordinary file name.")
        meta = os.stat(name, dir_fd=parent, follow_symlinks=False)
        if not stat.S_ISREG(meta.st_mode):
            raise FileProblem("Only regular files can be attached. Links and folders are unsupported.")
        fd = os.open(name, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK | os.O_NOCTTY, dir_fd=parent)
        with os.fdopen(fd, "rb") as source:
            obj = os.fstat(fd)
            if (not stat.S_ISREG(obj.st_mode) or not os.path.samestat(meta, obj)
                    or obj.st_size > min(MAX_FILE, remaining)):
                raise FileProblem("Check the selected files. Maximum 50 MiB each and 200 MiB total.")
            data = source.read(obj.st_size + 1)
            if len(data) != obj.st_size or os.fstat(fd).st_mtime_ns != obj.st_mtime_ns:
                raise FileProblem("An attachment changed while reading. Select it again.")
    return name, data


# The shell programs are constants. Paths travel as positional arguments only.
_WRITE = '''set -C
umask 077
cat > "$1"
test "$(stat -c %s -- "$1")" = "$2"
'''
_READ = '''set -- "$1"/*
test "$#" = 1
test ! -L "$1" && test -f "$1" || exit 1
test "$(stat -c %h -- "$1")" = 1
stat -c %s -- "$1"
cat -- "$1"
'''


def _upload(session, remote, data):
    args = _exec(session, "/bin/sh", "-ec", _WRITE, "upload", remote, str(len(data)))
    proc = session.spawn(args, stdin=subprocess.PIPE)
    try:
        for _ in session.chunks(proc.stdout.fileno(), time.monotonic() + 90, proc.stdin, memoryview(data)):
            raise FileProblem("Unexpected response while preparing attachments.")
        if proc.wait(2):
            raise FileProblem("Could not stage all attachments. No prompt was submitted.")
    finally:
        session.stop(proc)


@contextmanager
def attachments(session, paths):
    """Yield CLI flags only once every selected file is staged in the container."""
    if not isinstance(paths, list) or len(paths) > MAX_COUNT:
        raise FileProblem("Choose up to ten files at a time.")
    if not paths:
        yield []
        return
    with _scratch(session) as directory:
        args = []
        remaining = MAX_BATCH
        for path in paths:
            try:
                name, data = _read_attachment(path, remaining)
            except (OSError, ValueError) as exc:
                raise FileProblem("Cannot read this attachment. Check the path and permissions.") from exc
            remote = directory + "/" + name
            if remote in args:
                raise FileProblem("Each attachment needs a different file name.")
            _upload(session, remote, data)
            remaining -= len(data)
            del data
            args.extend(["--attach", remote])
        yield args


def _retrieve(session, directory, target):
    proc = session.spawn(_exec(session, "/bin/sh", "-ec", _READ, "download", directory))
    try:
        header, size, received = b"", None, 0
        for block in session.chunks(proc.stdout.fileno(), time.monotonic() + 90):
            if size is None:
                prefix, marker, block = block.partition(b"\n")
                header += prefix
                if len(header) > 12 or not header.isdigit():
                    raise FileProblem("Unexpected file transfer response.")
                if not marker:
                    continue
                size = int(header)
                if size > MAX_BATCH:
                    raise FileProblem("This file is larger than the 200 MiB download limit.")
            received += len(block)
            if received > size:
                raise FileProblem("The downloaded file changed during transfer.")
            target.write(block)
        if proc.wait(2) or received != size:
            raise FileProblem("The download did not finish. No file was saved.")
    finally:
        session.stop(proc)


def save(session, identifier, path, name=None):
    """Only the broker's active-chat allowlist can select an ID. Ignore name hints."""
    if not isinstance(identifier, str) or not ASSET_ID.fullmatch(identifier):
        raise FileProblem("Invalid file reference.")
    try:
        with _parent(path) as (parent, dest):
            try:
                os.stat(dest, dir_fd=parent, follow_symlinks=False)
            except FileNotFoundError:
                pass
            else:
                raise FileProblem("Choose a new name. Existing files are never overwritten.")
            temporary = ".aaha-" + secrets.token_hex(16) + ".part"
            flags = os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW
            fd = os.open(temporary, flags, 0o600, dir_fd=parent)
            try:
                with os.fdopen(fd, "wb") as target, _scratch(session) as directory:
                    session.checked(session.cli("computer", "artifacts", "save", "--to", directory,
                                                identifier, "--json"), 150, "Cannot retrieve this file.")
                    _retrieve(session, directory, target)
                    target.flush()
                    os.fsync(target.fileno())
                # Link into place atomically, including against a concurrent new destination.
                os.link(temporary, dest, src_dir_fd=parent, dst_dir_fd=parent, follow_symlinks=False)
            finally:
                os.unlink(temporary, dir_fd=parent)
    except session.Problem as exc:
        raise FileProblem("Could not retrieve the requested file. Check the session and available space.") from exc
    except (OSError, ValueError) as exc:
        raise FileProblem("Cannot save here. Choose a new name in a writable local folder.") from exc
