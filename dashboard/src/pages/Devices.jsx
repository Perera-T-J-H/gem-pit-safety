
import { useData } from '../DataContext.jsx';
import StatusPill from '../components/StatusPill.jsx';
import { ago } from '../util.js';

export default function Devices() {
  const { data } = useData();
  if (!data) return <p className="muted pad">Loading…</p>;

  return (
    <>
      <header className="page-head"><h1>Devices</h1></header>

      <div className="card">
        <h3>Safety bands</h3>
        <table className="tbl">
          <thead><tr><th>Band</th><th>Worn by</th><th>Status</th><th>Battery</th><th>Last signal</th></tr></thead>
          <tbody>
            {data.workers.map((w) => (
              <tr key={w.id}>
                <td>{w.id}</td><td>{w.name}</td>
                <td><StatusPill status={w.status === 'LOST' ? 'LOST' : 'OK'} /></td>
                <td className={w.battery < 20 ? 'low' : ''}>{w.battery} %</td>
                <td>{ago(w.lastSeen)}</td>
              </tr>
            ))}
          </tbody>
        </table>
      </div>

      <div className="card" style={{ marginTop: 16 }}>
        <h3>Pit nodes (gas)</h3>
        <table className="tbl">
          <thead><tr><th>Node</th><th>Location</th><th>Gas status</th><th>Battery</th><th>Last signal</th></tr></thead>
          <tbody>
            {data.nodes.map((n) => (
              <tr key={n.id}>
                <td>{n.id}</td><td>{n.name} ({n.depth} m)</td>
                <td><StatusPill status={n.level} /></td>
                <td className={n.battery < 20 ? 'low' : ''}>{n.battery} %</td>
                <td>{ago(n.lastSeen)}</td>
              </tr>
            ))}
          </tbody>
        </table>
      </div>
    </>
  );
}
