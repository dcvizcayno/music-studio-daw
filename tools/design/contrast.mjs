#!/usr/bin/env node
// WCAG 2.2 contrast check for every look defined in src/app/Theme.cpp.
// Usage: node tools/design/contrast.mjs [path/to/Theme.cpp]
// Exit code 1 when a required pair falls below its minimum.
import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import path from "node:path";

const here = path.dirname(fileURLToPath(import.meta.url));
const themePath = process.argv[2] ?? path.resolve(here, "../../src/app/Theme.cpp");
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

function parseLooks(text) {
  const looks = [];
  const re = /makeLook\s*\(\s*"([^"]+)"\s*,\s*"([^"]+)"[\s\S]*?\{([\s\S]*?)\}\s*(?:,\s*(?:true|false)\s*)?\)\s*[,}]/g;
  let m;
  while ((m = re.exec(text))) {
    const colours = {};
    const cre = /\{\s*"(\w+)"\s*,\s*juce::Colour\s*\(\s*0x([0-9a-fA-F]{8})\s*\)\s*\}/g;
    let c;
    while ((c = cre.exec(m[3]))) colours[c[1]] = parseInt(c[2], 16) >>> 0;
    looks.push({ id: m[1], name: m[2], colours });
  }
  return looks;
}

const channel = (v) => { v /= 255; return v <= 0.03928 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4; };
const rgb = (argb) => [(argb >>> 16) & 255, (argb >>> 8) & 255, argb & 255];
const alpha = (argb) => ((argb >>> 24) & 255) / 255;
const blend = (fg, bg) => { const a = alpha(fg), f = rgb(fg), b = rgb(bg); return f.map((v, i) => Math.round(v * a + b[i] * (1 - a))); };
const lum = ([r, g, b]) => 0.2126 * channel(r) + 0.7152 * channel(g) + 0.0722 * channel(b);
const ratio = (a, b) => { const [x, y] = [lum(a), lum(b)].sort((p, q) => q - p); return (x + 0.05) / (y + 0.05); };

const looks = parseLooks(src);
if (looks.length === 0) { console.error(`No looks found in ${themePath}`); process.exit(2); }

let failures = 0;
for (const look of looks) {
  console.log(`\n${look.name} (${look.id})`);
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
const harmonyPath = path.resolve(here, "../../src/model/src/Harmony.cpp");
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
      if (!ok || look === looks[0]) console.log(`  ${ok ? "pass" : "FAIL"} onContent on ${names[i]} (${look.name}): ${r.toFixed(2)}:1 (min 4.5)`);
    });
  }
}

console.log(failures ? `\n${failures} required pair(s) below minimum.` : "\nAll required pairs meet WCAG 2.2 AA.");
process.exit(failures ? 1 : 0);
