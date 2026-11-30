# Building the firmware

How to build and flash the watch (`src/FallDetector_trials`) and the waist board (`src/WaistBoard`)
from a clean copy of this repository, on Windows with the Arduino IDE. No code changes are needed.

## 1. Board package

1. In the Arduino IDE, open the Boards Manager (left sidebar, or Tools → Board → Boards Manager).
2. Search for `esp32` and install **esp32 by Espressif Systems**, version **3.3.11**.
   Not "Arduino ESP32 Boards by Arduino", which is a different package.
3. If it does not appear, go to File → Preferences and add this to Additional boards manager URLs,
   then search again:
   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`

The Bluetooth code needs 3.3.x.

## 2. Libraries (watch only)

Install from the Library Manager (left sidebar, or Tools → Manage Libraries), choosing these
exact versions:

| Search for | Install | Version |
| --- | --- | --- |
| GFX Library for Arduino | GFX Library for Arduino by Moon On Our Nation (Arduino_GFX) | 1.6.5 |
| SensorLib | SensorLib by Lewis He | 0.3.1 |
| PubSubClient | PubSubClient by Nick O'Leary | 2.8 |

The waist board needs no extra libraries.

## 3. Wi-Fi and broker settings (watch only)

Copy `src/FallDetector_trials/secrets_example.h` to `secrets.h` in the same folder and fill in
the Wi-Fi name and password and the broker's IPv4 address. `secrets.h` is not committed.
The watch runs without a broker; it keeps retrying in the background. The broker and the Pi are
set up in `src/dashboard/README.md`.

## 4. Watch

Open `src/FallDetector_trials/FallDetector_trials.ino`. In the Tools menu:

| Setting | Value |
| --- | --- |
| Board | ESP32S3 Dev Module |
| USB CDC On Boot | Enabled |
| Flash Size | 16MB (128Mb) |
| Partition Scheme | 16M Flash (3MB APP/9.9MB FATFS) |
| PSRAM | OPI PSRAM |
| Port | the COM port that appears when the watch is plugged in |

Everything else stays at its default (Upload Speed 921600, USB Mode Hardware CDC and JTAG,
CPU 240 MHz, Flash Mode QIO 80MHz). Upload, then open the Serial Monitor at 115200 baud. Expect
`# Running`, then `# WiFi OK`, `# MQTT connected` (with the broker running) and, once the waist
board is on, `# waist board connected` and `# waist link interval 15.00 ms`.

Compiler warnings about `volatile` are expected and harmless.

## 5. Waist board

Wire it as in `src/WaistBoard/README.md`, then open `src/WaistBoard/WaistBoard.ino`.
Board: ESP32 Dev Module, all other settings at their defaults. Upload and open the Serial
Monitor at 115200 baud. Keep the board still for the first 3 s while it measures the gyro
offset. Expect `# sensors ok`, the gyro offset line, then `# advertising as FallWaist`.

## 6. Check both together

With both powered and worn, knock the wrist firmly on a table. The watch's Serial Monitor
should print an impact line with `F` (the waist board answered), for example
`# impact #1 8.3 g  p=0.43 (F, wrist 0.37)  upright`.
