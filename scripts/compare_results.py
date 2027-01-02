#!/usr/bin/env python3
"""Compares two sets of ktplace runs: the wirelength and the time of every design.

    scripts/compare_results.py output before

Both are folders with one work directory per design, named after the design. The time
is that of the whole run without its pictures. "same cells" means that every cell is at
the same place. The table is Markdown, for a terminal and for GitHub alike.
"""

from __future__ import annotations

import argparse
import json
import math
from dataclasses import dataclass
from pathlib import Path

TIMER_FILE = "ktplace_timer.json"


@dataclass
class Result:
    wirelength: float
    checksum: str
    seconds: float


def read_results(folder: Path) -> dict[str, Result]:
    results = {}
    for file in sorted(folder.glob(f"*/{TIMER_FILE}")):
        run = json.loads(file.read_text(encoding="utf-8"))
        last = run["stages"][-1]
        seconds = sum(
            step["wall"] for step in run["steps"] if step["depth"] == 0 and step["step"] != "draw"
        )
        results[file.parent.name] = Result(last["hpwl"], last["ktDM"], seconds)
    return results


def get_percent(ratio: float) -> str:
    return f"{100 * (ratio - 1):+.2f}%"


def get_mean(ratios: list[float]) -> float:
    return math.exp(sum(map(math.log, ratios)) / len(ratios))


def print_table(rows: list[list[str]]) -> None:
    widths = [max(map(len, column)) for column in zip(*rows)]
    rule = ["-" * widths[0], *("-" * (width - 1) + ":" for width in widths[1:])]
    for row in (rows[0], rule, *rows[1:]):
        name, *numbers = (cell.rjust(width) for cell, width in zip(row, widths))
        print(f"| {' | '.join([name.strip().ljust(widths[0]), *numbers])} |")


def main() -> None:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("runs", type=Path)
    parser.add_argument("before", type=Path)
    parser.add_argument(
        "--allow",
        type=float,
        metavar="PERCENT",
        help="fail when a wirelength is longer than before by more than this",
    )
    arguments = parser.parse_args()
    runs, before = read_results(arguments.runs), read_results(arguments.before)

    rows = [["design", "wirelength (M)", "before", "change", "seconds", "before", "change"]]
    lengths, times = [], []
    for design, now in runs.items():
        row = [design, f"{now.wirelength / 1e6:.4f}", "", "", f"{now.seconds:.2f}", "", ""]
        if old := before.get(design):
            lengths.append(now.wirelength / old.wirelength)
            times.append(now.seconds / old.seconds)
            row[2] = f"{old.wirelength / 1e6:.4f}"
            row[3] = "same cells" if now.checksum == old.checksum else get_percent(lengths[-1])
            row[5] = f"{old.seconds:.2f}"
            row[6] = get_percent(times[-1])
        rows.append(row)
    if lengths:
        means = get_percent(get_mean(lengths)), get_percent(get_mean(times))
        rows.append([f"mean of {len(lengths)}", "", "", means[0], "", "", means[1]])
    print_table(rows)
    if arguments.allow is not None and max(lengths, default=1.0) > 1 + arguments.allow / 100:
        raise SystemExit(f"\na wirelength is more than {arguments.allow:g}% longer than before")


if __name__ == "__main__":
    main()
