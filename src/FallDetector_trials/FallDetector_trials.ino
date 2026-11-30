/*
 * FallDetector_trials
 * Wrist fall detector for the Waveshare ESP32-S3-Touch-AMOLED-2.06 watch.
 *
 * Core 1 samples the IMU at 238 Hz and runs the fall classifier (fall_detect.c).
 * Core 0 runs the display, the SD card logger, the Wi-Fi/MQTT task and the Bluetooth link
 * to the waist board (src/WaistBoard).
 *
 * After each impact window the watch asks the waist board for its features and decides
 * with the fused wrist + waist model (fall_model_fusion.h). If the waist board is not
 * connected or does not answer in time, the wrist-only model (fall_model.h) decides.
 *
 * After a fall the wearer has 15 s to cancel with BOOT. Otherwise an alert goes to the
 * MQTT broker on the laptop. If the wrist then stays still for 60 s, an escalation is
 * sent. Pressing BOOT after the alert has gone out tells the dashboard the wearer is OK.
 * Each message is resent until the Pi acknowledges it on pi/dashboard/ack.
 *
 * BOOT button: 1 press = fall trial, 2 presses = non-fall trial, hold 1 s = void the
 * trial, press during an alert = cancel. Presses during a running trial are ignored.
 * Only the first FALL in a trial raises an alert.
 *
 * SD log and MQTT message formats are in README.md. Wi-Fi and broker settings go in
 * secrets.h (copy secrets_example.h).
 *
 * Board: ESP32S3 Dev Module (esp32 by Espressif 3.3.11), USB CDC On Boot enabled, OPI PSRAM.
 * Libraries: SensorLib 0.3.1, GFX Library for Arduino (Arduino_GFX) 1.6.5, PubSubClient 2.8.
 */
#include <Arduino.h>
#include <Wire.h>
#include <string.h>
#include <FS.h>
#include <SD_MMC.h>
#include "SensorQMI8658.hpp"
#include "Arduino_GFX_Library.h"
#include "esp_timer.h"
#include "esp_system.h"
#include <WiFi.h>
#include <PubSubClient.h>
#include <BLEDevice.h>
#if defined(CONFIG_NIMBLE_ENABLED)
#include <host/ble_gap.h>
#endif
#include <time.h>
#include <sys/time.h>
#include "secrets.h"
extern "C" {
#include "fall_detect.h"
}

static void displayTask(void *);
static void sdTask(void *);
static void netTask(void *);
static void bleTask(void *);

// Pins, as in Waveshare's pin_config.h
#define IMU_SDA 15
#define IMU_SCL 14
#define LCD_SDIO0 4
#define LCD_SDIO1 5
#define LCD_SDIO2 6
#define LCD_SDIO3 7
#define LCD_SCLK 11
#define LCD_CS 12
#define LCD_RESET 8
#define LCD_WIDTH 410
#define LCD_HEIGHT 502
#define SDMMC_CLK 2
#define SDMMC_CMD 1
#define SDMMC_DATA 3
#define BOOT_BTN 0

#define RAW_LOG 1              // 1 = log every IMU sample to the SD card (about 3.8 KB/s)
#define PRINT_RAW 0            // 1 = also print every sample over USB serial
#define CANCEL_WINDOW_MS 15000
#define SENT_SHOW_MS 5000
#define CANCEL_SHOW_MS 3000
#define DOUBLE_PRESS_MS 500     // second press within this time counts as a double press
#define HOLD_MS 1000            // hold time that voids the current trial
#define TRIAL_WINDOW_MS 15000   // trial length; analyze_session.py uses the same 15 s
#define BRIGHTNESS 120         // 0-255

// Post-fall check (REQ-FD-06). Movement thresholds are starting values, not yet tuned.
#define STILL_ESCALATE_MS 60000 // continuous stillness that escalates
#define POSTFALL_MAX_MS  120000 // check ends as MOVED if no escalation by then
#define MOVE_ACC_G       0.15f  // a 1 s block moves if max|a| - min|a| exceeds this
#define MOVE_GYR_DPS     20.0f  // or if its mean |g| exceeds this
#define ESC_SHOW_MS      10000
#define OK_SHOW_MS        5000

// MQTT
#define DEVICE_ID    "watch01"
#define TOPIC_ALERT  "pi/dashboard/alert"
#define TOPIC_STATUS "pi/dashboard/status"
#define MSG_ONLINE   "{\"device\":\"" DEVICE_ID "\",\"event\":\"status\",\"msg\":\"" DEVICE_ID " online\"}"
#define MSG_OFFLINE  "{\"device\":\"" DEVICE_ID "\",\"event\":\"status\",\"msg\":\"" DEVICE_ID " OFFLINE\"}"
#define TOPIC_ACK    "pi/dashboard/ack"
#define RETRY_MS     2000       // wait between broker reconnect attempts

// Waist board link; names must match src/WaistBoard/WaistBoard.ino
#define USE_WAIST    1          // 0 = always decide with the wrist-only model
#define WB_NAME      "FallWaist"
#define WB_SERVICE   "930fee35-698a-4c8e-8888-387e4d8b6a76"
#define WB_REQ       "930fee35-698a-4c8e-8888-387e4d8b6a77"
#define WB_FEAT      "930fee35-698a-4c8e-8888-387e4d8b6a78"
#define WB_TIMEOUT_MS 1200      // wait this long for the waist features, then use the wrist model
#define BLE_FAST     1          // 1 = ask for a 7.5-15 ms connection interval and poll every 10 ms
#define WB_POLL_MS   (BLE_FAST ? 10 : 25)   // wait between reads of the waist features
#define ACK_TIMEOUT_MS 3000     // no ack by then: reconnect and send again

Arduino_DataBus *bus = new Arduino_ESP32QSPI(LCD_CS, LCD_SCLK, LCD_SDIO0, LCD_SDIO1, LCD_SDIO2, LCD_SDIO3);
Arduino_CO5300 *gfx = new Arduino_CO5300(bus, LCD_RESET, 0, LCD_WIDTH, LCD_HEIGHT, 22, 0, 0, 0);

static SensorQMI8658 qmi;
static fd_t fd;
static const double PERIOD_US = 1000000.0 / FD_FS;
static double next_us;

// State shared between cores (written by core 1, read by core 0)
struct Ev { uint32_t id, sec; float peak, p; bool fall; char model; };
static Ev events[4];
static volatile uint32_t ev_count = 0;       // impact windows evaluated
static volatile uint32_t n_falls = 0, n_marks = 0;
static volatile uint32_t fall_ms = 0;        // millis() at the active fall, 0 = none
static volatile uint32_t cancel_ms = 0;
static volatile float live_a = 1.0f, live_g = 0.0f, live_rate = 0.0f;
static volatile uint32_t read_fail = 0;
static volatile int last_label = 0;          // 0 none, 1 fall trial, 2 non-fall trial
static volatile uint32_t trial_start_ms = 0;
static bool trial_fall_called = false;       // a FALL was already called in the current trial

// SD logging buffers
struct __attribute__((packed)) Rec { uint32_t t_ms; int16_t v[6]; };   // 16 bytes per IMU sample
#define RAW_N 2048                                                      // about 8.6 s of samples
static Rec rawbuf[RAW_N];
static volatile uint32_t raw_head = 0, raw_tail = 0, raw_drop = 0;
#define EVQ_N 16
static char evq[EVQ_N][420];
static volatile uint32_t evq_head = 0, evq_tail = 0;
static volatile int sd_state = 0;            // 0 starting, 1 logging, 2 no card / error
static volatile uint32_t sd_session = 0, sd_kb = 0;

// Alert queue: core 1 adds an alert when the cancel window ends, the network task sends it
struct Alert { uint32_t id, detect_boot_ms; uint64_t detect_epoch_ms; float p, peak; uint8_t kind; uint16_t still_s; };
enum { A_FALL = 0, A_ESCALATE = 1, A_CANCEL = 2 };
#define AQ_N 4
static Alert aq[AQ_N];
static volatile uint32_t aq_head = 0, aq_tail = 0;
static volatile uint32_t sent_boot_ms[AQ_N];  // millis() when the Pi acknowledged each alert
static volatile uint8_t sent_tries[AQ_N];     // sends it took
static uint32_t aq_logged = 0;               // alerts already written to the SD log (core 1)
static Alert cur_fall;                       // the fall in its cancel window (core 1)
static bool cur_queued = true;
static volatile int net_state = 0;           // 0 joining Wi-Fi, 1 Wi-Fi ok / broker down, 2 broker ok
static uint16_t boot_id = 0;                 // random per power-up, part of each alert id

// Waist board link: core 1 asks, the Bluetooth task answers
static volatile int wb_state = 0;            // 0 searching, 1 connected
static volatile bool wb_req_pending = false;
static volatile uint32_t wb_req_id = 0, wb_req_peak_ms = 0, wb_resp_id = 0;
static volatile int wb_resp_status = -1;     // 0 ok, 1 window not in the waist buffer
static float wb_resp[15];                    // 14 waist features + height change (m)
static volatile uint16_t ble_int = 0;        // connection interval in effect, 1.25 ms units
static volatile bool ble_int_new = false;    // set by the Bluetooth task, logged by core 1

// Impact window waiting for the waist features (core 1)
struct Pending { bool active, asked; uint32_t id, t0; float w[14], p_wrist, peak; };
static Pending pw;

// Post-fall check state (written by core 1, read by the display)
static volatile bool pf_active = false;
static volatile bool resp_open = false;      // a sent alert the wearer can still cancel
static volatile uint32_t pf_start_ms = 0, pf_last_move_ms = 0;
static uint32_t pf_move_s = 0;
static volatile uint32_t esc_ms = 0, ok_ms = 0;
static float blk_amin = 99, blk_amax = 0; static double blk_gsum = 0; static uint32_t blk_n = 0;

static uint64_t epoch_ms() {                 // 0 until NTP has set the clock
    struct timeval tv; gettimeofday(&tv, nullptr);
    if (tv.tv_sec < 1700000000) return 0;
    return (uint64_t)tv.tv_sec * 1000ULL + tv.tv_usec / 1000;
}

static void log_line(const char *s) {        // core 1 only
    uint32_t h = evq_head;
    if (h - evq_tail < EVQ_N) {
        strncpy(evq[h % EVQ_N], s, sizeof evq[0] - 1); evq[h % EVQ_N][sizeof evq[0] - 1] = 0;
        __sync_synchronize(); evq_head = h + 1;
    }
}
static int16_t to_counts(float v, float scale) {
    long c = lroundf(v / scale); if (c > 32767) c = 32767; if (c < -32768) c = -32768; return (int16_t)c;
}

// Detection and sampling (core 1)
static void enqueue_alert(const Alert &a) {
    uint32_t h = aq_head;
    if (h - aq_tail < AQ_N) {
        aq[h % AQ_N] = a; __sync_synchronize(); aq_head = h + 1;
        Serial.printf("# %s %u queued\n", a.kind == A_ESCALATE ? "escalation" : a.kind == A_CANCEL ? "cancel" : "alert", (unsigned)a.id);
    } else Serial.println("# alert queue full, alert dropped");
}

static void postfall_end(const char *outcome) {
    pf_active = false;
    uint32_t m = millis();
    char line[96];
    snprintf(line, sizeof line, "POSTFALL,%lu,%u,%.1f,%u,%s,%.1f,%.1f,,,,,,,,,,,,", (unsigned long)m, (unsigned)cur_fall.id,
             (m - cur_fall.detect_boot_ms) / 1000.0f, (unsigned)pf_move_s, outcome,
             (pf_last_move_ms - cur_fall.detect_boot_ms) / 1000.0f, (m - pf_last_move_ms) / 1000.0f);
    log_line(line);
    Serial.printf("# post-fall check %u: %s\n", (unsigned)cur_fall.id, outcome);
}

static void postfall_sample(float a, float g) {      // called for every IMU sample
    if (a < blk_amin) blk_amin = a;
    if (a > blk_amax) blk_amax = a;
    blk_gsum += g; blk_n++;
    if (blk_n < FD_FS) return;                        // 1 s block complete
    bool moving = (blk_amax - blk_amin) > MOVE_ACC_G || (blk_gsum / blk_n) > MOVE_GYR_DPS;
    if (pf_active && moving) { pf_last_move_ms = millis(); pf_move_s++; }
    blk_amin = 99; blk_amax = 0; blk_gsum = 0; blk_n = 0;
}

static void on_fall_detected(float p, float peak) {
    if (pf_active) postfall_end("REPLACED");
    resp_open = false;
    n_falls++;
    cancel_ms = 0;
    uint32_t m = millis(); fall_ms = m ? m : 1;
    cur_fall.id = n_falls; cur_fall.detect_boot_ms = m; cur_fall.detect_epoch_ms = epoch_ms();
    cur_fall.p = p; cur_fall.peak = peak;
    cur_fall.kind = A_FALL; cur_fall.still_s = 0;
    cur_queued = false;                      // queued when the cancel window ends
    pf_start_ms = pf_last_move_ms = m; pf_move_s = 0; esc_ms = ok_ms = 0;
    pf_active = true;
    Serial.printf("FALL DETECTED  (p=%.2f, total=%u, t=%lu ms)\n", p, (unsigned)n_falls, (unsigned long)millis());
}

// A window was evaluated by the wrist model: ask the waist board, decide later
static void start_window() {
    pw.active = true; pw.id = fd.n_eval; pw.t0 = millis();
    memcpy(pw.w, fd.last_feat, sizeof pw.w); pw.p_wrist = fd.last_prob; pw.peak = fd.last_peak_g;
    pw.asked = USE_WAIST && wb_state == 1 && !wb_req_pending;
    if (pw.asked) {
        wb_req_id = pw.id;
        wb_req_peak_ms = pw.t0 - (uint32_t)((FD_POST - 1) * 1000L / FD_FS);   // the window ends 2 s after the peak
        __sync_synchronize(); wb_req_pending = true;
    }
}

// model: F fused, W wrist (waist not connected), T wrist (no answer in time), B wrist (window not in the waist buffer)
static void decide(char model, const float *z) {
    pw.active = false;
    float p = model == 'F' ? fd_predict_fusion(pw.w, z) : pw.p_wrist;
    float thr = model == 'F' ? fd_threshold_fusion() : fd_threshold();
    int fell = p >= thr;
    bool upright = fell && model == 'F' && fd_waist_upright(z);   // waist check
    if (upright) fell = 0;
    bool suppressed = false;
    if (fell && last_label != 0 && millis() - trial_start_ms < TRIAL_WINDOW_MS) {
        if (trial_fall_called) { fell = 0; suppressed = true; }    // one FALL per trial window
        else trial_fall_called = true;
    }
    uint32_t id = ev_count + 1;
    Ev &e = events[ev_count % 4];
    e.id = id; e.sec = millis() / 1000; e.peak = pw.peak; e.p = p; e.fall = fell != 0; e.model = model;
    char line[420];
    int n = snprintf(line, sizeof line, "IMPACT,%lu,%u,%.3f,%.4f,%s", (unsigned long)millis(), (unsigned)id,
                     pw.peak, p, fell ? "FALL" : suppressed ? "suppressed" : upright ? "upright" : "ignored");
    for (int k = 0; k < 14; k++) n += snprintf(line + n, sizeof line - n, ",%.4f", pw.w[k]);
    n += snprintf(line + n, sizeof line - n, ",%c,%.4f", model, pw.p_wrist);
    for (int k = 0; k < 15; k++) n += model == 'F' ? snprintf(line + n, sizeof line - n, ",%.4f", z[k]) : snprintf(line + n, sizeof line - n, ",");
    snprintf(line + n, sizeof line - n, ",%lu", (unsigned long)(millis() - pw.t0));
    log_line(line);
    ev_count = id;
    Serial.printf("# impact #%u %.1f g  p=%.2f (%c, wrist %.2f)  %s\n", (unsigned)id, pw.peak, p, model, pw.p_wrist,
                  fell ? "FALL" : suppressed ? "suppressed" : upright ? "upright" : "ignored");
    if (fell) on_fall_detected(p, pw.peak);
}

static void try_decide() {
    if (!pw.asked) { decide('W', nullptr); return; }
    if (wb_resp_id == pw.id && !wb_req_pending) {
        static float z[15];
        memcpy(z, wb_resp, sizeof z);
        if (wb_resp_status == 0) decide('F', z); else decide('B', nullptr);
    } else if (millis() - pw.t0 > WB_TIMEOUT_MS) {
        decide('T', nullptr);
    }
}

static bool trial_running(uint32_t t) { return last_label != 0 && t - trial_start_ms < TRIAL_WINDOW_MS; }

static void emit_mark(uint32_t t_ms, bool is_fall_trial) {
    n_marks++; last_label = is_fall_trial ? 1 : 2; trial_start_ms = t_ms; trial_fall_called = false;
    char line[96];
    snprintf(line, sizeof line, "MARK,%lu,%u,,,%s,,,,,,,,,,,,,,", (unsigned long)t_ms, (unsigned)n_marks, is_fall_trial ? "FALLTRIAL" : "NOFALL");
    log_line(line);
    Serial.printf("# MARK %u  %s\n", (unsigned)n_marks, is_fall_trial ? "FALL trial" : "NON-FALL trial");
}

static uint32_t seen_eval = 0, n_samples = 0;
static double sum_a = 0, sum_g = 0;
static int64_t last_pub_us = 0, last_status_us = 0;
static bool btn_prev = false, hold_done = true; static uint32_t btn_t = 0, pend_ms = 0, no_mark_until = 0, btn_down_ms = 0;

void setup() {
    Serial.begin(115200);
    Serial.setTxTimeoutMs(0);                // do not block when no PC is connected
    pinMode(BOOT_BTN, INPUT_PULLUP);
    boot_id = (uint16_t)(esp_random() & 0xFFFF); if (!boot_id) boot_id = 1;

    gfx->begin();
    gfx->setBrightness(BRIGHTNESS);
    gfx->fillScreen(RGB565_BLACK);
    gfx->setTextSize(3); gfx->setTextColor(RGB565_WHITE, RGB565_BLACK);
    gfx->setCursor(20, 200); gfx->print("Starting IMU...");

    bool ok = qmi.begin(Wire, QMI8658_L_SLAVE_ADDRESS, IMU_SDA, IMU_SCL);
    if (!ok) ok = qmi.begin(Wire, QMI8658_H_SLAVE_ADDRESS, IMU_SDA, IMU_SCL);
    if (!ok) {
        gfx->fillScreen(RGB565_RED); gfx->setTextColor(RGB565_WHITE, RGB565_RED);
        gfx->setCursor(20, 200); gfx->print("IMU NOT FOUND");
        Serial.println("# ERROR: QMI8658 not found");
        while (true) delay(1000);
    }
    Wire.setClock(400000);
    qmi.configAccelerometer(SensorQMI8658::ACC_RANGE_8G, SensorQMI8658::ACC_ODR_500Hz, SensorQMI8658::LPF_MODE_3);
    qmi.configGyroscope(SensorQMI8658::GYR_RANGE_1024DPS, SensorQMI8658::GYR_ODR_448_4Hz, SensorQMI8658::LPF_MODE_3);
    qmi.enableGyroscope();
    qmi.enableAccelerometer();
    delay(100);

    fd_init(&fd);
    gfx->fillScreen(RGB565_BLACK);
    xTaskCreatePinnedToCore(sdTask, "sd", 8192, NULL, 1, NULL, 0);
    xTaskCreatePinnedToCore(displayTask, "disp", 8192, NULL, 1, NULL, 0);
    xTaskCreatePinnedToCore(netTask, "net", 8192, NULL, 0, NULL, 0);   // same priority as the idle task, see README
#if USE_WAIST
    xTaskCreatePinnedToCore(bleTask, "ble", 8192, NULL, 0, NULL, 0);
#endif

    next_us = (double)esp_timer_get_time() + PERIOD_US;
    last_pub_us = last_status_us = esp_timer_get_time();
    Serial.println("# Running");
}

void loop() {
    if (ble_int_new) {
        ble_int_new = false;
        char line[64];
        snprintf(line, sizeof line, "BLE,%lu,,%.2f,,INTERVAL_MS,,,,,,,,,,,,,,", (unsigned long)millis(), ble_int * 1.25f);
        log_line(line);
        Serial.printf("# waist link interval %.2f ms\n", ble_int * 1.25f);
    }
    int64_t now = esp_timer_get_time();
    int guard = 0;
    while ((double)now >= next_us && guard < 8) {
        float ax, ay, az, gx, gy, gz;
        if (qmi.getAccelerometer(ax, ay, az) && qmi.getGyroscope(gx, gy, gz)) {
#if PRINT_RAW
            Serial.printf("%lu,%.5f,%.5f,%.5f,%.3f,%.3f,%.3f\n", (unsigned long)millis(), ax, ay, az, gx, gy, gz);
#endif
#if RAW_LOG
            {   // scales: accel 8 g / 32768, gyro 1024 dps / 32768 (same in raw_to_csv.py)
                uint32_t h = raw_head;
                if (h - raw_tail < RAW_N) {
                    Rec &r = rawbuf[h % RAW_N]; r.t_ms = millis();
                    r.v[0] = to_counts(ax, 8.0f / 32768); r.v[1] = to_counts(ay, 8.0f / 32768); r.v[2] = to_counts(az, 8.0f / 32768);
                    r.v[3] = to_counts(gx, 1024.0f / 32768); r.v[4] = to_counts(gy, 1024.0f / 32768); r.v[5] = to_counts(gz, 1024.0f / 32768);
                    __sync_synchronize(); raw_head = h + 1;
                } else raw_drop++;
            }
#endif
            float amag = sqrtf(ax*ax + ay*ay + az*az), gmag = sqrtf(gx*gx + gy*gy + gz*gz);
            sum_a += amag; sum_g += gmag;
            postfall_sample(amag, gmag);
            n_samples++;
            fd_push(&fd, ax, ay, az, gx, gy, gz);
            if (fd.n_eval != seen_eval) {                       // a window was just evaluated
                seen_eval = fd.n_eval;
                if (pw.active) decide('T', nullptr);            // previous one still waiting
                start_window();
            }
        } else {
            read_fail++;
        }
        next_us += PERIOD_US;
        guard++;
    }
    if (guard >= 8) next_us = (double)now + PERIOD_US;
    if (pw.active) try_decide();

    // BOOT button: cancel, or 1 press = fall trial, 2 presses = non-fall trial, hold = void
    bool b = digitalRead(BOOT_BTN) == LOW;
    uint32_t nowm = millis();
    if (b && !btn_prev && nowm - btn_t > 60) {                   // 60 ms debounce
        btn_t = nowm; btn_down_ms = nowm; hold_done = false;
        if (fall_ms && (nowm - fall_ms) < CANCEL_WINDOW_MS) {
            cancel_ms = nowm; fall_ms = 0; pend_ms = 0; no_mark_until = nowm + 1500; hold_done = true;   // ignore presses right after a cancel
            pf_active = false;                                    // no alert, so no post-fall check
            char line[64]; snprintf(line, sizeof line, "CANCEL,%lu,,,,,,,,,,,,,,,,,,", (unsigned long)nowm); log_line(line);
            Serial.println("# alert cancelled");
        } else if (resp_open) {                                   // alert already sent: wearer is OK
            resp_open = false; pend_ms = 0; no_mark_until = nowm + 1500; hold_done = true;
            if (pf_active) postfall_end("WEARER_OK");
            Alert c = cur_fall; c.kind = A_CANCEL; enqueue_alert(c);
            esc_ms = 0; ok_ms = nowm ? nowm : 1;
            char line[80];
            snprintf(line, sizeof line, "RESOLVE,%lu,%u,%.1f,,BOOT,,,,,,,,,,,,,,", (unsigned long)nowm, (unsigned)cur_fall.id,
                     (nowm - cur_fall.detect_boot_ms) / 1000.0f);
            log_line(line);
        } else if (nowm < no_mark_until) {
            /* too soon after a cancel */
        } else if (trial_running(nowm)) {
            Serial.println("# trial running, press ignored (hold to void)");
        } else if (pend_ms && nowm - pend_ms < DOUBLE_PRESS_MS) {
            emit_mark(pend_ms, false); pend_ms = 0;               // second press: non-fall trial, stamped at the first press
        } else {
            pend_ms = nowm;                                       // first press: wait for a possible second
        }
    }
    btn_prev = b;
    if (pend_ms && !b && millis() - pend_ms >= DOUBLE_PRESS_MS) { emit_mark(pend_ms, true); pend_ms = 0; }   // released, no second press: fall trial
    if (b && !hold_done && nowm - btn_down_ms >= HOLD_MS) {      // held: void the current trial
        hold_done = true; pend_ms = 0;
        if (last_label != 0) {
            char line[64]; snprintf(line, sizeof line, "VOID,%lu,%u,,,,,,,,,,,,,,,,,", (unsigned long)nowm, (unsigned)n_marks); log_line(line);
            Serial.printf("# trial %u VOIDED\n", (unsigned)n_marks);
            last_label = 0;
        }
    }

    // Cancel window over with no cancel: queue the alert for the network task
    if (!cur_queued && fall_ms && millis() - fall_ms >= CANCEL_WINDOW_MS) {
        cur_queued = true;
        enqueue_alert(cur_fall);
        resp_open = true;
    }

    // Post-fall check: escalate after 60 s without movement, stop after 120 s
    if (pf_active && cur_queued) {
        uint32_t m = millis();
        if (m - pf_last_move_ms >= STILL_ESCALATE_MS) {
            Alert e = cur_fall; e.kind = A_ESCALATE; e.still_s = (uint16_t)((m - pf_last_move_ms) / 1000);
            enqueue_alert(e);
            esc_ms = m ? m : 1;
            postfall_end("ESCALATED");
        } else if (m - pf_start_ms >= POSTFALL_MAX_MS) {
            postfall_end("MOVED");
        }
    }

    while (aq_logged != aq_tail) {                                // log alerts the network task sent
        const Alert &a = aq[aq_logged % AQ_N];
        char line[96];
        if (a.kind == A_ESCALATE)
            snprintf(line, sizeof line, "ALERT,%lu,%u,%.3f,%.4f,ESC_SENT,%u,%u,,,,,,,,,,,,", (unsigned long)sent_boot_ms[aq_logged % AQ_N],
                     (unsigned)a.id, a.peak, a.p, (unsigned)a.still_s, (unsigned)sent_tries[aq_logged % AQ_N]);
        else
            snprintf(line, sizeof line, "ALERT,%lu,%u,%.3f,%.4f,%s,,%u,,,,,,,,,,,,", (unsigned long)sent_boot_ms[aq_logged % AQ_N],
                     (unsigned)a.id, a.peak, a.p, a.kind == A_CANCEL ? "OK_SENT" : "SENT", (unsigned)sent_tries[aq_logged % AQ_N]);
        log_line(line);
        aq_logged++;
    }

    if (now - last_pub_us >= 250000) {                           // live values, 4 Hz
        if (n_samples) {
            live_a = sum_a / n_samples; live_g = sum_g / n_samples;
            live_rate = n_samples / ((now - last_pub_us) / 1e6);
        }
        n_samples = 0; sum_a = sum_g = 0; last_pub_us = now;
    }
    if (now - last_status_us >= 2000000) {
        Serial.printf("# rate=%.1f Hz (want %d)  |a|=%.2f g  |g|=%.1f dps  read_fail=%u  falls=%u  raw_drop=%u\n",
                      (float)live_rate, FD_FS, (float)live_a, (float)live_g, (unsigned)read_fail, (unsigned)n_falls, (unsigned)raw_drop);
        last_status_us = now;
    }
}

// SD card writer (core 0)
static const char *reset_reason() {          // why the watch last restarted
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON:  return "POWERON";
        case ESP_RST_BROWNOUT: return "BROWNOUT";
        case ESP_RST_PANIC:    return "CRASH";
        case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: return "WATCHDOG";
        case ESP_RST_SW:       return "SOFTWARE";
        case ESP_RST_USB:      return "USB";
        default:               return "OTHER";
    }
}
static void sdTask(void *) {
    SD_MMC.setPins(SDMMC_CLK, SDMMC_CMD, SDMMC_DATA);
    if (!SD_MMC.begin("/sdcard", true) || SD_MMC.cardType() == CARD_NONE) { sd_state = 2; Serial.println("# SD: no card / mount failed"); vTaskDelete(NULL); return; }
    char pe[40], pr[40]; uint32_t n = 1;
    for (; n < 1000; n++) { snprintf(pe, sizeof pe, "/events_%03u.csv", (unsigned)n); if (!SD_MMC.exists(pe)) break; }
    snprintf(pr, sizeof pr, "/raw_%03u.bin", (unsigned)n);
    File fe = SD_MMC.open(pe, FILE_WRITE);
#if RAW_LOG
    File fr = SD_MMC.open(pr, FILE_WRITE);
    if (!fe || !fr) { sd_state = 2; Serial.println("# SD: cannot create files"); vTaskDelete(NULL); return; }
#else
    if (!fe) { sd_state = 2; Serial.println("# SD: cannot create file"); vTaskDelete(NULL); return; }
#endif
    fe.print("kind,boot_ms,id,peak_g,p,called,peak,pre_min,pre_std,pre_max,post_dev,post_std,post_max,jerk,gyr_peak,gyr_pre,gyr_post,gyr_post_late,tilt_deg,dur_hi,"
             "model,p_wrist,z_peak,z_pre_min,z_pre_std,z_pre_max,z_post_dev,z_post_std,z_post_max,z_jerk,z_gyr_peak,z_gyr_pre,z_gyr_post,"
             "z_gyr_post_late,z_tilt_deg,z_dur_hi,dh_m,wait_ms\n");
    fe.printf("START,%lu,%u,,,%s,,,,,,,,,,,,,,\n", (unsigned long)millis(), (unsigned)n, reset_reason());
    fe.flush();
    sd_session = n; sd_state = 1;
    Serial.printf("# SD: session %u -> %s\n", (unsigned)n, pe);

    uint32_t last_flush = millis(); uint64_t bytes = 0;
    for (;;) {
        bool wrote = false;
        while (evq_tail != evq_head) {                           // event rows: write and flush each
            fe.print(evq[evq_tail % EVQ_N]); fe.print("\n"); fe.flush();
            evq_tail = evq_tail + 1; wrote = true;
        }
#if RAW_LOG
        uint32_t h = raw_head, t = raw_tail;
        while (t != h) {                                         // raw samples, in contiguous chunks
            uint32_t idx = t % RAW_N, run = h - t; if (run > RAW_N - idx) run = RAW_N - idx; if (run > 256) run = 256;
            fr.write((const uint8_t *)&rawbuf[idx], run * sizeof(Rec));
            t += run; raw_tail = t; bytes += run * sizeof(Rec); wrote = true;
        }
        if (millis() - last_flush > 1000) { fr.flush(); last_flush = millis(); sd_kb = (uint32_t)(bytes / 1024); }
#endif
        if (!wrote) vTaskDelay(pdMS_TO_TICKS(20));
    }
}

// Network (core 0): Wi-Fi, NTP clock and MQTT; publishes queued alerts
static WiFiClient net;
static PubSubClient mqtt(net);

static bool mqtt_connect() {
    const char *user = strlen(MQTT_USER) ? MQTT_USER : nullptr;
    const char *pass = strlen(MQTT_USER) ? MQTT_PASS : nullptr;
    // Last Will: the broker publishes OFFLINE for us if the watch drops off
    if (!mqtt.connect(DEVICE_ID, user, pass, TOPIC_STATUS, 1, true, MSG_OFFLINE)) {
        Serial.printf("# MQTT connect failed, state=%d\n", mqtt.state());
        return false;
    }
    mqtt.publish(TOPIC_STATUS, MSG_ONLINE, true);
    mqtt.subscribe(TOPIC_ACK, 1);
    Serial.println("# MQTT connected");
    return true;
}

static const char *event_name(const Alert &a) {
    return a.kind == A_ESCALATE ? "escalate" : a.kind == A_CANCEL ? "cancel" : "fall";
}

// Ack from the Pi; only one for the message being sent counts
static bool ack_ok = false;
static void on_mqtt(char *topic, byte *data, unsigned int len) {
    if (strcmp(topic, TOPIC_ACK) != 0 || aq_tail == aq_head) return;
    char buf[128]; unsigned n = len < sizeof buf - 1 ? len : sizeof buf - 1;
    memcpy(buf, data, n); buf[n] = 0;
    const Alert &a = aq[aq_tail % AQ_N];
    char want[64];
    snprintf(want, sizeof want, "\"aid\":\"%04x-%u\"", (unsigned)boot_id, (unsigned)a.id);
    char want_ev[32];
    snprintf(want_ev, sizeof want_ev, "\"event\":\"%s\"", event_name(a));
    if (strstr(buf, want) && strstr(buf, want_ev)) ack_ok = true;
}

static bool publish_alert(const Alert &a, unsigned tries) {
    uint64_t sent_epoch = epoch_ms();
    char hhmmss[9] = "--:--:--";
    struct tm t;
    if (getLocalTime(&t, 0)) strftime(hhmmss, sizeof hhmmss, "%H:%M:%S", &t);
    const char *ev = event_name(a);
    char msg[64];
    if (a.kind == A_ESCALATE)    snprintf(msg, sizeof msg, "WEARER IN CRITICAL CONDITION - %s", DEVICE_ID);
    else if (a.kind == A_CANCEL) snprintf(msg, sizeof msg, "WEARER OK, ALERT CANCELLED - %s", DEVICE_ID);
    else                         snprintf(msg, sizeof msg, "FALL DETECTED - %s", DEVICE_ID);
    char payload[460];
    snprintf(payload, sizeof payload,
             "{\"device\":\"%s\",\"event\":\"%s\",\"msg\":\"%s\",\"aid\":\"%04x-%u\",\"n\":%u,\"ts\":\"%s\","
             "\"p\":%.3f,\"peak_g\":%.2f,\"still_s\":%u,\"detect_ms\":%llu,\"sent_ms\":%llu,\"wait_ms\":%lu,\"rssi\":%d,\"try\":%u}",
             DEVICE_ID, ev, msg, (unsigned)boot_id, (unsigned)a.id, (unsigned)a.id, hhmmss, a.p, a.peak,
             (unsigned)a.still_s, (unsigned long long)a.detect_epoch_ms, (unsigned long long)sent_epoch,
             (unsigned long)(millis() - a.detect_boot_ms), WiFi.RSSI(), tries);
    bool ok = mqtt.publish(TOPIC_ALERT, payload);
    Serial.printf("# %s %s\n", ok ? "ALERT SENT" : "ALERT publish failed", payload);
    return ok;
}

static void netTask(void *) {
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    configTzTime("EST5EDT,M3.2.0,M11.1.0", "pool.ntp.org", "time.nist.gov");   // syncs once Wi-Fi is up
    mqtt.setServer(MQTT_HOST, MQTT_PORT);
    mqtt.setCallback(on_mqtt);
    mqtt.setBufferSize(512);
    mqtt.setKeepAlive(15);
    mqtt.setSocketTimeout(5);
    uint32_t last_try = 0, inflight_ms = 0;   // inflight_ms: time of the last send, 0 = not sent
    unsigned tries = 0;
    bool wifi_was_up = false;

    for (;;) {
        bool wifi_up = WiFi.status() == WL_CONNECTED;
        if (wifi_up && !wifi_was_up) Serial.printf("# WiFi OK  IP=%s  RSSI=%d dBm\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
        wifi_was_up = wifi_up;

        if (!wifi_up) {
            net_state = 0; inflight_ms = 0;
        } else if (!mqtt.connected()) {
            net_state = 1; inflight_ms = 0;
            if (millis() - last_try >= RETRY_MS) { last_try = millis(); if (mqtt_connect()) net_state = 2; }
        } else {
            net_state = 2;
            mqtt.loop();
            if (aq_tail != aq_head) {                             // one message at a time, in order
                uint32_t t = aq_tail;
                if (ack_ok) {
                    sent_boot_ms[t % AQ_N] = millis(); sent_tries[t % AQ_N] = tries;
                    Serial.printf("# %s %u acknowledged (try %u)\n", event_name(aq[t % AQ_N]), (unsigned)aq[t % AQ_N].id, tries);
                    ack_ok = false; inflight_ms = 0; tries = 0;
                    __sync_synchronize(); aq_tail = t + 1;
                } else if (!inflight_ms) {
                    if (publish_alert(aq[t % AQ_N], tries + 1)) { tries++; inflight_ms = millis() ? millis() : 1; }
                } else if (millis() - inflight_ms >= ACK_TIMEOUT_MS) {
                    Serial.println("# no ack, reconnecting to send again");
                    inflight_ms = 0; net.stop();                  // a stalled link needs a new connection
                }
            }
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

// Waist board link (core 0): find it, connect, and fetch features when core 1 asks
static void bleTask(void *) {
    BLEDevice::init(DEVICE_ID);
    BLEDevice::setMTU(185);
    BLEScan *scan = BLEDevice::getScan();
    scan->setActiveScan(true);
    BLEClient *client = BLEDevice::createClient();
    BLERemoteCharacteristic *req = nullptr, *feat = nullptr;
    for (;;) {
        if (!client->isConnected()) {
            wb_state = 0; wb_req_pending = false;
            BLEScanResults *res = scan->start(2, false);
            int found = -1;
            for (int i = 0; res && i < res->getCount(); i++) {
                BLEAdvertisedDevice d = res->getDevice(i);
                if (d.haveServiceUUID() && d.isAdvertisingService(BLEUUID(WB_SERVICE))) { found = i; break; }
            }
            if (found >= 0) {
                BLEAdvertisedDevice d = res->getDevice(found);
                if (client->connect(&d)) {
                    BLERemoteService *svc = client->getService(WB_SERVICE);
                    req = svc ? svc->getCharacteristic(WB_REQ) : nullptr;
                    feat = svc ? svc->getCharacteristic(WB_FEAT) : nullptr;
                    if (req && feat) {
#if BLE_FAST
                        client->updateConnParams(6, 12, 0, 400);   // 7.5-15 ms (1.25 ms units), timeout 4 s (10 ms units)
#endif
#if defined(CONFIG_NIMBLE_ENABLED)
                        vTaskDelay(pdMS_TO_TICKS(1000));           // let the change take effect, then log it
                        ble_gap_conn_desc desc;
                        if (ble_gap_conn_find(client->getConnId(), &desc) == 0) { ble_int = desc.conn_itvl; ble_int_new = true; }
#endif
                        wb_state = 1; Serial.println("# waist board connected");
                    }
                    else client->disconnect();
                }
            }
            scan->clearResults();
            if (wb_state != 1) vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        if (wb_req_pending) {
            uint32_t id = wb_req_id;
            char msg[32];
            snprintf(msg, sizeof msg, "%u,%lu", (unsigned)id, (unsigned long)(millis() - wb_req_peak_ms));
            int status = -1;
            if (req->writeValue((uint8_t *)msg, strlen(msg), true)) {
                for (int t = 0; t < 1000 / WB_POLL_MS && status < 0; t++) {   // up to about 1 s; the board
                    vTaskDelay(pdMS_TO_TICKS(WB_POLL_MS));                    // waits until its window is complete
                    String v = feat->readValue();
                    unsigned rid; int st, used = 0;
                    if (sscanf(v.c_str(), "%u,%d%n", &rid, &st, &used) == 2 && rid == id) {
                        status = st;
                        const char *q = v.c_str() + used;
                        for (int k = 0; k < 15 && st == 0; k++) {
                            if (*q != ',') { status = 1; break; }
                            wb_resp[k] = strtof(q + 1, (char **)&q);   // "nan" parses to NaN
                        }
                    }
                }
            }
            wb_resp_status = status;
            __sync_synchronize();
            if (status >= 0) wb_resp_id = id;                     // no answer: core 1 times out
            wb_req_pending = false;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

// Display (core 0)
enum { S_READY, S_CHECK, S_FALL, S_SENT, S_CANCEL, S_WATCH, S_ESC, S_OK };

static int current_state(uint32_t t) {
    if (cancel_ms && t - cancel_ms < CANCEL_SHOW_MS) return S_CANCEL;
    if (ok_ms && t - ok_ms < OK_SHOW_MS) return S_OK;
    if (esc_ms && t - esc_ms < ESC_SHOW_MS) return S_ESC;
    if (aq_head != aq_tail) return S_SENT;                        // not yet acknowledged by the Pi
    uint32_t f = fall_ms;
    if (f) {
        uint32_t dt = t - f;
        if (dt < CANCEL_WINDOW_MS) return S_FALL;
        if (dt < CANCEL_WINDOW_MS + SENT_SHOW_MS) return S_SENT;
    }
    if (fd.state != 0) return S_CHECK;
    if (resp_open) return S_WATCH;
    return S_READY;
}

struct Slot { char s[40]; uint16_t fg, bg; };
static Slot slots[20];
static void put(int id, int x, int y, int size, uint16_t fg, uint16_t bg, const char *s) {
    Slot &c = slots[id];
    if (c.fg == fg && c.bg == bg && strcmp(c.s, s) == 0) return;       // unchanged
    strncpy(c.s, s, 39); c.s[39] = 0; c.fg = fg; c.bg = bg;
    gfx->setTextSize(size); gfx->setTextColor(fg, bg); gfx->setCursor(x, y); gfx->print(s);
}
static void put_centered(int id, int y, int size, uint16_t fg, uint16_t bg, const char *s) {
    int x = (LCD_WIDTH - (int)strlen(s) * 6 * size) / 2; if (x < 0) x = 0;
    put(id, x, y, size, fg, bg, s);
}

static void displayTask(void *) {
    memset(slots, 0, sizeof slots);
    int shown_state = -1, shown_trial = -1;
    for (;;) {
        uint32_t t = millis();
        // trial banner
        int tt = last_label; uint32_t tel = t - trial_start_ms;
        if (tt && tel >= TRIAL_WINDOW_MS) tt = 0;
        uint16_t tbg = tt == 1 ? RGB565(255, 200, 0) : (tt == 2 ? RGB565(0, 150, 255) : RGB565(40, 40, 40));
        uint16_t tfg = tt == 0 ? RGB565_WHITE : RGB565_BLACK;
        if (tt != shown_trial) { gfx->fillRect(0, 0, LCD_WIDTH, 46, tbg); slots[0].s[0] = 0; slots[0].fg = 0xFFFF; shown_trial = tt; }
        char tb[40];
        if (tt) snprintf(tb, sizeof tb, "#%-2u %s  %2ds", (unsigned)n_marks, tt == 1 ? "REAL FALL" : "NON-FALL", (int)((TRIAL_WINDOW_MS - tel) / 1000));
        else    snprintf(tb, sizeof tb, "NO TRIAL");
        put_centered(0, 12, 3, tfg, tbg, tb);
        int st = current_state(t);
        uint16_t bg; const char *big; char sub[40];
        switch (st) {
            case S_CHECK:  bg = RGB565(200, 110, 0); big = "CHECKING"; snprintf(sub, sizeof sub, "impact seen, analysing"); break;
            case S_FALL: { bg = RGB565(200, 0, 0); big = "FALL!";
                           int left = (CANCEL_WINDOW_MS - (int)(t - fall_ms) + 999) / 1000; if (left < 0) left = 0;
                           snprintf(sub, sizeof sub, "BOOT = cancel   %2d s", left); break; }
            case S_SENT:   bg = RGB565(130, 0, 130); big = "ALERT";
                           if (aq_head != aq_tail) strcpy(sub, "waiting for dashboard");
                           else strcpy(sub, "sent to caregiver");
                           break;
            case S_CANCEL: bg = RGB565(0, 60, 170); big = "CANCELLED"; snprintf(sub, sizeof sub, "no alert sent"); break;
            case S_WATCH:  bg = RGB565(150, 70, 0); big = "ALERT";
                           if (pf_active) snprintf(sub, sizeof sub, "still %2u/%us  BOOT = OK", (unsigned)((t - pf_last_move_ms) / 1000), STILL_ESCALATE_MS / 1000);
                           else snprintf(sub, sizeof sub, "BOOT = I'm OK");
                           break;
            case S_ESC:    bg = RGB565(200, 0, 0); big = "NO MOVE"; snprintf(sub, sizeof sub, "escalated  BOOT = OK"); break;
            case S_OK:     bg = RGB565(0, 60, 170); big = "OK SENT"; snprintf(sub, sizeof sub, "caregiver told you're OK"); break;
            default:       bg = RGB565(0, 90, 0);  big = "READY";  snprintf(sub, sizeof sub, "monitoring"); break;
        }
        if (st != shown_state) {                                  // state changed: repaint the box
            gfx->fillRect(0, 50, LCD_WIDTH, 150, bg);
            slots[1].s[0] = slots[2].s[0] = 0; slots[1].fg = slots[2].fg = 0xFFFF;
            shown_state = st;
        }
        put_centered(1, 80, 6, RGB565_WHITE, bg, big);
        put_centered(2, 160, 2, RGB565_WHITE, bg, sub);

        char b[48];
        snprintf(b, sizeof b, "|a| %5.2f g   ", (float)live_a);  put(3, 20, 212, 3, RGB565_WHITE, RGB565_BLACK, b);
        snprintf(b, sizeof b, "|g| %5.1f dps ", (float)live_g);  put(4, 20, 244, 3, RGB565_WHITE, RGB565_BLACK, b);

        snprintf(b, sizeof b, "IMPACTS  F>=%.2f W>=%.2f", fd_threshold_fusion(), fd_threshold());
        put(5, 20, 285, 2, RGB565_CYAN, RGB565_BLACK, b);
        uint32_t n = ev_count;
        for (int i = 0; i < 4; i++) {
            if (n > (uint32_t)i) {
                Ev e = events[(n - 1 - i) % 4];
                snprintf(b, sizeof b, "#%-3u %4us %4.1fg p=%.2f %c %-6s ", (unsigned)e.id, (unsigned)e.sec, e.peak, e.p, e.model, e.fall ? "FALL" : "ignore");
                put(6 + i, 20, 313 + i * 28, 2, e.fall ? RGB565_RED : RGB565_WHITE, RGB565_BLACK, b);
            } else {
                put(6 + i, 20, 313 + i * 28, 2, RGB565_DARKGREY, RGB565_BLACK, "-                       ");
            }
        }
        const char *sds = sd_state == 1 ? "ok" : (sd_state == 2 ? "NONE" : "...");
        const char *ns = net_state == 2 ? "ok" : (net_state == 1 ? "--" : "W?");
        snprintf(b, sizeof b, "tr:%u SD:%s %uKB MQ:%s WB:%s  ", (unsigned)n_marks, sds, (unsigned)sd_kb, ns, wb_state == 1 ? "ok" : "--");
        put(10, 20, 436, 2, sd_state == 2 ? RGB565_RED : RGB565_WHITE, RGB565_BLACK, b);
        snprintf(b, sizeof b, "falls:%u up:%lus %3.0fHz drop:%u  ", (unsigned)n_falls, (unsigned long)(t / 1000), (float)live_rate, (unsigned)raw_drop);
        put(11, 20, 466, 2, RGB565_DARKGREY, RGB565_BLACK, b);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
