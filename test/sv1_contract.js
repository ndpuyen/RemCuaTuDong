const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const root = path.resolve(__dirname, '..');
const read = name => JSON.parse(fs.readFileSync(path.join(root, name), 'utf8').replace(/^\uFEFF/, ''));
const diagram = read('diagram.json');
const ids = new Set(diagram.parts.map(p => p.id));
assert.equal(ids.size, diagram.parts.length);
const connected = (a, b) => diagram.connections.some(c =>
  (c[0] === a && c[1] === b) || (c[1] === a && c[0] === b));
for (const [name, pin] of [['faultSwitch', 27], ['limitOpen', 32], ['limitClosed', 33]]) {
  assert(ids.has(name));
  assert(connected(name + ':2', 'esp:' + pin));
  assert(connected(name + ':3', 'esp:GND.1'));
  assert.equal(diagram.parts.find(p => p.id === name).attrs.value, '');
}
for (const [a, b] of [['resetJam:1.l', 'esp:25'], ['resetJam:2.l', 'esp:GND.1'],
  ['servo1:PWM', 'esp:18'], ['ldr1:AO', 'esp:34'], ['dht1:SDA', 'esp:21'],
  ['esp:17', '$serialMonitor:RX'], ['esp:16', '$serialMonitor:TX']]) assert(connected(a, b), a);
console.log('PASS: Wokwi end-stop/reset/sensor/servo/UART wiring');

const nodes = new Map();
for (const filename of ['RemCuaTuDong.json']) {
  const flow = read('nodered/' + filename);
  const local = new Set();
  assert(flow.some(n => n.type === 'tab'), filename + ': missing complete tab');
  for (const n of flow) {
    assert(!local.has(n.id), filename + ': duplicate local ID');
    local.add(n.id);
    if (nodes.has(n.id)) assert.deepEqual(n, nodes.get(n.id), 'conflicting shared config');
    nodes.set(n.id, n);
    if (n.type === 'inject' && /(?:request\/manual|command(?:\/reset)?)$/.test(n.topic || ''))
      assert.equal(n.once, false, 'import must not trigger an automatic movement/reset request');
  }
}
for (const n of nodes.values()) {
  if (n.z) assert.equal(nodes.get(n.z)?.type, 'tab', n.id + ': missing tab');
  for (const id of (n.wires || []).flat()) assert(nodes.has(id), 'dangling wire: ' + id);
  for (const id of n.links || []) assert(nodes.has(id), 'dangling Link: ' + id);
  for (const key of ['broker', 'bot', 'client']) {
    if (n.type !== 'mqtt-broker' && n.type !== 'telegram bot' && n[key])
      assert(nodes.has(n[key]), n.id + ': missing config ' + key);
  }
  if (n.type === 'mqtt out' && /^remcuatudong\/(command|controller\/heartbeat)/.test(n.topic || ''))
    assert(n.retain === false || n.retain === 'false');
}
assert.equal([...nodes.values()].filter(n => n.type === 'tab').length, 3);
console.log('PASS: combined group flow has three resolved tabs, config and cross-tab Links (structure only)');
