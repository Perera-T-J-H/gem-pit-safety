import StatusPill from './StatusPill.jsx';
import { ago } from '../util.js';

export default function WorkerPanel({ worker }) {
  if (!worker) {
    return (
      <div className="card">
        <h3>Worker details</h3>
        <p className="muted">Click a worker dot on the pit view to see details.</p>
      </div>
    );
  }
  const rows = [
    ['Band ID', worker.id],
    ['Depth', `${worker.depth} m`],
    ['Temperature', `${worker.temp} °C`],
    ['Humidity', `${worker.hum} %`],
    ['Band battery', `${worker.battery} %`],
    ['Last signal', ago(worker.lastSeen)],
  ];
  return (
    <div className="card">
      <h3>{worker.name}</h3>
      <div className="row-between">
        <StatusPill status={worker.status} />
        {worker.reason && <span className="reason">{worker.reason}</span>}
      </div>
      <dl className="kv">
        {rows.map(([k, v]) => (
          <div key={k}><dt>{k}</dt><dd>{v}</dd></div>
        ))}
      </dl>
    </div>
  );
}
