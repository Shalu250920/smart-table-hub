# server/: Node.js backend and dashboards


- `server.js` — Node/Express backend. Receives occupancy events from the
  ESP32 (`firmware/smart_table_hub.ino`), tracks table/order/bill state, and
  serves the three dashboards below.
- `public/index.html` — landing page with buttons to the 3 dashboards.
- `public/table.html` — customer ordering screen (`?table=1` for your real
  hardware table; `?table=2..8` are software-only demo tables).
- `public/kitchen.html` — kitchen order dashboard.
- `public/cashier.html` — cashier + floor-status dashboard (table 1 is
  tagged **LIVE · ESP32**, tables 2-8 are tagged **DEMO**).

## Run it

```
npm install
npm start
```

Then see `../SETUP_GUIDE.md` Part 7 for exactly which URL to open on each
of your 3 laptops.

## Confirmed compatible with your firmware

This server was tested against the exact endpoints your `smart_table_hub.ino`
calls:
- `POST /api/esp32/occupancy` with `{table_id, occupied}`
- `GET /api/esp32/:id/led-state` → `{led: "GREEN"|"BLUE"|"YELLOW_BLINK"|"YELLOW_SOLID"|"RED"}`

No firmware changes were needed or made.
