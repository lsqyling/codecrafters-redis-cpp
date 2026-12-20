#!/usr/bin/env python3
"""Regenerate tests/codecrafters_cases.json from a redis-tester checkout.

The CodeCrafters tester describes its tests as Go test functions and its
human-readable stage metadata in course_definition.yml. This script turns those
two files into the JSON manifest consumed by tests/CMakeLists.txt, so the CTest
suite stays in sync when the tester is updated.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path


# Map the section comments in tester_definition.go to compact CTest group names.
GROUP_LABELS = {
    "Base stages": "base",
    "RDB Persistence": "rdb",
    "AOF persistence": "aof",
    "Replication": "replication",
    "Streams": "streams",
    "Transactions": "transactions",
    "Optimistic locking": "optimistic",
    "Lists": "lists",
    "Pub-Sub": "pubsub",
    "Sorted sets": "sorted_sets",
    "Bitmaps": "bitmaps",
    "Geospatial commands": "geospatial",
    "Auth and ACL": "auth",
}


def parse_test_cases(tester_definition: str) -> list[tuple[str, str, str]]:
    """Return (group, slug, test_function) tuples in stage order."""
    in_cases = False
    group = ""
    slug: str | None = None
    cases: list[tuple[str, str, str]] = []

    for line in tester_definition.splitlines():
        if not in_cases:
            # Do not match AntiCheatTestCases: []tester_definition.TestCase{.
            if re.match(r"^\s*TestCases:\s*\[\]tester_definition\.TestCase\{", line):
                in_cases = True
            continue

        # The top-level closing brace ends testerDefinition.
        if line.startswith("}"):
            break

        stripped = line.strip()
        if stripped.startswith("//"):
            group = stripped[2:].strip()
            continue

        match = re.match(r'\s*Slug:\s*"([^"]+)"', line)
        if match:
            slug = match.group(1)
            continue

        match = re.match(r"\s*TestFunc:\s*([A-Za-z_][A-Za-z0-9_]*)", line)
        if match:
            if slug is None:
                raise ValueError("TestFunc without a preceding Slug in tester_definition.go")
            if not group:
                raise ValueError(f"Test case {slug} has no group comment")
            cases.append((group, slug, match.group(1)))
            slug = None

    if slug is not None:
        raise ValueError(f"Slug {slug} has no TestFunc")
    return cases


def parse_stage_titles(course_definition: str) -> dict[str, str]:
    """Parse slug -> name for the `stages:` list in course_definition.yml."""
    titles: dict[str, str] = {}
    in_stages = False
    pending_slug: str | None = None

    for line in course_definition.splitlines():
        if not in_stages:
            if line.strip() == "stages:":
                in_stages = True
            continue

        # A new top-level key ends the stages list.
        if re.match(r"^[A-Za-z_][A-Za-z0-9_]*:", line):
            break

        match = re.match(r'\s*-\s+slug:\s*"([^"]+)"', line)
        if match:
            pending_slug = match.group(1)
            continue

        match = re.match(r"\s+name:\s*(.+?)\s*$", line)
        if match and pending_slug is not None:
            raw = match.group(1)
            if len(raw) >= 2 and raw[0] == raw[-1] and raw[0] in "\"'":
                title = raw[1:-1]
            else:
                title = raw.split("#", 1)[0].strip()
            titles[pending_slug] = title
            pending_slug = None

    return titles


def camel_to_snake(name: str) -> str:
    """Convert a Go test function name to a readable CTest case name."""
    if name.startswith("test"):
        name = name[4:]
    name = re.sub(r"(?<=[a-z0-9])(?=[A-Z])", "_", name)
    name = re.sub(r"(?<=[A-Z])(?=[A-Z][a-z])", "_", name)
    return re.sub(r"[^a-z0-9_]+", "_", name.lower()).strip("_")


def build_cases(tester_source: Path) -> list[dict[str, str]]:
    definition_path = tester_source / "internal" / "tester_definition.go"
    course_path = tester_source / "internal" / "test_helpers" / "course_definition.yml"
    if not definition_path.is_file() or not course_path.is_file():
        raise FileNotFoundError(
            "expected internal/tester_definition.go and "
            "internal/test_helpers/course_definition.yml under the tester source"
        )

    raw_cases = parse_test_cases(definition_path.read_text(encoding="utf-8"))
    titles = parse_stage_titles(course_path.read_text(encoding="utf-8"))

    cases: list[dict[str, str]] = []
    seen_names: set[str] = set()
    for group_text, slug, test_func in raw_cases:
        if slug not in titles:
            raise ValueError(f"stage {slug} is missing from course_definition.yml")
        group = GROUP_LABELS.get(group_text)
        if group is None:
            group = re.sub(r"[^a-z0-9]+", "_", group_text.lower()).strip("_") or "misc"
        ctest_name = f"codecrafters.{group}.{camel_to_snake(test_func)}"
        if ctest_name in seen_names:
            raise ValueError(f"duplicate CTest name: {ctest_name}")
        seen_names.add(ctest_name)
        cases.append(
            {
                "group": group,
                "slug": slug,
                "title": titles[slug],
                "test_func": test_func,
                "ctest_name": ctest_name,
            }
        )
    return cases


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "tester_source",
        type=Path,
        help="path to a codecrafters-io/redis-tester checkout",
    )
    parser.add_argument(
        "-o",
        "--output",
        type=Path,
        default=Path(__file__).resolve().parent.parent / "tests" / "codecrafters_cases.json",
        help="output manifest (default: tests/codecrafters_cases.json)",
    )
    args = parser.parse_args()

    try:
        cases = build_cases(args.tester_source)
    except (OSError, ValueError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1

    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("w", encoding="utf-8") as handle:
        json.dump(cases, handle, indent=2)
        handle.write("\n")
    print(f"Wrote {len(cases)} test cases to {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
