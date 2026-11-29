# Alert delivery tests (REQ-FD-02)

15 to 17 Nov 2026. A fall was triggered by dropping the watch onto a soft surface; the alert
went over MQTT to the broker on the laptop and on to the Pi (`screen.py`). Hotspot, laptop
and Pi stayed together; only the watch moved.

| Run | Firmware | Conditions |
| --- | --- | --- |
| r1_strong | no ack | watch in the same room as the hotspot |
| r1_weak | no ack | watch in the basement; the watch restarted once (two SD sessions) |
| r2_weak | ack, network task priority 1 | basement again; restarted once (`WATCHDOG`) |
| r3_moderate | ack, network task priority 0 | basement, but a stronger signal than r1/r2 |
| outage_stop | ack, network task priority 0 | broker stopped for 10-15 s during each alert |
| outage_suspend | ack, network task priority 0 | broker suspended for about 20 s during each alert |
| g2_strong | ack, model v3 | 27 Nov, worn falls on a mat, house Wi-Fi, near the router; the network was busy |
| g2_strong_extra | ack, model v3 | straight after g2_strong, same place; 4 recovery trials added for the post-fall check |
| g2_second | ack, model v3 | 27 Nov, basement, but the signal was as strong as g2_strong |
| g2_weak | ack, model v3 | 27 Nov, weakest spot found in the house; low battery, two shutdowns (two SD sessions) |
| g2_weak_last | ack, model v3 | 28 Nov, same spot, the 10th weak-link alert |

The g2 runs are worn falls from the Gate 2 tests and double as the worn post-fall check
(`../postfall`). Every fall was left uncancelled, so each one sent an alert.

"ack" = the watch resends each message until the Pi acknowledges it (`pi/dashboard/ack`).

- `original/events_*.csv`: SD card event logs as recorded
- `original/alerts_log_*.csv`: what the Pi received. `alerts_log_r1.csv` covers both round 1 runs; `alerts_log_r3.csv` starts with one row from an earlier test, which the script ignores
- `../raw/raw_link_r3_moderate.bin`: every IMU sample of r3
- `clean/link_messages.csv`: one row per message the watch should have sent, with whether and when it reached the Pi
- `clean/link_summary.csv`: one row per run

Run `python src/session_analysis/link_results.py` to rebuild `clean/`. `delay_s` is detection
to arrival at the Pi and needs NTP time on both; the first r2 fall came before NTP had synced.

## Results

Delay is from detection on the watch to arrival at the Pi and includes the 15 s cancel window.

| Run | Firmware | RSSI (dBm) | Fall alerts delivered | Fall alert delay (s) | Watch restarts |
| --- | --- | --- | --- | --- | --- |
| Strong link | no ack | -53 to -71 | 10 of 10 | 15.22-15.38 | 0 |
| Weak link | no ack | -65 to -78 | 9 of 10 | 15.06-15.53 | 1 |
| Weak link | ack | -71 to -79 | 10 of 10 | 15.07-24.48 | 1 (watchdog) |
| Moderate link | ack, watchdog fix | -66 to -74 | 10 of 10 | 15.01-15.08 | 0 |
| Broker stopped 10-15 s | ack, watchdog fix | -63 to -65 | 5 of 5 | 28.29-40.10 | 0 |
| Broker suspended about 20 s | ack, watchdog fix | -61 to -70 | 5 of 5 | 34.50-60.76 | 0 |

| Strong, worn (g2_strong) | ack, v3 | -62 to -72 | 10 of 10 | 15.08-50.15 (9 within 25 s) | 0 |
| Strong, 4 extra (g2_strong_extra) | ack, v3 | -59 to -71 | 4 of 4 | 15.04-15.10 | 0 |
| Second run (g2_second) | ack, v3 | -52 to -72 | 10 of 10 | 15.06-15.96 | 0 |
| Weak/moderate (g2_weak + g2_weak_last) | ack, v3 | -72 to -79 | 10 of 10 | 15.07-39.92 (8 within 25 s) | 2 (low battery) |

Without acknowledgements one alert was lost at the weak link. With them every message arrived, including after the broker outages, where delays over 25 s are expected. The watchdog restarts happened while the watch was reconnecting; running the network task at the idle task's priority stopped them.

In the g2 runs every alert arrived, but 3 of 34 took longer than 25 s: 50.15 s on the strong link
(-68 dBm, busy network) and 29.90 s and 39.92 s on the weak link (-79 and -76 dBm). In all three the
delay was on the watch, before the first send; the Pi received each message within a few seconds of
it leaving the watch. The weakest signal reachable in the house was about -79 dBm.
