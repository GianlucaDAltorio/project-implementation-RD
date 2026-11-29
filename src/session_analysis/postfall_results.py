"""Cleans the post-fall check sessions (REQ-FD-06) and writes one row per trial.

Trial types come from the test plan (SESSIONS), not the log. Voided falls are dropped
with their CANCEL and MARK rows. Writes to data/sessions/postfall/clean.

Usage: python postfall_results.py
"""
from pathlib import Path
import pandas as pd

DATA = Path(__file__).resolve().parents[2] / "data" / "sessions"
ROOT = DATA / "postfall"
ESCALATE_S = 60

# session -> log files, Pi boot id, setup, trial types ("still" should escalate, "recovery"
# should not) and voided falls. Falls not listed are left out.
SESSIONS = {
    "001_alert": {"events": "postfall/original/events_001_alert.csv", "pi": "postfall/original/alerts_log_001_alert.csv",
                  "boot": None, "setup": "dropped",
                  "trials": {1: "still", 2: "recovery", 3: "still", 6: "recovery", 7: "still",
                             8: "recovery", 9: "still", 10: "recovery", 12: "still"},
                  "void": [4, 5, 11]},   # 4 and 5: second fall triggered while moving; 11: trial started by accident
    "002_alert": {"events": "postfall/original/events_002_alert.csv", "pi": "postfall/original/alerts_log_002_alert.csv",
                  "boot": None, "setup": "dropped",
                  "trials": {1: "recovery"}, "void": []},   # extra recovery trial to make 5 of each
    # Gate 2, worn, model v3 (logs shared with the link tests)
    "g2_strong_a": {"events": "link/original/events_g2_strong_a.csv", "pi": "link/original/alerts_log_g2_strong_a.csv",
                    "boot": "ac5c", "setup": "worn",
                    "trials": {1: "still", 2: "still", 3: "still", 4: "still", 5: "still", 7: "recovery"},
                    "void": []},   # 6, 8, 9, 10 left out: OK pressed before 60 s
    "g2_strong_b": {"events": "link/original/events_g2_strong_b.csv", "pi": "link/original/alerts_log_g2_strong_b.csv",
                    "boot": "cd76", "setup": "worn",
                    "trials": {1: "recovery", 2: "recovery", 3: "recovery", 4: "recovery"}, "void": []},
    "g2_second": {"events": "link/original/events_g2_second.csv", "pi": "link/original/alerts_log_g2_second.csv",
                  "boot": "7e9e", "setup": "worn",
                  "trials": {1: "still", 2: "still", 3: "still", 4: "still", 5: "still",
                             6: "recovery", 7: "recovery", 8: "recovery", 9: "recovery", 10: "recovery"},
                  "void": []},
    "g2_weak_a": {"events": "link/original/events_g2_weak_a.csv", "pi": "link/original/alerts_log_g2_weak_ab.csv",
                  "boot": "a61a", "setup": "worn",
                  "trials": {1: "still", 2: "still", 3: "still", 4: "still", 5: "still"},
                  "void": []},   # 6 left out: watch shut down (battery)
    "g2_weak_b": {"events": "link/original/events_g2_weak_b.csv", "pi": "link/original/alerts_log_g2_weak_ab.csv",
                  "boot": "f84d", "setup": "worn",
                  "trials": {1: "recovery", 2: "recovery"}, "void": []},   # 3 left out: battery
    "g2_weak_c": {"events": "link/original/events_g2_weak_c.csv", "pi": "link/original/alerts_log_g2_weak_c.csv",
                  "boot": "3430", "setup": "worn",
                  "trials": {1: "recovery"}, "void": []},
}


def clean(session, cfg):
    trials = cfg["trials"]
    ev = pd.read_csv(DATA / cfg["events"])
    pi = pd.read_csv(DATA / cfg["pi"])
    if cfg["boot"]:
        pi = pi[pi.aid.str.split("-").str[0] == cfg["boot"]].copy()

    # fall ids count falls only; other rows go with the last fall
    is_fall = ev.kind.eq("IMPACT") & ev.called.eq("FALL")
    ev["fall"] = ev["id"].where(ev.kind.isin(["ALERT", "POSTFALL", "RESOLVE"]))
    ev.loc[is_fall, "fall"] = is_fall.cumsum()[is_fall]
    ev["fall"] = ev.fall.ffill()
    keep = ev.kind.eq("START") | (ev.fall.isin(trials) & ~ev.kind.isin(["CANCEL", "MARK"]))
    ev = ev[keep]
    ev.drop(columns="fall").to_csv(ROOT / "clean" / f"events_{session}_clean.csv", index=False)

    pi["fall"] = pi.aid.str.split("-").str[1].astype(int)
    pi = pi[pi.fall.isin(trials)]
    pi.drop(columns="fall").to_csv(ROOT / "clean" / f"alerts_log_{session}_clean.csv", index=False)
    return ev, pi


def main():
    rows = []
    for session, cfg in SESSIONS.items():
        ev, pi = clean(session, cfg)
        for fid, kind in cfg["trials"].items():
            e = ev[ev.fall == fid]
            imp = e[(e.kind == "IMPACT") & (e.called == "FALL")].iloc[0]
            pf = e[e.kind == "POSTFALL"].iloc[0]
            res = e[e.kind == "RESOLVE"]
            p = pi[pi.fall == fid].set_index("event")
            esc = pf.called == "ESCALATED"
            expected = "ESCALATED" if kind == "still" else "MOVED"
            rows.append({
                "trial": len(rows) + 1, "session": session, "setup": cfg["setup"], "fall_id": fid, "type": kind,
                "peak_g": imp.peak_g, "p": imp.p, "expected": expected, "outcome": pf.called,
                # OK pressed after 60 s also counts
                "pass": pf.called == expected or (kind == "recovery" and pf.called == "WEARER_OK"
                                                  and pf.peak_g >= ESCALATE_S),
                "escalation_s": pf.peak_g if esc else None,
                "last_move_s": pf.peak, "still_s": pf.pre_min, "moving_s": pf.p,
                "alert_delay_pi_s": p.delay_s.get("fall"),
                "escalation_delay_pi_s": p.delay_s.get("escalate") if esc else None,
                "ok_pressed_s": res.peak_g.iloc[0] if len(res) else None,
                "ok_reached_pi": "cancel" in p.index,
                "rssi_dbm": p.rssi.get("fall"),
            })
    out = pd.DataFrame(rows)
    out.to_csv(ROOT / "clean" / "postfall_trials.csv", index=False)

    print(out.to_string(index=False))
    for setup in ("dropped", "worn"):
        o = out[out.setup == setup]
        print(f"\n{setup}:")
        for kind in ("still", "recovery"):
            t = o[o.type == kind]
            print(f"  {kind}: {int(t['pass'].sum())}/{len(t)} as expected")
        s = o[o.type == "still"]
        print(f"  escalation after detection: {s.escalation_s.min():.1f}-{s.escalation_s.max():.1f} s "
              f"(stillness at escalation {s.still_s.min():.1f}-{s.still_s.max():.1f} s, rule {ESCALATE_S} s)")


if __name__ == "__main__":
    main()
