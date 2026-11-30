# Running the analysis tools

What to install and how to run the Python scripts that train the models and score the test
sessions. Run every command from the repository root. Not yet tested on a fresh machine.

## 1. Install

- **Python 3** (tested with 3.13). Then `pip install -r requirements.txt` (numpy, pandas,
  scipy, scikit-learn; tested with numpy 2.5, pandas 3.0, scipy 1.18, scikit-learn 1.9).
- **gcc**, only for the parity checks that compare the C detector with Python. On Windows,
  install MSYS2, run `pacman -S mingw-w64-ucrt-x86_64-gcc` in its terminal, and add
  `C:\msys64\ucrt64\bin` to PATH.
- **FallAllD**, only for training the models: download it and build the subsets as described in
  `data/fallalld/README.md`. The scored session logs are already in `data/sessions`.

## 2. Scoring the test sessions (no FallAllD or gcc needed)

| Command | What it gives |
| --- | --- |
| `python src/session_analysis/clean_sessions.py` | cleaned logs in `data/sessions/clean` (exclusions listed in the script) |
| `python src/session_analysis/analyze_session.py` | detection rounds: falls detected and false alarms per session |
| `python src/session_analysis/link_results.py` | alert delivery: delays and lost messages per run |
| `python src/session_analysis/postfall_results.py` | post-fall check: escalations per trial |
| `python src/session_analysis/ble_results.py` | waist board reply times for both Bluetooth settings |
| `python src/session_analysis/raw_to_csv.py raw_001.bin` | converts a raw IMU log from the watch's SD card to CSV |

`analyze_session.py` scores every cleaned session by default, or the files you pass; the two v3
fall sessions are scored together, as in `data/sessions/README.md`.

## 3. Training the models (needs FallAllD; gcc for the parity checks)

The full steps are in `src/fall_model/README.md`. In short:

- Wrist model: `build_features.py`, `wrist_windows.py`, `wrist_classify.py`, then
  `export_c.py` (writes `src/FallDetector_trials/fall_model.h`) and
  `parity_test/parity_check.py`.
- Fused model: `fusion_windows.py`, `fusion_classify.py`, then `fusion_export_c.py` (writes
  `src/FallDetector_trials/fall_model_fusion.h`) and `fusion_parity.py`.

Re-running an export rewrites the model header used by the watch.
