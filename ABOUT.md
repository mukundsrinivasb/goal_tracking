# Goal Tracking + ESP32 Desk Organizer

A personal accountability system. I write a daily log in markdown, GitHub Actions turn it into structured data in a cloud database, and a physical ESP32-S3 desk device reads that data and nags me until tomorrow's plan is written.

The point is to make goals, planning and follow-through hard to ignore: a log I have to push every day, and a light on my desk that will not stop flashing until I have.

## How it works

```
 logs/DD_MM_YYYY.md            GitHub Actions                 Turso (libSQL)               ESP32-S3
 (daily Goals / Strategy  -->  parse the ## Plan table  -->   daily_plans table   <--HTTPS-- desk device
  / Plan / reflection)         and sync it on push            (log_date, time,               polls it and
                                                              task, remarks)                 drives an LED
```

1. **Write the log.** One markdown file per day in `logs/`, with Goals, Strategy, a Plan table and a "days until reflection" counter.
2. **Push it.** Workflows react to changes under `logs/`:
   - `sync_to_db.yml` runs `scripts/parse_plan.py` and inserts new plan rows into Turso. Existing tasks are skipped, so re-runs are safe.
   - `update_readme.yml` copies the latest log into the root `README.md`.
   - `days_to_reflection.yml` recalculates the reflection counter after the README update.
   - `check_image.yml` runs `scripts/validate_image.py` to confirm the log has its matching image in `images/`.
3. **Daily cleanup.** `daily_remark_cleanup.yml` runs on a schedule (19:00 UTC) and replaces unfilled `_add_remarks_` placeholders in the latest log with `incomplete`.
4. **The desk device** (`src/`) connects to WiFi, syncs the clock over SNTP, then queries Turso for the next day's plan and shows the result on an LED.

> The root `README.md` is **overwritten automatically** with the latest daily log. This overview lives in `src/README.md` so it survives.

## The ESP32 firmware (`src/`)

ESP-IDF v5 project for an ESP32-S3 (Freenove ESP32-S3 WROOM), written in C with FreeRTOS tasks pinned to cores.

| File | Role |
|---|---|
| `main/main.c` | Starts tasks, waits for WiFi, syncs time (SNTP), sets the Australian Eastern timezone, and runs the polling loop |
| `main/wifi.c` | WiFi station mode and connection state |
| `main/turso.c` | HTTPS client for Turso's `/v2/pipeline` API; `get_plans(date)` returns that day's plan rows |
| `main/led.c` | LED task: status blinks, and the red/green strobe reminder |
| `main/shared_state.h` | Flags shared between tasks (`g_wifi_connected`, `g_tomorrow_plans_uploaded`) |
| `main/Kconfig.projbuild` | Config menu for WiFi and Turso settings |

**Behaviour today**
- Between 23:00 and 03:00 local time the device checks every second whether tomorrow's plan has been uploaded (after midnight it checks the current day).
- No plan yet: the LED strobes red/green. Plan uploaded: the LED goes dark.
- Outside that window it re-checks every 30 minutes and shows a slow green blink when WiFi is up, or red when it is not.

### Build and flash

Requires [ESP-IDF v5](https://docs.espressif.com/projects/esp-idf/) and an ESP32-S3 board.

```bash
cd src
idf.py set-target esp32s3
idf.py menuconfig          # Desk Organizer Configuration: WiFi SSID/password, Turso host/token
idf.py build flash monitor
```

Set credentials in `menuconfig` (stored in your local, git-ignored `sdkconfig`). **Never commit WiFi passwords or database tokens.**

The `espressif/led_strip` component is fetched by the IDF component manager and pinned in `dependencies.lock`.

## Repository layout

```
.
├── .github/workflows/   Automation: DB sync, README refresh, image check, daily cleanup
├── images/              Photos that accompany each daily log
├── logs/                Daily markdown logs (DD_MM_YYYY.md)
├── scripts/             Python helpers used by the workflows
└── src/                 ESP32 firmware (ESP-IDF project) and this README
```

## Configuration for the automation

The workflows read these GitHub repository secrets: `TURSO_URL`, `TURSO_TOKEN` and `PAT_TOKEN` (used by the cleanup workflow to push).
