// OfficeSign control page. Everything the sign does goes through the app's
// /api routes; mode and brightness use the sign's console commands (the same
// letters as its USB serial port), so this page and `python -m officesign.cmd`
// do exactly the same thing.

const $ = (sel) => document.querySelector(sel);
const $$ = (sel) => Array.from(document.querySelectorAll(sel));

// ---------- talking to the app ----------

async function api(path, body) {
  const opts = body === undefined && !path.startsWith("POST ")
    ? {}
    : { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body ?? {}) };
  const url = path.replace(/^POST /, "");
  const resp = await fetch(url, opts);
  const data = await resp.json().catch(() => ({}));
  if (!resp.ok) {
    let detail = data.detail;
    if (Array.isArray(detail)) detail = detail.map((d) => d.msg).join("; ");
    throw new Error(detail || `${url} failed (${resp.status})`);
  }
  return data;
}

// Runs a console command on the sign and returns what it printed.
async function command(line) {
  return (await api("/api/command", { line })).output;
}

function toast(text, isError = false) {
  const el = document.createElement("div");
  el.className = "toast" + (isError ? " error" : "");
  el.textContent = text;
  $("#toasts").append(el);
  setTimeout(() => el.classList.add("fade"), isError ? 6000 : 2500);
  setTimeout(() => el.remove(), isError ? 6400 : 2900);
}

// Runs an action, shows how it went, and refreshes what the sign is showing.
async function act(button, fn, okText) {
  if (button) button.disabled = true;
  try {
    const result = await fn();
    if (okText) toast(okText);
    return result;
  } catch (err) {
    toast(err.message, true);
  } finally {
    if (button) button.disabled = false;
    refreshStatus(true);
  }
}

// ---------- status ----------

let status = { connected: false, has_commands: false };
let wasConnected = false;

const signControls = () =>
  $$(".tile, #brightness, #brightness-presets .chip, #meeting-form button[type=submit], #set-time, #console-form button, #console-card .chip");

function showStatus(s) {
  status = s;
  const link = $("#link");
  if (s.connected) {
    link.dataset.state = "connected";
    link.textContent = "Connected";
  } else if (s.searching) {
    link.dataset.state = "searching";
    link.textContent = "Looking for the sign…";
  } else {
    link.dataset.state = "disconnected";
    link.textContent = "Not connected";
  }
  $("#reconnect").hidden = s.connected || s.searching;

  for (const el of signControls()) {
    // Mode tiles, brightness and the console need the command
    // characteristic; meeting and set-time only need a connection.
    const needsCommands = !el.matches("#meeting-form button, #set-time");
    el.disabled = !s.connected || (needsCommands && !s.has_commands);
  }

  showWeather(s.last_weather);
  $("#d-laptop-time").textContent = s.laptop_time ?? "–";
  if (s.sign) showSign(s.sign, s.laptop_time);
  if (!s.connected) {
    $("#sign-facts").textContent = s.searching
      ? "Scanning for it over Bluetooth."
      : "The app keeps trying to reconnect on its own.";
    $$(".tile").forEach((t) => t.classList.remove("active"));
  }
}

const MODE_NAMES = {
  clock: "the clock", meeting: "a meeting", vibe: "vibe", dark: "nothing (dark)",
  drips: "drips", snake: "snake", tetris: "Tetris", dali: "the melting clock",
  sand: "the sand clock", hourglass: "the hourglass",
};

function showSign(sign, laptopTime) {
  const facts = [];
  if (sign.mode) facts.push(`Showing ${MODE_NAMES[sign.mode] ?? sign.mode}`);
  if (sign.brightness !== undefined) facts.push(`brightness ${sign.brightness}`);
  if (sign.time) facts.push(`sign clock ${sign.time.slice(11, 16)}`);
  $("#sign-facts").textContent = facts.join(" · ");

  $$(".tile").forEach((t) => t.classList.toggle("active", t.dataset.mode === sign.mode));
  if (sign.brightness !== undefined && !brightnessDragging) setBrightnessUI(sign.brightness);

  const timeEl = $("#d-time");
  timeEl.textContent = sign.time ? `${sign.time} (${sign.clock})` : "–";
  const drift = sign.time && laptopTime ? Math.abs(Date.parse(sign.time.replace(" ", "T")) - Date.parse(laptopTime.replace(" ", "T"))) : 0;
  timeEl.classList.toggle("warn", drift > 120000);
  timeEl.title = drift > 120000 ? "More than 2 minutes off the laptop's clock" : "";
  $("#d-wifi").textContent = sign.wifi ?? "–";
  $("#d-build").textContent = sign.build ? `${sign.build} (${sign.build_date})` : "–";
}

let lastSignRead = 0;

// Every few seconds: the app's own state (cheap). With askSign, or once a
// minute: also the sign's own status, which is a Bluetooth round trip.
async function refreshStatus(askSign = false) {
  askSign = askSign || Date.now() - lastSignRead > 60000;
  try {
    const s = await api(askSign ? "/api/status?sign=1" : "/api/status");
    if (s.sign) lastSignRead = Date.now();
    // Just connected: read the sign right away rather than in a minute.
    const justConnected = s.connected && !wasConnected;
    wasConnected = s.connected;
    showStatus(s);
    if (justConnected && !s.sign) refreshStatus(true);
  } catch {
    $("#link").dataset.state = "disconnected";
    $("#link").textContent = "App not running";
  }
}

$("#reconnect").addEventListener("click", (e) =>
  act(e.currentTarget, () => api("POST /api/connect"), "Connected"));
$("#refresh-status").addEventListener("click", (e) => act(e.currentTarget, () => Promise.resolve()));

// ---------- show (modes and screensavers) ----------

for (const tile of $$(".tile")) {
  tile.addEventListener("click", () => {
    let line = tile.dataset.line;
    if (line === "c" && !$("#clock-weather").checked) line = "c 0";
    act(tile, async () => {
      const out = await command(line);
      if (!/^OK/m.test(out)) throw new Error(out.trim() || "The sign didn't say OK");
    });
  });
}

$("#clock-weather").addEventListener("change", () => {
  if (status.sign?.mode === "clock") $('.tile[data-mode="clock"]').click();
});

// ---------- brightness ----------

// The slider is logarithmic: the sign faces the desk, so almost everything
// interesting is between 1 and 32, but it goes up to 255.
const toBrightness = (pos) => Math.max(1, Math.round(Math.pow(255, pos / 100)));
const toSlider = (b) => Math.round((Math.log(b) / Math.log(255)) * 100);
let brightnessDragging = false;

function setBrightnessUI(b) {
  $("#brightness").value = toSlider(b);
  $("#brightness-value").textContent = b;
  $$("#brightness-presets .chip").forEach((c) => c.classList.toggle("active", Number(c.dataset.b) === b));
}

async function sendBrightness(b) {
  setBrightnessUI(b);
  await act(null, async () => {
    const out = await command(`b ${b}`);
    if (!/^Brightness/m.test(out)) throw new Error(out.trim());
  });
}

const slider = $("#brightness");
slider.addEventListener("input", () => {
  brightnessDragging = true;
  $("#brightness-value").textContent = toBrightness(Number(slider.value));
});
slider.addEventListener("change", async () => {
  await sendBrightness(toBrightness(Number(slider.value)));
  brightnessDragging = false;
});
$$("#brightness-presets .chip").forEach((chip) =>
  chip.addEventListener("click", () => sendBrightness(Number(chip.dataset.b))));

// ---------- meeting ----------

const meetingForm = $("#meeting-form");

// Their time: the offset is worked out for right now, in the browser, so
// daylight saving on either side comes out right.
const ZONES = [
  ["", "Same as mine"],
  ["America/Los_Angeles", "Pacific"],
  ["America/Denver", "Mountain"],
  ["America/Chicago", "Central"],
  ["America/New_York", "Eastern"],
  ["Europe/London", "UK"],
  ["Europe/Berlin", "Central Europe"],
  ["Asia/Kolkata", "India"],
  ["Asia/Tokyo", "Japan"],
  ["Australia/Sydney", "Sydney"],
];

function zoneOffsetMinutes(zone, when = new Date()) {
  const name = new Intl.DateTimeFormat("en-US", { timeZone: zone, timeZoneName: "longOffset" })
    .formatToParts(when).find((p) => p.type === "timeZoneName").value; // "GMT-05:00"
  const m = name.match(/GMT([+-])(\d{2}):(\d{2})/);
  return m ? (m[1] === "-" ? -1 : 1) * (Number(m[2]) * 60 + Number(m[3])) : 0;
}

function theirOffsetFromMine(zone) {
  if (!zone) return 0;
  return zoneOffsetMinutes(zone) + new Date().getTimezoneOffset();
}

const zoneSelect = $("#their-zone");
const myZone = Intl.DateTimeFormat().resolvedOptions().timeZone;
for (const [zone, label] of ZONES) {
  if (zone === myZone) continue; // "Same as mine" covers it.
  const opt = new Option(label, zone);
  if (zone) {
    const off = theirOffsetFromMine(zone);
    const h = off / 60;
    opt.text = `${label} (${off === 0 ? "same" : (h > 0 ? "+" : "") + h + " h"})`;
  }
  zoneSelect.add(opt);
}

function markDuration() {
  const v = Number(meetingForm.elements.duration_minutes.value);
  $$("#duration-chips .chip").forEach((c) => c.classList.toggle("active", Number(c.dataset.min) === v));
}
$$("#duration-chips .chip").forEach((chip) =>
  chip.addEventListener("click", () => {
    meetingForm.elements.duration_minutes.value = chip.dataset.min;
    markDuration();
  }));
meetingForm.elements.duration_minutes.addEventListener("input", markDuration);
markDuration();

meetingForm.addEventListener("submit", (e) => {
  e.preventDefault();
  const f = meetingForm.elements;
  const name = f.participant_name.value.trim();
  act(e.submitter, () => api("/api/messages/meeting-mode", {
    duration_minutes: Number(f.duration_minutes.value),
    participant_name: name,
    tz_offset_minutes: theirOffsetFromMine(f.their_zone.value),
    style: Number(f.style.value),
  }), `Meeting with ${name} on the sign`);
});

$("#use-next-meeting").addEventListener("click", (e) => act(e.currentTarget, async () => {
  const note = $("#calendar-note");
  const m = await api("/api/calendar/next-meeting");
  note.hidden = false;
  if (!m.found) {
    note.textContent = m.reason === "calendar_access_denied"
      ? "No calendar access (System Settings → Privacy & Security → Calendars)."
      : "Nothing on your calendar in the next 12 hours.";
    return;
  }
  meetingForm.elements.duration_minutes.value = m.duration_minutes;
  meetingForm.elements.participant_name.value = m.participant_name.slice(0, 14);
  markDuration();
  note.textContent = `From “${m.title}”.`;
}));

// ---------- weather ----------

const WEATHER = [
  ["☀️", "Sunny"],
  ["☁️", "Cloudy"],
  ["⛅", "Partly cloudy"],
  ["🌧️", "Rain"],
  ["❄️", "Snow"],
];
let weatherShownAt = null;

function ago(seconds) {
  const min = Math.round((Date.now() / 1000 - seconds) / 60);
  if (min < 1) return "just now";
  if (min < 60) return `${min} min ago`;
  return `${Math.round(min / 60)} h ago`;
}

function showWeather(w) {
  if (!w) {
    $("#weather-temp").textContent = "–";
    $("#weather-detail").textContent = "No weather yet";
    $("#weather-age").textContent = "";
    return;
  }
  const [glyph, sky] = WEATHER[w.condition] ?? ["·", "?"];
  $("#weather-glyph").textContent = glyph;
  $("#weather-temp").textContent = `${w.current_f}°F`;
  $("#weather-detail").textContent = `${sky} · high ${w.high_f}° · low ${w.low_f}°`;
  $("#weather-age").textContent = w.fetched_at ? `${w.source === "typed in" ? "Typed in" : "From weather.gov"} ${ago(w.fetched_at)}` : "";
  // Fill the type-it-in form with what's there, unless someone's editing it.
  if (w.fetched_at !== weatherShownAt && !$("#weather-form").contains(document.activeElement)) {
    const f = $("#weather-form").elements;
    f.condition.value = w.condition;
    f.current_f.value = w.current_f;
    f.high_f.value = w.high_f;
    f.low_f.value = w.low_f;
    weatherShownAt = w.fetched_at;
  }
}

$("#weather-refresh").addEventListener("click", (e) => act(e.currentTarget, async () => {
  const r = await api("POST /api/weather/refresh");
  showWeather(r.weather);
  toast(r.sent ? "Weather sent to the sign" : "Got the weather; it goes to the sign when it connects");
}));

$("#weather-form").addEventListener("submit", (e) => {
  e.preventDefault();
  const f = e.target.elements;
  act(e.submitter, () => api("/api/messages/weather", {
    condition: Number(f.condition.value),
    current_f: Number(f.current_f.value),
    high_f: Number(f.high_f.value),
    low_f: Number(f.low_f.value),
  }), "Weather sent");
});

// ---------- clock ----------

$("#set-time").addEventListener("click", (e) =>
  act(e.currentTarget, () => api("POST /api/messages/set-time"), "Clock set from the laptop"));

// ---------- console ----------

const history = [];
let historyAt = 0;
const consoleLine = $("#console-line");

async function runConsole(line) {
  const out = $("#console-output");
  out.hidden = false;
  out.textContent = `> ${line}\n…`;
  const text = await act(null, () => command(line));
  out.textContent = `> ${line}\n${text ?? "(failed)"}`;
}

$("#console-form").addEventListener("submit", (e) => {
  e.preventDefault();
  const line = consoleLine.value.trim();
  if (!line) return;
  history.push(line);
  historyAt = history.length;
  consoleLine.value = "";
  runConsole(line);
});
consoleLine.addEventListener("keydown", (e) => {
  if (e.key !== "ArrowUp" && e.key !== "ArrowDown") return;
  e.preventDefault();
  historyAt = Math.max(0, Math.min(history.length, historyAt + (e.key === "ArrowUp" ? -1 : 1)));
  consoleLine.value = history[historyAt] ?? "";
});
$$("#console-card .chip").forEach((chip) =>
  chip.addEventListener("click", () => runConsole(chip.dataset.line)));

// ---------- go ----------

refreshStatus(true);
setInterval(() => {
  if (!document.hidden) refreshStatus();
}, 5000);
document.addEventListener("visibilitychange", () => {
  if (!document.hidden) refreshStatus(true);
});
