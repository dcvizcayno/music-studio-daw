#!/usr/bin/env node
// WCAG 2.2 contrast check for every compiled look in src/app/Theme.cpp
// plus checked-in JSON theme fixtures under resources/themes/examples/ (and any CLI-supplied JSON files).
// Usage: node tools/design/contrast.mjs [path/to/Theme.cpp] [extra.mrtheme.json ...]
// Exit code 1 when a required pair falls below its minimum.
import { existsSync, readdirSync, readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import path from "node:path";

const here = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(here, "../..");
const args = process.argv.slice(2);
const themePath = args[0] && !args[0].endsWith(".json") ? args[0] : path.resolve(repoRoot, "src/app/Theme.cpp");
const extraJsonPaths = args.filter((a) => a.endsWith(".json"));
const src = readFileSync(themePath, "utf8");

// Pairs: [foreground, background, minimum ratio, why]
const PAIRS = [
  ["text", "canvas", 4.5, "body text"],
  ["text", "panel", 4.5, "body text"],
  ["text", "control", 4.5, "button labels"],
  ["text", "controlHover", 4.5, "menu bar item under the pointer"],
  ["text", "controlDown", 4.5, "open menu bar item"],
  ["textDim", "panel", 4.5, "secondary text"],
  ["textDim", "control", 4.5, "secondary text on controls"],
  ["textFaint", "panel", 3.0, "hints and meta (large or non-essential)"],
  ["onAccent", "accent", 4.5, "text on accent buttons"],
  ["accent", "panel", 3.0, "accent as a UI component (WCAG 1.4.11)"],
  ["lineStrong", "panel", 1.5, "control outlines (advisory)"],
  // Frequency band colours (ADR-0077): content marks such as band strips and step outlines.
  ...[1, 2, 3, 4, 5, 6, 7].map((n) => [`band${n}`, "panel", 3.0, "frequency band colour as a UI mark (WCAG 1.4.11)"]),
];

const REQUIRED_TOKENS = [
  "canvas", "panel", "raised", "control", "controlHover", "controlDown",
  "hairline", "line", "lineStrong",
  "text", "textDim", "textFaint",
  "accent", "accentSoft", "onAccent", "playhead", "record",
  "success", "warning", "danger", "mute", "solo",
  "gridBar", "gridBeat", "gridStep", "blackKeyRow", "whiteKeyRow",
  "meterLow", "meterMid", "meterHigh", "meterTrack",
  "onContent",
  "band1", "band2", "band3", "band4", "band5", "band6", "band7",
];

function parseLooks(text) {
  const looks = [];
  const re = /makeLook\s*\(\s*"([^"]+)"\s*,\s*"([^"]+)"[\s\S]*?\{([\s\S]*?)\}\s*(?:,\s*(?:true|false)\s*)?\)\s*[,}]/g;
  let m;
  while ((m = re.exec(text))) {
    const colours = {};
    const cre = /\{\s*"(\w+)"\s*,\s*juce::Colour\s*\(\s*0x([0-9a-fA-F]{8})\s*\)\s*\}/g;
    let c;
    while ((c = cre.exec(m[3]))) colours[c[1]] = parseInt(c[2], 16) >>> 0;
    looks.push({ id: m[1], name: m[2], source: "compiled", colours });
  }
  return looks;
}

function parseFileHex(str, allowAlpha) {
  if (typeof str !== "string" || !str.startsWith("#")) return null;
  const hex = str.slice(1);
  if (hex.length === 6 && /^[0-9A-Fa-f]{6}$/.test(hex)) {
    return (0xff000000 | parseInt(hex, 16)) >>> 0;
  }
  if (allowAlpha && hex.length === 8 && /^[0-9A-Fa-f]{8}$/.test(hex)) {
    const r = parseInt(hex.slice(0, 2), 16);
    const g = parseInt(hex.slice(2, 4), 16);
    const b = parseInt(hex.slice(4, 6), 16);
    const a = parseInt(hex.slice(6, 8), 16);
    return (((a << 24) | (r << 16) | (g << 8) | b) >>> 0);
  }
  return null;
}

function parseJsonLook(obj, fileLabel) {
  const colours = {};
  const errors = [];
  if (!obj || typeof obj !== "object") {
    errors.push(`${fileLabel}: root is not an object`);
    return { id: fileLabel, name: fileLabel, source: fileLabel, colours, errors };
  }
  if (obj.format !== "mr-music-studio.theme") errors.push(`${fileLabel}: unexpected format '${obj.format}'`);
  if (obj.schemaVersion !== 1) errors.push(`${fileLabel}: unexpected schemaVersion '${obj.schemaVersion}'`);
  const rawCols = obj.colours ?? {};
  for (const tok of REQUIRED_TOKENS) {
    if (!(tok in rawCols)) {
      errors.push(`${fileLabel}: missing colour token '${tok}'`);
      continue;
    }
    const parsed = parseFileHex(rawCols[tok], tok === "accentSoft");
    if (parsed === null) {
      errors.push(`${fileLabel}: invalid hex colour for '${tok}': '${rawCols[tok]}'`);
      continue;
    }
    colours[tok] = parsed;
  }
  for (const key of Object.keys(rawCols)) {
    if (!REQUIRED_TOKENS.includes(key)) errors.push(`${fileLabel}: unknown colour token '${key}'`);
  }
  return { id: obj.id ?? fileLabel, name: obj.name ?? fileLabel, source: fileLabel, colours, errors };
}

function loadJsonFixtures() {
  const files = [];
  const examplesDir = path.resolve(repoRoot, "resources/themes/examples");
  if (existsSync(examplesDir)) {
    for (const f of readdirSync(examplesDir).sort()) {
      if (f.endsWith(".mrtheme.json") || f.endsWith(".mrthemes.json")) {
        files.push(path.join(examplesDir, f));
      }
    }
  }
  for (const extra of extraJsonPaths) files.push(path.resolve(extra));

  const out = [];
  for (const file of files) {
    const label = path.relative(repoRoot, file);
    const data = JSON.parse(readFileSync(file, "utf8"));
    if (data && data.format === "mr-music-studio.theme-pack" && Array.isArray(data.themes)) {
      for (const t of data.themes) out.push(parseJsonLook(t, label));
    } else if (data && data.format === "mr-music-studio.current-look" && data.theme) {
      out.push(parseJsonLook(data.theme, label));
    } else {
      out.push(parseJsonLook(data, label));
    }
  }
  return out;
}

const channel = (v) => { v /= 255; return v <= 0.03928 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4; };
const rgb = (argb) => [(argb >>> 16) & 255, (argb >>> 8) & 255, argb & 255];
const alpha = (argb) => ((argb >>> 24) & 255) / 255;
const blend = (fg, bg) => { const a = alpha(fg), f = rgb(fg), b = rgb(bg); return f.map((v, i) => Math.round(v * a + b[i] * (1 - a))); };
const lum = ([r, g, b]) => 0.2126 * channel(r) + 0.7152 * channel(g) + 0.0722 * channel(b);
const ratio = (a, b) => { const [x, y] = [lum(a), lum(b)].sort((p, q) => q - p); return (x + 0.05) / (y + 0.05); };

const compiledLooks = parseLooks(src);
if (compiledLooks.length === 0) { console.error(`No looks found in ${themePath}`); process.exit(2); }
const jsonLooks = loadJsonFixtures();
const looks = [...compiledLooks, ...jsonLooks];

let failures = 0;
for (const look of looks) {
  console.log(`\n${look.name} (${look.id}) [${look.source}]`);
  if (look.errors && look.errors.length > 0) {
    for (const e of look.errors) { console.log(`  FAIL ${e}`); failures++; }
  }
  for (const [fg, bg, min, why] of PAIRS) {
    if (!(fg in look.colours) || !(bg in look.colours)) { console.log(`  ?    ${fg} on ${bg}: missing token`); failures++; continue; }
    const back = rgb(look.colours[bg]);
    const r = ratio(blend(look.colours[fg], look.colours[bg]), back);
    const advisory = why.includes("advisory");
    const ok = r >= min;
    if (!ok && !advisory) failures++;
    console.log(`  ${ok ? "pass" : advisory ? "note" : "FAIL"} ${fg} on ${bg}: ${r.toFixed(2)}:1 (min ${min}, ${why})`);
  }
}

// Chord degree colours (ADR-0070) are content colours shared by every look: text drawn on
// them uses each look's onContent token and must keep 4.5:1.
const harmonyPath = path.resolve(repoRoot, "src/model/src/Harmony.cpp");
let harmonySrc = "";
try { harmonySrc = readFileSync(harmonyPath, "utf8"); } catch { /* model file not present */ }
const block = harmonySrc.match(/degreeColour\s*\(int degree\)[\s\S]*?\{([\s\S]*?)\};/);
if (harmonySrc && !block) { console.error(`No degree colours found in ${harmonyPath}`); failures++; }
if (block) {
  const degreeColours = [...block[1].matchAll(/0x([0-9a-fA-F]{8})u/g)].map((m) => parseInt(m[1], 16) >>> 0);
  const names = ["I", "ii", "iii", "IV", "V", "vi", "vii"];
  console.log(`\nChord degree colours (${degreeColours.length})`);
  if (degreeColours.length !== 7) { console.log("  FAIL expected 7 degree colours"); failures++; }
  for (const look of looks) {
    if (!("onContent" in look.colours)) { console.log(`  ?    ${look.name}: missing token onContent`); failures++; continue; }
    degreeColours.forEach((c, i) => {
      const r = ratio(rgb(look.colours.onContent), rgb(c));
      const ok = r >= 4.5;
      if (!ok) failures++;
      if (!ok || look === looks[0] || look.source !== "compiled") {
        console.log(`  ${ok ? "pass" : "FAIL"} onContent on ${names[i]} (${look.name}): ${r.toFixed(2)}:1 (min 4.5)`);
      }
    });
  }
}

console.log(failures ? `\n${failures} required pair(s) below minimum.` : `\nAll ${compiledLooks.length} compiled look(s) and ${jsonLooks.length} JSON fixture(s) meet WCAG 2.2 AA.`);
process.exit(failures ? 1 : 0);
