
import { STATUS_COLOR } from '../util.js';

// 2D cross-section of the pit, drawn from the layout the API sends.
const W = 760;
const TOP = 70;        // y of the ground surface
const SHAFT_X = 90;
const SHAFT_W = 34;
const SCALE_X = 28;    // px per metre along a tunnel
const TUNNEL_H = 26;

export default function PitView({ pit, workers, nodes, selectedId, onSelect }) {
  const scale = 34;                                  // px per metre of depth
  const H = TOP + pit.maxDepth * scale + 50;
  const y = (d) => TOP + d * scale;
  const warnY = y(pit.warnDepth);

  return (
    <svg className="pit" viewBox={`0 0 ${W} ${H}`} role="img" aria-label="Pit cross-section with worker positions">
      <defs>
        <pattern id="soil" width="14" height="14" patternUnits="userSpaceOnUse">
          <rect width="14" height="14" fill="var(--soil)" />
          <circle cx="3" cy="4" r="1" fill="var(--soil-dot)" />
          <circle cx="10" cy="10" r="1.2" fill="var(--soil-dot)" />
        </pattern>
      </defs>

      {/* ground / soil */}
      <rect x="0" y={TOP} width={W} height={H - TOP} fill="url(#soil)" />
      <rect x="0" y={TOP - 14} width={W} height="14" fill="var(--grass)" />
      <text x={W - 12} y={TOP - 22} textAnchor="end" className="svg-note">Surface (0 m)</text>

      {/* depth ruler */}
      {Array.from({ length: pit.maxDepth + 1 }, (_, d) => (
        <g key={d}>
          <line x1="0" x2="10" y1={y(d)} y2={y(d)} className="tick" />
          <text x="14" y={y(d) + 4} className="svg-note">{d} m</text>
        </g>
      ))}

      {/* too-deep line */}
      <line x1="0" x2={W} y1={warnY} y2={warnY} className="warn-line" />
      <text x={W - 12} y={warnY - 6} textAnchor="end" className="svg-warn">Max safe depth {pit.warnDepth} m</text>

      {/* shaft and tunnels */}
      <rect x={SHAFT_X} y={TOP - 14} width={SHAFT_W} height={pit.maxDepth * scale + 14} className="void" />
      {pit.tunnels.map((t) => (
        <rect key={t.depth}
          x={SHAFT_X + SHAFT_W} y={y(t.depth) - TUNNEL_H / 2}
          width={t.length * SCALE_X + 20} height={TUNNEL_H} className="void" />
      ))}

      {/* gas nodes */}
      {nodes.map((n) => {
        const cx = SHAFT_X + SHAFT_W / 2 + n.x * SCALE_X;
        const cy = y(n.depth);
        return (
          <g key={n.id}>
            <rect x={cx - 9} y={cy - 9} width="18" height="18" rx="3"
              fill="var(--bg)" stroke={STATUS_COLOR[n.level]} strokeWidth="3" />
            <text x={cx} y={cy + 4} textAnchor="middle" className="node-letter" fill={STATUS_COLOR[n.level]}>G</text>
          </g>
        );
      })}

      {/* workers */}
      {workers.map((w) => {
        const cx = SHAFT_X + SHAFT_W / 2 + w.x * SCALE_X;
        const cy = y(w.depth);
        const color = STATUS_COLOR[w.status];
        const sel = w.id === selectedId;
        return (
          <g key={w.id} className="worker" style={{ transform: `translate(${cx}px, ${cy}px)` }}
             onClick={() => onSelect(w.id)} tabIndex={0}
             onKeyDown={(e) => (e.key === 'Enter' ? onSelect(w.id) : null)}>
            {w.status === 'DANGER' && <circle r="16" fill={color} className="pulse" />}
            {sel && <circle r="17" fill="none" stroke="var(--text)" strokeWidth="2" strokeDasharray="4 3" />}
            <circle r="11" fill={color} stroke="var(--bg)" strokeWidth="3" />
            <text y="-18" textAnchor="middle" className="svg-label">{w.name.split(' ')[0]}</text>
          </g>
        );
      })}
    </svg>
  );
}
