// SPDX-License-Identifier: Apache-2.0
// Shared by the standalone page and Node tests; no network or DOM dependencies.
(function (root, factory) {
  const api = factory();
  if (typeof module === "object" && module.exports) module.exports = api;
  else root.BoxCalibration = api;
})(typeof globalThis !== "undefined" ? globalThis : this, function () {
  "use strict";
  const STORAGE_KEY = "followBoxCalibration.v2";
  // Starting estimates only. Pose, clothing and a model's box convention vary;
  // measure a known distance to calibrate each class on the installed model.
  const PROFILES = Object.freeze({
    face: Object.freeze({ title: "Face", width: 0.15, aspect: 1.6 }),
    person: Object.freeze({ title: "Person", width: 0.45, aspect: 5.0 }),
    human: Object.freeze({ title: "Human", width: 0.45, aspect: 5.0 }),
  });
  function labelOf(label) {
    if (typeof label !== "string") return null;
    const key = label.trim().toLowerCase();
    return Object.prototype.hasOwnProperty.call(PROFILES, key) ? key : null;
  }
  const finite = (n) => typeof n === "number" && Number.isFinite(n);
  const validK = (k) => finite(k) && k > 0 && k <= 5;
  function defaultK(label, hfov = 54 * Math.PI / 180) {
    const kind = labelOf(label);
    if (!kind) throw new Error("Expected person, face or human");
    return PROFILES[kind].width / (2 * Math.tan(hfov / 2));
  }
  function validBox(box) {
    return box && [box.x, box.y, box.w, box.h, box.score].every(finite) &&
      box.x >= 0 && box.x <= 1 && box.y >= 0 && box.y <= 1 &&
      box.w > 0 && box.w <= 1 && box.h > 0 && box.h <= 1 && box.score >= 0 && box.score <= 100;
  }
  function fullyVisible(box) {
    return validBox(box) && box.x - box.w / 2 > 0.005 && box.x + box.w / 2 < 0.995 &&
      box.y - box.h / 2 > 0.005 && box.y + box.h / 2 < 0.995;
  }
  function normalizeBoxes(payload, flip = false) {
    if (!payload || !Array.isArray(payload.objects) || !["fraction", "pixels"].includes(payload.units)) return [];
    let width = 1, height = 1;
    if (payload.units === "pixels") {
      // Keep the previous page's 640x480 fallback for older firmware, while
      // honouring an explicit resolution when provided.
      const frame = payload.resolution;
      [width, height] = Array.isArray(frame) && frame.length === 2 ? frame : [640, 480];
      if (![width, height].every((n) => finite(n) && n > 0)) return [];
    }
    return payload.objects.flatMap((o) => {
      if (!o || ![o.x, o.y, o.w, o.h, o.score].every(finite)) return [];
      const x = o.x / width;
      const box = { label: o.label, score: o.score, x: flip ? 1 - x : x,
                    y: o.y / height, w: o.w / width, h: o.h / height };
      return validBox(box) ? [box] : [];
    });
  }
  function selectBest(boxes, minScore = 60) {
    let best = null;
    for (const box of boxes) {
      if (validBox(box) && labelOf(box.label) && box.score >= minScore && (!best || box.score > best.score)) best = box;
    }
    return best;
  }
  class Calibration {
    constructor(storage, hfov = 54 * Math.PI / 180) {
      this.storage = storage;
      this.hfov = hfov;
      this.values = {};
      this.migratedFace = false;
      try {
        const saved = JSON.parse(storage?.getItem(STORAGE_KEY) || "null");
        if (saved?.version === 2) {
          for (const label of Object.keys(PROFILES)) {
            const k = saved.values?.[label];
            if (validK(k)) this.values[label] = k;
          }
          return;
        }
      } catch (_) { /* Missing/corrupt/blocked storage uses defaults. */ }
      try {
        const legacy = storage?.getItem("followK");
        const k = legacy === null || legacy === undefined || !legacy.trim() ? NaN : Number(legacy);
        if (validK(k)) {
          this.values.face = k; // Never apply an old face coefficient to a body.
          this.migratedFace = true;
          this.save();
        }
      } catch (_) { /* Private browsing and disabled storage remain usable. */ }
    }
    coefficient(label, mode = "live") {
      const kind = labelOf(label);
      if (!kind) throw new Error("Expected person, face or human");
      return mode === "demo" ? defaultK(kind, this.hfov) : this.values[kind] ?? defaultK(kind, this.hfov);
    }
    calibrated(label) { return Object.prototype.hasOwnProperty.call(this.values, labelOf(label)); }
    distance(box, mode = "live") {
      if (!validBox(box) || !labelOf(box.label)) return null;
      return this.coefficient(box.label, mode) / box.w;
    }
    calibrate(label, boxWidth, knownDistance) {
      const kind = labelOf(label);
      if (!kind || !finite(boxWidth) || boxWidth <= 0 || boxWidth > 1 ||
          !finite(knownDistance) || knownDistance < 0.25 || knownDistance > 5) {
        throw new Error("Use a valid box and a measured distance from 0.25 to 5 m");
      }
      this.values[kind] = boxWidth * knownDistance;
      return this.save();
    }
    reset(label) {
      const kind = labelOf(label);
      if (!kind) throw new Error("Expected person, face or human");
      delete this.values[kind];
      return this.save();
    }
    save() {
      try {
        if (!this.storage) return false;
        this.storage.setItem(STORAGE_KEY, JSON.stringify({ version: 2, values: this.values }));
        return true;
      } catch (_) { return false; }
    }
  }
  return { PROFILES, STORAGE_KEY, labelOf, defaultK, validBox, fullyVisible, normalizeBoxes, selectBest, Calibration };
});
