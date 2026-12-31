// Draws the review page (static/index.html) for a receiver with two cars and
// made-up answers, and checks that no internal drive number (the car's index x
// 1,000,000 + its own number) is shown: the Drives list calls it "Beta 4".
// No browser: a stub page that keeps what the script would have shown.
// Run by test_smoke.py (when node is installed).
const fs = require("fs"), path = require("path"), vm = require("vm"), assert = require("assert");
const html = fs.readFileSync(path.join(__dirname, "static", "index.html"), "utf8");
const script = [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)].map(m => m[1]).join("\n");

const shown = [], els = new Map(), listeners = {};
function el(name) {
  if (els.has(name)) return els.get(name);
  const e = {
    value: "", checked: true, style: {}, dataset: {}, rows: [], tBodies: [],
    classList: { add() {}, remove() {}, toggle() {}, contains: () => false },
    set innerHTML(v) { this._h = v; shown.push(v); }, get innerHTML() { return this._h || ""; },
    set outerHTML(v) { shown.push(v); },
    querySelector: s => el(name + " " + s), querySelectorAll: () => [],
    addEventListener() {}, insertAdjacentHTML: (_, v) => shown.push(v), dispatchEvent() {},
  };
  els.set(name, e);
  return e;
}

const A = 4, B = 1000004, B2 = 1000003;      // one car's drive 4, the other's 4 and 3
const cars = [{ key: "", index: 0, label: "Alpha", name: "Alpha", first_drive: 1 },
              { key: "beta", index: 1, label: "Beta", name: "Beta", first_drive: 1000001 }];
const at = "2026-12-01T12:00:00Z", mac = "00:0B:A5:00:00:01";
const answers = {
  "api/cars": cars,
  "api/summary": { by_kind: {}, files: 1, drives: 3 },
  "api/firmware": { cars },
  "api/drops": [], "api/channels": [], "api/fixed": [], "api/quiet": [], "api/marks": [],
  "api/resets": [{ uploaded: at, line: `CRASH drive=${B} uptime=5s` }],
  "api/homelog": [{ uploaded: at, line: `drive=${B2} up=40s joining` }],
  "api/drives": [{ drive: B, first: at, last: at }, { drive: B2, first: at, last: at }, { drive: A, first: at, last: at }],
  "api/arrivals": [{ at, drive: B }, { at, drive: null }],
  "api/finder": { candidates: [], baseline_snapshots: 0, police_snapshots: 0 },
  "api/autoquiet": { auto: [], keep: [], sites: [], units: [], forgotten: [],
                     spots: [{ days: [`drive ${B}`, "2026-12-02"], presses: 2, drives: [B] }] },
  "api/moves": [{ mac, radio: "Wi-Fi", places: 3, hint: true, drives: [A, B2, B], with_you: [{ drive: B, km: 2 }], last: at }],
  "api/fleet": [],
};

const ctx = {
  console, setTimeout, requestAnimationFrame: f => f(), URL, URLSearchParams,
  document: { querySelector: el, querySelectorAll: () => [], getElementById: id => el("#" + id), createElement: t => el("new " + t),
              addEventListener: (t, f) => (listeners[t] = listeners[t] || []).push(f), body: el("body") },
  window: { addEventListener() {} }, navigator: {},
  location: { hash: "#none", reload() {} }, history: { replaceState() {} },
  localStorage: { getItem: k => k === "aw_seen_map" ? '{"0":3,"1":1000002}' : null, setItem() {} },
  MutationObserver: class { observe() {} },
  fetch: async u => {
    const k = u.split("?")[0];
    return { ok: true, status: 200, json: async () => answers[k] ?? [] };
  },
};
vm.createContext(ctx);
vm.runInContext(script + "\n;globalThis.page={LOADERS,spotTag,summaryLine,get};", ctx);

// What a person reads: tags (and their attributes: links and data-v carry the internal number) taken out.
const text = h => h.replace(/<[^>]*>/g, " ").replace(/\s+/g, " ");

(async () => {
  await new Promise(r => setTimeout(r, 20));      // api/cars, then the first route
  const bad = [];
  const look = (what, h) => {
    const found = text(h).match(/.{0,40}\b100000\d\b.{0,20}/g);
    if (found) bad.push(`${what}: ${found.join(" | ")}`);
  };
  for (const view of ["home", "board", "fixed"]) {
    shown.length = 0;
    await ctx.page.LOADERS[view]();
    look(view, shown.join(" "));
  }
  look("a mark's heard table, moves", ctx.page.spotTag({ moves: true, drive: B2, m: 3400 }));
  look("an alert's summary", ctx.page.summaryLine({ summary: { where: "moves", equipment: "x", evidence: "y", strength: "possible",
    where_note: `heard in 3 places, went 1.2 mi with you on drive ${B}` } }));
  assert.deepStrictEqual(bad, [], "internal drive numbers on the page:\n" + bad.join("\n"));
  // Drives and Marks were opened, then a drive and a mark upload: Home announces them, so the
  // lists it links to must have them too.
  const run = code => vm.runInContext(code, ctx);
  await run("loaded.drives=false;DRV=null;driveView()");
  await run("loaded.marks=true;LOADERS.marks()");
  await run("LOADERS.home()");
  assert.strictEqual(run("loaded.marks"), true, "Marks is not redrawn when nothing is new");
  answers["api/drives"] = [{ drive: 9, first: at, last: at }, ...answers["api/drives"]];
  answers["api/marks"] = [{ drive: 9, mark: 1, kind: "hit", time: at, alerting: "none" }];
  const all = ctx.document.querySelectorAll;
  ctx.document.querySelectorAll = s => s === "#marks .fixtext" ? [{ value: "half a note" }] : [];
  await run("LOADERS.home()");
  assert.strictEqual(run("loaded.marks"), true, "a note being typed in Marks is not drawn over");
  ctx.document.querySelectorAll = all;
  await run("LOADERS.home()");
  assert.strictEqual(run("loaded.marks"), undefined, "Marks is to be asked for again");
  shown.length = 0;
  await run("driveView()");
  assert(shown.join(" ").includes('data-d="9"'), "Drives list lacks the drive Home announced");
  // (4) A request that fails says what the server answered, not just the address and the status
  const realFetch = ctx.fetch;
  ctx.fetch = async u => u.split("?")[0] === "api/quiet"
    ? { ok: false, status: 400, text: async () => "need drive and mark (whole numbers)" } : realFetch(u);
  const said = await run('page.get("api/quiet").then(() => "no error", e => e.message)');
  assert.strictEqual(said, "need drive and mark (whole numbers)", "get() must show the server's error text");
  // (3) One part of Home failing must not blank the page: the rest stays, the failed part is named
  ctx.fetch = async u => u.split("?")[0] === "api/arrivals"
    ? { ok: false, status: 500, text: async () => "board busy" } : realFetch(u);
  shown.length = 0;
  await run("LOADERS.home()");
  const home = shown.join(" ");
  assert(home.includes("Could not load: arrivals"), "Home does not name the part that failed");
  assert(home.includes("<span>drives</span>"), "Home lost the parts that loaded");
  // ... whichever part it is, and it never says "all good" about what it could not ask
  for (const [bad, name] of [["api/summary", "totals"], ["api/firmware", "firmware"], ["api/drops", "capture health"], ["api/resets", "crashes"],
    ["api/homelog", "home Wi-Fi log"], ["api/drives", "drives"], ["api/marks", "marks"], ["api/fixed", "stationary routers"], ["api/quiet", "quiet list"],
    ["api/autoquiet", "automatic quieting"], ["api/finder", "signature finder"], ["api/arrivals", "arrivals"]]) {
    ctx.fetch = async u => u.split("?")[0] === bad ? { ok: false, status: 500, text: async () => "" } : realFetch(u);
    shown.length = 0;
    await run("LOADERS.home()");
    assert(shown.join(" ").includes("Could not load: " + name + "."), bad + ": not named");
    if (["firmware", "drops", "resets", "homelog", "arrivals"].some(x => bad === "api/" + x))
      assert(!shown.join(" ").includes("all good"), bad + ": 'all good' without having asked");
  }
  // when every part fails, Home fails as before (show() says so)
  ctx.fetch = async () => ({ ok: false, status: 500, text: async () => "down" });
  let threw = null;
  try { await run("LOADERS.home()"); } catch (e) { threw = e; }
  assert(threw, "Home should fail when every part fails");
  ctx.fetch = realFetch;
  // (7b) the builder checks in every 30 minutes: three hours without one is a builder that has stopped
  const staleAt = new Date(Date.now() - 3.5 * 3600e3).toISOString(), freshAt = new Date(Date.now() - 1000).toISOString();
  const bp = fw => run(`boardProblems(${JSON.stringify(fw)},[],[],[],[]).map(p=>p.html).join(" ")`);
  assert(bp({ builder: { at: staleAt, result: "up to date" } }).includes("builder has stopped"),
    "a builder that has not checked in for 3.5 hours is not named as stopped");
  assert(!bp({ builder: { at: freshAt, result: "up to date" } }).includes("builder has stopped"),
    "a builder that checked in a second ago is named as stopped");
  assert(!bp({ builder: { at: staleAt, result: "failed", error: "boom" } }).includes("builder has stopped"),
    "a builder that already shows its error is named as stopped too");
  assert(!bp({}).includes("builder has stopped"), "no builder at all is named as stopped (the page says so itself)");
  // (8) an upload whose compressed form arrived damaged is named on the Board (and Home), from the
  // raw copies kept on disk — api/summary's "damaged", not anything the index remembers
  const dmg = sm => run(`boardProblems({},[],[],[],[],${JSON.stringify(sm)}).map(p=>p.html).join(" ")`);
  assert(dmg({ damaged: ["030415_drive8_samples.log"] }).includes("partly damaged"),
    "a damaged upload is not named");
  assert(!dmg({ damaged: [] }).includes("partly damaged"), "an empty damaged list is named");
  assert(!dmg({}).includes("partly damaged"), "no damaged list at all is named");
  answers["api/summary"] = { by_kind: {}, files: 1, drives: 3, damaged: ["030415_drive8_samples.log"] };
  shown.length = 0;
  await ctx.page.LOADERS.board();
  assert(shown.join(" ").includes("partly damaged"), "Board does not show the damaged upload");
  answers["api/summary"] = { by_kind: {}, files: 1, drives: 3 };
  // (11) Analysis > Silenced at a press: devices heard but kept quiet at a police press,
  // by car name, escaped, with the reason
  answers["api/silenced"] = [
    { mac: "00:30:44:55:66:77", drive: B, time: at, tier: "IGNORED_FLEET", label: "HenricoFire", ssid: "HenricoFire", vendor: "unknown", why: "a fleet network the board silences" },
    { mac: "00:30:44:11:22:33", drive: A, time: at, mark: 2, tier: "QUIET", label: "<img src=x onerror=alert(1)>", vendor: "(random)", why: "on the quiet list" }];
  shown.length = 0;
  await ctx.page.LOADERS.silenced();
  const sil = shown.join(" ");
  assert(sil.includes("Silenced while you pressed police"), "the Silenced-at-a-press view is not shown");
  assert(sil.includes("00:30:44:11:22:33") && sil.includes("on the quiet list"), "the silenced device and its reason are not shown");
  assert(sil.includes(">Beta drive 4</a>"), "the second car's drive is not shown by its car name");
  assert(sil.includes("press 2"), "the press is not named");
  assert(!sil.includes("<img src=x") && sil.includes("&lt;img"), "a device label is shown as HTML instead of text");
  answers["api/silenced"] = [];
  shown.length = 0;
  await ctx.page.LOADERS.silenced();
  assert(shown.join(" ").includes("Nothing was held back"), "the empty state is not shown");
  // (9) "Time to alert" renamed: the page says how long after its first recorded frame a device alerted
  assert(!/time to alert/i.test(html), "the page still says 'Time to alert'");
  assert(/how long after its first recorded frame/i.test(html), "the page does not say what the time is measured from");
  console.log("review page, two cars: drives shown by car and own number");
})().catch(e => { console.error(e.message); process.exit(1); });
