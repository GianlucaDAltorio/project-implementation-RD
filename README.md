# project-implementation-RD

Repository for the research and development work on the 247-519-VA (Project I) project at Vanier College: an ESP32-based smartwatch and custom waist-worn system for fall detection and caregiver alerting.

## Contents

- `documents/proposal/` the Project Proposal (LaTeX, `Proposal.pdf`).
- `documents/gate1/` the Stage 1 Concept and Feasibility Report (LaTeX, `gate1_report.pdf`).
- `documents/gate2/` the Gate 2 proof-of-concept report (LaTeX, `gate2_report.pdf`), the script that draws its results figure (`make_figures.py`), and the Gate 2 presentation (`presentation/`).
- `figures/generated/` the context diagram, the functional block diagrams and the Gate 2 results figure.
- `setup/` instructions for building and flashing the firmware and for setting up the analysis tools.
- `src/FallDetector_trials/` watch firmware: 238 Hz IMU sampling, impact-triggered fall classifier, 15 s cancel window, MQTT alerts, 60 s post-fall check, SD logging.
- `src/WaistBoard/` waist board firmware (ESP32, MPU6050, BMP280) that sends its features to the watch over Bluetooth LE.
- `src/fall_model/` training pipeline for the wrist and fused classifiers and the C-versus-Python parity checks.
- `src/dashboard/` Raspberry Pi alert screen and the alert path setup.
- `src/session_analysis/` tools that clean and score the watch logs.
- `src/watch_WiFi_OLED_test/`, `src/watch_MQTT_test/`, `src/waist_sensor_test/` bring-up sketches for the watch and the waist board.
- `data/` model features, the watch test logs, and `fallalld/` instructions for recreating the FallAllD subset ([IEEE DataPort](https://ieee-dataport.org/open-access/fallalld-comprehensive-dataset-human-falls-and-activities-daily-living); the data itself is not committed).

Each folder has its own README with the details. `secrets.h` (Wi-Fi details) is not committed; copy `secrets_example.h` and fill it in.

## Reproducing

- Firmware (watch and waist board): `setup/firmware-build-and-flash-instructions.md`.
- Analysis tools (models and session scoring): `setup/analysis-tools-setup-instructions.md`.
- Alert path (broker, watch, Pi): `src/dashboard/README.md`.
- Gate 2 results figure: `python documents/gate2/make_figures.py` from the repository root.

## Status

Gate 2 (proof of concept) is complete. The full chain works on the prototype: the watch and the waist board detect a fall together (fused classifier, version 3), the wearer can cancel within 15 s, the alert reaches the Raspberry Pi over MQTT, and the post-fall check escalates after 60 s of stillness. The Gate 2 report recommends integrating with conditions; the open items are false alarms from hard sits, occasional alerts held on the watch past the 25 s limit, testing a second wearer, measuring battery life, and repeating the firmware build on a clean machine. Test results are in `documents/gate2/gate2_report.pdf` and the READMEs under `data/sessions/`.
