"""Count potential draw groups in one complete NV2A method-frame trace."""

import argparse
from collections import Counter
from dataclasses import dataclass, field
import json
from pathlib import Path
import re


METHOD = re.compile(r"\[FTRACE\]   m (\d+):([0-9A-F]{4}) = ([0-9A-F]{8})")
DRAW = re.compile(
    r"\[FTRACE\] (PRG|FIX) prim \d+ n \d+ (surf .+?) \| tris (\d+) px (\d+)"
)
FOG = re.compile(
    r"\[FTRACE\]     rc stages 2 ctl 00011102 prog 00041 fin 130C0305 00001380"
    r" \| t0 [0-9A-F]{8} \d+x\d+ fmt 0C \| t1 [0-9A-F]{8} \d+x\d+ fmt 31"
)
FOG_STAGE_PREFIXES = (
    "[FTRACE]       s0 icw C4C920C1 D4D930D1 ocw 00000D00 00000D00 c ",
    "[FTRACE]       s1 icw CDC80000 DDD81010 ocw 000100C0 000100C0 c ",
)


@dataclass
class Draw:
    state: str
    triangles: int
    pixels: int
    methods: list[tuple[int, int, int]]
    masked_depth: bool
    zeta: int | None = None
    masked_depth_alpha_unknown: bool = False
    combiner: list[str] = field(default_factory=list)

    @property
    def two_stage_fog(self):
        return (
            len(self.combiner) == 3
            and FOG.fullmatch(self.combiner[0]) is not None
            and all(row.startswith(prefix) for row, prefix in
                    zip(self.combiner[1:], FOG_STAGE_PREFIXES))
        )


def read_frame(lines, allow_prefix=False):
    flip = None
    draws = []
    pending = []
    methods = Counter()
    registers = {}
    for line in lines:
        pos = line.find("[FTRACE]")
        if pos < 0:
            continue
        row = line[pos:].rstrip()
        if row.startswith("[FTRACE] frame begins"):
            if flip is not None:
                raise ValueError("Second frame began before the first ended")
            flip = int(re.search(r"flip (\d+)", row)[1])
        elif flip is None:
            continue
        elif row == "[FTRACE] end of frame":
            if not draws or not methods:
                raise ValueError("Completed frame has no draw or method records")
            return flip, draws, methods, True
        elif row.startswith("[FTRACE]   m "):
            match = METHOD.fullmatch(row)
            if not match:
                raise ValueError(f"Malformed method row: {row!r}")
            subchannel, method, parameter = match.groups()
            command = int(subchannel), int(method, 16), int(parameter, 16)
            pending.append(command)
            methods[command[:2]] += 1
            registers[command[:2]] = command[2]
        elif row.startswith(("[FTRACE] PRG ", "[FTRACE] FIX ")):
            match = DRAW.fullmatch(row)
            if not match:
                raise ValueError(f"Malformed draw row: {row!r}")
            kind, state, triangles, pixels = match.groups()
            alpha_test = registers.get((0, 0x0300))
            zeta = registers.get((0, 0x0214))
            masked_depth = (
                kind == "PRG" and " | z test 1 func 203 mask 1" in state
                and (registers.get((0, 0x0358), 0x01010101) & 0x01010101) == 0
                and registers.get((0, 0x17CC)) == 1
            )
            draws.append(Draw(
                f"{kind} {state}", int(triangles), int(pixels), pending,
                masked_depth and alpha_test == 0, zeta,
                masked_depth and alpha_test is None and zeta is not None,
            ))
            pending = []
        elif draws and row.startswith(("[FTRACE]     rc stages", "[FTRACE]       s")):
            draws[-1].combiner.append(row)
    if allow_prefix and flip is not None and len(draws) > 1 and methods:
        # The last draw can end halfway through its metadata.
        return flip, draws[:-1], methods, False
    raise ValueError("No complete method frame")


def geometry_only(command):
    subchannel, method, _ = command
    return subchannel == 0 and (0x1720 <= method <= 0x179C or method == 0x17FC)


def format_counts(counts):
    return {f"{sub}:{method:04X}": count for (sub, method), count in counts.most_common()}


def group_draws(draws, qualifies, allow_constant_load=False):
    groups = []
    active = []
    boundary_methods = Counter()
    for draw in draws:
        boundaries = {
            command[:2] for command in draw.methods if not geometry_only(command)
            and not (allow_constant_load and command[:2] == (0, 0x1EA4))
        }
        eligible = qualifies(draw)
        if active and eligible:
            boundary_methods.update(boundaries)
        if active and (not eligible or draw.state != active[-1].state or draw.zeta != active[-1].zeta
                       or draw.combiner != active[-1].combiner or boundaries):
            groups.append(active)
            active = []
        if eligible:
            active.append(draw)
    if active:
        groups.append(active)

    return {
        "draws": sum(map(len, groups)),
        "group_size_counts": dict(sorted(Counter(map(len, groups)).items())),
        "largest_groups": [
            {"draws": len(group), "triangles": sum(d.triangles for d in group),
             "pixels": sum(d.pixels for d in group), "state": group[0].state}
            for group in sorted(groups, key=len, reverse=True)[:8]
        ],
        "intervening_non_geometry_methods": format_counts(boundary_methods),
    }


def analyze(lines, allow_prefix=False):
    flip, draws, methods, complete = read_frame(lines, allow_prefix)
    return {
        "flip": flip,
        "complete": complete,
        "draws": len(draws),
        "methods": sum(methods.values()),
        "method_counts": format_counts(methods),
        "two_stage_fog": group_draws(draws, lambda d: d.two_stage_fog),
        "confirmed_masked_depth": group_draws(draws, lambda d: d.masked_depth),
        "masked_depth_with_unknown_alpha": group_draws(draws, lambda d: d.masked_depth_alpha_unknown),
        "masked_depth_with_unknown_alpha_allow_constant_load": group_draws(
            draws, lambda d: d.masked_depth_alpha_unknown, allow_constant_load=True,
        ),
        "scope": (
            "Potential groups only. The tracer omits NO_OPERATION, pattern fences, "
            "bulk vertex/constant methods, and DMA segment boundaries. "
            "The relaxed groups assume transformed geometry is already captured before "
            "the CPU changes the constant upload cursor. Alpha remains unverified."
        ),
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--allow-prefix", action="store_true",
                        help="Label a truncated frame and exclude its final draw")
    args = parser.parse_args()
    with args.log.open(encoding="utf-8", errors="replace") as log:
        print(json.dumps(analyze(log, args.allow_prefix), indent=2))
