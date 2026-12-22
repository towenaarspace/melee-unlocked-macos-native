// Read only the launcher's three text entries from its stored ZIP. Never unpack to disk.
// SPDX-License-Identifier: GPL-2.0-or-later
import { reportNames, safeEngine, safeVersion, sanitizedText, scrubLine, tailBytes } from "./privacy.js";
export const MAX_MARKDOWN_BYTES = 1536 * 1024;
const MAX_ZIP_BYTES = 8 * 1024 * 1024;
const TEXT_FILES = new Map([
  ["melee_port_crash.txt", 256 * 1024],
  ["melee_port.stderr.log", 256 * 1024],
  ["melee_port.log", 512 * 1024],
  // The session before the last one: a problem is often reported after the game was started again.
  ["melee_port.prev.log", 384 * 1024],
  // An older session that played online, sent when neither of the two newest did (launcher_crash_zip.h).
  ["melee_port.prev.2.log", 384 * 1024],
  ["melee_port.prev.3.log", 384 * 1024],
  ["melee_port.prev.4.log", 384 * 1024],
  ["lobby.log", 128 * 1024],
  // The launcher's own lines: why a Play started no game, and what the YouGame connection did and why it failed.
  ["launcher.log", 64 * 1024],
  ["launcher-yougame.log", 64 * 1024],
  // The SHFFL mod's media window: which player it used and whether a picture was drawn.
  ["media_window.log", 64 * 1024],
  // The game's own Send logs: what it froze when the player opened it (state, settings, the last 90 seconds).
  ["game_session.txt", 192 * 1024],
]);
// The game's own Send logs also carries a picture of the screen when it opened: kept beside the report, never
// in the Markdown, only when it really is a PNG.
export const PICTURE_NAME = "screenshot.png";
const PICTURE_BYTES = 3 * 1024 * 1024;
// A "Send logs" report may add the newest session trace (frame rows of inputs and checksums). It is
// stored beside the report for pulling, never put in the Markdown.
export const TRACE_NAME = "session.trace";
const TRACE_BYTES = 4 * 1024 * 1024;
const encoder = new TextEncoder();
const decoder = new TextDecoder();
const crcTable = Uint32Array.from({ length: 256 }, (_, value) => {
  let crc = value;
  for (let bit = 0; bit < 8; ++bit) crc = (crc >>> 1) ^ ((crc & 1) ? 0xEDB88320 : 0);
  return crc >>> 0;
});
export class InvalidZip extends Error {}
function reject(reason) { throw new InvalidZip(reason); }
function bounded(at, size, end) {
  if (!Number.isSafeInteger(at) || !Number.isSafeInteger(size) || at < 0 || size < 0 || at > end || size > end - at)
    reject("A ZIP field or file extends beyond its bounded region.");
}
function crc32(bytes) {
  let crc = 0xFFFFFFFF;
  for (const byte of bytes) crc = (crc >>> 8) ^ crcTable[(crc ^ byte) & 255];
  return (crc ^ 0xFFFFFFFF) >>> 0;
}

export function storedTextFiles(input) {
  const bytes = input instanceof Uint8Array ? input : new Uint8Array(input);
  if (bytes.length < 22 || bytes.length > MAX_ZIP_BYTES) reject("The ZIP size is outside the relay limit.");
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const u16 = at => { bounded(at, 2, bytes.length); return view.getUint16(at, true); };
  const u32 = at => { bounded(at, 4, bytes.length); return view.getUint32(at, true); };
  let end = -1;
  for (let at = bytes.length - 22; at >= Math.max(0, bytes.length - 22 - 65535); --at) {
    if (u32(at) === 0x06054B50 && at + 22 + u16(at + 20) === bytes.length) { end = at; break; }
  }
  if (end < 0) reject("The ZIP end directory is missing or truncated.");
  const count = u16(end + 10), centralSize = u32(end + 12), central = u32(end + 16);
  if (u16(end + 4) || u16(end + 6) || u16(end + 8) !== count || count > 64 || count === 0xFFFF ||
      centralSize === 0xFFFFFFFF || central === 0xFFFFFFFF)
    reject("Split, ZIP64 or excessive-entry archives are unsupported.");
  bounded(central, centralSize, end);
  if (central + centralSize !== end) reject("The central directory size is inconsistent.");
  const names = new Set(), ranges = [], texts = new Map();
  let cursor = central;
  for (let index = 0; index < count; ++index) {
    bounded(cursor, 46, end);
    if (u32(cursor) !== 0x02014B50) reject("A central directory entry is malformed.");
    const flags = u16(cursor + 8), method = u16(cursor + 10), crc = u32(cursor + 16);
    const packed = u32(cursor + 20), size = u32(cursor + 24), nameSize = u16(cursor + 28);
    const extraSize = u16(cursor + 30), commentSize = u16(cursor + 32), local = u32(cursor + 42);
    if (u16(cursor + 34) || packed === 0xFFFFFFFF || size === 0xFFFFFFFF || local === 0xFFFFFFFF)
      reject("Split or ZIP64 file entries are unsupported.");
    if (flags & 1) reject("Encrypted ZIP entries cannot be included in the readable report.");
    if (flags & ~0x0800) reject("ZIP data descriptors and unsupported flags are not accepted.");
    if (method !== 0) reject("Compressed ZIP entries are unsupported; the launcher uses ZIP_STORED.");
    if (packed !== size) reject("A stored ZIP file has inconsistent sizes.");
    bounded(cursor + 46, nameSize + extraSize + commentSize, end);
    const nameBytes = bytes.subarray(cursor + 46, cursor + 46 + nameSize);
    // The launcher writes plain ASCII basenames. Reject paths and ambiguous case aliases.
    if (!nameSize || nameSize > 128 || nameBytes.some(byte => byte < 32 || byte > 126))
      reject("A ZIP filename is not a supported plain basename.");
    const name = decoder.decode(nameBytes);
    if (name.includes("/") || name.includes("\\") || name.includes(":") || name === "." || name === "..")
      reject("ZIP paths are not accepted in a readable crash report.");
    const key = name.toLowerCase();
    if (names.has(key)) reject("Duplicate or ambiguous ZIP filenames are not accepted.");
    names.add(key);
    bounded(local, 30, central);
    if (u32(local) !== 0x04034B50 || u16(local + 6) !== flags || u16(local + 8) !== method ||
        u32(local + 14) !== crc || u32(local + 18) !== packed || u32(local + 22) !== size ||
        u16(local + 26) !== nameSize)
      reject("A local file header disagrees with the central directory.");
    const dataAt = local + 30 + nameSize + u16(local + 28);
    bounded(local + 30, nameSize + u16(local + 28), central);
    for (let i = 0; i < nameSize; ++i)
      if (bytes[local + 30 + i] !== nameBytes[i]) reject("Local and central filenames disagree.");
    bounded(dataAt, size, central);
    const stop = dataAt + size;
    if (ranges.some(([start, finish]) => local < finish && start < stop)) reject("ZIP file regions overlap.");
    ranges.push([local, stop]);
    if (name === PICTURE_NAME && size <= PICTURE_BYTES) {
      const png = bytes.subarray(dataAt, stop);
      if (crc32(png) !== crc) reject("A collected picture failed its ZIP checksum.");
      if (png.length > 8 && png[0] === 0x89 && png[1] === 0x50 && png[2] === 0x4E && png[3] === 0x47) texts.set(name, png);
    }
    if (TEXT_FILES.has(name) || name === TRACE_NAME) {
      // Only these text payloads are viewed. The original ZIP and minidump are never forwarded.
      const text = bytes.subarray(dataAt, stop);
      if (crc32(text) !== crc) reject("A collected text file failed its ZIP checksum.");
      texts.set(name, text);
    }
    cursor += 46 + nameSize + extraSize + commentSize;
  }
  if (cursor !== end) reject("The central directory entry count is inconsistent.");
  return texts;
}

// Kept lines can hold backticks, so the cap is applied after the fence escape lengthens them.
function block(text, cap = MAX_MARKDOWN_BYTES) {
  const safe = tailBytes(text.replace(/``/g, "``\u200b"), cap);
  return "```text\n" + safe + (safe.endsWith("\n") ? "" : "\n") + "```\n\n";
}

export function makeStoredZip(texts) {
  const parts = [], central = [];
  let offset = 0, centralSize = 0;
  for (const [name, data] of texts) {
    if (!TEXT_FILES.has(name)) reject("Outgoing archives may contain only redacted diagnostic text.");
    const filename = encoder.encode(name), checksum = crc32(data);
    const local = new Uint8Array(30), lv = new DataView(local.buffer);
    lv.setUint32(0, 0x04034B50, true); lv.setUint16(4, 20, true);
    lv.setUint32(14, checksum, true); lv.setUint32(18, data.length, true); lv.setUint32(22, data.length, true);
    lv.setUint16(26, filename.length, true);
    parts.push(local, filename, data);
    const entry = new Uint8Array(46), cv = new DataView(entry.buffer);
    cv.setUint32(0, 0x02014B50, true); cv.setUint16(4, 20, true); cv.setUint16(6, 20, true);
    cv.setUint32(16, checksum, true); cv.setUint32(20, data.length, true); cv.setUint32(24, data.length, true);
    cv.setUint16(28, filename.length, true); cv.setUint32(42, offset, true);
    central.push(entry, filename); centralSize += entry.length + filename.length;
    offset += local.length + filename.length + data.length;
  }
  const end = new Uint8Array(22), ev = new DataView(end.buffer);
  ev.setUint32(0, 0x06054B50, true); ev.setUint16(8, texts.size, true); ev.setUint16(10, texts.size, true);
  ev.setUint32(12, centralSize, true); ev.setUint32(16, offset, true);
  const zip = new Uint8Array(offset + centralSize + end.length);
  let at = 0;
  for (const part of [...parts, ...central, end]) { zip.set(part, at); at += part.length; }
  return zip;
}

// "game 0.8.77 (launcher 0.8.82)" when the crash line names a game version that differs from the
// launcher's, "0.8.82" when they agree or the line has none.
export function gameVersionLabel(where, launcherVersion) {
  const m = /version\s*(\d+(?:\.\d+){1,3})\s*$/.exec(String(where || ""));
  if (!m || m[1] === launcherVersion) return launcherVersion;
  return `game ${m[1]} (launcher ${launcherVersion})`;
}

// A "Send logs" report has no crash line; the game's own log names its version on its first line
// ("Melee Unlocked 0.8.79, melee_port.exe"). A player can run an older game from the Versions list.
export function logGameVersion(logText) {
  const m = /^Melee Unlocked (\d+(?:\.\d+){1,3}),/m.exec(String(logText || ""));
  return m ? m[1] : "";
}

export function sanitizedReport(input, version = "", engine = "", where = "", note = "", kind = "crash", beta = false, latest = "") {
  const extracted = storedTextFiles(input), texts = new Map();
  if (!extracted.size) reject("No supported diagnostic text was collected.");
  // A user folder name seen in any file or in the header line is removed from all of them.
  const first = String(where).split(/[\r\n]/)[0];
  const names = reportNames([first, ...[...extracted.values()].map(raw => decoder.decode(raw))].join("\n"));
  for (const [name, cap] of TEXT_FILES) {
    const raw = extracted.get(name);
    if (raw) texts.set(name, sanitizedText(raw, cap, name, names));
  }
  const buildVersion = safeVersion(version), buildEngine = safeEngine(engine);
  // The header line is posted as visible message text, so it gets the same scrub as a log line.
  const safeWhere = (scrubLine(first, names) || "").slice(0, 300);
  const logVersion = texts.has("melee_port.log") ? logGameVersion(decoder.decode(texts.get("melee_port.log"))) : "";
  const label = gameVersionLabel(safeWhere || (logVersion ? "version " + logVersion : ""), buildVersion);
  const safeNote = String(note).split(/\r?\n/).map(line => scrubLine(line, names) || "").join("\n").slice(0, 2000);
  const picture = extracted.get(PICTURE_NAME) || null;
  const rawTrace = extracted.get(TRACE_NAME);
  const trace = rawTrace ? sanitizedText(rawTrace, TRACE_BYTES, TRACE_NAME, names) : null;
  const summary = reportSummary(texts, { kind, where: safeWhere, note: safeNote, label, engine: buildEngine, beta: !!beta, latest });
  let out = (kind === "logs" ? "# Melee Unlocked logs from a player\n\n" : "# Melee Unlocked crash report\n\n")
    + summaryMarkdown(summary)
    + "## Build\n\n"
    + block("Version: " + label + "\nEngine: " + buildEngine
      + (beta ? "\nLobby: Beta (new lobby system)" : "")
      + (safeWhere ? "\nReported crash: " + safeWhere : "")
      + (trace ? "\nSession trace: attached (" + trace.length + " bytes)" : "")
      + (picture ? "\nScreen picture: attached (" + picture.length + " bytes)" : ""));
  if (safeNote.trim()) out += "## What the player says happened\n\n" + block(safeNote, 4096);
  for (const [name, text] of texts) out += "## " + name + "\n\n" + block(decoder.decode(text), TEXT_FILES.get(name));
  // Per-file UTF-8 caps total 1408 KiB, leaving room for fixed headers and fences.
  if (encoder.encode(out).length > MAX_MARKDOWN_BYTES) throw new Error("Readable report exceeded its text limit");
  return { zip: makeStoredZip(texts), markdown: out, version: buildVersion, engine: buildEngine, where: safeWhere, beta: !!beta,
           note: safeNote, trace, picture, label, summary };
}

export function crashMarkdown(input, version = "", engine = "", where = "") {
  return sanitizedReport(input, version, engine, where).markdown;
}

// ---------------------------------------------------------------------------------------------- summary
// Owner 12-21 ("make it 10x better, it sucks now"): a post said only "Build / Version" and "(442 KB left)", so
// every report had to be opened to learn anything. The summary is read from the already-scrubbed text only
// (never the raw upload) and leads both the Discord message and the Markdown file, whose preview shows its top.
// Lines that repeat every few seconds and say nothing about what went wrong.
const NOISE = new RegExp("^(?:pacing|render loop|gpu|render cost|display|reflex|vram|netplay summary|slippi: (?:served|exi)|audio: shared format"
  + "|\\[Privacy|\\[\\d+ lines omitted|\\[frame \\d+\\]|gecko: .* cannot run here|streamline:|authored:|renderer: \\d+ simulation"
  + "|pair rejection:|phase flips:|endpoint check:|memory: game|\\[game\\] css-state|mouse \\(beta\\)|d3d1[12]: pipelines|window: |textures: \\d+ of \\d+|slippi: search failed: Matchmaking shut down"
  + "|\\d{4}-\\d\\d-\\d\\d [\\d:]+ slippi: search failed: Matchmaking shut down)", "i");
const TROUBLE = /\b(?:fatal|crash(?:ed)?|panic|assert(?:ion)?|exception|error|failed|fail|could not|cannot|timed? ?out|desync|disconnect(?:ed)?|lost|stuck|hang|not respond|took [5-9]\d\d(?:\.\d+)? ms|took \d{4,}(?:\.\d+)? ms)/i;
// Only the scene numbers that are certain (Melee's major scenes, and the one Slippi online uses).
const SCENES = { 0x00: "on the title screen", 0x01: "in the menus", 0x02: "in VS Mode", 0x08: "online", 0x1C: "in Training Mode" };

function lines(text) { return String(text || "").split(/\r?\n/).filter(l => l.trim()); }
function short(s, n) { s = String(s || "").replace(/\s+/g, " ").trim(); return s.length > n ? s.slice(0, n - 1) + "…" : s; }

export function reportSummary(texts, { kind = "crash", where = "", note = "", label = "", engine = "", beta = false, latest = "" } = {}) {
  const read = name => texts.has(name) ? (typeof texts.get(name) === "string" ? texts.get(name) : decoder.decode(texts.get(name))) : "";
  const log = lines(read("melee_port.log"));
  const find = re => { for (const l of log) { const m = re.exec(l); if (m) return m; } return null; };
  const last = re => { for (let i = log.length - 1; i >= 0; --i) { const m = re.exec(log[i]); if (m) return m; } return null; };
  const s = { facts: [], trouble: [], tail: [], crash: [] };

  const cpu = find(/^cpu \(at start\): ([^,]+)/);
  const gpu = find(/^(d3d12|d3d11|vulkan|metal|opengl|gl): using (.+?)(?: \(|$)/i);
  const mem = find(/^memory: ([\d.]+) GB installed/);
  const os = find(/^(?:os|system|platform): (.+)/i);
  const pc = [cpu && short(cpu[1], 48), gpu && `${short(gpu[2], 40)} (${gpu[1].toUpperCase()})`, mem && `${Math.round(+mem[1])} GB`,
              os && short(os[1], 40)].filter(Boolean);
  if (pc.length) s.facts.push(["PC", pc.join(" · ")]);
  const set = find(/^settings: ((?:D3D1[12]|Vulkan|Metal|OpenGL)[^(]*)/i);
  if (set) s.facts.push(["Settings", short(set[1], 140)]);

  const scene = last(/^scene: major ([0-9A-Fa-f]{2}) minor ([0-9A-Fa-f]{2})/);
  const net = last(/^netplay summary: (.+)/);
  let doing = "";
  if (scene) { const major = parseInt(scene[1], 16); doing = SCENES[major] || `scene ${scene[1]}.${scene[2]}`; }
  if (net) {
    const g = k => (new RegExp("\\b" + k + " (\\S+)")).exec(net[1])?.[1];
    const bits = [g("mode") && g("mode") + " match", g("secs") && Math.round(+g("secs")) + " s",
                  g("p50") && "ping " + g("p50") + " ms", g("rollbacks") && g("rollbacks") + " rollbacks",
                  +g("desyncs") ? g("desyncs") + " desyncs" : "", g("result") && "result " + g("result")].filter(Boolean);
    doing = (doing ? doing + "; last online game: " : "last online game: ") + bits.join(", ");
  }
  if (doing) s.facts.push(["Doing", doing]);
  const ver = v => String(v || "").match(/\d+(?:\.\d+)+/)?.[0].split(".").map(Number) || null;
  const older = (a, b) => { for (let i = 0; i < Math.max(a.length, b.length); ++i) if ((a[i] || 0) !== (b[i] || 0)) return (a[i] || 0) < (b[i] || 0); return false; };
  if (ver(label) && ver(latest) && older(ver(label), ver(latest))) s.facts.push(["Old build", `the current release is ${latest}`]);

  const crash = lines(read("melee_port_crash.txt")).filter(l => !/^\[Privacy/.test(l));
  s.crash = crash.slice(0, 10).map(l => short(l, 160));
  const seen = new Set();
  for (let i = log.length - 1; i >= 0 && s.trouble.length < 6; --i) {
    const l = log[i];
    if (NOISE.test(l) || !TROUBLE.test(l)) continue;
    const key = l.replace(/\d+/g, "#").slice(0, 40);
    if (seen.has(key)) continue;
    seen.add(key); s.trouble.unshift(short(l, 160));
  }
  for (let i = log.length - 1; i >= 0 && s.tail.length < 8; --i) if (!NOISE.test(log[i])) s.tail.unshift(short(log[i], 160));
  const launcherSeen = new Set();
  const launcher = lines(read("launcher.log")).filter(l => TROUBLE.test(l) && !NOISE.test(l) && !/Matchmaking shut down/.test(l))
    .reverse().filter(l => { const k = l.replace(/^\d{4}-\d\d-\d\d [\d:]+ /, ""); if (launcherSeen.has(k)) return false; launcherSeen.add(k); return true; })
    .slice(0, 3).reverse().map(l => short(l, 160));
  if (launcher.length) s.launcher = launcher;
  s.head = (kind === "logs" ? "📄 **Logs** (not a crash)" : "💥 **Crash**") + ` · ${label || "?"} · ${engine || "?"}` + (beta ? " · Beta lobby" : "");
  s.where = where; s.note = note;
  return s;
}

function fence(rows) { return "```text\n" + rows.join("\n").replace(/``/g, "``\u200b") + "\n```"; }

// The Discord message: 2000 characters at most, the most useful parts first. Log lines are short bullets (a code
// block wraps a long line across the narrow channel); the whole log is in the attached file.
function bullet(line) { return "- `" + short(line, 110).replace(/`/g, "'") + "`"; }
export function discordContent(s, extras = []) {
  const parts = [s.head + (extras.length ? " · " + extras.join(" · ") : "")];
  if (s.where) parts.push("`" + short(s.where, 200).replace(/`/g, "'") + "`");
  if (s.note && s.note.trim()) parts.push("> " + short(s.note.replace(/^\[Beta: new lobby system\]\s*/, ""), 400));
  for (const [k, v] of s.facts) parts.push(`**${k}:** ${v}`);
  const tryAdd = (title, rows, most, first = false) => {
    if (!rows || !rows.length) return;
    const piece = `**${title}**\n` + (first ? rows.slice(0, most) : rows.slice(-most)).map(bullet).join("\n");
    if (parts.join("\n").length + piece.length + 1 <= 1990) parts.push(piece);
  };
  tryAdd("Crash", s.crash, 6, true);
  tryAdd("Problems in the log", s.trouble, 5);
  if (!s.crash.length && !s.trouble.length) tryAdd("Last lines", s.tail, 3);
  tryAdd("Launcher", s.launcher, 3);
  let out = parts.join("\n");
  if (out.length > 2000) out = out.slice(0, 1999) + "…";
  return out;
}

// The same summary as Markdown, for the top of the file.
export function summaryMarkdown(s) {
  let out = "## Summary\n\n" + s.head.replace(/\*\*/g, "") + "\n\n";
  if (s.where) out += "- **Crash line:** " + short(s.where, 300).replace(/`/g, "'") + "\n";
  if (s.note && s.note.trim()) out += "- **Player says:** " + short(s.note, 600) + "\n";
  for (const [k, v] of s.facts) out += `- **${k}:** ${v}\n`;
  out += "\n";
  if (s.crash.length) out += "### Crash\n\n" + fence(s.crash) + "\n\n";
  if (s.trouble.length) out += "### Problems in the log\n\n" + fence(s.trouble) + "\n\n";
  if (s.tail.length) out += "### Last lines\n\n" + fence(s.tail) + "\n\n";
  if (s.launcher) out += "### Launcher\n\n" + fence(s.launcher) + "\n\n";
  return out;
}
