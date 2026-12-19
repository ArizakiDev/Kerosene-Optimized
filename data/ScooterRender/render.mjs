// Local, single-image helper. No long-running service, live process access or user save files.
import fs from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { spawnSync } from 'node:child_process';
const baseDir = dirname(fileURLToPath(import.meta.url));
process.chdir(baseDir);
const [game, token, model, model64, type32, serialized] = process.argv.slice(2);
if (
  !game ||
  !/^[a-z0-9_]{1,48}$/.test(model) ||
  !/^[a-f0-9]{16}$/.test(token) ||
  !/^[a-f0-9]{16}$/.test(model64) ||
  !/^[a-f0-9]{8}$/.test(type32) ||
  !/^([a-f0-9]{8}){1,2048}$/.test(serialized)
)
  throw Error('invalid request');
const arch = join(resolve(game), 'levels.rpf'),
  db = JSON.parse(fs.readFileSync('catalog.json', 'utf8')),
  meta = db.models[model];
if (!meta || meta.key !== model64 || fs.statSync(arch).size !== db.bytes) throw Error('unsupported model/build');
const cache = join(baseDir, 'Cache'),
  out = join(cache, token + '.s3d');
fs.mkdirSync(cache, { recursive: true });
const tmp = fs.mkdtempSync(join(cache, 'work-'));
function cleanup() {
  try {
    fs.rmSync(tmp, { force: true, recursive: true });
  } catch {}
}
process.on('exit', cleanup);
function prune() {
  const files = fs
    .readdirSync(cache, { withFileTypes: true })
    .filter((x) => x.isFile() && /^[a-f0-9]{16}\.s3d$/.test(x.name))
    .map((x) => join(cache, x.name))
    .map((p) => ({ p, t: fs.statSync(p).mtimeMs }))
    .sort((a, b) => b.t - a.t);
  for (let { p } of files.slice(48))
    if (p !== out)
      try {
        fs.unlinkSync(p);
      } catch {}
}
const start = performance.now(),
  models = new Map(),
  catalog = serialized.match(/.{8}/g),
  chosen = new Set(catalog);
const hex = (n) => (n >>> 0).toString(16).padStart(8, '0');
function jo(s) {
  let k = 0;
  for (let c of s.toLowerCase()) {
    k = Math.imul(k + c.charCodeAt(0), 1025);
    k ^= k >>> 6;
  }
  k = Math.imul(k, 9);
  k ^= k >>> 11;
  return hex(Math.imul(k, 32769));
}
if (type32 !== jo(model) && !meta.handling?.includes(type32)) throw Error('record model mismatch');
const found = new Set();
function expand(k, n = 0) {
  if (n > 6 || found.has(k) || found.size > 4096) return;
  found.add(k);
  for (let a of db.expand[k] || []) expand(a, n + 1);
}
for (let k of chosen) expand(k);
const parts = [...[...found].filter((k) => !chosen.has(k)), ...chosen];
const stuff = [],
  wheel = {},
  changes = [],
  finish = {},
  hide = new Set(),
  matches = [];
const defaultWheel = {};
for (const k of meta.defaults)
  if (db.wheel[k]) {
    const [key, x] = db.wheel[k];
    defaultWheel[key] = x;
  }
for (const k of parts) {
  let used = false;
  if (db.wheel[k]) {
    let [key, x] = db.wheel[k];
    wheel[key] = x;
    used = true;
  }
  if (db.size[k]) {
    changes.push(db.size[k]);
    used = true;
  }
  if (db.colors[k]) {
    let [id, ...c] = db.colors[k];
    finish[id] = c;
    used = true;
  }
  if (db.visual[k]) {
    stuff.push(...db.visual[k]);
    used = true;
  }
  if (used) matches.push(k);
}
if (!matches.length) throw Error('no visual data');
const paint = (finish[1] || finish[2] || [112, 123, 136]).map((x) => Math.max(14, 255 * Math.pow(x / 255, 0.76)));
const accent = (finish[2] || paint).map((x) => Math.max(14, 255 * Math.pow(x / 255, 0.76)));
let totalBytes = 0;
function meshAt(offset) {
  if (
    !Number.isSafeInteger(offset) ||
    offset <= 0 ||
    offset >= db.bytes ||
    performance.now() - start > 16000 ||
    totalBytes > 214e6
  )
    throw Error('mesh limit');
  const path = join(tmp, offset + '.glb');
  const r = spawnSync(join(baseDir, 'openrage-cli.exe'), ['rpf', 'scan-export', arch, '' + offset, path], {
    windowsHide: true,
    stdio: 'ignore',
    timeout: 8500,
    env: { ...process.env, OPENRAGE_CONFIG_DIR: tmp },
  });
  if (r.status !== 0) throw Error('archive read');
  const len = fs.statSync(path).size;
  if (len <= 20 || len > 85e6) throw Error('mesh length');
  totalBytes += len;
  const bytes = fs.readFileSync(path);
  fs.unlinkSync(path);
  return bytes;
}

const ident = [0, 0, 0, 1],
  add = (a, b) => a.map((x, i) => x + b[i]),
  mul = (a, t) => a.map((x) => x * t),
  dot = (a, b) => a.reduce((s, n, i) => s + n * b[i], 0),
  unit = (a) => mul(a, 1 / (Math.sqrt(dot(a, a)) || 1));
const cross = ([x, y, z], [X, Y, Z]) => [y * Z - z * Y, z * X - x * Z, x * Y - y * X];
function rot([x, y, z, w], [a, b, c]) {
  const u = y * c - z * b,
    v = z * a - x * c,
    r = x * b - y * a;
  return [a + 2 * (w * u + y * r - z * v), b + 2 * (w * v + z * u - x * r), c + 2 * (w * r + x * v - y * u)];
}
function qmul([x, y, z, w], [a, b, c, d]) {
  return [
    x * d + w * a + y * c - z * b,
    y * d + w * b + z * a - x * c,
    z * d + w * c + x * b - y * a,
    w * d - x * a - y * b - z * c,
  ];
}
function load(name) {
  if (models.has(name)) return models.get(name);
  const f = meshAt(name),
    len = f.readUInt32LE(12);
  const g = JSON.parse(f.toString('utf8', 20, len + 20)),
    base = len + 28;
  const arr = (i) => {
    if (i === undefined) return [];
    const a = g.accessors[i],
      b = g.bufferViews[a.bufferView],
      T = { 5126: Float32Array, 5123: Uint16Array, 5125: Uint32Array, 5121: Uint8Array }[a.componentType];
    if (b.byteStride) throw Error('Strided buffer');
    return new T(
      f.buffer,
      base + f.byteOffset + (b.byteOffset || 0) + (a.byteOffset || 0),
      a.count * { SCALAR: 1, VEC4: 4, VEC3: 3, VEC2: 2 }[a.type],
    );
  };
  const bones = {};
  function traverse(i, from = [0, 0, 0], q = ident) {
    const n = g.nodes[i],
      p = add(from, rot(q, n.translation || [0, 0, 0])),
      r = qmul(q, n.rotation || ident);
    bones[n.name] = { p, q: r };
    for (let ch of n.children || []) traverse(ch, p, r);
  }
  // All bind geometry in source Z-up space. Ignore the glTF wrapper's Y-up conversion.
  if (g.nodes.length > 1) traverse(1);
  const joints = (g.skins?.[0]?.joints || []).map((i) => g.nodes[i].name),
    prims = [];
  for (let [m, me] of g.meshes.entries())
    for (let p of me.primitives) {
      const at = p.attributes;
      if (g.materials?.[p.material]?.extras?.rage?.shader === 'hash_FC34F08B') continue;
      prims.push({
        m,
        uvs: [0, 1, 2, 3].map((i) => arr(at['TEXCOORD_' + i])),
        mat: p.material,
        pos: arr(at.POSITION),
        normal: arr(at.NORMAL),
        index: arr(p.indices),
        j: arr(at.JOINTS_0),
        weight: arr(at.WEIGHTS_0),
        color: arr(at.COLOR_0),
      });
    }
  if (!prims.length || !prims.some((p) => p.pos.length > 15)) throw Error('empty');
  let obj = { prims, bones, joints };
  models.set(name, obj);
  return obj;
}

const car = load(meta.base);
const bindings = new Map(Object.keys(car.bones).map((n) => [jo(n), n]));
const attach = [];
const isRotorcraft = Object.keys(car.bones).some((k) => k.startsWith('rotor_main_'));
const extraRims = stuff.filter(([off, key, remove, label]) => /^rim_misc_/.test(label));
if (extraRims.length && !wheel.rim) wheel.rim = extraRims[0][0];
let skipped = 0;
// Real selected panels and mechanical parts first. Cosmetic mounts last.
const rank = ([off, key, remove, name]) =>
  /_mnt_|dangle_mount|whiplight|aerial_offr|snorkel_body_offr/.test(name) ? 2 : !remove.length ? 1 : 0;
const sortedParts = stuff
  .filter(([off, key, remove, label]) => {
    // Many factory kits list every possible mount. Unused holders are hidden at runtime.
    if (/_mnt_|_dangle_mount|whiplight_offr_mnt|^rim_misc_|_(rusty|worn|tarnished)_heavy_overlay$/.test(label))
      return false;
    if (/snorkel_body_offr/.test(label) && !stuff.some((t) => /snorkel/.test(t[3]) && !/snorkel_body/.test(t[3])))
      return false;
    return true;
  })
  .sort((x, y) => rank(x) - rank(y));
const accessoryBones = new Map();
for (let [off, key, remove, label] of sortedParts) {
  if (attach.length >= 48 || off === meta.base || attach.some((a) => a.off === off && a.key === key)) continue;
  const bone = bindings.get(key);
  if (!bone && !accessoryBones.has(key)) {
    skipped++;
    continue;
  }
  try {
    const part = load(off);
    const local = car.bones[bone] || accessoryBones.get(key),
      origin = car.bones.chassis || { p: [0, 0, 0], q: ident };
    // Some free-standing hood panels are already bound to the chassis in their own scene.
    const pa = part.prims[0].pos;
    let maxY = -99,
      minY = 99;
    for (let i = 1; i < pa.length; i += 3) {
      maxY = Math.max(pa[i], maxY);
      minY = Math.min(pa[i], minY);
    }
    const w = Math.abs((minY + maxY) / 2);
    const place = w > 1.3 && Math.abs(local.p[1]) > 1.1 ? origin : local;
    if (!place || !place.p.every(Number.isFinite)) continue;
    const nodeLabel = label || part.joints[0] || '';
    attach.push({ off, key, label: nodeLabel, place });
    for (let [n, frame] of Object.entries(part.bones)) {
      const h = jo(n);
      if (!bindings.has(h) && !accessoryBones.has(h))
        accessoryBones.set(h, { p: add(place.p, rot(place.q, frame.p)), q: qmul(place.q, frame.q) });
    }
    for (let k of remove) if (bindings.has(k) && k !== 'd418625e') hide.add(bindings.get(k));
  } catch {
    skipped++;
  }
}
function limits(obj) {
  let low = [Infinity, Infinity, Infinity],
    high = [-Infinity, -Infinity, -Infinity];
  for (let { pos } of obj.prims)
    for (let k = 0; k < pos.length; k++) {
      const i = k % 3;
      low[i] = Math.min(low[i], pos[k]);
      high[i] = Math.max(high[i], pos[k]);
    }
  return { low, high };
}
let { low, high } = limits(car);
const size = high.map((x, i) => x - low[i]);
if (!size.every((x) => Number.isFinite(x) && x > 0.1 && x < 40)) throw Error('invalid body bounds');
const wheelList = [];
const axis = Object.keys(car.bones).filter((k) => /^wheel_[lr]([fr]|m\d?)$/i.test(k));
const bike = axis.length === 2 && axis.every((k) => Math.abs(car.bones[k].p[0]) < 0.17);
let floor = low[2];
if (axis.length >= 4 || bike) {
  for (let name of axis) {
    const b = car.bones[name],
      rear = /[mr]\d?$/i.test(name),
      right = name.startsWith('wheel_r');
    const ry = rear ? 'tireR' : 'tire',
      rr = rear ? 'rimR' : 'rim',
      ax = rear ? 'RearAxle' : 'FrontAxle';
    const tire = wheel[ry] || wheel.tire || defaultWheel[ry] || defaultWheel.tire || wheel.tireR || defaultWheel.tireR;
    const rim = wheel[rr] || wheel.rim || defaultWheel[rr] || defaultWheel.rim || wheel.rimR || defaultWheel.rimR;
    if (!rim) continue;
    try {
      const r = load(rim),
        rm = limits(r),
        t = tire ? load(tire) : null,
        tr = t ? limits(t) : null;
      const uses = (key) =>
        key === ax || key === 'AllAxles' || (key === 'MiddleAxle' && ((bike && rear) || name[7] === 'm'));
      function ratioFor(items) {
        let positive = 0,
          delta = 0;
        for (const entry of items) {
          if (!entry) continue;
          const [a, rat] = entry;
          if (!uses(a)) continue;
          if (rat > 0.27 && rat < 1) positive = rat;
          else if (Math.abs(rat) < 0.2) delta += rat;
        }
        return positive ? Math.min(0.92, Math.max(0.41, positive + delta)) : 0;
      }
      const stock = ratioFor(meta.defaults.map((k) => db.size[k]));
      let ratio = ratioFor(changes) || stock || 0.735,
        space = 0,
        camber = 0,
        wide = 0;
      const rimSize = meta.radii?.[rear ? 1 : 0];
      let radius = bike
        ? 0.306
        : Math.max(0.225, Math.min(0.79, size[0] * 0.178, Math.max(size[0] * 0.165, b.p[2] - low[2] + 0.105)));
      if (rimSize >= 0.055 && rimSize < 0.9) {
        const fromRim = rimSize / (stock || ratio);
        radius = bike
          ? Math.min(0.49, Math.max(0.085, fromRim))
          : Math.max(radius * 0.84, Math.min(radius * 1.35, fromRim));
      }
      for (let [a, rat, delta, extra, sp, cam] of changes) {
        if (!uses(a)) continue;
        if (Math.abs(delta) < 0.28) radius += delta * 0.5;
        wide += Math.min(0.14, Math.max(-0.09, extra));
        space += sp;
        camber += cam;
      }
      const at = b.p.slice();
      if (!bike) at[0] += (right ? 1 : -1) * Math.max(-0.12, Math.min(0.12, space));
      radius = Math.max(bike ? 0.075 : 0.16, Math.min(0.91, radius));
      let width = bike
        ? Math.min(0.245, Math.max(0.047, radius * (rear ? 0.58 : 0.389) + wide))
        : Math.max(0.12, Math.min(0.58, radius * 0.686 + wide));
      floor = Math.min(floor, at[2] - radius);
      const sin = Math.sin(camber / 2) * (right ? 1 : -1);
      const q = qmul(b.q, [0, sin, 0, Math.cos(camber / 2)]);
      const wheelParts = [[rim, 'rim', rm, tire ? radius * ratio : radius]];
      if (tire) wheelParts.push([tire, 'tyre', tr, radius]);
      for (let [id, kind, bb, rad] of wheelParts) {
        const sc = rad / Math.max(0.15, (bb.high[2] - bb.low[2]) / 2);
        const turn = right ? [0, 0, 1, 0] : ident;
        const scx = (width * (kind === 'tyre' ? 1 : 0.99)) / Math.max(0.1, bb.high[0] - bb.low[0]);
        wheelList.push([id, at, qmul(q, turn), [scx, sc, sc], kind, ratio]);
      }
    } catch {
      skipped++;
    }
  }
}
if (
  !isRotorcraft &&
  (bike || axis.length >= 4) &&
  wheelList.filter((x) => x[4] === 'rim').length < axis.length &&
  meta.kind !== 'Helicopters' &&
  meta.kind !== 'Planes'
)
  throw Error('wheel data unavailable');
const ss = 2,
  w = 1024 * ss,
  h = 512 * ss;
const eye = unit(bike ? [-1.42, 0.84, 0.29] : [-1.07, 1, 0.308]),
  right = unit(cross([0, 0, 1], eye)),
  up = cross(eye, right);
const center = [(low[0] + high[0]) / 2, (low[1] + high[1]) / 2, (floor + high[2]) / 2];
let zoom = 1,
  ox = 0,
  oy = 0;
const dist = Math.max(size[1], size[0], size[2]) * 2.75;
function project(p) {
  const a = [p[0] - center[0], p[1] - center[1], p[2] - center[2]];
  const z = dot(eye, a),
    f = (zoom * dist) / Math.max(0.5 * dist, dist - z);
  return [ox + dot(right, a) * f, oy - dot(up, a) * f, z];
}
const bound = [Infinity, -Infinity, Infinity, -Infinity];
const testPoint = (p) => {
  const [x, y] = project(p);
  bound[0] = Math.min(bound[0], x);
  bound[1] = Math.max(bound[1], x);
  bound[2] = Math.min(bound[2], y);
  bound[3] = Math.max(bound[3], y);
};
function fit(m, p = [0, 0, 0], q = ident, scale = [1, 1, 1]) {
  for (let { pos } of m.prims)
    for (let i = 0; i < pos.length; i += 3 * Math.max(1, Math.floor(pos.length / 5100))) {
      testPoint(add(p, rot(q, [pos[i] * scale[0], pos[i + 1] * scale[1], pos[i + 2] * scale[2]])));
    }
}
fit(car);
for (let { off, place } of attach) fit(load(off), place.p, place.q);
for (let [id, p, q, s] of wheelList) fit(load(id), p, q, s);
zoom = Math.min((w * 0.9) / (bound[1] - bound[0]), (h * 0.742) / (bound[3] - bound[2]));
if (!Number.isFinite(zoom) || zoom <= 0) throw Error('bad scale');
ox = w / 2 - ((bound[0] + bound[1]) * zoom) / 2;
oy = h * 0.454 - ((bound[2] + bound[3]) * zoom) / 2;

import { inflateSync } from 'node:zlib';
function unpackPNG(buf) {
  if (buf.readUInt32BE(0) !== 0x89504e47 || buf.readUInt32BE(4) !== 0x0d0a1a0a) throw Error('texture header');
  let w = buf.readUInt32BE(16),
    h = buf.readUInt32BE(20),
    cs = buf[25] === 6 ? 4 : 3;
  if (!w || !h || w * h > 16777216 || w > 8192 || h > 8192 || buf[24] !== 8 || ![2, 6].includes(buf[25]) || buf[28])
    throw Error('texture size');
  const stream = [];
  for (let a = 8; a + 12 <= buf.length; ) {
    const n = buf.readUInt32BE(a);
    if (a + 12 + n > buf.length) throw Error('PNG length');
    if (buf.readUInt32BE(a + 4) === 0x49444154) stream.push(buf.subarray(a + 8, a + 8 + n));
    a += n + 12;
  }
  const stride = w * cs,
    raw = inflateSync(Buffer.concat(stream), { maxOutputLength: (stride + 1) * h });
  if (raw.length !== (stride + 1) * h) throw Error('PNG rows');
  const pixels = Buffer.allocUnsafe(stride * h);
  for (let y = 0, dst = 0, src = 0; y < h; y++) {
    const mode = raw[src++];
    if (mode > 4) throw Error('PNG filter');
    if (mode === 0) {
      raw.copy(pixels, dst, src, src + stride);
      src += stride;
      dst += stride;
      continue;
    }
    for (let x = 0; x < stride; x++, src++, dst++) {
      let l = x < cs ? 0 : pixels[dst - cs],
        u = y === 0 ? 0 : pixels[dst - stride],
        ref;
      if (mode === 4) {
        let c = y === 0 || x < cs ? 0 : pixels[dst - stride - cs];
        let dl = Math.abs(u - c),
          du = Math.abs(l - c),
          dc = Math.abs(l + u - 2 * c);
        ref = dl <= du && dl <= dc ? l : du <= dc ? u : c;
      } else ref = mode === 1 ? l : mode === 2 ? u : (l + u) >> 1;
      pixels[dst] = raw[src] + ref;
    }
  }
  return { w, h, cs, pixels };
}

function regions(tex) {
  // Locate the reserved number plates in the control map from connected masks.
  const step = Math.max(1, Math.floor(tex.w / 512)),
    w = Math.floor(tex.w / step),
    h = Math.floor(tex.h / step),
    data = new Uint8Array(w * h),
    queue = new Int32Array(w * h);
  if (w * h > 1200000) return [];
  for (let y = 0; y < h; y++)
    for (let x = 0; x < w; x++) {
      const p = (y * step * tex.w + x * step) * tex.cs;
      if (tex.pixels[p + 1] > 100 && tex.pixels[p + 1] < 162 && Math.abs(tex.pixels[p] - 128) < 30) data[y * w + x] = 1;
    }
  const list = [];
  for (let i = 0; i < data.length; i++) {
    if (!data[i]) continue;
    let sx = 0,
      sy = 0,
      xy = 0,
      xx = 0,
      yy = 0,
      n = 1;
    queue[0] = i;
    data[i] = 0;
    for (let k = 0; k < n; k++) {
      let p = queue[k],
        x = p % w,
        y = (p - x) / w;
      sx += x;
      sy += y;
      xx += x * x;
      xy += x * y;
      yy += y * y;
      for (let q of [p - 1, p + 1, p - w, p + w])
        if (data[q]) {
          data[q] = 0;
          queue[n++] = q;
        }
    }
    if (n < 0.00075 * w * h || n > 0.035 * w * h) continue;
    let x = sx / n,
      y = sy / n,
      V = xx / n - x * x,
      W = yy / n - y * y,
      C = xy / n - x * y;
    let angle = 0.5 * Math.atan2(2 * C, V - W),
      major = Math.hypot(V - W, 2 * C);
    let u = Math.sqrt((V + W + major) * 6),
      v = Math.sqrt((V + W - major) * 6);
    if (!Number.isFinite(v) || v / u < 0.46 || n / (u * v) < 0.75) continue;
    list.push({ x: x / w, y: y / h, a: angle, s: u / w, t: v / h, fill: n / u / v });
  }
  return list;
}
// Texture references are indexed by installed parts, never by garage or slot.
const loadedTex = new Map();
let texBudget = 0;
function getTexture(ref) {
  if (!ref) return null;
  const [stem, index, w, h] = ref,
    key = stem + '/' + index;
  if (loadedTex.has(key)) return loadedTex.get(key);
  loadedTex.set(key, null);
  if (
    !/^ttdb_vehicles(?:_loose_[01]_1)?$/.test(stem) ||
    !Number.isSafeInteger(index) ||
    index < 0 ||
    w * h > 8388608 ||
    texBudget + w * h > 19000000 ||
    loadedTex.size > 6 ||
    performance.now() - start > 16000
  )
    return null;
  texBudget += w * h;
  try {
    const path = join(resolve(game), 'data', 'ttdb', 'vehicles', stem + '.ttpf');
    if (fs.statSync(path).size !== db.texpacks[stem]) return null;
    const dir = join(tmp, 'map' + loadedTex.size);
    fs.mkdirSync(dir);
    const r = spawnSync(
      join(baseDir, 'openrage-cli.exe'),
      ['ttpf', 'export', path, dir, '--index', '' + index, '--format', 'png'],
      { windowsHide: true, stdio: 'ignore', timeout: 4500, env: { ...process.env, OPENRAGE_CONFIG_DIR: tmp } },
    );
    if (r.status !== 0) return null;
    const file = join(dir, index + '.png');
    if (fs.statSync(file).size > 40e6) return null;
    const tex = unpackPNG(fs.readFileSync(file));
    if (tex.w !== w || tex.h !== h) return null;
    loadedTex.set(key, tex);
    return tex;
  } catch {
    return null;
  }
}
let wrap = null,
  under = null,
  banner = null,
  band = null,
  tirePrint = null;
const rimTone = {};
for (const key of parts) {
  const d = db.liveries[key];
  if (d && (!d.base || d.base === model)) {
    if (wrap?.base && !d.base) under = d;
    else {
      if (wrap && !wrap.base) under = wrap;
      wrap = d;
    }
  }
  if (db.tireLogo[key]) tirePrint = db.tireLogo[key];
  if (db.banner[key]) banner = db.banner[key];
  if (db.strip[key] && !db.noStrip.includes(key)) band = db.strip[key];
  const rim = db.rim[key];
  if (rim) rimTone[rim[0]] = rim[1];
}
function metal(rgb) {
  if (!rgb) return [153, 158, 165];
  let peak = Math.max(...rgb),
    floor = Math.min(...rgb);
  if (peak - floor < 6) return [peak * 0.86 + 29, peak * 0.92 + 31, peak * 1.03 + 36];
  return rgb.map((c, i) => Math.min(227, Math.max(14, c * (1.12 - 0.13 * i) + 7)));
}
const rimPaint = metal(rimTone[3] || rimTone[2] || rimTone[1]);
const diffuse = getTexture(wrap?.d);
const controlA = !diffuse || wrap?.sticker || (wrap?.d?.[0] && wrap?.a) ? getTexture(wrap?.a) : null;
const controlB = !diffuse || wrap?.sticker ? getTexture(wrap?.b) : null;
const beneath = !diffuse && under ? getTexture(under.a || under.b || under.d) : null;
const sticker = getTexture(wrap?.sticker?.[0]);
const art = !!(diffuse || controlA || controlB);
const placards = sticker ? [controlA, controlB].filter(Boolean).flatMap(regions).slice(0, 6) : [];
for (let t of placards) {
  t.ca = Math.cos(t.a);
  t.sa = Math.sin(t.a);
  if (t.y < 0.5) {
    t.ca *= -1;
    t.sa *= -1;
  }
}
const glassMark = getTexture(banner?.[0]);
const sideMark = getTexture(tirePrint?.[0]);
const stripColor = band && Math.max(...band[2]) >= 50 ? band[2].map((c) => Math.min(246, c * 1.35 + 9)) : null;
// Some diffuse layers are sparse sponsor sheets. Their white substrate is
// the identity of a multiply operation, not a fully painted white car.
function isOverlay(sheet, ctl) {
  if (!sheet || !ctl) return false;
  let bright = 0,
    n = 0;
  for (let y = 3; y < sheet.h; y += 17)
    for (let x = 3; x < sheet.w; x += 17) {
      const i = (y * sheet.w + x) * sheet.cs;
      if (sheet.pixels[i] > 243 && sheet.pixels[i + 1] > 243 && sheet.pixels[i + 2] > 243) bright++;
      n++;
    }
  return n > 30 && bright / n > 0.65;
}
const isDecalSheet = isOverlay(diffuse, controlA || controlB);
const racePack = parts
  .map((k) => db.glassKits[k])
  .filter(Boolean)
  .at(-1);
const stripArt = getTexture(racePack?.top[0]),
  idArt = getTexture(racePack?.num[0]),
  sponsorArt = getTexture(racePack?.logo?.[0]);
const sideGlass = [Infinity, -Infinity, Infinity, -Infinity];
if (racePack)
  for (let { pos, j } of car.prims) {
    for (let k = 0; k < pos.length / 3; k++) {
      if (!/^window_(quarter_)?[lr]r$/.test(car.joints[j[4 * k]] || '')) continue;
      const y = pos[3 * k + 1],
        z = pos[3 * k + 2];
      sideGlass[0] = Math.min(sideGlass[0], y);
      sideGlass[1] = Math.max(sideGlass[1], y);
      sideGlass[2] = Math.min(sideGlass[2], z);
      sideGlass[3] = Math.max(sideGlass[3], z);
    }
  }
function decalPixel(t, u, v, ink, px) {
  if (!t || !(u >= 0 && u < 1 && v >= 0 && v < 1)) return null;
  const i = texel(t, u, v),
    q = t.pixels;
  if (ink) return q[i] > 85 ? ink : null;
  if (t.cs === 4 && q[i + 3] < 120) return null;
  px[0] = q[i];
  px[1] = q[i + 1];
  px[2] = q[i + 2];
  return px;
}
function glassDecal(x, y, z, front, px) {
  const u = front ? (x - wind[0]) / (wind[1] - wind[0]) : 1 - (y - sideGlass[0]) / (sideGlass[1] - sideGlass[0]);
  const v = front ? (wind[3] - z) / (wind[3] - wind[2]) : (sideGlass[3] - z) / (sideGlass[3] - sideGlass[2]);
  if (front)
    return (
      decalPixel(stripArt, (0.82 - u) / 0.64, (v - 0.008) / 0.18, null, px) ||
      decalPixel(idArt, (0.802 - u) / 0.112, (v - 0.215) / 0.159, racePack.num[1], px)
    );
  return (
    decalPixel(sponsorArt, (u - 0.03) / 0.34, (v - 0.43) / 0.41, null, px) ||
    decalPixel(idArt, (u - 0.421) / 0.22, (v - 0.444) / 0.32, racePack.num[1], px)
  );
}

const wind = [Infinity, -Infinity, Infinity, -Infinity];
if (glassMark || stripColor || racePack)
  for (let { pos, j } of car.prims) {
    for (let k = 0; k < pos.length / 3; k++) {
      if (car.joints[j[4 * k]] !== 'windscreen') continue;
      const x = pos[3 * k],
        z = pos[3 * k + 2];
      wind[0] = Math.min(wind[0], x);
      wind[1] = Math.max(wind[1], x);
      wind[2] = Math.min(wind[2], z);
      wind[3] = Math.max(wind[3], z);
    }
  }
function texel(tex, u, v) {
  return (
    (Math.min(tex.h - 1, Math.max(0, Math.floor(v * tex.h))) * tex.w +
      Math.min(tex.w - 1, Math.max(0, Math.floor(u * tex.w)))) *
    tex.cs
  );
}
function glassColor(x, z) {
  const u = (x - wind[0]) / (wind[1] - wind[0]),
    v = (wind[3] - z) / (wind[3] - wind[2]);
  if (v > 0.166 || v < 0) return null;
  if (glassMark) {
    const U = 0.5 + (u - 0.5) / 0.64,
      V = v / 0.166;
    if (U > 0 && U < 1 && glassMark.pixels[texel(glassMark, U, V)] > 79) return banner[1];
  }
  return stripColor;
}
// The blue-channel high nibble selects the material. The second control
// texture addresses the upper 16 palette rows. Green varies within a slot.
function toneAt(ctrl, layout, offset, u, v, base) {
  const j = texel(ctrl, u, v),
    q = ctrl.pixels,
    i = offset + (q[j + 2] >> 4),
    p = layout.colors[i],
    m = layout.variants[i];
  if (!p && !m) return base;
  const main = p || base;
  if (isDecalSheet && m) {
    if (q[j + 1] > 179 && m[1]) return m[1];
    if (q[j + 1] > 62 && m[0]) return m[0];
    return main;
  }
  if (m && q[j + 1] > 166 && m[1]) return m[1];
  if (m && q[j + 1] < 77 && m[0]) return m[0];
  return main;
}
function liveryColor(u, v, hue, px) {
  if (u < 0 || u >= 1 || v <= 0 || v >= 1) return null;
  for (let a of placards) {
    let dx = u - a.x,
      dy = v - a.y;
    if (Math.abs(dx) + Math.abs(dy) > 0.19) continue;
    let U = (dx * a.ca + dy * a.sa) / a.s + 0.5,
      V = (-dx * a.sa + dy * a.ca) / a.t + 0.5;
    if (U < 0 || U >= 1 || V < 0 || V >= 1) continue;
    if (V > 0.85 || V < 0.065 || U < 0.045 || U > 0.955) return wrap.sticker[2];
    return sticker.pixels[texel(sticker, U, (V - 0.06) / 0.76)] > 85 ? wrap.sticker[2] : wrap.sticker[1];
  }
  let paintSlot = null;
  if (beneath) paintSlot = toneAt(beneath, under, under.a ? 0 : 16, u, v, null);
  if (controlA) paintSlot = toneAt(controlA, wrap, 0, u, v, paintSlot);
  if (controlB) paintSlot = toneAt(controlB, wrap, 16, u, v, paintSlot);
  if (!diffuse) return paintSlot || null;
  let j = texel(diffuse, u, v),
    q = diffuse.pixels;
  if (isDecalSheet && Math.min(q[j], q[j + 1], q[j + 2]) > 237) return paintSlot || hue;
  if (diffuse.cs === 4 && q[j + 3] < 120) return paintSlot || hue;
  px[0] = q[j];
  px[1] = q[j + 1];
  px[2] = q[j + 2];
  return px;
}
const light = unit([-0.62, 0.5, 1]),
  soft = unit([0.52, 0.83, 0.49]),
  spec = unit(add(light, eye));
const tire = [40, 42, 47],
  silver = [161, 168, 173],
  glass = [26, 43, 59],
  black = [35, 40, 47],
  red = [178, 31, 34],
  pale = [95, 108, 122];
function tint(b, m, mat, type) {
  if (type === 'rim') return rimPaint;
  if (type === 'pipe' || /exhaust/.test(b)) return silver;
  if (/headlightcase/.test(b)) return mat > 1 ? pale : black;
  if (/drlight|foglight/.test(b)) return silver;
  if (/grill/.test(b)) return black;
  if (type === 'tyre') return tire;
  if (type === 'wing') return mat === 0 ? paint : black;
  if (type === 'panel') return mat === 0 ? paint : mat === 1 ? black : mat === 2 ? accent : black;
  if (/taillight|brake_light|reflector/.test(b)) return red;
  if (/headlight|light_glass/.test(b)) return pale;
  if (/window_|windscreen|glass/.test(b) || mat === 27) return glass;
  if (/exhaust|badge|brakedisc|handle/.test(b)) return silver;
  if (
    ((m === 0 || m === 1) && mat === 0) ||
    (mat === 0 && /door_|bodyshell|boot_mesh|bumper_|bonnet_mesh|chassis|wing_/.test(b))
  )
    return paint;
  if (m === 1 && mat === 2) return silver;
  return black;
}
const rgb = new Uint8ClampedArray(w * h * 3),
  zbuf = new Float32Array(w * h),
  tag = new Int32Array(w * h);
const clamp = (t) => Math.max(0, Math.min(1, t));
function background() {
  zbuf.fill(-1e8);
  tag.fill(0);
  for (let y = 0; y < h; y++)
    for (let x = 0; x < w; x++) {
      const p = (y * w + x) * 3,
        X = x / w - 0.5,
        Y = y / h;
      const glow = Math.exp(-3.1 * X * X - 3.7 * (Y - 0.54) ** 2);
      const a = 34 + glow * 81 + 14 * Y + Math.exp(-((Y - 0.63) ** 2) * 42) * 12;
      rgb[p] = a;
      rgb[p + 1] = a * 1.1 + 5;
      rgb[p + 2] = a * 1.23 + 14;
    }
  for (let step = -5; step <= 5; step++) {
    let yc = center[1] + step * 0.082 * size[1],
      pt = project([center[0], yc, floor]),
      rx = zoom * size[0] * (isRotorcraft ? 0.12 : 0.43),
      ry = zoom * size[0] * (isRotorcraft ? 0.05 : 0.128);
    for (let y = Math.max(0, Math.floor(pt[1] - ry * 2)); y < Math.min(h, pt[1] + ry * 2); y++)
      for (let x = Math.max(0, Math.floor(pt[0] - rx * 2)); x < Math.min(w, pt[0] + rx * 2); x++) {
        let p = 3 * (y * w + x),
          fac = 1 - 0.5 * Math.exp(-1.6 * (((x - pt[0]) / rx) ** 2 + ((y - pt[1]) / ry) ** 2));
        rgb[p] *= fac;
        rgb[p + 1] *= fac;
        rgb[p + 2] *= fac;
      }
  }
}
function draw(name, where, q, scale, type, hide, id, ratio = 0) {
  const obj = load(name);
  const rubber = type === 'tyre',
    tireSize = rubber ? limits(obj).high[2] : 0;
  let count = 0,
    suppressed = 0;
  for (let { m, mat, pos, normal, index, j, uvs } of obj.prims) {
    const uv = uvs[2],
      pxColor = [0, 0, 0];
    const hasMap = art && uv.length && mat <= 1 && ((type === 'body' && m <= 1) || type === 'panel' || type === 'wing');
    const n = pos.length / 3,
      px = new Float32Array(n * 3),
      shade = new Float32Array(n * 2);
    for (let k = 0; k < n; k++) {
      let i = 3 * k;
      let sy = scale[1],
        sz = scale[2];
      if (rubber && tireSize > 0.51) {
        const R = Math.hypot(pos[i + 1], pos[i + 2]);
        // Fit the bead to this rim without shrinking the tread or the sidewall width.
        const delta = ratio * tireSize - 0.5;
        const deformation = 1 + (delta * clamp((tireSize - R) / (tireSize - 0.5))) / Math.max(0.5, R);
        sy *= deformation;
        sz *= deformation;
      }
      let a = add(where, rot(q, [pos[i] * scale[0], pos[i + 1] * sy, pos[i + 2] * sz]));
      const b = project(a);
      px.set(b, i);
      let N = normal.length
        ? unit(rot(q, [normal[i] / scale[0], normal[i + 1] / scale[1], normal[i + 2] / scale[2]]))
        : [0, 0, 1];
      const facing = clamp(dot(N, eye)),
        sky = clamp((N[2] + 0.3) * 2.1);
      const sun = clamp(dot(N, light)),
        fill = clamp(dot(N, soft));
      const rz = 2 * facing * N[2] - eye[2],
        shine = clamp(dot(N, spec));
      shade[2 * k] = 0.56 + 0.31 * sun + 0.21 * sky + 0.135 * fill + 0.084 * facing;
      if (type === 'rim') {
        const shape = clamp(0.8 + pos[i] * 1.7);
        shade[2 * k] *= 0.97 - 0.62 * shape;
      }
      shade[2 * k + 1] =
        0.055 +
        0.42 * (1 - facing) ** 4 +
        0.27 * shine ** 16 +
        0.57 * shine ** 80 +
        0.29 * Math.exp(-((rz - 0.58) ** 2) / 0.027) +
        0.158 * Math.exp(-((rz + 0.025) ** 2) / 0.004) +
        0.105 * Math.exp(-((rz + 0.63) ** 2) / 0.025);
      if (type === 'rim') shade[2 * k + 1] *= 1 - 0.8 * clamp(0.8 + pos[i] * 1.7);
    }
    for (let t = 0; t < index.length; t += 3) {
      const ia = index[t],
        ib = index[t + 1],
        ic = index[t + 2],
        a = 3 * ia,
        b = 3 * ib,
        c = 3 * ic;
      const bone = obj.joints[j[4 * ia]] || '';
      if (
        hide.has(bone) ||
        (isRotorcraft && bone.includes('_fast_')) ||
        /^(?:head|fog|dr|tail|brake|indicator|reverse).*_glass/.test(bone)
      ) {
        suppressed++;
        continue;
      }
      const x0 = px[a],
        x1 = px[b],
        x2 = px[c],
        y0 = px[a + 1],
        y1 = px[b + 1],
        y2 = px[c + 1];
      const dx1 = x1 - x0,
        dy1 = y1 - y0,
        dx2 = x2 - x0,
        dy2 = y2 - y0,
        D = dx1 * dy2 - dx2 * dy1;
      if (Math.abs(D) < 0.001) continue;
      const left = Math.max(0, Math.ceil(Math.min(x0, x1, x2))),
        end = Math.min(w - 1, Math.floor(Math.max(x0, x1, x2)));
      const top = Math.max(0, Math.ceil(Math.min(y0, y1, y2))),
        bottom = Math.min(h - 1, Math.floor(Math.max(y0, y1, y2)));
      if (left > end || top > bottom) continue;
      count++;
      const decal =
        hasMap &&
        !/grill|headlight|glass|brakedisc|tyre|exhaust/.test(bone) &&
        Math.min(uv[ia * 2], uv[ib * 2], uv[ic * 2]) >= 0 &&
        uv[ia * 2] + uv[ib * 2] + uv[ic * 2] > 0.004 &&
        uv[ia * 2 + 1] + uv[ib * 2 + 1] + uv[ic * 2 + 1] < 2.999;
      const raceWindow = racePack && (bone === 'windscreen' || /^window_(quarter_)?[lr]r$/.test(bone));
      const windshield = bone === 'windscreen' && (glassMark || stripColor) && wind[3] > wind[2] && wind[1] > wind[0];
      const hue = tint(bone, m, mat, type),
        shine =
          hue === tire
            ? 30
            : hue === black
              ? 68
              : hue === glass
                ? 136
                : hue === rimPaint
                  ? 151
                  : hue === silver
                    ? 142
                    : 129;
      for (let y = top; y <= bottom; y++)
        for (let x = left; x <= end; x++) {
          let u = ((x - x0) * dy2 - (y - y0) * dx2) / D,
            v = (dx1 * (y - y0) - dy1 * (x - x0)) / D;
          if (u < 0 || v < 0 || u + v > 1) continue;
          let r = 1 - u - v,
            p = w * y + x,
            z = px[a + 2] * r + px[b + 2] * u + px[c + 2] * v;
          if (z < zbuf[p]) continue;
          tag[p] = id;
          zbuf[p] = z;
          let kd = shade[ia * 2] * r + shade[ib * 2] * u + shade[ic * 2] * v;
          let ks = shine * (shade[ia * 2 + 1] * r + shade[ib * 2 + 1] * u + shade[ic * 2 + 1] * v);
          let surface = null;
          if (decal) {
            const u0 = uv[ia * 2] * r + uv[ib * 2] * u + uv[ic * 2] * v;
            const v0 = uv[ia * 2 + 1] * r + uv[ib * 2 + 1] * u + uv[ic * 2 + 1] * v;
            surface = liveryColor(u0, v0, hue, pxColor);
          } else if (windshield) {
            surface = glassColor(
              pos[a] * r + pos[b] * u + pos[c] * v,
              pos[a + 2] * r + pos[b + 2] * u + pos[c + 2] * v,
            );
          }
          if (raceWindow)
            surface =
              glassDecal(
                pos[a] * r + pos[b] * u + pos[c] * v,
                pos[a + 1] * r + pos[b + 1] * u + pos[c + 1] * v,
                pos[a + 2] * r + pos[b + 2] * u + pos[c + 2] * v,
                bone === 'windscreen',
                pxColor,
              ) || surface;
          if (rubber && sideMark) {
            const Y = pos[a + 1] * r + pos[b + 1] * u + pos[c + 1] * v,
              Z = pos[a + 2] * r + pos[b + 2] * u + pos[c + 2] * v;
            const radius = (Math.hypot(Y, Z) - 0.5) / Math.max(0.01, tireSize - 0.5);
            if (radius > 0.09 && radius < 0.71) {
              let t = Math.atan2(Y, Z);
              if (t > 1.57) t -= Math.PI;
              else if (t < -1.57) t += Math.PI;
              if (Math.abs(t) < 0.66 && sideMark.pixels[texel(sideMark, 0.5 - t / 1.32, (0.71 - radius) / 0.62)] > 87)
                surface = tirePrint[2];
            }
          }
          const tone = surface || hue;
          for (let k = 0; k < 3; k++) rgb[3 * p + k] = kd * tone[k] + ks * (1 - 0.0017 * tone[k]);
        }
    }
  }
  if (!count && type === 'body') throw Error('empty geometry ' + name);
}

background();
draw(meta.base, [0, 0, 0], ident, [1, 1, 1], 'body', hide, 1);
for (let [id, p, q, s, k, ratio] of wheelList) draw(id, p, q, s, k, new Set(), 2, ratio);
for (let [i, { off, place, label }] of attach.entries())
  draw(
    off,
    place.p,
    place.q,
    [1, 1, 1],
    /spoiler|wing/.test(label) ? 'wing' : /exhaust|muffler/.test(label) ? 'pipe' : 'panel',
    new Set(),
    3 + i,
  );
// Screen-space contact shading with short and medium samples in object space.
function shadeScene() {
  const channels = new Uint8ClampedArray(256);
  for (let i = 0; i < 256; i++) {
    const t = i / 255;
    channels[i] = 255 * (Math.pow(t, 0.9) * 0.982 + 0.018 * t);
  }
  const ring = [
    [-2, -1],
    [2, 1],
    [-1, 2],
    [1, -2],
    [-7, -1],
    [1, -7],
    [7, 1],
    [-1, 7],
    [-12, -11],
    [12, -11],
    [-12, 11],
    [12, 11],
  ];
  const offsets = ring.map(([x, y]) => x + y * w),
    step = 0.7 / zoom,
    limit = size[0] * 0.27;
  for (let y = 13; y < h - 13; y++)
    for (let x = 14; x < w - 14; x++) {
      const p = y * w + x;
      if (!tag[p]) continue;
      const z = zbuf[p];
      let shadow = 0;
      for (let i = 0; i < 12; i++) {
        const dis = zbuf[p + offsets[i]] - z,
          near = step * (i < 4 ? 3.5 : i < 8 ? 10 : 21);
        if (dis > near && dis < limit) shadow += Math.min(1, (dis - near) * 42) * (1 - dis / limit);
      }
      let f = 1 - 0.036 * shadow;
      const b = p * 3;
      rgb[b] = f * channels[rgb[b]];
      rgb[b + 1] = f * channels[rgb[b + 1]];
      rgb[b + 2] = f * channels[rgb[b + 2]];
    }
}
shadeScene();
let visible = 0,
  wheelPixels = 0;
for (let id of tag) {
  if (id === 1) visible++;
  if (id === 2) wheelPixels++;
}
if (visible < w * h * (bike ? 0.006 : 0.035) || (wheelList.length && wheelPixels < 150)) throw Error('empty scene');
const raw = Buffer.alloc(16 + 1024 * 512 * 4);
raw.write(token, 0, 16, 'ascii');
for (let y = 0; y < 512; y++)
  for (let x = 0; x < 1024; x++) {
    let pos = 16 + (y * 1024 + x) * 4;
    for (let k = 0; k < 3; k++) {
      const p = 3 * (2 * y * w + x * 2) + k;
      raw[pos + 2 - k] = Math.round((rgb[p] + rgb[p + 3] + rgb[p + 3 * w] + rgb[p + 3 * w + 3]) / 4);
    }
    raw[pos + 3] = 255;
  }
const file = join(tmp, 'tile.tmp');
fs.writeFileSync(file, raw);
fs.renameSync(file, out);
try {
  prune();
} catch {}
console.log(
  JSON.stringify({
    model,
    ms: Math.round(performance.now() - start),
    diffuse: !!diffuse,
    mask: !!(controlA || controlB),
    numbers: placards.length,
    banner: !!glassMark,
    parts: matches.length,
    paint: finish[1],
    wheels: wheelList.length,
    added: attach.map((x) => x.label),
    hide: [...hide],
    skipped,
    visible,
    wheelPixels,
  }),
);
