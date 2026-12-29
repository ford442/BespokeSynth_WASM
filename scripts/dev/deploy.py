#!/usr/bin/env python3
"""Publish dist/ to the project's web host as one zip.

The host's deploy service unzips it and copies the files over SFTP; the SFTP credentials stay on
that server. Run by .github/workflows/publish.yml, or by hand after `npm run build`:

    DEPLOY_TOKEN=... python3 scripts/dev/deploy.py

Files on the host that are not in dist/ are left alone. See docs/DEPLOYMENT_GUIDE.md.
"""

import io
import json
import os
import sys
import urllib.error
import urllib.request
import uuid
import zipfile
from pathlib import Path

DEPLOY_URL = "https://storage.noahcohn.com/api/deploy/modular/bundle"
TARGET_FOLDER = "modular"
# The host's directory index is 1ink.1ink, which it serves as "charset=utf-16". A UTF-8 byte order
# mark outranks that header (HTML Standard, encoding sniffing), so the page is still read as UTF-8.
INDEX_ALIAS = "1ink.1ink"
UTF8_BOM = b"\xef\xbb\xbf"
REQUIRED = ("index.html", "wasm/BespokeSynthWASM.wasm", "wasm/BespokeSynthWASM_audio.wasm")


class NoRedirect(urllib.request.HTTPRedirectHandler):
    """A redirect would drop the upload and hand the token to another address."""

    def redirect_request(self, *args, **kwargs):
        return None


def build_zip(build_dir: Path) -> bytes:
    # Everything is sent. Content hashes keep index.html the same length from build to build, so
    # skipping files whose size matches the host's would leave the old page up.
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        for path in sorted(build_dir.rglob("*")):
            if path.is_file():
                archive.write(path, path.relative_to(build_dir).as_posix())
        index = (build_dir / "index.html").read_bytes()
        archive.writestr(INDEX_ALIAS, UTF8_BOM + index.removeprefix(UTF8_BOM))
    return buffer.getvalue()


def multipart(folder: str, archive: bytes) -> tuple[bytes, str]:
    boundary = uuid.uuid4().hex
    head = (
        f"--{boundary}\r\n"
        'Content-Disposition: form-data; name="target_folder"\r\n\r\n'
        f"{folder}\r\n"
        f"--{boundary}\r\n"
        'Content-Disposition: form-data; name="bundle"; filename="build.zip"\r\n'
        "Content-Type: application/zip\r\n\r\n"
    ).encode()
    body = head + archive + f"\r\n--{boundary}--\r\n".encode()
    return body, f"multipart/form-data; boundary={boundary}"


def main() -> int:
    token = os.environ.get("DEPLOY_TOKEN", "").strip()
    if not token:
        print("DEPLOY_TOKEN is not set.", file=sys.stderr)
        return 2

    build_dir = Path(__file__).resolve().parents[2] / "dist"
    missing = [name for name in REQUIRED if not (build_dir / name).is_file()]
    if missing:
        print(f"dist/ is not a full build (no {', '.join(missing)}). Run `npm run build`.", file=sys.stderr)
        return 2

    archive = build_zip(build_dir)
    body, content_type = multipart(TARGET_FOLDER, archive)
    request = urllib.request.Request(
        os.environ.get("DEPLOY_URL") or DEPLOY_URL,
        data=body,
        headers={"Content-Type": content_type, "X-Deploy-Token": token, "User-Agent": "bespoke-wasm-deploy"},
    )
    print(f"Uploading {len(archive) / 1024:.0f} KB to '{TARGET_FOLDER}'")
    try:
        with urllib.request.build_opener(NoRedirect).open(request, timeout=300) as response:
            result = json.load(response)
    except urllib.error.HTTPError as error:
        print(f"Upload refused: HTTP {error.code} {error.read(400).decode(errors='replace')}", file=sys.stderr)
        return 1
    except (OSError, ValueError) as error:
        print(f"Upload failed: {error}", file=sys.stderr)
        return 1

    for failure in result.get("failed") or []:
        print(f"  failed: {failure}", file=sys.stderr)
    uploaded = result.get("uploaded", 0)
    print(f"{uploaded} files uploaded")
    return 0 if uploaded and not result.get("failed") else 1


if __name__ == "__main__":
    sys.exit(main())
