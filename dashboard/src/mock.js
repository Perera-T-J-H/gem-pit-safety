const WARN_GAS = 1.5;   // gas index = reading / clean-air baseline
const DANGER_GAS = 2.5;
const HEAT_C = 38;
const DEPTH_MAX_M = 10;

const pit = {
  id: 'PIT-01',
  name: 'Pit 1 - Rathnapura',
  maxDepth: 12,                 // metres
  warnDepth: DEPTH_MAX_M,
  tunnels: [                    // side tunnels leaving the shaft
    { depth: 4, length: 18 },
    { depth: 8, length: 14 },
  ],
};

const rnd = (a, b) => a + Math.random() * (b - a);
const clamp = (v, a, b) => Math.min(b, Math.max(a, v));

const workers = [
  { id: 'B-01', name: 'Nimal Perera',    depth: 4, x: 6,  temp: 31, hum: 78, battery: 92, kind: 'tunnel', tunnelDepth: 4 },
  { id: 'B-02', name: 'Sunil Fernando',  depth: 8, x: 9,  temp: 33, hum: 82, battery: 74, kind: 'tunnel', tunnelDepth: 8 },
  { id: 'B-03', name: 'Kamal Silva',     depth: 6, x: 0,  temp: 30, hum: 75, battery: 58, kind: 'shaft' },
  { id: 'B-04', name: 'Ruwan Jayasinghe',depth: 2, x: 0,  temp: 29, hum: 70, battery: 31, kind: 'shaft' },
].map((w) => ({ ...w, sos: false, manDown: false, lost: false, lastSeen: Date.now(), dir: 1 }));

const nodes = [
  { id: 'N-01', name: 'Shaft node',     depth: 3, x: 0,  battery: 88, gas: { co: 1.0, co2: 1.0, ch4: 1.0 }, forced: null },
  { id: 'N-02', name: 'Tunnel A end',   depth: 4, x: 18, battery: 65, gas: { co: 1.0, co2: 1.0, ch4: 1.0 }, forced: null },
  { id: 'N-03', name: 'Tunnel B end',   depth: 8, x: 14, battery: 47, gas: { co: 1.0, co2: 1.0, ch4: 1.0 }, forced: null },
];

function gasLevel(n) {
  const worst = Math.max(n.gas.co, n.gas.co2, n.gas.ch4);
  return worst >= DANGER_GAS ? 'DANGER' : worst >= WARN_GAS ? 'WARNING' : 'OK';
}

function step() {
  const now = Date.now();
  for (const w of workers) {
    if (!w.lost) {
      w.lastSeen = now;
      if (w.kind === 'shaft') {
        w.depth = clamp(w.depth + rnd(-0.6, 0.6), 0.5, 9.5);
      } else {
        w.x = clamp(w.x + w.dir * rnd(0, 1.2), 2, pit.tunnels.find((t) => t.depth === w.tunnelDepth).length - 1);
        if (Math.random() < 0.15) w.dir *= -1;
        w.depth = w.tunnelDepth;
      }
      w.temp = clamp(w.temp + rnd(-0.4, 0.4), 26, 45);
      w.hum = clamp(w.hum + rnd(-1, 1), 55, 95);
    }
    w.battery = clamp(w.battery - 0.01, 0, 100);
  }
  for (const n of nodes) {
    for (const k of Object.keys(n.gas)) {
      const target = n.forced ? (k === n.forced ? 2.9 : 1.1) : 1.0;
      n.gas[k] += (target - n.gas[k]) * 0.4 + rnd(-0.03, 0.03);
      n.gas[k] = Math.max(0.8, n.gas[k]);
    }
  }
}

function workerStatus(w, pitGas) {
  if (w.lost || Date.now() - w.lastSeen > 15000) return { status: 'LOST', reason: 'SIGNAL LOST' };
  if (w.sos) return { status: 'DANGER', reason: 'SOS PRESSED' };
  if (w.manDown) return { status: 'DANGER', reason: 'MAN DOWN' };
  if (pitGas === 'DANGER') return { status: 'DANGER', reason: 'GAS DANGER' };
  if (w.temp > HEAT_C) return { status: 'WARNING', reason: 'HEAT WARNING' };
  if (w.depth > DEPTH_MAX_M) return { status: 'WARNING', reason: 'TOO DEEP' };
  if (pitGas === 'WARNING') return { status: 'WARNING', reason: 'GAS WARNING' };
  return { status: 'OK', reason: '' };
}

export async function mockStatus() {
  step();
  const nodeOut = nodes.map((n) => ({
    id: n.id, name: n.name, depth: n.depth, x: n.x, battery: Math.round(n.battery),
    gas: { co: +n.gas.co.toFixed(2), co2: +n.gas.co2.toFixed(2), ch4: +n.gas.ch4.toFixed(2) },
    level: gasLevel(n),
    lastSeen: new Date().toISOString(),
  }));
  const levels = nodeOut.map((n) => n.level);
  const pitGas = levels.includes('DANGER') ? 'DANGER' : levels.includes('WARNING') ? 'WARNING' : 'OK';

  return {
    serverTime: new Date().toISOString(),
    pit,
    workers: workers.map((w) => ({
      id: w.id, name: w.name,
      depth: +w.depth.toFixed(1), x: +w.x.toFixed(1),
      temp: +w.temp.toFixed(1), hum: Math.round(w.hum), battery: Math.round(w.battery),
      lastSeen: new Date(w.lastSeen).toISOString(),
      ...workerStatus(w, pitGas),
    })),
    nodes: nodeOut,
  };
}

// Demo buttons (viva): force an event on a worker or node.
export function mockTrigger(kind, id) {
  const w = workers.find((x) => x.id === id);
  const n = nodes.find((x) => x.id === id);
  if (kind === 'sos' && w) w.sos = true;
  if (kind === 'mandown' && w) w.manDown = true;
  if (kind === 'heat' && w) w.temp = 41;
  if (kind === 'lost' && w) { w.lost = true; w.lastSeen = Date.now() - 20000; }
  if (kind === 'gas' && n) n.forced = 'ch4';
  if (kind === 'clear') {
    workers.forEach((x) => { x.sos = false; x.manDown = false; x.lost = false; x.temp = Math.min(x.temp, 32); x.lastSeen = Date.now(); });
    nodes.forEach((x) => { x.forced = null; });
  }
}

export const workerIds = () => workers.map((w) => ({ id: w.id, name: w.name }));
export const nodeIds = () => nodes.map((n) => ({ id: n.id, name: n.name }));
