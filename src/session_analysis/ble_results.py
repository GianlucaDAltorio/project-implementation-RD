"""Waist board reply time (wait_ms) for each Bluetooth timing run, first 20 impacts of each.
Pass mark: every reply at or under 200 ms (REQ-FD-02 sub-budget)."""

from pathlib import Path

import pandas as pd

DIR = Path(__file__).resolve().parents[2] / "data" / "sessions" / "ble"
BUDGET_MS = 200
N = 20
RUNS = {"default": "BLE_FAST 0, first build",
        "fast": "BLE_FAST 1, first build",
        "fast_gfx165": "BLE_FAST 1, Arduino_GFX 1.6.5"}

for run, label in RUNS.items():
    ev = pd.read_csv(DIR / f"events_ble_{run}.csv")
    interval = ev.loc[ev.kind == "BLE", "peak_g"].iloc[0]
    imp = ev[ev.kind == "IMPACT"].head(N)
    w = imp.wait_ms.astype(int)
    gap = imp.boot_ms.diff().median() / 1000
    print(f"{label}: interval {interval:.2f} ms, knocks {gap:.1f} s apart, {len(w)} impacts "
          f"(models {''.join(sorted(set(imp.model)))}), wait {w.min()}-{w.max()} ms, median {w.median():.0f} ms, "
          f"{(w <= BUDGET_MS).sum()}/{len(w)} within {BUDGET_MS} ms")
