import { mockStatus } from './mock.js';

export const USE_MOCK = import.meta.env.VITE_USE_MOCK !== 'false';
const BASE = import.meta.env.VITE_API_URL || 'http://localhost:8080';

export async function getStatus() {
  if (USE_MOCK) return mockStatus();
  const res = await fetch(`${BASE}/api/status`);
  if (!res.ok) throw new Error(`API error ${res.status}`);
  return res.json();
}

export async function login(username, password) {
  if (USE_MOCK) {
    if (username && password === 'admin123') return { name: username, role: 'SUPERVISOR' };
    throw new Error('Wrong username or password');
  }
  const res = await fetch(`${BASE}/api/auth/login`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ username, password }),
  });
  if (!res.ok) throw new Error('Wrong username or password');
  return res.json();
}
