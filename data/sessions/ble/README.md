# Waist link timing (29 Nov 2026)

Bench test of the waist board's reply time (`wait_ms`) with the watch's two Bluetooth settings
(`BLE_FAST` in `src/FallDetector_trials`). Both devices worn as for the fall trials; 20 wrist knocks
per run, about 9 s apart. The waist check marked the knocks `upright`, so no alerts were sent.
Pass mark, set before testing: every reply at or under 200 ms (REQ-FD-02 sub-budget). The first
two runs have one extra impact after the 20th, not counted.

| Run | Interval in use | Reply, 20 impacts | Within 200 ms |
| --- | --- | --- | --- |
| `BLE_FAST 0` (default), first build | 50 ms | 185-485 ms, median 306 ms | 4 of 20 |
| `BLE_FAST 1` (7.5-15 ms requested), first build | 15 ms | 67-155 ms, median 109 ms | 20 of 20 |
| `BLE_FAST 1`, rebuilt with Arduino_GFX 1.6.5 | 15 ms | 63-248 ms, median 116 ms | 19 of 20 |

The first two runs were built on the main PC; the third after moving to Arduino_GFX 1.6.5 for the
fresh-machine build. Typical replies are the same (medians 109 and 116 ms), but single replies can
reach about 250 ms; earlier runs with knocks under 6 s apart had more of them. The cause is not
known. Every impact used the fused model (`F`). Battery use with the shorter interval was not measured.

Files: `events_ble_*.csv` (SD logs), `serial_ble_*.txt` (serial monitor, first two runs). Run
`python src/session_analysis/ble_results.py` for the numbers above.
