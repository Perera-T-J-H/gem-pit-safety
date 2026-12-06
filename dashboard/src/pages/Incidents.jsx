
import { useData } from '../DataContext.jsx';
import StatusPill from '../components/StatusPill.jsx';
import { timeOnly } from '../util.js';

export default function Incidents() {
  const { incidents } = useData();

  return (
    <>
      <header className="page-head">
        <div>
          <h1>Incidents</h1>
        </div>
      </header>
      <div className="card">
        {incidents.length === 0 ? (
          <p className="muted">No incidents yet.</p>
        ) : (
          <table className="tbl">
            <thead><tr><th>Time</th><th>Worker</th><th>Status</th><th>Event</th><th>Depth</th></tr></thead>
            <tbody>
              {incidents.map((i) => (
                <tr key={i.id}>
                  <td>{timeOnly(i.time)}</td>
                  <td>{i.name}</td>
                  <td><StatusPill status={i.status} /></td>
                  <td>{i.reason}</td>
                  <td>{i.depth} m</td>
                </tr>
              ))}
            </tbody>
          </table>
        )}
      </div>
    </>
  );
}
