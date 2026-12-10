// SPDX-License-Identifier: Apache-2.0
// Exercise the real page handlers without a browser or any network/hardware.
"use strict";
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("node:fs");
const vm = require("node:vm");
const path = require("node:path");
const near = (a, b) => assert.ok(Math.abs(a - b) < 1e-8, `${a} != ${b}`);
function page() {
  const elements = new Map(), timers = [], windowEvents = new Map();
  let clockMs = 100_000;
  const element = (id = "") => ({ id, value: id === "demo-label" ? "person" : id === "calib-distance" ? "1.0" : "",
    style: {}, checked: false, disabled: false, textContent: "", innerHTML: "", children: [],
    scrollTop: 0, scrollHeight: 200, clientHeight: 200, dataset: {},
    classList: { add() {}, remove() {}, toggle() {} },
    addEventListener() {}, animate() {}, setPointerCapture() {},
    appendChild(child) { this.children.push(child); },
  });
  const get = (id) => { if (!elements.has(id)) elements.set(id, element(id)); return elements.get(id); };
  const ctx = vm.createContext({ console, URLSearchParams, Math: Object.assign(Object.create(Math), { random: () => .5 }),
    performance: { now: () => clockMs }, location: { protocol: "file:", search: "" },
    localStorage: { values: {}, getItem(k) { return this.values[k] ?? null; }, setItem(k, v) { this.values[k] = v; } },
    setTimeout(f) { timers.push(f); }, requestAnimationFrame() {},
    matchMedia: () => ({ addEventListener() {} }), getComputedStyle: () => ({ getPropertyValue: () => "#000000" }),
    document: { getElementById: get, createElement: () => element(), createTextNode: (text) => ({ textContent: text }),
      querySelectorAll: () => [], addEventListener() {}, documentElement: {} },
    window: { addEventListener(name, handler) { windowEvents.set(name, handler); }, devicePixelRatio: 1 },
  });
  const root = path.join(__dirname, "..");
  vm.runInContext(fs.readFileSync(path.join(root, "calibration.js"), "utf8"), ctx);
  const html = fs.readFileSync(path.join(root, "index.html"), "utf8");
  vm.runInContext(html.match(/<script>([\s\S]*?)<\/script>/)[1], ctx);
  const run = (s) => vm.runInContext(s, ctx);
  function detection(label, width, extras = {}) {
    ctx.result = { ok: true, payload: { units: "fraction", objects: [{ label, score: 90, x: .5, y: .5, w: width, h: .5, ...extras }] } };
    run('onDetect("box3", result, 100)');
  }
  return { run, get, detection, timers, windowEvents, advance(ms) { clockMs += ms; } };
}

test("live class switching uses its own scale immediately, without blending face and body positions", () => {
  const p = page(); p.run('setMode("live", true)');
  for (const [label, distance] of [["person", 2], ["Face", 1.25], ["human", 3]]) {
    const width = p.run(`BoxCalibration.defaultK(${JSON.stringify(label)}) / ${distance}`);
    p.detection(label, width);
    near(p.run("S.meas.d"), distance);
    near(p.run("S.est.y"), distance);
    assert.equal(p.get("calib").disabled, false);
    assert.match(p.get("calib-status").textContent.toLowerCase(), new RegExp(label.toLowerCase()));
  }
});

test("live calibration and reset update only the detected label and discard old-scale estimates", () => {
  const p = page(); p.run('setMode("live", true)'); p.detection("person", .2);
  p.get("calib-distance").value = "2.5"; p.get("calib").onclick();
  assert.equal(p.run("S.est"), null);
  p.detection("person", .2); near(p.run("S.meas.d"), 2.5);
  p.detection("face", .1);
  p.get("calib-distance").value = "1.2"; p.get("calib").onclick();
  p.detection("Face", .1); near(p.run("S.meas.d"), 1.2);
  p.get("calib-reset").onclick();
  p.detection("person", .2); near(p.run("S.meas.d"), 2.5);
  assert.equal(p.run('calibration.calibrated("face")'), false);
});

test("malformed, unsupported and clipped detections cannot calibrate", () => {
  const p = page(); p.run('setMode("live", true)');
  p.detection("dog", .2); assert.equal(p.run("S.bestBox"), null);
  assert.equal(p.get("calib").disabled, true);
  p.detection("person", .4, { x: .1 }); assert.equal(p.get("calib").disabled, true);
  p.detection("person", .3);
  p.get("calib-distance").value = "NaN"; p.get("calib-distance").oninput();
  assert.equal(p.get("calib").disabled, true);
  p.get("calib").onclick(); assert.equal(p.run('calibration.calibrated("person")'), false);
});

test("all three demo labels preserve the dragged distance despite saved live calibration", () => {
  const p = page();
  p.run('calibration.calibrate("person", .8, 3); S.truth = { x: 0, y: 2 }');
  for (const label of ["person", "face", "human"]) {
    p.get("demo-label").value = label; p.get("demo-label").onchange();
    p.run("demoTimer = 1; demoCamera(1, now())");
    p.timers.pop()();
    near(p.run("S.meas.d"), 2);
    assert.equal(p.run("S.meas.label"), label);
    assert.equal(p.get("calib").disabled, true);
  }
});

test("a delayed demo frame is ignored after changing box type", () => {
  const p = page(); p.run("demoTimer = 1; demoCamera(1, now())");
  const stale = p.timers.pop();
  p.get("demo-label").value = "face"; p.get("demo-label").onchange(); stale();
  assert.equal(p.run("S.bestBox"), null);
});


test("expired detections disable calibration even if their old box remains on screen", () => {
  const p = page(); p.run('setMode("live", true)'); p.detection("human", .3);
  assert.equal(p.get("calib").disabled, false);
  p.advance(1500); p.run("renderCalibration()");
  assert.equal(p.get("calib").disabled, true);
  p.get("calib").onclick();
  assert.equal(p.run('calibration.calibrated("human")'), false);
});

test("editing calibration controls does not steer the car or suppress field keys", () => {
  const p = page(); p.run('setDrive("remote")');
  const keydown = p.windowEvents.get("keydown"), keyup = p.windowEvents.get("keyup");
  for (const code of ["ArrowUp", "ArrowDown", "KeyW", "Space"]) {
    keydown({ code, target: { closest: () => p.get("calib-distance") },
      preventDefault() { assert.fail("Form controls must keep their normal keyboard behavior"); } });
    assert.equal(p.run("R.keys.size"), 0);
  }
  keydown({ code: "ArrowUp", target: { closest: () => null }, preventDefault() {} });
  assert.equal(p.run('R.keys.has("up")'), true);
  // Releasing over a control must still clear a key pressed outside it.
  keyup({ code: "ArrowUp", target: p.get("calib-distance") });
  assert.equal(p.run("R.keys.size"), 0);
});
