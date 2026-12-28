#!/usr/bin/env python3
"""Check that a published site serves this build of dist/.

    python3 scripts/check_deployment.py https://host/path/ <commit> [dist]

Fails if the page is not UTF-8, names another commit, or lacks the cross-origin isolation headers,
or if a served file differs from the one in dist/.
"""

import os
import re
import sys
import urllib.error
import urllib.request
from pathlib import Path

UTF8_BOM = b"\xef\xbb\xbf"
UTF16_BOMS = (b"\xff\xfe", b"\xfe\xff")
ISOLATION = {"Cross-Origin-Opener-Policy": "same-origin", "Cross-Origin-Embedder-Policy": "require-corp"}


def report(level: str, message: str) -> None:
    if os.environ.get("GITHUB_ACTIONS"):
        print(f"::{level}::{message}")
    else:
        print(f"{level}: {message}")


def fetch(url: str):
    request = urllib.request.Request(url, headers={"Cache-Control": "no-cache", "User-Agent": "bespoke-wasm-deploy"})
    with urllib.request.urlopen(request, timeout=60) as response:
        return response.headers, response.read()


def check_page(url: str, commit: str, index: Path | None, problems: list[str]) -> None:
    headers, body = fetch(url)
    for name, wanted in ISOLATION.items():
        if headers.get(name) != wanted:
            problems.append(f"{url}: {name} is {headers.get(name)!r}, not {wanted!r}")
    if body.startswith(UTF16_BOMS):
        problems.append(f"{url}: the page is UTF-16")
        return
    charset = headers.get_content_charset()
    if charset and charset != "utf-8":
        if body.startswith(UTF8_BOM):
            report("warning", f"{url} is sent as charset={charset}. Browsers follow its UTF-8 byte order "
                              "mark, but the server's charset for this file type should be utf-8.")
        else:
            problems.append(f"{url}: sent as charset={charset} with no byte order mark")
    # The directory URL is its own file on the host (deploy.py's alias), so compare it too.
    if index and body.removeprefix(UTF8_BOM) != index.read_bytes().removeprefix(UTF8_BOM):
        problems.append(f"{url}: differs from dist/index.html")
    try:
        text = body.decode("utf-8-sig")
    except UnicodeDecodeError as error:
        problems.append(f"{url}: not valid UTF-8 ({error.reason} at byte {error.start})")
        return
    wanted = f"build {commit[:12]}"
    if wanted not in text:
        found = re.search(r"build [0-9a-f]{7,12}", text)
        problems.append(f"{url}: shows {found.group(0) if found else 'no build'}, not {wanted}")


def check_files(url: str, dist: Path, problems: list[str]) -> None:
    for path in sorted(dist.rglob("*")):
        if not path.is_file():
            continue
        name = path.relative_to(dist).as_posix()
        try:
            headers, body = fetch(url + name)
        except urllib.error.URLError as error:
            problems.append(f"{url}{name}: {error}")
            continue
        if body != path.read_bytes():
            problems.append(f"{url}{name}: differs from dist/{name}")
        if name.endswith(".wasm") and headers.get_content_type() != "application/wasm":
            problems.append(f"{url}{name}: Content-Type is {headers.get_content_type()}, not application/wasm")


def main() -> int:
    if len(sys.argv) not in (3, 4):
        print(__doc__, file=sys.stderr)
        return 2
    url = sys.argv[1].rstrip("/") + "/"
    dist = Path(sys.argv[3]) if len(sys.argv) == 4 else None
    if dist and not (dist / "index.html").is_file():
        report("error", f"{dist} has no index.html: nothing to compare the site with")
        return 2
    problems: list[str] = []
    try:
        check_page(url, sys.argv[2], dist / "index.html" if dist else None, problems)
    except urllib.error.URLError as error:
        problems.append(f"{url}: {error}")
    if dist:
        check_files(url, dist, problems)
    for problem in problems:
        report("error", problem)
    if not problems:
        print(f"{url} serves build {sys.argv[2][:12]}")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
