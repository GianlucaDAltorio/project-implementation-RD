# Waist link timing (29 Nov 2026)

Bench test of the waist board's reply time (`wait_ms`) with the watch's two Bluetooth settings
(`BLE_FAST` in `src/FallDetector_trials`). Both devices worn as for the fall trials, same day and
place; 20 wrist knocks per setting, about 5 s apart. The waist check marked the knocks `upright`,
so no alerts were sent. Pass mark, set before testing: every reply at or under 200 ms
(REQ-FD-02 sub-budget). Each run has one extra impact after the 20th, not counted.

| Setting | Interval in use | Reply, 20 impacts | Within 200 ms |
| --- | --- | --- | --- |
| `BLE_FAST 0` (default) | 50 ms | 185-485 ms, median 306 ms | 4 of 20 |
| `BLE_FAST 1` (7.5-15 ms requested) | 15 ms | 67-155 ms, median 109 ms | 20 of 20 |

Every impact used the fused model (`F`). The serial logs show the sample rate at 236-240 Hz with
both settings. Battery use with the shorter interval was not measured.

Files: `events_ble_*.csv` (SD logs), `serial_ble_*.txt` (serial monitor). Run
`python src/session_analysis/ble_results.py` for the numbers above.
