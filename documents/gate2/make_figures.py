"""Gate 2 results figure: v3 detection, worn alert delay and waist reply time against their thresholds.
Run from the repository root: python documents/gate2/make_figures.py"""
import contextlib, io, runpy, sys
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import pandas as pd

ROOT = Path(__file__).resolve().parents[2]
CLEAN = ROOT / "data" / "sessions" / "clean"
OUT = ROOT / "figures" / "generated" / "gate2_results.pdf"
THR_P, THR_S, THR_MS = 0.324, 25.0, 200


def scored(*names):
    sys.argv = ["analyze_session.py"] + [str(CLEAN / n) for n in names]
    with contextlib.redirect_stdout(io.StringIO()):
        g = runpy.run_path(str(ROOT / "src" / "session_analysis" / "analyze_session.py"))
    return pd.concat(g["allr"], ignore_index=True)


nonfalls = scored("r5_events_001_clean.csv")
falls = scored("r5_events_002_clean.csv", "r5_events_003_clean.csv")
slow = scored("r5_events_004_clean.csv")

msg = pd.read_csv(ROOT / "data" / "sessions" / "link" / "clean" / "link_messages.csv")
alerts = msg[msg.run.str.startswith("g2") & (msg.event == "fall")].reset_index(drop=True)

ble = {}
for run, label in [("default", "50 ms\n(default)"), ("fast", "15 ms\nbuild 1"), ("fast_gfx165", "15 ms\nfinal")]:
    ev = pd.read_csv(ROOT / "data" / "sessions" / "ble" / f"events_ble_{run}.csv")
    ble[label] = ev[ev.kind == "IMPACT"].head(20).wait_ms.astype(int).tolist()

plt.rcParams.update({"font.size": 7, "font.family": "serif", "axes.linewidth": 0.6})
fig, ax = plt.subplots(1, 3, figsize=(7.1, 2.15), gridspec_kw={"width_ratios": [1.25, 1.25, 0.9]})

# (a) highest fused probability in each v3 trial
x = 0
for df, lab, mk in [(falls, "falls (20)", "o"), (slow, "slow falls (5)", "s"), (nonfalls, "non-falls (20)", "^")]:
    p = df.max_p.fillna(0).values
    called = df.result.isin(["detected", "FALSE ALARM"]).values
    xs = range(x + 1, x + len(p) + 1)
    ax[0].scatter([i for i, c in zip(xs, called) if c], p[called], marker=mk, s=12, c="k", label=lab, lw=0.5)
    ax[0].scatter([i for i, c in zip(xs, called) if not c], p[~called], marker=mk, s=12, facecolors="none",
                  edgecolors="k", lw=0.6)
    x += len(p) + 2
ax[0].axhline(THR_P, color="k", ls="--", lw=0.7)
ax[0].text(1, THR_P + 0.02, "threshold 0.324", fontsize=6)
ax[0].set(xlabel="trial (falls, slow falls, non-falls)", ylabel="highest fused probability", ylim=(0, 1.05),
          title="(a) v3 detection, filled = fall called")
ax[0].legend(loc="lower left", fontsize=5.5, frameon=False, bbox_to_anchor=(0.0, 0.03))

# (b) detection-to-Pi delay of every worn alert
styles = {"g2_strong": ("o", "strong"), "g2_strong_extra": ("o", None), "g2_second": ("s", "second strong"),
          "g2_weak": ("^", "weak"), "g2_weak_last": ("^", None)}
for run, (mk, lab) in styles.items():
    r = alerts[alerts.run == run]
    ax[1].scatter(r.index + 1, r.delay_s, marker=mk, s=12, c="k", label=lab, lw=0.5)
ax[1].axhline(THR_S, color="k", ls="--", lw=0.7)
ax[1].axhline(15, color="0.6", ls=":", lw=0.7)
ax[1].text(1, THR_S + 1, "25 s limit", fontsize=6)
ax[1].text(1, 15 - 3.2, "15 s cancel window", fontsize=6, color="0.4")
ax[1].set(xlabel="alert (n = 34)", ylabel="delay, detection to Pi (s)", ylim=(10, 55),
          title="(b) worn alert delivery, model v3")
ax[1].legend(loc="upper right", fontsize=5.5, frameon=False)

# (c) waist board reply time, 20 impacts per run
for i, (lab, w) in enumerate(ble.items()):
    ax[2].scatter([i + 1 + (j % 5 - 2) * 0.06 for j in range(len(w))], w, s=8, c="k", lw=0)
ax[2].axhline(THR_MS, color="k", ls="--", lw=0.7)
ax[2].text(1.55, THR_MS + 12, "200 ms sub-budget", fontsize=6)
ax[2].set_xticks([1, 2, 3], list(ble), fontsize=6)
ax[2].set(xlim=(0.5, 3.5), ylim=(0, 520), ylabel="waist reply (ms)", title="(c) Bluetooth interval")

for a in ax:
    a.title.set_fontsize(7)
fig.tight_layout(pad=0.3, w_pad=0.8)
OUT.parent.mkdir(parents=True, exist_ok=True)
fig.savefig(OUT)
print("wrote", OUT)
