#!/usr/bin/env python3
"""Merge the performance numbers one CI run produces into a single JSON artifact.

Inputs (all optional, a missing one is recorded as null so the artifact is always written):
  --unit-log   output of `npm run test:unit`; lines `BESPOKE_PERF_JSON {...}` are C++ benchmarks
  --e2e        JSON written by tests/e2e/perf.spec.ts (PERF_E2E_OUT)
  --out        where to write the merged file

The step that runs this uses `if: always()`, so a failed test still leaves its numbers behind.
"""

import argparse
import json
import os
import sys
from datetime import datetime, timezone

MARKER = "BESPOKE_PERF_JSON "


def read_benchmarks(path):
    if not path or not os.path.exists(path):
        return None
    found = []
    with open(path, encoding="utf-8", errors="replace") as handle:
        for line in handle:
            index = line.find(MARKER)
            if index < 0:
                continue
            try:
                found.append(json.loads(line[index + len(MARKER):]))
            except json.JSONDecodeError as error:
                print(f"collect_perf: ignoring malformed benchmark line: {error}", file=sys.stderr)
    return found


def read_json(path):
    if not path or not os.path.exists(path):
        return None
    with open(path, encoding="utf-8") as handle:
        return json.load(handle)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--unit-log")
    parser.add_argument("--e2e")
    parser.add_argument("--out", required=True)
    args = parser.parse_args()

    report = {
        "generatedAt": datetime.now(timezone.utc).isoformat(timespec="seconds"),
        "commit": os.environ.get("GITHUB_SHA"),
        "run": os.environ.get("GITHUB_RUN_ID"),
        "cppBenchmarks": read_benchmarks(args.unit_log),
        "e2e": read_json(args.e2e),
    }

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, "w", encoding="utf-8") as handle:
        json.dump(report, handle, indent=2)
        handle.write("\n")

    summary = os.environ.get("GITHUB_STEP_SUMMARY")
    if summary:
        with open(summary, "a", encoding="utf-8") as handle:
            handle.write("### Performance\n\n```json\n" + json.dumps(report, indent=2) + "\n```\n")
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
