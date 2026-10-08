'use client';

import { useAuth } from '@/context/AuthContext';

export default function HeaderBanner() {
  const { user } = useAuth();
  const name = user?.name || 'Dev Team';

  return (
    <div>
      <div className="header-banner">
        <div>
          <h1 className="welcome-title">Welcome back, {name}</h1>
          <p style={{ fontSize: '13px', color: '#64748b', fontWeight: 600, marginTop: '2px' }}>
            Anteiku Game Server & Anteiku Cluster Infrastructure Status
          </p>
        </div>

        <div className="quick-stats-row">
          <div className="quick-stat-item">
            <span className="quick-stat-val">14.2K</span>
            <span className="quick-stat-lbl">Online CCU</span>
          </div>
          <div className="quick-stat-item">
            <span className="quick-stat-val">840</span>
            <span className="quick-stat-lbl">Matches / sec</span>
          </div>
          <div className="quick-stat-item">
            <span className="quick-stat-val">12</span>
            <span className="quick-stat-lbl">Active Nodes</span>
          </div>
        </div>
      </div>

      {/* Progress pills customized for Game Backend */}
      <div className="progress-bar-row">
        <div className="progress-pill progress-pill-dark">RPC Latency: 4ms</div>
        <div className="progress-pill progress-pill-yellow">Matchmaking: Optimal</div>
        <div className="progress-pill progress-pill-stripe">99.98% Anteiku Cluster Health (CockroachDB Connected)</div>
        <div className="progress-pill progress-pill-outline">Lua/TS Plugins: 24 Loaded</div>
      </div>
    </div>
  );
}
