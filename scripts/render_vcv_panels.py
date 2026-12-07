#!/usr/bin/env python3
"""Render the active VCV panel SVGs from their PanelGenerator documents.

PanelGenerator emits helper layers and C++ alongside the SVGs. SpaceTime
currently maintains its Rack widget code separately, so export to a temporary
directory and copy only each module's dark and light panel artwork into vcv/res.
"""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]
PANELS = ROOT / "Panels"
VCV_RES = ROOT / "vcv" / "res"
ACTIVE_PANELS = (
    "Head.panelgen",
    "HeadAll.panelgen",
    "Program.panelgen",
    "Stage4.panelgen",
    "Midi.panelgen",
    "GlueLeft.panelgen",
    "GlueRight.panelgen",
)


def find_panelgen(requested: str) -> Path | None:
    candidate = Path(os.path.expanduser(requested))
    if candidate.is_file() and os.access(candidate, os.X_OK):
        return candidate

    # Allow a PATH-installed build, and the usual local PanelGenerator source
    # and app-bundle locations. An unavailable editor should not block Linux or
    # Docker builds, which can still use the checked-in generated SVGs.
    on_path = shutil.which(requested) if "/" not in requested else None
    candidates = [Path(on_path)] if on_path else []
    candidates.extend(
        Path.home() / relative
        for relative in (
            "Development/PanelGenerator/.build/release/PanelGenerator",
            "Development/PanelGenerator/.build/debug/PanelGenerator",
            "Development/PanelGenerator/PanelGenerator.app/Contents/MacOS/PanelGenerator",
            "Applications/PanelGenerator.app/Contents/MacOS/PanelGenerator",
        )
    )
    return next((p for p in candidates if p.is_file() and os.access(p, os.X_OK)), None)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--panelgen", default="PanelGenerator", help="PanelGenerator executable")
    args = parser.parse_args()

    docs: list[tuple[Path, str]] = []
    for filename in ACTIVE_PANELS:
        source = PANELS / filename
        if not source.is_file():
            print(f"Panel render failed: missing source {source}", file=sys.stderr)
            return 1
        try:
            document = json.loads(source.read_text())
            slug = document["moduleSlug"]
        except (OSError, json.JSONDecodeError, KeyError, TypeError) as error:
            print(f"Panel render failed: cannot read module slug from {source}: {error}", file=sys.stderr)
            return 1
        docs.append((source, slug))

    panelgen = find_panelgen(args.panelgen)
    if panelgen is None:
        print(
            f"PanelGenerator not found at {args.panelgen}; using checked-in VCV panel SVGs. "
            "Set PANELGEN or install PanelGenerator to refresh them.",
            file=sys.stderr,
        )
        return 0

    # Copy only active source docs into the export input. Panels/ also contains
    # retired and reference layouts with duplicate module slugs.
    with tempfile.TemporaryDirectory(prefix="spacetime-panelgen-") as temporary:
        work = Path(temporary)
        source_dir = work / "Panels"
        output_dir = work / "output"
        source_dir.mkdir()
        for source, _ in docs:
            shutil.copy2(source, source_dir / source.name)

        result = subprocess.run(
            [str(panelgen), "--emit", str(source_dir), str(output_dir)],
            text=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
        )
        if result.stdout:
            print(result.stdout, end="" if result.stdout.endswith("\n") else "\n")
        if result.returncode:
            print(f"PanelGenerator failed with exit code {result.returncode}.", file=sys.stderr)
            return result.returncode

        rendered = output_dir / "res"
        assets: list[tuple[Path, Path]] = []
        for _, slug in docs:
            dark = rendered / f"{slug}.svg"
            if not dark.is_file():
                print(f"PanelGenerator did not produce {dark}", file=sys.stderr)
                return 1
            assets.append((dark, VCV_RES / dark.name))
            light = rendered / f"{slug}-light.svg"
            if light.is_file():
                assets.append((light, VCV_RES / light.name))

        # Do not partially update the plugin if any active panel failed to emit.
        for source, destination in assets:
            shutil.copy2(source, destination)
            print(f"  → {destination.relative_to(ROOT)}")

    print(f"Rendered {len(docs)} SpaceTime VCV panels from Panels/*.panelgen.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
