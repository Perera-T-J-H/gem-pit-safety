import { createContext, useContext, useEffect, useRef, useState } from 'react';
import { getStatus } from './api.js';

const Ctx = createContext(null);
export const useData = () => useContext(Ctx);

const POLL_MS = 2000;

export function DataProvider({ children }) {
  const [data, setData] = useState(null);
  const [error, setError] = useState(null);
  const [incidents, setIncidents] = useState([]);
  const prev = useRef({});      // last known status per worker
  const counter = useRef(0);

  useEffect(() => {
    let stopped = false;

    async function tick() {
      try {
        const d = await getStatus();
        if (stopped) return;
        const fresh = [];
        for (const w of d.workers) {
          const before = prev.current[w.id];
          if (before !== undefined && before !== w.status + w.reason) {
            fresh.push({
              id: ++counter.current,
              time: new Date().toISOString(),
              workerId: w.id,
              name: w.name,
              status: w.status,
              reason: w.status === 'OK' ? 'Back to normal' : w.reason,
              depth: w.depth,
            });
          }
          prev.current[w.id] = w.status + w.reason;
        }
        if (fresh.length) setIncidents((old) => [...fresh.reverse(), ...old].slice(0, 200));
        setData(d);
        setError(null);
      } catch (e) {
        if (!stopped) setError(e.message || 'Cannot reach server');
      }
    }

    tick();
    const t = setInterval(tick, POLL_MS);
    return () => { stopped = true; clearInterval(t); };
  }, []);

  return <Ctx.Provider value={{ data, error, incidents }}>{children}</Ctx.Provider>;
}
