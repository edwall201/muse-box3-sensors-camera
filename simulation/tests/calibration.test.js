// SPDX-License-Identifier: Apache-2.0
"use strict";
const test = require("node:test");
const assert = require("node:assert/strict");
const B = require("../calibration.js");
class Storage {
  constructor(values = {}) { this.values = { ...values }; }
  getItem(k) { return this.values[k] ?? null; }
  setItem(k, v) { this.values[k] = v; }
}
const box = (label, w, extra = {}) => ({ label, score: 90, x: .5, y: .5, w, h: .5, ...extra });
const near = (a, b) => assert.ok(Math.abs(a - b) < 1e-10, `${a} != ${b}`);

test("default body boxes and face boxes give the same distance at their physical scale", () => {
  const c = new B.Calibration();
  for (const label of ["person", "face", "human", "Person", "FACE", " Human "]) {
    const k = B.defaultK(label);
    near(c.distance(box(label, k / 2)), 2);
  }
  near(B.defaultK("person"), B.defaultK("human"));
  near(B.defaultK("person") / B.defaultK("face"), 3);
});

test("calibrations remain independent per label, persist, and reset only their label", () => {
  const storage = new Storage(), c = new B.Calibration(storage);
  c.calibrate("person", .2, 2.5);
  c.calibrate("face", .08, 1.5);
  c.calibrate("human", .25, 2);
  const loaded = new B.Calibration(storage);
  near(loaded.distance(box("PERSON", .2)), 2.5);
  near(loaded.distance(box("face", .08)), 1.5);
  near(loaded.distance(box("human", .25)), 2);
  loaded.reset("face");
  const reset = new B.Calibration(storage);
  near(reset.coefficient("face"), B.defaultK("face"));
  near(reset.coefficient("person"), .5);
  near(reset.coefficient("human"), .5);
});

test("old followK migrates to face only, and never resurrects a reset face calibration", () => {
  const storage = new Storage({ followK: "0.25" });
  const c = new B.Calibration(storage);
  near(c.coefficient("face"), .25);
  near(c.coefficient("person"), B.defaultK("person"));
  near(c.coefficient("human"), B.defaultK("human"));
  assert.equal(c.migratedFace, true);
  c.reset("face");
  near(new B.Calibration(storage).coefficient("face"), B.defaultK("face"));
});

test("corrupt, nonfinite and blocked storage are safe and calibration still works in memory", () => {
  for (const followK of ["Infinity", "NaN", "0", "-1", "0.2garbage", "", "99"]) {
    near(new B.Calibration(new Storage({ followK })).coefficient("face"), B.defaultK("face"));
  }
  const broken = new B.Calibration(new Storage({ [B.STORAGE_KEY]: "{bad json" }));
  near(broken.coefficient("person"), B.defaultK("person"));
  const blocked = new B.Calibration({ getItem() { throw Error("blocked"); }, setItem() { throw Error("quota"); } });
  assert.equal(blocked.calibrate("person", .3, 2), false);
  near(blocked.distance(box("person", .3)), 2);
});

test("demo geometry ignores every live calibration", () => {
  const c = new B.Calibration(new Storage());
  for (const label of ["person", "face", "human"]) {
    c.calibrate(label, .7, 3);
    near(c.coefficient(label, "demo"), B.defaultK(label));
    near(c.distance(box(label, B.defaultK(label) / 2), "demo"), 2);
  }
});

test("normalizes and mirrors valid boxes; rejects malformed geometry and unknown dimensions", () => {
  const pixels = { units: "pixels", resolution: [320, 240], objects: [{ label: "person", x: 80, y: 120, w: 64, h: 120, score: 80 }] };
  const normalized = B.normalizeBoxes(pixels, true)[0];
  near(normalized.x, .75); near(normalized.w, .2); near(normalized.h, .5);
  assert.equal(B.normalizeBoxes({ units: "unknown", objects: [box("face", .1)] }).length, 0);
  for (const bad of [null, box("person", 0), box("face", NaN), box("human", .2, { x: Infinity }), box("person", .2, { score: "90" })]) {
    assert.equal(B.normalizeBoxes({ units: "fraction", objects: [bad] }).length, 0);
  }
});

test("only supported labels can win selection; low score and clipped calibration boxes are rejected", () => {
  const face = box("FACE", .1, { score: 70 });
  assert.equal(B.selectBest([box("dog", .4, { score: 99 }), face, box("person", .4, { score: 59 })]), face);
  assert.equal(B.selectBest([box("__proto__", .4), box("dog", .4)]), null);
  assert.equal(B.fullyVisible(box("person", .4)), true);
  assert.equal(B.fullyVisible(box("person", .4, { x: .1 })), false);
  assert.equal(B.fullyVisible(box("person", .4, { h: 1 })), false);
  const c = new B.Calibration();
  for (const d of [0, -.5, NaN, Infinity, 5.01]) assert.throws(() => c.calibrate("person", .3, d));
  assert.throws(() => c.calibrate("dog", .3, 2));
  assert.throws(() => c.calibrate("face", 0, 2));
  assert.equal(c.distance(box("dog", .2)), null);
});
