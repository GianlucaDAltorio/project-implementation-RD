"""Waist board reply time (wait_ms) for the two Bluetooth settings, first 20 impacts of each.
Pass mark: every reply at or under 200 ms (REQ-FD-02 sub-budget)."""

from pathlib import Path

import pandas as pd

DIR = Path(__file__).resolve().parents[2] / "data" / "sessions" / "ble"
BUDGET_MS = 200
N = 20

for setting in ("default", "fast"):
    ev = pd.read_csv(DIR / f"events_ble_{setting}.csv")
    interval = ev.loc[ev.kind == "BLE", "peak_g"].iloc[0]
    imp = ev[ev.kind == "IMPACT"]
    w = imp.wait_ms.astype(int).head(N)
    print(f"{setting}: interval {interval:.2f} ms, {len(w)} impacts (models {''.join(sorted(set(imp.model.head(N))))}), "
          f"wait {w.min()}-{w.max()} ms, median {w.median():.0f} ms, {(w <= BUDGET_MS).sum()}/{len(w)} within {BUDGET_MS} ms"
          f" ({len(imp) - len(w)} extra impact not counted)")
