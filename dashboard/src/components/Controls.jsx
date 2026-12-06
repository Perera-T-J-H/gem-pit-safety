import { mockTrigger, workerIds, nodeIds } from '../mock.js';

export default function Controls() {
  const w = workerIds();
  const n = nodeIds();
  return (
    <div className="card demo">
      <h3>Demo controls</h3>
      <div className="btn-row">
        <button onClick={() => mockTrigger('sos', w[0].id)}>SOS – {w[0].name.split(' ')[0]}</button>
        <button onClick={() => mockTrigger('mandown', w[1].id)}>Man down – {w[1].name.split(' ')[0]}</button>
        <button onClick={() => mockTrigger('heat', w[2].id)}>Heat – {w[2].name.split(' ')[0]}</button>
        <button onClick={() => mockTrigger('lost', w[3].id)}>Signal lost – {w[3].name.split(' ')[0]}</button>
        <button onClick={() => mockTrigger('gas', n[2].id)}>Gas leak – {n[2].name}</button>
        <button className="ghost" onClick={() => mockTrigger('clear')}>Clear all</button>
      </div>
    </div>
  );
}
