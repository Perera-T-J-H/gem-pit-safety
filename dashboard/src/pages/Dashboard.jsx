import { useState } from 'react';
import { useData } from '../DataContext.jsx';
import { USE_MOCK } from '../api.js';
import PitView from '../components/PitView.jsx';
import WorkerPanel from '../components/WorkerPanel.jsx';
import StatusPill from '../components/StatusPill.jsx';
import Controls from '../components/Controls.jsx';
import { timeOnly } from '../util.js';

function Stat({ label, value, tone }) {
  return (
    <div className={'stat ' + (tone || '')}>
      <span>{label}</span>
      <strong>{value}</strong>
    </div>
  );
}

export default function Dashboard() {
  const { data, error } = useData();
  const [selected, setSelected] = useState(null);

  if (!data) {
    return <p className="muted pad">{error ? `Cannot load data: ${error}` : 'Loading…'}</p>;
  }

  const { pit, workers, nodes } = data;
  const alerts = workers.filter((w) => w.status !== 'OK');
  const gasBad = nodes.filter((n) => n.level !== 'OK').length;
  const lost = workers.filter((w) => w.status === 'LOST').length;
  const selectedWorker = workers.find((w) => w.id === selected) || null;

  return (
    <>
      <header className="page-head">
        <div>
          <h1>{pit.name}</h1>
          <p className="muted">Updated {timeOnly(data.serverTime)} · refreshes every 2 s</p>
        </div>
      </header>

      <section className="stats">
        <Stat label="Workers underground" value={workers.length} />
        <Stat label="Active alerts" value={alerts.length} tone={alerts.length ? 'bad' : ''} />
        <Stat label="Gas nodes in alarm" value={gasBad} tone={gasBad ? 'bad' : ''} />
        <Stat label="Signal lost" value={lost} tone={lost ? 'lost' : ''} />
      </section>

      <section className="grid">
        <div className="card pit-card">
          <div className="row-between">
            <h3>Pit cross-section</h3>
            <div className="legend">
              <span><i className="dot ok" />Safe</span>
              <span><i className="dot warn" />Warning</span>
              <span><i className="dot danger" />Danger</span>
              <span><i className="dot lost" />Lost</span>
              <span><i className="sq" />Gas node</span>
            </div>
          </div>
          <PitView pit={pit} workers={workers} nodes={nodes} selectedId={selected} onSelect={setSelected} />
        </div>

        <div className="stack">
          <WorkerPanel worker={selectedWorker} />

          <div className="card">
            <h3>Gas readings</h3>
            <p className="muted small">Index = reading ÷ clean-air baseline (warn 1.5, danger 2.5)</p>
            <table className="mini">
              <thead><tr><th>Node</th><th>CO</th><th>CO₂</th><th>CH₄</th><th></th></tr></thead>
              <tbody>
                {nodes.map((n) => (
                  <tr key={n.id}>
                    <td>{n.name}</td>
                    <td>{n.gas.co.toFixed(1)}</td>
                    <td>{n.gas.co2.toFixed(1)}</td>
                    <td>{n.gas.ch4.toFixed(1)}</td>
                    <td><StatusPill status={n.level} /></td>
                  </tr>
                ))}
              </tbody>
            </table>
          </div>

          {USE_MOCK && <Controls />}
        </div>
      </section>
    </>
  );
}
