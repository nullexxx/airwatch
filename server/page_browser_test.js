// Opens the review page in a real headless browser (Chromium, through Playwright) against a real
// receiver (receiver.py, in a temporary folder) that was sent made-up uploads for two cars. Checks:
//  - every view loads and fits, at a phone's and a desktop's size, with no script error;
//  - the main controls work: tabs, search, sorting, drives, marks, the quiet list, names, export, refresh, delete;
//  - what was uploaded while the page was open turns up where Home links to it;
//  - the page still works when the map library cannot be loaded.
// page_test.js checks the page's own functions without a browser; this one finds what only a browser shows.
//
//   npm install --prefix /tmp/aw playwright@1.63.0 leaflet@1.9.4 && npx --prefix /tmp/aw playwright install chromium
//   NODE_PATH=/tmp/aw/node_modules node server/page_browser_test.js
//
// PYTHON: the Python to run the receiver with (python3). SHOTS: a folder to save a screenshot of every view in.
// Nothing here goes to the network: Leaflet comes from node_modules (the page's integrity hash still
// checks it), map tiles are a blank picture, and the receiver cannot fetch its vendor lists.
const assert = require("assert"), fs = require("fs"), net = require("net"), os = require("os"), path = require("path");
const { spawn } = require("child_process");
const { chromium } = require("playwright");
const leaflet = path.dirname(require.resolve("leaflet/package.json"));

const TOKEN = "browser-test-token", SHOTS = process.env.SHOTS;
const SIZES = { phone: { viewport: { width: 390, height: 844 }, isMobile: true, hasTouch: true },
                desktop: { viewport: { width: 1280, height: 800 } } };
const VIEWS = ["home", "drives", "drives/3", "allmap", "marks", "police", "finder", "score", "repeat", "journal", "fixed", "board", "export"];

// ---- made-up uploads ----
// A router on a building (ROUTER) alerts on drives 1-3 at one spot: something to quiet. A body camera
// (CAM) alerts where police were marked, over a mile away.
const ROUTER = "00:30:44:00:00:01", CAM = "00:25:DF:00:00:02", HOME = "AC:91:9B:00:00:03";
const at = (drive, min) => `2026-11-20T${12 + drive}:${String(min).padStart(2, "0")}:00Z`;      // all on one day: on two, the router quiets itself
const alertLine = (drive, min, tier, src, mac, label, ssid, lat, lon) =>
  `A drive=${drive} up=${min * 60} time=${at(drive, min)} tier=${tier} src=${src} mac=${mac} best=-52 ch=6 dur=24 seen=40 label="${label}"` +
  `${ssid ? ` ssid="${ssid}"` : ""} at=${lat},${lon} mph=28 tl=-82,-75,,-60,-52,-63,-80 from=${lat - .001},${lon - .001} to=${lat + .001},${lon + .001} moved=290 why=[PRF_LO|]\n`;
const alerts = drive => alertLine(drive, 5, "LOW", "WIFI", ROUTER, "Cradlepoint GW", "Depot-Router-With-A-Long-Name-01", 40.6, -75.4) +
  (drive > 1 ? alertLine(drive, 20, "HIGH", "BLE", CAM, "Axon Body Cam", "", 40.64, -75.45) : "");
const marks = drive => `#MARK drive=${drive} mark=1 saw=POLICE type=DURING_ALERT uptime=1210s heard=2 obs_dropped=2 drops=0 ble_drops=0 q_ie=3/10 q_hdr=12/64 q_ble=2/24 evicted=0 ble=on ble_ext=5 ble_coded=0 time=${at(drive, 20)} lat=40.64 lon=-75.45 mph=28 alerting=HIGH lead="Axon Body Cam" in_range=1
WIFI ${HOME} frames=BR ch=1 rssi=-70 secs=5 ago=500ms first=20000ms ssid="HomeNet_1234"
BLE  ${CAM} addr=public rssi=-52 secs=9 ago=300ms first=16000ms name="Body cam" adv=0201060303FDFE alerted=HIGH
ALERT ${CAM} tier=HIGH src=BLE rssi=-55 ago=300ms seen=40 in_range_for=16s beeped=yes label="Axon Body Cam" best=-52 at=40.64,-75.45 mph=28 tl=-82,-75,,-60,-52 why=[BLE_ADDR|]
#MARK drive=${drive} mark=2 saw=NOTHING type=NO_ALERT uptime=1800s heard=1 obs_dropped=0 time=${at(drive, 30)} lat=40.67 lon=-75.5 mph=40 alerting=NONE
WIFI ${HOME} frames=BR ch=1 rssi=-75 secs=5 ago=900ms first=9000ms ssid="HomeNet_1234"
`;
const samples = drive => [2, 10, 26, 34].map((min, i) => `#SAMPLE drive=${drive} n=${i + 1} type=NO_ALERT uptime=${min * 60}s heard=1 obs_dropped=0 time=${at(drive, min)} lat=${40.58 + min * .003} lon=${-75.38 - min * .003} mph=45 alerting=NONE
WIFI ${HOME} frames=BR ch=1 rssi=-70 secs=5 ago=500ms first=20000ms ssid="HomeNet_1234"
`).join("");
const seen = drive => `#SEEN drive=${drive} n=1 uptime=2000s lines=3 total=3 lost=0 time=${at(drive, 33)} lat=40.67 lon=-75.5
WIFI ${ROUTER} frames=BP ch=6 rssi=-52 secs=24 start=290s dur=24s best_at=300s ssid="Depot-Router-With-A-Long-Name-01" at=40.6,-75.4 mph=28
WIFI ${HOME} frames=BP ch=1 rssi=-70 secs=10 start=600s dur=70s best_at=610s ssid="HomeNet_1234" at=40.61,-75.41 mph=40
BLE  ${CAM} addr=public rssi=-52 secs=16 start=1190s dur=20s best_at=1200s name="Body cam" at=40.64,-75.45 mph=28
`;

let base;
async function upload(kind, drive, body, car = "") {
  const r = await fetch(`${base}/upload?kind=${kind}&drive=${drive}${car ? "&car=" + car : ""}`,
                        { method: "POST", headers: { "X-AirWatch-Token": TOKEN }, body });
  assert.strictEqual(r.status, 200, `upload ${kind} ${drive}: ${await r.text()}`);
}
async function uploadDrive(drive, car) {
  await upload("alerts", drive, alerts(drive), car);
  await upload("marks", drive, marks(drive), car);
  await upload("samples", drive, samples(drive), car);
  await upload("seen", drive, seen(drive), car);
}
async function sampleData() {
  for (const n of [1, 2, 3]) await uploadDrive(n);
  await uploadDrive(4, "beta");
  await upload("resets", 3, "CRASH drive=3 uptime=812s reason=PANIC\n");
  await upload("homelog", 3, "drive=3 up=40s joining home_m=60 wifi=-61\n");
  await upload("arrival", 3, "drive=3 heard_to_join_start=3100 join=1900 assoc=700 fast=1 rssi=-58 ch=6 upload=2400 bytes=48000 area=home home_m=20 loop_stack=11000\n");
}

// ---- the receiver ----
const freePort = () => new Promise((ok, no) => { const s = net.createServer().on("error", no).listen(0, "127.0.0.1", () => { const { port } = s.address(); s.close(() => ok(port)); }); });
let receiver, said = "";
async function startReceiver(data) {
  const port = await freePort(), env = { ...process.env, AIRWATCH_DATA: data, AIRWATCH_PORT: port, AIRWATCH_TOKEN: TOKEN, AIRWATCH_UI_OPEN: "1",
    AIRWATCH_UI_PASSWORD: "", AIRWATCH_TZ: "America/New_York", PYTHONDONTWRITEBYTECODE: "1", HTTPS_PROXY: "http://127.0.0.1:9", https_proxy: "http://127.0.0.1:9" };
  delete env.AIRWATCH_DB;
  base = `http://127.0.0.1:${port}`;
  receiver = spawn(process.env.PYTHON || "python3", ["-u", path.join(__dirname, "receiver.py")], { env });
  for (const s of [receiver.stdout, receiver.stderr]) s.on("data", d => { said += d; });
  for (let i = 0; i < 100; i++) {
    if (await fetch(base + "/healthz").then(r => r.ok, () => false)) return;
    assert.strictEqual(receiver.exitCode, null, "the receiver stopped:\n" + said);
    await new Promise(r => setTimeout(r, 100));
  }
  throw new Error("the receiver did not start:\n" + said);
}

// ---- the browser ----
const PIXEL = Buffer.from("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==", "base64");
let browser;
async function open(size, { maps = true, tiles = true } = {}) {
  const ctx = await browser.newContext({ ...SIZES[size], acceptDownloads: true });
  await ctx.route(u => u.origin !== base, r => {
    const u = new URL(r.request().url()), m = u.host === "unpkg.com" && u.pathname.match(/^\/leaflet@[\d.]+\/(dist\/[\w./-]+)$/);
    if (m && maps) return r.fulfill({ path: path.join(leaflet, m[1]), headers: { "Access-Control-Allow-Origin": "*" } });
    // tiles = false: the answer is not a picture, so every tile fails as it would with no internet
    if (u.host.endsWith("tile.openstreetmap.org")) return tiles ? r.fulfill({ body: PIXEL, contentType: "image/png" })
      : r.fulfill({ body: "no internet", contentType: "text/plain" });
    return r.abort();
  });
  const page = await ctx.newPage();
  page.setDefaultTimeout(10000);
  page.errors = [];
  page.on("pageerror", e => page.errors.push(String(e)));
  page.on("console", m => { if (m.type() === "error" && (maps || !/ERR_FAILED/.test(m.text()))) page.errors.push(m.text()); });
  return page;
}
const noErrors = (page, what) => assert.deepStrictEqual(page.errors.splice(0), [], `script errors: ${what}`);
// Opens a view from scratch and waits until it is drawn.
const READY = { drives: "#drives tr[data-d]", allmap: "#map.leaflet-container" };
async function go(page, view) {
  await page.goto("about:blank");
  await page.goto(`${base}/#${view}`);
  await page.locator(view.includes("/") ? "#dmap.leaflet-container" : READY[view] || `#${view} > :not(.tabq)`).first().waitFor();
  await settled(page);
}
// Two frames on: the phone layout's cell labels are put in on the next frame after a change.
const settled = page => page.evaluate(() => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r))));
// What a person would see as broken: the page scrolls sideways, something is cut off at the right
// edge (inside a box that scrolls or clips by itself is fine), the open tab's button is out of
// sight, a phone cell's label runs into the next cell, or a value was never filled in.
const layout = page => page.evaluate(() => {
  const W = document.documentElement.clientWidth, bad = [];
  if (document.documentElement.scrollWidth > W) bad.push(`the page is ${document.documentElement.scrollWidth} px wide in a ${W} px window`);
  const boxed = e => { for (let p = e.parentElement; p && p !== document.body; p = p.parentElement) if (getComputedStyle(p).overflowX !== "visible") return true; return false; };
  for (const e of document.querySelectorAll("body *")) {
    const r = e.getBoundingClientRect();
    if (r.width && r.height && (r.right > W + 1 || r.left < -1) && !boxed(e)) bad.push(`<${e.tagName.toLowerCase()} id="${e.id}"> spans ${Math.round(r.left)} to ${Math.round(r.right)} of ${W} px: ${e.textContent.trim().slice(0, 40)}`);
  }
  for (const b of document.querySelectorAll("nav button.on, section.on .subnav button.on")) {
    const r = b.getBoundingClientRect(), p = b.parentElement.getBoundingClientRect();
    if (r.left < p.left - 1 || r.right > p.right + 1) bad.push(`the open tab's button is out of sight: ${b.textContent}`);
  }
  for (const c of document.querySelectorAll("section.on .leaf.on table.st td[data-l]")) {
    const s = getComputedStyle(c, "::before"), h = parseFloat(s.height);
    if (s.display !== "none" && h > c.clientHeight + 1) bad.push(`the label "${c.dataset.l}" is ${h} px high in a cell of ${c.clientHeight} px`);
  }
  const odd = document.body.innerText.match(/.{0,30}(\bundefined\b|\bNaN\b|\[object |Invalid Date).{0,30}/g);
  if (odd) bad.push(...odd);
  return bad;
});
async function looksRight(page, size, view) {
  if (SHOTS) await page.screenshot({ path: path.join(SHOTS, `${size}-${view.replace(/\W/g, "-")}.png`), fullPage: true });
  assert.deepStrictEqual(await layout(page), [], `layout: ${view} (${size})`);
  noErrors(page, `${view} (${size})`);
}
const text = (page, sel) => page.locator(sel).innerText();
const has = (page, sel, what) => page.locator(sel).filter({ hasText: what }).first().waitFor();
const answerNext = (page, reply) => page.once("dialog", d => reply === undefined ? d.accept() : d.accept(reply));

// ---- the checks ----
async function views(size) {
  const page = await open(size);
  for (const view of VIEWS) {
    await go(page, view);
    await looksRight(page, size, view);
  }
  // the long parts that open on a tap
  await go(page, "drives/3");
  await page.locator("#dt tr[data-i]").first().click();
  await page.locator("#dt tr.detail svg").waitFor();
  const graph = await page.locator("#dt tr.detail svg").boundingBox();
  assert(graph.x + graph.width <= SIZES[size].viewport.width, `an alert's signal graph is cut off (${size})`);
  await page.locator("#dt tr[data-id]").first().click();
  await page.locator("#dt table.heard").waitFor();
  await page.locator("#seenload").click();
  await page.locator("#seenlist table").waitFor();
  await settled(page);
  await looksRight(page, size, "drives/3 opened");
  await page.context().close();
}

async function controls(size) {
  const page = await open(size);
  await go(page, "home");
  // every tab, then every view in it
  for (const tab of await page.locator("#nav button").all()) {
    await tab.click();
    const id = await tab.getAttribute("data-t");
    await page.locator(`#t-${id}.on .leaf.on > :not(.tabq)`).first().waitFor();
    for (const sub of await page.locator(`#t-${id} .subnav button`).all()) {
      await sub.click();
      await page.locator(`#${await sub.getAttribute("data-v")}.on > :not(.tabq)`).first().waitFor();
    }
  }
  noErrors(page, `tabs (${size})`);
  // the drive list: one car, search, open a drive, back
  await go(page, "drives");
  const rows = page.locator("#drives tr[data-d]:visible");
  assert.strictEqual(await rows.count(), 4);
  await page.locator("#carf").selectOption({ label: "Beta" });
  assert.deepStrictEqual(await rows.locator("b").allInnerTexts(), ["Beta 4"]);
  await page.locator("#carf").selectOption("");
  await page.locator("#gq").fill("10:02");
  assert.deepStrictEqual(await rows.locator("b").allInnerTexts(), ["Car 1 3"]);
  await page.locator("#gq").fill("");
  assert.strictEqual(await rows.count(), 4);
  if (size === "desktop") {      // the column headers are not shown on a phone
    await page.locator("#drives th", { hasText: "Drive" }).click();
    assert.deepStrictEqual(await rows.locator("b").allInnerTexts(), ["Car 1 1", "Car 1 2", "Car 1 3", "Beta 4"]);
  }
  await page.locator("#seenq").fill("Depot");
  await page.locator("#seengo").click();
  await has(page, "#seenres", "4 stays");
  await rows.filter({ hasText: "Car 1 2" }).click();
  await has(page, "#drives .card", "Car 1 drive 2");
  await page.locator("#dmap path.leaflet-interactive").first().waitFor();
  await page.locator("#drives a", { hasText: "Car 1 drive 3" }).click();
  await has(page, "#drives .card", "Car 1 drive 3");
  await page.locator("#drives a", { hasText: "all drives" }).click();
  await rows.first().waitFor();
  // the signature finder's own filter and backtest
  await go(page, "finder");
  await page.locator("#fb [data-bt]").first().click();
  await has(page, "#btout", "Police sightings heard at: 4 of 4");
  await page.locator("#gq").fill("no such signature");
  await has(page, "#fb", "Nothing yet");
  noErrors(page, `lists (${size})`);
  await page.context().close();
}

// What changes something on the receiver: run once, at the phone's size (where the buttons are hardest to reach).
async function changes() {
  const page = await open("phone");
  // a mark: open it, correct it, add a note
  await go(page, "marks");
  const mark = page.locator("#mt tr[data-id]").filter({ hasText: "Car 1 drive 3 · 2" });
  await mark.click();
  await page.locator("#mt .fixtext").fill("parked truck");
  await page.locator("#mt [data-fix=UNSURE]").click();
  await mark.filter({ hasText: "Unsure" }).waitFor();
  await mark.click();
  await has(page, "#mt .fix", "note: parked truck");
  // the router that is always there: quiet it, then not
  await go(page, "fixed");
  await page.locator("#fxb [data-add]").click();
  await has(page, "#fxq", ROUTER);
  await page.locator("#fxq [data-rm]").click();
  await has(page, "#fxq", "Empty.");
  // a car's name
  await go(page, "board");
  await page.locator("tr[data-car=beta] .cn").fill("Blue van");
  await page.locator("tr[data-car=beta] [data-carsave]").click();
  await has(page, "tr[data-car=beta]", "saved");
  await go(page, "drives");
  await has(page, "#drives tr[data-d]", "Blue van 4");
  // the board's lists: clear the crashes, look at them, bring them back, clear everything
  await go(page, "board");
  const card = name => page.locator("#board .card").filter({ has: page.locator("b:first-child", { hasText: new RegExp(`^${name}$`) }) });
  const crashes = card("Crashes and power dips"), summary = card("Summary"), crash = crashes.locator("td", { hasText: "CRASH" });
  await summary.filter({ hasText: "1 crash in the last week" }).waitFor();
  await crashes.locator("[data-clear]").click();
  await crashes.filter({ hasText: "Nothing new since you cleared this list." }).waitFor();
  assert(!(await summary.innerText()).includes("crash in the last week"), "a cleared crash still counts as a problem");
  await crashes.locator("[data-showcleared]").click();
  await crash.waitFor();
  await crashes.locator("[data-restore]").click();
  await summary.filter({ hasText: "1 crash in the last week" }).waitFor();
  // a crash that arrives while the page is open is not cleared unseen
  await upload("resets", 3, "CRASH drive=3 uptime=99s reason=LATER\n");
  await summary.locator("[data-clear]").click();
  await crash.filter({ hasText: "LATER" }).waitFor();
  assert.strictEqual(await crash.count(), 1, "only the crash that came in later is listed");
  for (const name of ["Arrivals home", "Home Wi-Fi log", "Capture health"]) await card(name).filter({ hasText: "Nothing new since" }).waitFor();
  await crashes.locator("[data-clear]").click();
  await summary.filter({ hasText: "no new crashes" }).waitFor();
  await settled(page);
  await looksRight(page, "phone", "board cleared");
  await go(page, "home");
  await has(page, "#home .need", "no new crashes");
  // export: refused with nothing picked, then a file
  await go(page, "export");
  const refused = page.waitForEvent("dialog").then(d => d.accept().then(() => d.message()));
  await page.locator("#xgo").click();
  assert.strictEqual(await refused, "Pick at least one drive.");
  await page.locator("#xall").check();
  const file = page.waitForEvent("download");
  await page.locator("#xgo").click();
  assert(fs.readFileSync(await (await file).path(), "utf8").includes(CAM), "the export lacks the marked device");
  // delete a drive: not with another number, then with its own
  await go(page, "drives/1");
  page.once("dialog", d => { d.accept("9"); answerNext(page); });
  await page.locator("#deldrive").click();
  assert((await text(page, "#drives")).includes("Car 1 drive 1"));
  page.once("dialog", d => { d.accept("1"); answerNext(page); });
  await page.locator("#deldrive").click();
  await page.locator("#drives tr[data-d]").first().waitFor();
  assert.strictEqual(await page.locator("#drives tr[data-d='1']").count(), 0, "drive 1 is still listed");
  noErrors(page, "changes");
  await page.context().close();
}

// Uploads that come in while the page is open (#40, #43, #46).
async function newUploads() {
  const page = await open("phone"), tab = t => page.locator(`#nav [data-t=${t}]`).click();
  await go(page, "drives");
  await tab("marks");
  await page.locator("#mt tr[data-id]").first().click();
  await page.locator("#mt .fixtext").fill("half a note");
  await uploadDrive(5);
  // a link to it finds it, though the list on this page is older
  await page.evaluate(() => { location.hash = "#drives/5"; });
  await has(page, "#drives .card", "Car 1 drive 5");
  await tab("home");
  await has(page, "#home .need", "1 new drive");
  // Marks keeps the note being typed; with it gone, the next look at Home brings the new marks in
  await page.locator("#home .stats").waitFor();
  await tab("marks");
  assert.strictEqual(await page.locator("#mt .fixtext").inputValue(), "half a note");
  await page.locator("#mt .fixtext").fill("");
  await uploadDrive(6);
  await page.locator("#drives").evaluate(() => { delete loaded.home; });
  await tab("home");
  await has(page, "#home .need", "Car 1 6");
  await page.locator("#home a[href='#marks']").click();
  await has(page, "#mt tr[data-id]", "Car 1 drive 6");
  await tab("home");
  await page.locator("#home a[href='#drives']").first().click();
  await has(page, "#drives tr[data-d]", "Car 1 6");
  // another car's first upload: named after a refresh, not "car 3" or 2000001
  await uploadDrive(1, "gamma");
  await page.locator("#refresh").click();
  await has(page, "#drives tr[data-d]", "Gamma 1");
  noErrors(page, "new uploads");
  await page.context().close();
}

async function withoutMaps() {
  const page = await open("phone", { maps: false });
  await page.goto(`${base}/#drives/3`);
  await has(page, "#drives", "Map not available");
  await page.locator("#dt tr[data-id]").first().click();
  await page.locator("#dt table.heard").waitFor();
  await page.goto(`${base}/#allmap`);
  await has(page, "#allmap", "Map not available");
  noErrors(page, "without the map library");
  await page.context().close();
}

// Tiles that never arrive (no internet): the map says so in its place instead of an empty box,
// and the markers and lines still work (#6).
async function tilesMissing() {
  const page = await open("phone", { tiles: false });
  await go(page, "allmap");
  await page.locator("#map.leaflet-container").waitFor();                    // the map itself is still there
  await has(page, "#allmap", "Map images did not load");                     // ... and it says so beside the legend
  await page.locator("#map path.leaflet-interactive").first().waitFor();     // markers still drawn
  await go(page, "drives/3");
  await page.locator("#dmap.leaflet-container").waitFor();
  await has(page, "#drives", "Map images did not load");
  await page.locator("#dmap path.leaflet-interactive").first().waitFor();
  page.errors = page.errors.filter(e => !/tile\.openstreetmap|ERR_FAILED/.test(e));   // the tiles' own failures are the point
  // ... until some do: one lost tile among them is nothing to report
  assert.strictEqual(await page.evaluate(() => { const m = document.createElement("div"); m.style.cssText = "width:9px;height:9px"; document.body.append(m);
    const l = document.createElement("div"); l.id = "lgt"; document.body.append(l); const t = osmTiles(L.map(m), "#lgt"), n = () => l.querySelectorAll(".notiles").length;
    t.fire("tileerror"); t.fire("tileerror"); const a = n(); t.fire("tileload"); const b = n(); t.fire("tileerror"); return [a, b, n()].join(); }), "1,0,0");
  noErrors(page, "tiles missing");
  await page.context().close();
}

// Search finds the words on the screen (a car's name, a kind's word, a tier's word), the search box
// clears when a drive opens, and the new-marks notice survives opening Drives (#2, #5).
async function searchAndSeen() {
  await uploadDrive(63, "accord");                     // another car's drive 63, shown "Accord 63"
  const page = await open("phone"), tab = t => page.locator(`#nav [data-t=${t}]`).click();
  const subview = async v => { const t = { journal: "analysis", finder: "analysis" }[v] || v;
    await page.locator(`#nav [data-t=${t}]`).click();
    if (v !== t) await page.locator(`#t-${t} .subnav [data-v=${v}]`).click(); };
  const indexed = async (d, mark) => {   // the upload is indexed before the page looks (ingestion is in the background)
    for (let i = 0; i < 150; i++) {
      const [ds, ms] = await Promise.all([fetch(`${base}/api/drives`).then(r => r.json()), fetch(`${base}/api/marks`).then(r => r.json())]);
      if (ds.some(x => x.drive === d) && (!mark || ms.some(m => m.drive === d))) return;
      await new Promise(r => setTimeout(r, 100));
    }
    throw new Error(`drive ${d} never showed up in api/drives${mark ? " or api/marks" : ""}`);
  };
  await indexed(3000063, true);                        // the upload is indexed before the page looks
  await go(page, "home");                              // first look: the marks already here count as seen
  await page.locator("#home .stats").waitFor();
  await tab("drives");                                 // ... and the drives list marks the drives seen
  await has(page, "#drives tr[data-d]", "Accord 63");
  await uploadDrive(7);
  await indexed(7, true);
  await page.evaluate(() => { delete loaded.home; });
  await tab("home");
  await has(page, "#home .need", "1 new drive");
  await has(page, "#home .need", "2 new marks");       // each upload presses two marks: one confirmed, one "nothing there"
  await page.evaluate(() => { delete loaded.home; delete loaded.drives; DRV = null; });   // as a refresh would
  await tab("drives");                                 // opening the list marks the drives seen...
  await has(page, "#drives tr[data-d]", "Accord 63");
  await page.evaluate(() => document.querySelector("#home .card").setAttribute("data-old", "1"));
  await page.evaluate(() => { delete loaded.home; });
  await tab("home");
  await page.waitForFunction(() => !document.querySelector("#home .card[data-old]"));   // the drawn-again Home, not the one still on screen
  await has(page, "#home .need", "2 new marks");       // ...but not the marks: the notice stays
  assert.strictEqual(await page.locator("#home .need").filter({ hasText: "new drive" }).count(), 0,
    "the new-drive notice should be gone once the drives were opened");
  // the search box finds what is on screen, in the lists that kept their own filter
  await subview("journal");
  await page.locator("#gq").fill("accord");
  await has(page, "#jt tr", "Accord drive 63");
  await page.locator("#gq").fill("police");
  await has(page, "#jt tr", "Axon Body Cam");          // the row's word for a HIGH alert
  await page.locator("#gq").fill("");
  await tab("marks");
  await page.locator("#gq").fill("accord");
  await has(page, "#mt tr", "Accord drive 63");
  await page.locator("#gq").fill("");
  await subview("finder");
  await page.locator("#gq").fill("accord");
  await has(page, "#fb tr", "Accord 63");
  await page.locator("#gq").fill("");
  // and a search typed for the drives list does not follow into a drive
  await tab("drives");
  await page.locator("#gq").fill("accord");
  await page.locator("#drives tr[data-d]").filter({ hasText: "Accord" }).first().click();
  await has(page, "#drives .card", "Accord drive 63");
  assert.strictEqual(await page.locator("#gq").inputValue(), "", "the search box should clear when a drive opens");
  noErrors(page, "search and seen");
  await page.context().close();
}

(async () => {
  const data = fs.mkdtempSync(path.join(os.tmpdir(), "airwatch-page-"));
  let failed = 0;
  try {
    if (SHOTS) fs.mkdirSync(SHOTS, { recursive: true });
    await startReceiver(data);
    await sampleData();
    browser = await chromium.launch();
    for (const [name, check] of [["views fit, phone", () => views("phone")], ["views fit, desktop", () => views("desktop")],
                                 ["controls, phone", () => controls("phone")], ["controls, desktop", () => controls("desktop")],
                                 ["changes are saved", changes], ["uploads while the page is open", newUploads],
                                 ["search and seen", searchAndSeen],
                                 ["no map library", withoutMaps],
                                 ["tiles missing", tilesMissing]]) {
      try { await check(); console.log("ok    " + name); }
      catch (e) { failed++; console.error(`FAIL  ${name}\n${e.stack}`); }
    }
  } finally {
    if (browser) await browser.close();
    if (receiver && receiver.exitCode === null) { const gone = new Promise(r => receiver.once("exit", r)); receiver.kill(); await gone; }
    fs.rmSync(data, { recursive: true, force: true });
  }
  if (failed) { console.error(`${failed} failed`); process.exitCode = 1; }
  else console.log("review page: works in a browser, phone and desktop");
})().catch(e => { console.error(e); process.exitCode = 1; });
