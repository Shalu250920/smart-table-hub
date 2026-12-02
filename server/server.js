/**
 * Smart Restaurant System — Backend (multi-batch orders)
 */
const express = require("express");
const cors = require("cors");
const path = require("path");
const os = require("os");

const app = express();
app.use(cors());
app.use(express.json());
app.use(express.static(path.join(__dirname, "public")));

const PORT = process.env.PORT || 3000;

function getLanIp() {
  const nets = os.networkInterfaces();
  for (const name of Object.keys(nets)) {
    for (const net of nets[name]) {
      if (net.family === "IPv4" && !net.internal) return net.address;
    }
  }
  return "localhost";
}
const LAN_IP = getLanIp();

app.get("/api/server-info", (req, res) => {
  res.json({ ip: LAN_IP, port: PORT });
});

// ---------------------------------------------------------------------------
// Menu
// ---------------------------------------------------------------------------
const MENU = [
  { id: "st1", category: "Starters", name: "Paneer Tikka", price: 220 },
  { id: "st2", category: "Starters", name: "Chicken 65", price: 260 },
  { id: "st3", category: "Starters", name: "Veg Spring Rolls", price: 180 },
  { id: "mc1", category: "Main Course", name: "Chicken Biryani", price: 320 },
  { id: "mc2", category: "Main Course", name: "Paneer Butter Masala", price: 280 },
  { id: "mc3", category: "Main Course", name: "Butter Naan", price: 60 },
  { id: "mc4", category: "Main Course", name: "Dal Tadka", price: 190 },
  { id: "dr1", category: "Drinks", name: "Coke", price: 60 },
  { id: "dr2", category: "Drinks", name: "Fresh Lime Soda", price: 90 },
  { id: "dr3", category: "Drinks", name: "Masala Chaas", price: 80 },
  { id: "ds1", category: "Desserts", name: "Gulab Jamun", price: 120 },
  { id: "ds2", category: "Desserts", name: "Ice Cream Scoop", price: 100 },
];

const TABLE_COUNT = 8;

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------
function freshTable(id) {
  return {
    id,
    status: "available",          // available | occupied | preparing | ready | needs_cleaning
    occupiedAt: null,
    vacatedAt: null,
    lastSensorSeenAt: null,
    assistance: [],
    orders: [],                   // array of batches (never overwrite previous)
    billHistory: [],
    isDemo: id !== 1,
    demoNextChangeAt: null,
  };
}

const tables = {};
for (let i = 1; i <= TABLE_COUNT; i++) tables[i] = freshTable(i);

let orderSeq = 1000;
let requestSeq = 1;

function computeTotal(items) {
  return items.reduce((sum, it) => sum + it.price * it.qty, 0);
}

function openOrders(t) {
  return (t.orders || []).filter((o) => o.status !== "paid");
}

function unpaidOrders(t) {
  return (t.orders || []).filter((o) => !o.paidAt);
}

function allBatchesServedOrPaid(t) {
  const open = openOrders(t);
  if (open.length === 0) return true;
  return open.every((o) => o.status === "served" || o.status === "paid");
}

function deriveTableStatus(t) {
  // highest priority from sensors + orders
  if (t.status === "needs_cleaning") return "needs_cleaning";
  if (t.status === "available") return "available";

  const open = openOrders(t);
  if (open.some((o) => o.status === "ready")) return "ready";
  if (open.some((o) => ["received", "preparing"].includes(o.status))) return "preparing";
  return "occupied";
}

function publicTable(t) {
  return {
    ...t,
    openOrders: openOrders(t),
    unpaidTotal: unpaidOrders(t).reduce((s, o) => s + o.total, 0),
  };
}

// ---------------------------------------------------------------------------
// Demo animation (tables 2..N only)
// ---------------------------------------------------------------------------
function randBetween(min, max) {
  return Math.floor(Math.random() * (max - min + 1)) + min;
}

function tickDemoTables() {
  const now = Date.now();
  for (let id = 2; id <= TABLE_COUNT; id++) {
    const t = tables[id];
    if (!t || !t.isDemo) continue;
    if (!t.demoNextChangeAt) {
      t.demoNextChangeAt = now + randBetween(4000, 9000);
      continue;
    }
    if (now < t.demoNextChangeAt) continue;

    if (t.status === "available") {
      t.status = "occupied";
      t.occupiedAt = now;
      t.vacatedAt = null;
      if (Math.random() < 0.7) {
        const qty = randBetween(1, 3);
        const total = randBetween(180, 950);
        t.orders.push({
          orderId: orderSeq++,
          items: [{ id: "demo", name: "Sample order", price: Math.round(total / qty), qty }],
          total,
          status: Math.random() < 0.5 ? "preparing" : "ready",
          placedAt: now,
          statusLog: [],
          paidAt: null,
        });
        t.status = deriveTableStatus(t);
      }
      t.demoNextChangeAt = now + randBetween(15000, 40000);
    } else if (["occupied", "preparing", "ready"].includes(t.status)) {
      // only go to needs_cleaning if no unpaid orders
      if (unpaidOrders(t).length === 0) {
        t.status = "needs_cleaning";
        t.vacatedAt = now;
        t.demoNextChangeAt = now + randBetween(6000, 15000);
      } else {
        t.demoNextChangeAt = now + randBetween(8000, 15000);
      }
    } else if (t.status === "needs_cleaning") {
      const wasId = t.id;
      Object.assign(t, freshTable(wasId));
      t.demoNextChangeAt = now + randBetween(5000, 12000);
    }
  }
}
setInterval(tickDemoTables, 2000);

// ---------------------------------------------------------------------------
// Occupancy (ESP32)
// ---------------------------------------------------------------------------
function applyOccupancy(table_id, occupied) {
  const t = tables[table_id];
  if (!t) return null;

  const now = Date.now();
  t.lastSensorSeenAt = now;

  if (occupied) {
    // Only allow sit if cleaned (available). Ignore if still needs_cleaning.
    if (t.status === "available") {
      t.status = "occupied";
      t.occupiedAt = now;
      t.vacatedAt = null;
    } else if (t.status === "needs_cleaning") {
      // do nothing — must Mark Cleaned first
    } else {
      // already occupied / preparing / ready → just refresh occupiedAt optional
      t.vacatedAt = null;
    }
  } else {
    // Guest left (sensors). Only flip to needs_cleaning when bill is fully settled
    // (no unpaid orders). This prevents washroom trips from clearing the table.
    if (["occupied", "preparing", "ready"].includes(t.status)) {
      if (unpaidOrders(t).length === 0) {
        t.status = "needs_cleaning";
        t.vacatedAt = now;
      }
      // else: keep current status (occupied/preparing/ready) — customer still "there"
    }
  }
  return t;
}

app.post("/api/esp32/occupancy", (req, res) => {
  const { table_id, occupied } = req.body;
  const t = applyOccupancy(Number(table_id), occupied);
  if (!t) return res.status(404).json({ error: "unknown table_id" });
  res.json({ ok: true, table: publicTable(t) });
});

app.get("/api/esp32/:id/led-state", (req, res) => {
  const t = tables[req.params.id];
  if (!t) return res.status(404).json({ error: "unknown table" });
  const map = {
    available: "GREEN",
    occupied: "BLUE",
    preparing: "YELLOW_BLINK",
    ready: "YELLOW_SOLID",
    needs_cleaning: "RED",
  };
  res.json({ led: map[t.status] || "GREEN" });
});

// ---------------------------------------------------------------------------
// Shared reads
// ---------------------------------------------------------------------------
app.get("/api/menu", (req, res) => res.json(MENU));

app.get("/api/tables", (req, res) => {
  res.json(Object.values(tables).map(publicTable));
});

app.get("/api/table/:id", (req, res) => {
  const t = tables[req.params.id];
  if (!t) return res.status(404).json({ error: "unknown table" });
  res.json(publicTable(t));
});

app.get("/api/kitchen/orders", (req, res) => {
  const active = [];
  Object.values(tables).forEach((t) => {
    (t.orders || []).forEach((o) => {
      if (o.status !== "served" && o.status !== "paid") {
        active.push({ tableId: t.id, ...o });
      }
    });
  });
  res.json(active);
});

// ---------------------------------------------------------------------------
// Customer actions
// ---------------------------------------------------------------------------
app.post("/api/table/:id/order", (req, res) => {
  const t = tables[req.params.id];
  if (!t) return res.status(404).json({ error: "unknown table" });

  // Only allow orders when guests are actually seated
  if (!["occupied", "preparing", "ready"].includes(t.status)) {
    return res.status(400).json({
      error: "Table must be occupied before placing an order. Current status: " + t.status,
    });
  }

  const { items } = req.body;
  if (!items || !items.length) return res.status(400).json({ error: "empty order" });

  const priced = items.map((it) => {
    const menuItem = MENU.find((m) => m.id === it.id);
    if (!menuItem) return null;
    return { id: it.id, name: menuItem.name, price: menuItem.price, qty: it.qty };
  }).filter(Boolean);

  if (!priced.length) return res.status(400).json({ error: "invalid items" });

  const order = {
    orderId: orderSeq++,
    items: priced,
    total: computeTotal(priced),
    status: "received",
    placedAt: Date.now(),
    statusLog: [{ status: "received", at: Date.now() }],
    paidAt: null,
  };

  t.orders.push(order);
  t.status = deriveTableStatus(t);

  res.json({ ok: true, order, table: publicTable(t) });
});

app.post("/api/table/:id/assistance", (req, res) => {
  const t = tables[req.params.id];
  if (!t) return res.status(404).json({ error: "unknown table" });
  const { type } = req.body;
  const request = { id: requestSeq++, type, requestedAt: Date.now(), resolvedAt: null };
  t.assistance.push(request);
  res.json({ ok: true, request });
});

// ---------------------------------------------------------------------------
// Kitchen
// ---------------------------------------------------------------------------
app.post("/api/kitchen/table/:id/status", (req, res) => {
  const t = tables[req.params.id];
  if (!t) return res.status(404).json({ error: "unknown table" });

  const { status, orderId } = req.body; // preparing | ready | served + orderId of the batch
  if (!orderId) return res.status(400).json({ error: "orderId required" });

  const order = (t.orders || []).find((o) => o.orderId === Number(orderId));
  if (!order) return res.status(404).json({ error: "order batch not found" });

  order.status = status;
  order.statusLog.push({ status, at: Date.now() });

  t.status = deriveTableStatus(t);
  res.json({ ok: true, order, table: publicTable(t) });
});

// ---------------------------------------------------------------------------
// Cashier
// ---------------------------------------------------------------------------
app.post("/api/cashier/table/:id/resolve-assistance/:reqId", (req, res) => {
  const t = tables[req.params.id];
  if (!t) return res.status(404).json({ error: "unknown table" });
  const r = t.assistance.find((a) => a.id === Number(req.params.reqId));
  if (r) r.resolvedAt = Date.now();
  res.json({ ok: true });
});

app.post("/api/cashier/table/:id/mark-cleaned", (req, res) => {
  const t = tables[req.params.id];
  if (!t) return res.status(404).json({ error: "unknown table" });
  // Archive any remaining paid orders
  (t.orders || []).forEach((o) => {
    if (o.paidAt) t.billHistory.push(o);
  });
  Object.assign(t, freshTable(t.id));
  res.json({ ok: true, table: publicTable(t) });
});

app.post("/api/cashier/table/:id/settle-bill", (req, res) => {
  const t = tables[req.params.id];
  if (!t) return res.status(404).json({ error: "unknown table" });

  const open = openOrders(t);
  if (open.length === 0) {
    return res.status(400).json({ error: "No open orders to settle" });
  }

  // Prefer settle only after all batches are served
  const notReady = open.filter((o) => !["served", "ready"].includes(o.status));
  if (notReady.length > 0 && !req.body.force) {
    return res.status(400).json({
      error: "Some batches are still in kitchen (Received/Preparing). Finish them first, or send {force:true}.",
      pending: notReady.map((o) => o.orderId),
    });
  }

  const now = Date.now();
  open.forEach((o) => {
    o.status = "paid";
    o.paidAt = now;
    if (!o.statusLog.some((s) => s.status === "served")) {
      o.statusLog.push({ status: "served", at: now });
    }
    o.statusLog.push({ status: "paid", at: now });
    t.billHistory.push({ ...o });
  });

  // Auto-resolve any open "bill" assistance requests
  t.assistance.forEach((a) => {
    if (a.type === "bill" && !a.resolvedAt) a.resolvedAt = now;
  });

  t.status = deriveTableStatus(t); // will become occupied if still seated
  res.json({ ok: true, table: publicTable(t) });
});

// Manual / demo occupancy
app.post("/api/simulate/table/:id/occupancy", (req, res) => {
  const { occupied } = req.body;
  const t = applyOccupancy(Number(req.params.id), occupied);
  if (!t) return res.status(404).json({ error: "unknown table" });
  res.json({ ok: true, table: publicTable(t) });
});

app.listen(PORT, "0.0.0.0", () => {
  console.log(`Smart Restaurant backend running.`);
  console.log(`This machine's LAN IP: ${LAN_IP}`);
  console.log(``);
  console.log(`On THIS laptop, open:      http://localhost:${PORT}/`);
  console.log(`On the OTHER 2 laptops:    http://${LAN_IP}:${PORT}/`);
});