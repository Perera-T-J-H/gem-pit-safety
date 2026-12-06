export const STATUS_COLOR = {
  OK: 'var(--ok)',
  WARNING: 'var(--warn)',
  DANGER: 'var(--danger)',
  LOST: 'var(--lost)',
};

export const STATUS_LABEL = {
  OK: 'Safe',
  WARNING: 'Warning',
  DANGER: 'Danger',
  LOST: 'Signal lost',
};

export function timeOnly(iso) {
  return new Date(iso).toLocaleTimeString([], { hour: '2-digit', minute: '2-digit', second: '2-digit' });
}

export function ago(iso) {
  const s = Math.max(0, Math.round((Date.now() - new Date(iso).getTime()) / 1000));
  if (s < 60) return `${s}s ago`;
  if (s < 3600) return `${Math.floor(s / 60)}m ago`;
  return `${Math.floor(s / 3600)}h ago`;
}

export function gasLevelOf(n) {
  return n.level;
}
