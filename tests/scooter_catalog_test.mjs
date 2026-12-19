// Run with Node.js. Does not read the game, player data or the local cache.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const raw = readFileSync(new URL('../data/ScooterRender/catalog.json', import.meta.url), 'utf8');
const db = JSON.parse(raw);
const maps = ['wheel', 'colors', 'size', 'visual', 'expand', 'liveries', 'rim', 'banner', 'strip', 'tireLogo', 'glassKits'];
const keys = [...new Set(maps.flatMap(name => Object.keys(db[name])))].sort();
assert(keys.length > 0 && keys.length < 65536);
assert(keys.every(id => /^[0-9a-f]{8}$/.test(id)));
assert.equal(db.imageKeys, keys.join(''), 'refresh the visual part index');
assert(raw.startsWith('{"imageKeys":"' + db.imageKeys + '",'), 'keep the index readable by the trainer');
assert(Number.isSafeInteger(db.bytes) && db.bytes > 0);
for (const [name, model] of Object.entries(db.models)) {
    assert.match(name, /^[a-z0-9_]{1,48}$/);
    assert.match(model.key, /^[0-9a-f]{16}$/);
    assert(Number.isSafeInteger(model.base) && model.base > 0 && model.base < db.bytes, name);
}
console.log('PASS', Object.keys(db.models).length, 'models and', keys.length, 'indexed part IDs');
