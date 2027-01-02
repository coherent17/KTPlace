#!/usr/bin/env python3
"""Shows where a run of ktplace spent its time.

    scripts/profile_report.py output/ibm01                    one run
    scripts/profile_report.py output/ibm01 output/before      next to an earlier one

Every run writes ktplace_timer.json into its work directory. This script prints its
steps and writes profile.html next to it: a page with the whole run drawn over time,
which any browser opens without a network.
"""

from __future__ import annotations

import argparse
import json
from dataclasses import asdict, dataclass, field
from pathlib import Path

TIMER_FILE = "ktplace_timer.json"
PAGE = Path(__file__).with_suffix(".html")
ONE_THREAD = 1.5


@dataclass
class Time:
    """All runs of one step, in seconds; `own` is what no nested step covers."""

    runs: int = 0
    wall: float = 0.0
    cpu: float = 0.0
    own: float = 0.0
    own_cpu: float = 0.0
    longest: float = 0.0


@dataclass
class Step:
    name: str
    depth: int
    times: tuple[Time, Time] = field(default_factory=lambda: (Time(), Time()))
    nested: dict[str, Step] = field(default_factory=dict)

    def get_all(self) -> list[Step]:
        return [step for child in self.nested.values() for step in (child, *child.get_all())]


def read_run(path: Path) -> dict:
    """The timer file of a work directory, with the totals of the run."""
    file = path / TIMER_FILE if path.is_dir() else path
    try:
        run = json.loads(file.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise SystemExit(f"cannot read a timer file: {error}") from error
    run["directory"] = str(path)
    run["wall"] = max(event["start"] + event["wall"] for event in run["steps"])
    run["cpu"] = sum(event["cpu"] for event in run["steps"] if event["depth"] == 0)
    return run


def add_times(whole: Step, run: dict, index: int) -> None:
    """Adds up the runs of every step under the step that they are nested in."""
    open_steps = [whole]
    for event in run["steps"]:
        del open_steps[event["depth"] + 1 :]
        outer = open_steps[-1]
        step = outer.nested.setdefault(event["step"], Step(event["step"], event["depth"]))
        event["of"] = step
        time = step.times[index]
        time.runs += 1
        time.wall += event["wall"]
        time.cpu += event["cpu"]
        time.own += event["wall"]
        time.own_cpu += event["cpu"]
        time.longest = max(time.longest, event["wall"])
        outer.times[index].own -= event["wall"]
        outer.times[index].own_cpu -= event["cpu"]
        open_steps.append(step)


def get_change(now: float, before: float) -> str:
    return f"{100 * (now / before - 1):+.1f}%" if now and before else "new" if now else "gone"


def print_steps(steps: list[Step], runs: list[dict]) -> None:
    compares = len(runs) > 1
    titles = ("seconds", "before", "change") if compares else ("seconds", "share", "own")
    width = max(len(step.name) + 2 * step.depth for step in steps)
    print(f"{'step':<{width}}" + "".join(f"{title:>9}" for title in (*titles, "threads", "runs")))
    for step in steps:
        now, before = step.times
        row = [f"{now.wall:.3f}"]
        if compares:
            row += [f"{before.wall:.3f}", get_change(now.wall, before.wall)]
        else:
            row += [f"{100 * now.wall / runs[0]['wall']:.1f}%"]
            row += [f"{now.own:.3f}" if step.nested else ""]
        row += [f"{now.cpu / now.wall:.1f}" if now.wall else "", str(now.runs)]
        bar = "█" * round(24 * now.wall / runs[0]["wall"])
        print(f"{'  ' * step.depth + step.name:<{width}}" + "".join(f"{x:>9}" for x in row), bar)


def get_page(steps: list[Step], runs: list[dict]) -> str:
    numbers = {id(step): number for number, step in enumerate(steps)}
    content = {
        "steps": [
            {"name": step.name, "depth": step.depth, "times": [asdict(time) for time in step.times]}
            for step in steps
        ],
        "runs": [
            {
                **run,
                "oneThread": sum(
                    step.times[index].own
                    for step in steps
                    if step.times[index].own_cpu < ONE_THREAD * step.times[index].own
                ),
                "steps": [
                    [numbers[id(event["of"])], event["start"], event["wall"], event["cpu"]]
                    for event in run["steps"]
                ],
            }
            for index, run in enumerate(runs)
        ],
    }
    text = json.dumps(content, separators=(",", ":")).replace("</", "<\\/")
    return PAGE.read_text(encoding="utf-8").replace("{{content}}", text)


def main() -> None:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("run", type=Path, help="work directory of the run")
    parser.add_argument("before", type=Path, nargs="?", help="work directory of an earlier run")
    parser.add_argument("-o", "--output", type=Path, help="default: profile.html in <run>")
    arguments = parser.parse_args()

    whole = Step("run", -1)
    runs = [read_run(path) for path in (arguments.run, arguments.before) if path]
    for index, run in enumerate(runs):
        add_times(whole, run, index)
    steps = whole.get_all()
    print_steps(steps, runs)

    folder = arguments.run if arguments.run.is_dir() else arguments.run.parent
    page = arguments.output or folder / "profile.html"
    page.write_text(get_page(steps, runs), encoding="utf-8")
    print(f"\n{page}")


if __name__ == "__main__":
    main()
