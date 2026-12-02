# Smart Table Hub — Complete Setup Guide
### Follow top to bottom

This guide covers installing the Arduino tools, flashing the firmware,
wiring the hardware, running the server, and opening all three dashboards
on separate devices.

---

## PART 1 — Install Arduino IDE on your MacBook (Apple Silicon)

1. Go to **arduino.cc/en/software** in your browser.
2. Download the **macOS (Apple Silicon)** build — there are two Mac options listed; pick the one that says Apple Silicon / ARM64, not the Intel one, since your M-series chip needs the ARM build.
3. Open the downloaded `.dmg` file, then drag the Arduino IDE icon into your **Applications** folder, like installing any Mac app.
4. Open Arduino IDE from Applications. The first time, macOS may show a security warning ("Apple could not verify..."). If so: go to **System Settings → Privacy & Security**, scroll down, and click **Open Anyway** next to the Arduino IDE message.

## PART 2 — Install ESP32 board support

1. In Arduino IDE, go to **Arduino IDE → Settings** (or **File → Preferences** depending on version).
2. Find the field labeled **"Additional Boards Manager URLs"** and paste this in:
   ```
   https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json
   ```
3. Click **OK**.
4. Go to the **Boards Manager** (icon on the left sidebar that looks like a circuit board, or **Tools → Board → Boards Manager**).
5. Search for **esp32** (by Espressif Systems) and click **Install**. This takes a few minutes — it's downloading the whole ESP32 toolchain.

## PART 3 — Install the required libraries

Still in Arduino IDE:

1. Open the **Library Manager** (icon on the left sidebar that looks like stacked books, or **Sketch → Include Library → Manage Libraries**).
2. Search for **Adafruit NeoPixel** → click **Install**. This is the library that drives your WS2812 LED ring — install it even if you already have a generic "NeoPixel" — search exactly for "Adafruit NeoPixel" by Adafruit.
3. Search for **ArduinoJson** → click **Install**. When it asks which version, install the **latest 6.x version** (not 7.x — the firmware's `StaticJsonDocument` syntax is from the 6.x series).
4. Close Library Manager.

## PART 4 — Flash the firmware

1. Open `firmware/smart_table_hub.ino` from your package (double-click it, or **File → Open** in Arduino IDE).
2. Near the top of the file, edit **only** these four lines — do not touch anything else in the file:
   ```cpp
   const char* WIFI_SSID     = "Restaurant_IoT";      // <- your actual Wi-Fi name
   const char* WIFI_PASSWORD = "your_wifi_password";  // <- your actual Wi-Fi password
   const char* BACKEND_HOST  = "192.168.1.50";         // <- your laptop's IP (Part 6 below shows how to find this)
   const int   TABLE_ID      = 1;
   ```
3. Plug the ESP32 into your Mac via USB.
4. In Arduino IDE, go to **Tools → Board → esp32 → ESP32 Dev Module**.
5. Go to **Tools → Port** and select the port that appears when the ESP32 is plugged in (it'll look like `/dev/cu.usbserial-XXXX` or `/dev/cu.SLAB_USBtoUART`).
   - **If no port shows up:** you likely need the CP2102 or CH340 USB driver depending on your board — search "CP210x driver Mac" or "CH340 driver Mac" for whichever chip is printed on your ESP32 board, download and install it, then unplug/replug the ESP32.
6. Click the **Upload** button (the right-arrow icon). Wait for "Done uploading."
7. Open **Tools → Serial Monitor**, set the baud rate dropdown (bottom-right of that window) to **115200**. You should see it connect to Wi-Fi and print its IP address.

## PART 5 — Wire the hardware

Open `diagrams/Beginner_StepByStep_Wiring.html` (double-click it, opens in any browser) — it has the full pin-by-pin diagram **plus a numbered build order and safety checklist**, generated directly from your actual `.ino` file so it's guaranteed to match your code. Follow it in order, and read the red warning box at the top before touching any wires.

## PART 6 — Run the server (on ONE laptop — this becomes your "host")

1. Install Node.js on the host laptop if it isn't already: go to **nodejs.org**, download the **LTS** version, run the installer.
2. Copy the whole `server/` folder from this package onto that laptop (or the whole package — doesn't matter, just need `server/` present).
3. Open Terminal (`Cmd+Space`, type "Terminal", Enter).
4. Type `cd ` (with a trailing space), then drag the `server` folder from Finder into the Terminal window, then press Enter. This moves you into that folder.
5. Run:
   ```
   npm install
   npm start
   ```
6. You'll see something like:
   ```
   Smart Restaurant backend running.
   This machine's LAN IP: 192.168.1.50
   On THIS laptop, open:      http://localhost:3000/
   On the OTHER 2 laptops:    http://192.168.1.50:3000/
   ```
   **Write down that IP address** — this is what goes into the ESP32's `BACKEND_HOST` in Part 4, and what the other two laptops will type into their browsers.
7. If macOS asks "Do you want the application node to accept incoming network connections?" — click **Allow**. Without this, the other two laptops can't reach it.
8. Leave this Terminal window open for the whole demo — closing it stops everything.

## PART 7 — Open the three dashboards (on 3 separate laptops)

**All 3 laptops must be on the same Wi-Fi network** as each other and as the ESP32 — not a "guest" network, since those often block devices from seeing each other.

| Laptop | What to open in any browser |
|---|---|
| **Host laptop** (running the server) | `http://localhost:3000/` — this also doubles as your Cashier/Manager screen |
| **Laptop 2** | `http://192.168.1.50:3000/` (use the real IP from Part 6) → click **Table Screen** |
| **Laptop 3** | `http://192.168.1.50:3000/` → click **Kitchen Dashboard** |

The landing page (`/`) has three big buttons so nobody needs to memorize URLs — just open that one address on each laptop and click the right button.

Every dashboard auto-refreshes every 2 seconds on its own — nothing else to click or configure.

## PART 8 — Final pre-presentation test

Run through this exact sequence once, tonight, before the actual presentation:

1. Start the server (Part 6). Confirm all 3 dashboards load on all 3 laptops.
2. Power on the ESP32. Watch the Serial Monitor — confirm it prints "Connected" with an IP.
3. Wave your hand in front of the HC-SR04 while the PIR also has a clear view of you. Within a second or two, the **cashier dashboard's Table 1 card** should flip from "Available" to "Occupied", and the LED ring should turn **blue**.
4. On the **Table Screen** laptop, place a test order. Confirm it appears instantly on the **Kitchen Dashboard**.
5. On Kitchen, click through **Accept → Mark Ready → Mark Served**. Confirm the Table Screen's order tracker updates live at each step, and the LED ring goes yellow (blinking, then solid) as it does.
6. Step away from the sensor and wait ~12 seconds (the debounce window). Confirm the table flips to "Needs Cleaning" (LED red) on the cashier screen.
7. Click **Mark Cleaned** on the cashier dashboard. Confirm it resets to "Available" (LED green).

If all 7 steps work, you're fully ready.

---

## Troubleshooting quick-reference

| Symptom | Likely cause |
|---|---|
| ESP32 won't show a port in Arduino IDE | Missing USB driver — see Part 4, step 5 |
| Serial Monitor shows garbage text | Baud rate isn't set to 115200 |
| ESP32 connects to Wi-Fi but table never goes "Occupied" | `BACKEND_HOST` doesn't match the server laptop's current IP — IPs can change if you reconnect to Wi-Fi; re-check with `ipconfig getifaddr en0` in Terminal on the host Mac |
| Other laptops can't open the dashboard at all | Not on the same Wi-Fi, or the host's firewall blocked Node (Part 6, step 7) |
| Distance readings are wrong/erratic | Check the TRIG/ECHO pins aren't swapped — see the red warning box in `Beginner_StepByStep_Wiring.html` |
| LED ring doesn't light up at all | Check it's powered from the 5V rail directly, not the ESP32's own 5V pin; check GND is common |
