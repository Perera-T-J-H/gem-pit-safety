
import { useState } from 'react';
import { Navigate, NavLink, Route, Routes, useNavigate } from 'react-router-dom';
import { useData } from './DataContext.jsx';
import { USE_MOCK } from './api.js';
import Login from './pages/Login.jsx';
import Dashboard from './pages/Dashboard.jsx';
import Workers from './pages/Workers.jsx';
import Devices from './pages/Devices.jsx';
import Incidents from './pages/Incidents.jsx';

function loadUser() {
  try { return JSON.parse(localStorage.getItem('gp_user')); } catch { return null; }
}
function saveUser(u) {
  try { u ? localStorage.setItem('gp_user', JSON.stringify(u)) : localStorage.removeItem('gp_user'); } catch { /* ignore */ }
}

function Shell({ user, onLogout }) {
  const { data, error } = useData();
  const alerts = data ? data.workers.filter((w) => w.status !== 'OK') : [];
  const danger = alerts.filter((w) => w.status === 'DANGER');

  return (
    <div className="shell">
      <aside className="side">
        <div className="brand">
          <span className="logo">◆</span>
          <div>
            <strong>Gem Pit Safety</strong>
            <small>Monitoring dashboard</small>
          </div>
        </div>
        <nav>
          <NavLink to="/" end>Live pit view</NavLink>
          <NavLink to="/workers">Workers</NavLink>
          <NavLink to="/devices">Devices</NavLink>
          <NavLink to="/incidents">Incidents</NavLink>
        </nav>
        <div className="side-foot">
          <div className={'conn ' + (error ? 'bad' : 'good')}>
            <i /> {error ? 'Server not reachable' : USE_MOCK ? 'Demo data' : 'Live connection'}
          </div>
          <div className="who">{user.name} · {user.role}</div>
          <button className="ghost" onClick={onLogout}>Log out</button>
        </div>
      </aside>

      <main className="main">
        {danger.length > 0 && (
          <div className="banner" role="alert">
            <strong>EMERGENCY</strong>
            {danger.map((w) => `${w.name}: ${w.reason}`).join('  |  ')}
          </div>
        )}
        <Routes>
          <Route path="/" element={<Dashboard />} />
          <Route path="/workers" element={<Workers />} />
          <Route path="/devices" element={<Devices />} />
          <Route path="/incidents" element={<Incidents />} />
          <Route path="*" element={<Navigate to="/" />} />
        </Routes>
      </main>
    </div>
  );
}

export default function App() {
  const [user, setUser] = useState(loadUser);
  const navigate = useNavigate();

  if (!user) {
    return <Login onLogin={(u) => { saveUser(u); setUser(u); navigate('/'); }} />;
  }
  return <Shell user={user} onLogout={() => { saveUser(null); setUser(null); }} />;
}
