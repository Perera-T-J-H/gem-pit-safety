import { useData } from '../DataContext.jsx';
import StatusPill from '../components/StatusPill.jsx';
import { ago } from '../util.js';

export default function Workers() {
  const { data } = useData();
  if (!data) return <p className="muted pad">Loading…</p>;

  return (
    <>
      <header className="page-head"><h1>Workers</h1></header>
      <div className="card">
        <table className="tbl">
          <thead>
            <tr><th>Worker</th><th>Band</th><th>Status</th><th>Reason</th><th>Depth</th><th>Temp</th><th>Humidity</th><th>Battery</th><th>Last signal</th></tr>
          </thead>
          <tbody>
            {data.workers.map((w) => (
              <tr key={w.id}>
                <td>{w.name}</td>
                <td>{w.id}</td>
                <td><StatusPill status={w.status} /></td>
                <td>{w.reason || '—'}</td>
                <td>{w.depth} m</td>
                <td>{w.temp} °C</td>
                <td>{w.hum} %</td>
                <td className={w.battery < 20 ? 'low' : ''}>{w.battery} %</td>
                <td>{ago(w.lastSeen)}</td>
              </tr>
            ))}
          </tbody>
        </table>
      </div>
    </>
  );
}
