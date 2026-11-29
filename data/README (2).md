# Post-fall check sessions (REQ-FD-06)

15 Nov 2026 (sessions 001 and 002), firmware `src/FallDetector_trials`. The watch was dropped onto a soft surface
and either left still (should escalate after 60 s) or picked up and kept moving (should not).

- `original/events_00n_alert.csv`: SD card event logs as recorded
- `original/alerts_log_00n_alert.csv`: what the Pi received (`screen.py`)
- `../raw/raw_postfall_001.bin`: every IMU sample of session 001
- `clean/`: the same logs without the voided falls, plus `postfall_trials.csv`, one row per trial

Session 002 is one extra recovery trial, run after session 001 to make 5 trials of each type.

The Gate 2 worn trials (27-28 Nov 2026, model v3) use the link test logs in `../link/original`
(the g2 runs): a real fall on a mat while wearing the watch and waist board, then either lying
still or getting up and moving. Recovery trials where OK was pressed before 60 s are left out,
since they cannot show the escalation being withheld; so are two trials cut off when the battery
ran out. A recovery trial ended by OK after 60 s still counts.

Run `python src/session_analysis/postfall_results.py` to rebuild `clean/`. In session 001, falls 4, 5 and 11
were mistakes during the session (a second fall triggered while moving, and a trial started
by accident); both were redone.

## Results

| Trial type | Trials | Result |
| --- | --- | --- |
| Still, dropped watch | 5 | 5 escalated, 60.0-70.8 s after detection (60.0 s of stillness each time) |
| Recovery, dropped watch | 5 | 5 did not escalate |
| Still, worn | 15 | 15 escalated, 60.0-99.6 s after detection |
| Recovery, worn | 13 | 13 did not escalate |

Worn, breathing never reset the stillness timer: in 11 of the 15 still trials nothing counted as
movement after the first few seconds. The movement limits (0.15 g, 20 dps) are unchanged.
