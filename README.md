# 🍽️ Smart Table Hub: IoT Seat Occupancy for Restaurants

An ESP32 device that sits on a restaurant table, detects which seats are occupied, and sends live status to kitchen, cashier and customer dashboards. When guests leave, the table is automatically flagged for cleaning.

**Team project (3 members) by [Sharon L Gerad](https://shalu250920.github.io) and two classmates** · IoT & Embedded Systems course, BSc Data Science, Mount Carmel College, Bengaluru  
ESP32 (Arduino C++) · Node.js / Express · HTML/JS dashboards

> **Simulation video:** [watch below](#simulation-demo) · **3D build preview:** [open in browser](https://shalu250920.github.io/smart-table-hub/diagrams/Smart_Table_Hub_3D_Household_Build.html)

![Smart Table Hub prototype, labelled 3D render](images/smart_table_hub_labelled.jpg)

## Simulation demo
[![Simulation of how Smart Table Hub works: guest arrives, sensors agree, status light changes](images/smart_table_hub_demo_poster.jpg)](images/smart_table_hub_demo.mp4)

**[▶ Play the 18-second simulation](images/smart_table_hub_demo.mp4)**: the table is free (green); a guest sits and both the motion sensor and the sweeping distance sensor confirm it (blue); the order is cooking (amber); the guest leaves and, after 12 s empty, the table needs cleaning (red), then it's ready again (green).

*This is an animated simulation built from a render of the real prototype, not footage of the device.*

## Gallery
| Front | Back |
|---|---|
| ![Smart Table Hub, front: ultrasonic head, PIR sensor and LED dome](images/smart_table_hub_studio.jpg) | ![Smart Table Hub, back: wiring and ESP32 cable entry](images/smart_table_hub_back.jpg) |

*Images are 3D renders of the actual cardboard prototype, made for presentation.*

## How it works
- **One sweeping ultrasonic sensor** (stepper-driven, 0°→350°→0°) refreshes each seat's distance reading as it passes
- **One shared PIR motion sensor** watches all three seats at once
- **Sensor fusion:** a seat is marked occupied only when *both* motion and distance agree (so a bag or jacket doesn't count), but once occupied, *either* signal keeps it held
- The table stays **OCCUPIED** while any seat is filled, and switches to **NEEDS_CLEANING** once every seat has been empty for 12 seconds
- A **WS2812 LED ring** shows table status; the ESP32 posts events to the backend over Wi-Fi, trying several saved networks in order

## System
```
ESP32 + ultrasonic + PIR + stepper + LED ring
        │  POST /api/esp32/occupancy
        ▼
Node.js / Express server ──► Customer ordering screen (table.html)
  (tables, orders, bills)  ──► Kitchen dashboard     (kitchen.html)
                           ──► Cashier + floor view  (cashier.html)
```
Table 1 is the live hardware table; tables 2–8 are simulated, so the dashboards can be demoed **without any hardware**.

## Try the dashboards without hardware
```bash
cd server
npm install
npm start
# open http://localhost:3000
```

## Repository contents
| Folder | What's inside |
|---|---|
| `firmware/` | ESP32 firmware (`smart_table_hub.ino`) |
| `server/` | Node.js backend and the three dashboards |
| `diagrams/` | Interactive wiring diagrams, 3D household-build preview, voltage-divider explainer (open in any browser) |
| `docs/` | Full setup and working guide (PDF) |
| `SETUP_GUIDE.md` | Step-by-step: install tools, flash firmware, wire hardware, run the server |

## Hardware
ESP32 dev board · HC-SR04 ultrasonic sensor · PIR motion sensor · stepper motor + driver · WS2812 LED ring · prototype case built from household items. Full pin table and wiring order are in `docs/` and `diagrams/`.

## Limitations and next steps
- A single shared PIR can briefly help hold a neighbouring seat as occupied when a guest leaves; three independent PIRs would remove this trade-off
- Next: log occupancy data to analyse table turnover time and peak hours
