# Watch test sessions

Fall detection trials (all rounds) are in this folder. The post-fall check trials are in
`postfall/` and the alert delivery tests in `link/`, each with its own README.

`original/` holds the `events_nnn.csv` files exactly as written to the SD card.
`clean/` holds the same sessions reduced to confirmed trial windows by
`src/session_analysis/clean_sessions.py`. A session with both trial types is split into
`_falls_clean.csv` and `_nonfalls_clean.csv`.

| Session | Model | Trial window | Trials kept | Result |
| --- | --- | --- | --- | --- |
| events_001 (round 1, real falls) | v1, threshold 0.26 | 30 s | 20 | 1 missed |
| events_002 (round 1, non-falls) | v1, threshold 0.26 | 30 s | 10 | 8 false alarms |
| r2_events_001 (round 2) | v2, threshold 0.30 | 15 s | 20 falls, 20 non-falls | 0 missed, 11 false alarms |
| r3_events_001 (round 3, real falls) | fused wrist + waist, threshold 0.348 | 15 s | 20 | 0 missed |
| r3_events_002 (round 3, non-falls) | fused wrist + waist, threshold 0.348 | 15 s | 20 | 11 false alarms (wrist model alone: 18) |
| r4_events_001 (Gate 2 baseline, non-falls) | fused wrist + waist, threshold 0.348 | 15 s | 20 | 10 false alarms (wrist model alone: 12) |
| r5_events_001 (v3, non-falls) | fused, threshold 0.324, waist check | 15 s | 20 | 5 false alarms (wrist model alone: 12) |
| r5_events_002 + r5_events_003 (v3, real falls) | fused, threshold 0.324, waist check | 15 s | 11 + 9 = 20 | 0 missed (wrist model alone: 1) |
| r5_events_004 (v3, slow falls) | fused, threshold 0.324, waist check | 15 s | 5 | 0 missed (wrist model alone: 1) |

Round 2 also used the one-FALL-per-trial lockout (extra FALL calls are logged as `suppressed`).

Round 3 was run with the waist board taped to the waist. The waist board
answered every impact (median reply 331 ms for falls and 340 ms for non-falls, longest 476 ms), so every decision used the fused model.
Each impact row also logs `p_wrist`, the wrist-only model's probability, which `analyze_session.py`
scores as the `wrist_only` column. The non-fall trials were sitting down hard, swinging the arms hard,
and hitting the wrist on a table or the side of the body; which trial was which was not recorded.
The Gate 2 baseline (r4_events_001) used a fixed activity list in this order: trials 1-5 sitting down
(normal and hard), 6-13 arm swings and clapping (8 is excluded and 11 repeats it), 14-18 wrist knocks,
19-21 walking and stairs, 22-23 sit-to-stand. Marks 9, 10 and 24 are accidental presses.
Version 3 (r5) keeps the fused model and adds the waist check: no fall is called if the waist stays under
30° tilt and 1.5 g (logged as `upright`). The threshold, 0.324, was chosen on FallAllD before these sessions.
r5_events_001 used the same activity list as the baseline but has 22 marks for 20 trials, with one extra
in the sitting block (1-6) and one in the arm swing and clapping block (7-12). Which ones were repeats was
not recorded, so the first five of each block are kept (6 and 12 dropped); any choice of two gives 4 to 6
false alarms. Trials 13-17 are wrist knocks, 18-20 walking and stairs, 21-22 sit-to-stand.
The 20 falls were run in two sessions. Score them together with
`analyze_session.py data/sessions/clean/r5_events_002_clean.csv data/sessions/clean/r5_events_003_clean.csv`.
`r5_falls_combined.csv` is the same two logs in one file: the second session's times are shifted by
60 s past the end of the first and its trial and impact numbers continue from 12.
r5_events_004 holds slow falls ending seated or half upright (slumping off a chair, falling onto the
seat, onto the knees then backwards), run to test the waist check and kept apart from the formal 20.
Trials excluded from each session are listed in `clean_sessions.py`. Rows outside the confirmed
windows are removed from the clean files and stay in `original/`.

Raw IMU recordings go in `raw/` and convert with `src/session_analysis/raw_to_csv.py`.
`raw_postfall_001.bin` and `raw_link_r3_moderate.bin` are from the post-fall and link tests;
`raw_r3_001.bin` and `raw_r3_002.bin` are the watch recordings from round 3.
