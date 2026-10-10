'use client';

import { useState, useEffect } from 'react';
import HeaderBanner from '@/components/HeaderBanner';
import { 
  ArrowUpRight, Play, Pause, RefreshCw, ChevronDown, 
  Database, Trophy, ShieldAlert, Server, 
  Users, ShoppingCart, AlertTriangle, Key,
  Lock, ShieldCheck, Activity, KeyRound
} from 'lucide-react';

interface DbLogRecord {
  id: string;
  page?: string;
  key?: string;
  value?: string;
  ip?: string;
  clientIp?: string;
  userAgent?: string;
  created?: string;
  username: string;
  attempt?: number;
  maxAttempts?: number;
  isRateLimited?: boolean;
  formattedTime?: string;
  reason: string;
}

export default function DashboardPage() {
  const [failedLogs, setFailedLogs] = useState<DbLogRecord[]>([]);
  const [loadingLogs, setLoadingLogs] = useState<boolean>(false);
  const [activeTelemetryTab, setActiveTelemetryTab] = useState<'failed_logins' | 'all_telemetry'>('failed_logins');

  const apiUrl = process.env.NEXT_PUBLIC_API_URL || 'http://localhost:4000';

  const fetchFailedLogs = async () => {
    setLoadingLogs(true);
    try {
      const token = typeof window !== 'undefined' ? localStorage.getItem('anteiku_token') : null;
      const headers: Record<string, string> = {};
      if (token) {
        headers['Authorization'] = `Bearer ${token}`;
      }
      const res = await fetch(`${apiUrl}/api/dashboard/failed-logins`, { headers });
      if (res.ok) {
        const data = await res.json();
        if (data.success && Array.isArray(data.logs)) {
          setFailedLogs(data.logs);
        }
      }
    } catch (err) {
      console.warn('Failed to fetch failed login telemetry:', err);
    } finally {
      setLoadingLogs(false);
    }
  };

  useEffect(() => {
    fetchFailedLogs();
    const interval = setInterval(fetchFailedLogs, 10000);
    return () => clearInterval(interval);
  }, []);

  return (
    <div style={{ display: 'flex', flexDirection: 'column', gap: '24px' }}>
      <HeaderBanner />

      <div className="dashboard-grid">
        
        {/* Column 1: Core Node & Health Checks */}
        <div style={{ display: 'flex', flexDirection: 'column', gap: '20px' }}>
          {/* Node Status Card */}
          <div 
            className="profile-card"
            style={{ 
              backgroundImage: `linear-gradient(135deg, rgba(15, 23, 42, 0.9), rgba(30, 41, 59, 0.95)), url('https://images.unsplash.com/photo-1558494949-ef010cbdcc31?auto=format&fit=crop&w=800&q=80')` 
            }}
          >
            <div className="profile-card-overlay" />
            <div className="profile-card-content">
              <div>
                <div style={{ display: 'flex', alignItems: 'center', gap: '6px', marginBottom: '4px' }}>
                  <span style={{ width: '8px', height: '8px', borderRadius: '50%', background: '#22c55e', display: 'inline-block' }} />
                  <span style={{ fontSize: '11px', textTransform: 'uppercase', fontWeight: 700, color: '#86efac' }}>Master Node Active</span>
                </div>
                <h3 style={{ fontSize: '20px', fontWeight: 800 }}>Anteiku Core-01</h3>
                <p style={{ fontSize: '12px', opacity: 0.8 }}>eu-central-1a • gRPC / HTTP</p>
              </div>
              <div className="badge-tag">v3.22.0</div>
            </div>
          </div>

          {/* Service Health Checks (Accordion Style) */}
          <div className="card" style={{ padding: '16px 20px', display: 'flex', flexDirection: 'column', gap: '16px', flex: 1 }}>
            {/* Accordion Item 1 */}
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', fontSize: '14px', fontWeight: 600 }}>
              <span>Database Cluster (CockroachDB)</span>
              <ChevronDown size={16} color="#64748b" />
            </div>
            <div style={{ borderTop: '1px dashed rgba(0,0,0,0.1)', paddingTop: '14px', display: 'flex', flexDirection: 'column', gap: '12px' }}>
              <div style={{ display: 'flex', gap: '12px', alignItems: 'center' }}>
                <div style={{ background: '#dbeafe', padding: '8px', borderRadius: '10px' }}>
                  <Database size={18} color="#2563eb" />
                </div>
                <div style={{ flex: 1 }}>
                  <div style={{ display: 'flex', justifyContent: 'space-between', marginBottom: '4px' }}>
                    <span style={{ fontSize: '13px', fontWeight: 700 }}>Query Latency</span>
                    <span style={{ fontSize: '12px', fontWeight: 700, color: '#16a34a' }}>1.2ms</span>
                  </div>
                  <div style={{ fontSize: '11px', color: '#64748b' }}>Replication lag: 0.04s</div>
                </div>
              </div>
            </div>

            {/* Accordion Item 2 */}
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', fontSize: '14px', fontWeight: 600, borderTop: '1px solid rgba(0,0,0,0.06)', paddingTop: '16px' }}>
              <span>Redis Cache Layer</span>
              <ChevronDown size={16} color="#64748b" />
            </div>
            
            {/* Accordion Item 3 */}
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', fontSize: '14px', fontWeight: 600, borderTop: '1px solid rgba(0,0,0,0.06)', paddingTop: '16px' }}>
              <span>Matchmaking Engine v2</span>
              <ChevronDown size={16} color="#64748b" />
            </div>

            {/* Accordion Item 4 */}
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', fontSize: '14px', fontWeight: 600, borderTop: '1px solid rgba(0,0,0,0.06)', paddingTop: '16px' }}>
              <span>WebSockets & Transport</span>
              <ChevronDown size={16} color="#64748b" />
            </div>
          </div>

          {/* Server Resources */}
          <div className="card" style={{ padding: '16px 20px', display: 'flex', flexDirection: 'column', gap: '12px' }}>
            <span style={{ fontSize: '14px', fontWeight: 600 }}>Cluster Hardware</span>
            <div>
              <div style={{ display: 'flex', justifyContent: 'space-between', fontSize: '12px', marginBottom: '6px' }}>
                <span style={{ color: '#64748b', fontWeight: 600 }}>CPU Usage (Avg)</span>
                <span style={{ fontWeight: 700 }}>42%</span>
              </div>
              <div style={{ background: '#f1f5f9', height: '6px', borderRadius: '10px' }}>
                <div style={{ width: '42%', height: '100%', background: '#3b82f6', borderRadius: '10px' }} />
              </div>
            </div>
            <div style={{ marginTop: '4px' }}>
              <div style={{ display: 'flex', justifyContent: 'space-between', fontSize: '12px', marginBottom: '6px' }}>
                <span style={{ color: '#64748b', fontWeight: 600 }}>RAM Allocation</span>
                <span style={{ fontWeight: 700 }}>18.4 / 32 GB</span>
              </div>
              <div style={{ background: '#f1f5f9', height: '6px', borderRadius: '10px' }}>
                <div style={{ width: '60%', height: '100%', background: '#8b5cf6', borderRadius: '10px' }} />
              </div>
            </div>
          </div>
        </div>

        {/* Column 2: CCU Analytics & Game Event Schedule */}
        <div style={{ display: 'flex', flexDirection: 'column', gap: '20px' }}>
          
          {/* Live CCU Graph */}
          <div className="card" style={{ display: 'flex', flexDirection: 'column', justifyContent: 'space-between', minHeight: '280px' }}>
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'flex-start' }}>
              <div>
                <span style={{ fontSize: '14px', fontWeight: 600, color: '#475569' }}>Realtime Network Traffic</span>
                <div style={{ fontSize: '36px', fontWeight: 800, color: '#111827', marginTop: '4px' }}>
                  14.2 K <span style={{ fontSize: '12px', fontWeight: 600, color: '#64748b' }}>CCU (Concurrent Users)</span>
                </div>
              </div>
              <div style={{ background: '#ffffff', borderRadius: '50%', padding: '8px', boxShadow: '0 4px 10px rgba(0,0,0,0.05)' }}>
                <ArrowUpRight size={18} />
              </div>
            </div>

            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'flex-end', height: '140px', marginTop: '20px' }}>
              {[
                { day: '08:00', h: '65%', val: '4.8k' },
                { day: '09:00', h: '90%', val: '6.2k', active: true },
                { day: '10:00', h: '45%', val: '2.1k' },
                { day: '11:00', h: '75%', val: '3.4k' },
                { day: '12:00', h: '35%', val: '1.1k' },
                { day: '13:00', h: '85%', tag: 'Peak Hour', val: '5.9k' },
                { day: '14:00', h: '50%', val: '1.8k' }
              ].map((item, idx) => (
                <div key={idx} style={{ display: 'flex', flexDirection: 'column', alignItems: 'center', gap: '8px', height: '100%', justifyContent: 'flex-end', position: 'relative' }}>
                  {item.tag && (
                    <span style={{ position: 'absolute', top: '-24px', background: '#facc15', fontSize: '10px', fontWeight: 700, padding: '2px 6px', borderRadius: '100px', whiteSpace: 'nowrap', zIndex: 10 }}>
                      {item.tag}
                    </span>
                  )}
                  <div style={{ width: '16px', height: item.h, background: item.tag ? '#facc15' : item.active ? '#1c1c1e' : '#1c1c1e', borderRadius: '100px' }} />
                  <span style={{ fontSize: '11px', fontWeight: 600, color: '#64748b' }}>{item.day}</span>
                </div>
              ))}
            </div>
          </div>

          {/* Schedule Calendar Widget (Game Backend Events) */}
          <div className="card" style={{ display: 'flex', flexDirection: 'column', gap: '16px', flex: 1 }}>
            <div style={{ display: 'flex', justifyContent: 'space-between', fontSize: '13px', fontWeight: 600, color: '#64748b', alignItems: 'center' }}>
              <span>Today</span>
              <span style={{ color: '#111827', fontWeight: 800, fontSize: '15px' }}>Scheduled Server Events</span>
              <span>Tomorrow</span>
            </div>
            
            <div style={{ position: 'relative', flex: 1, display: 'flex', flexDirection: 'column', gap: '24px', marginTop: '16px' }}>
              {/* Timeline Lines */}
              <div style={{ position: 'absolute', left: '48px', top: '12px', bottom: '12px', width: '0px', borderLeft: '2px dashed #cbd5e1' }} />
              
              {/* Event 1 */}
              <div style={{ display: 'flex', gap: '20px', alignItems: 'flex-start', position: 'relative', zIndex: 2 }}>
                <div style={{ width: '38px', fontSize: '11px', fontWeight: 700, color: '#64748b', textAlign: 'right', paddingTop: '12px' }}>14:00</div>
                
                {/* Timeline Dot */}
                <div style={{ position: 'absolute', left: '48px', top: '16px', transform: 'translateX(-50%)', width: '10px', height: '10px', borderRadius: '50%', background: '#facc15', border: '2px solid #fff' }} />

                <div style={{ background: '#1c1c1e', color: '#fff', padding: '12px 16px', borderRadius: '16px', flex: 1, display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
                  <div>
                    <div style={{ fontSize: '13px', fontWeight: 700 }}>Season 5 Ranked Reset</div>
                    <div style={{ fontSize: '11px', opacity: 0.7, marginTop: '2px' }}>Anteiku Lua script execution</div>
                  </div>
                  <div style={{ display: 'flex' }}>
                    <div style={{ width: '28px', height: '28px', borderRadius: '50%', background: '#475569', border: '2px solid #1c1c1e', display: 'flex', alignItems: 'center', justifyContent: 'center' }}><Trophy size={14} color="#facc15" /></div>
                  </div>
                </div>
              </div>

              {/* Event 2 */}
              <div style={{ display: 'flex', gap: '20px', alignItems: 'flex-start', position: 'relative', zIndex: 2 }}>
                <div style={{ width: '38px', fontSize: '11px', fontWeight: 700, color: '#64748b', textAlign: 'right', paddingTop: '10px' }}>18:30</div>
                
                {/* Timeline Dot */}
                <div style={{ position: 'absolute', left: '48px', top: '14px', transform: 'translateX(-50%)', width: '10px', height: '10px', borderRadius: '50%', background: '#cbd5e1', border: '2px solid #fff' }} />

                <div style={{ border: '1px solid #e2e8f0', background: '#f8fafc', padding: '12px 16px', borderRadius: '16px', flex: 1, display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
                  <div>
                    <div style={{ fontSize: '13px', fontWeight: 700, color: '#1e293b' }}>Agones Fleet Scale-Up</div>
                    <div style={{ fontSize: '11px', color: '#64748b', marginTop: '2px' }}>Preparing for peak hours (+50 servers)</div>
                  </div>
                  <Server size={18} color="#64748b" />
                </div>
              </div>
            </div>
          </div>

          {/* Matchmaking Pools */}
          <div className="card" style={{ padding: '16px 20px', display: 'flex', flexDirection: 'column', gap: '14px' }}>
             <span style={{ fontSize: '14px', fontWeight: 600 }}>Active Match Pools</span>
             <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', background: '#f8fafc', padding: '10px 12px', borderRadius: '10px', border: '1px solid #e2e8f0' }}>
               <span style={{ fontSize: '12px', fontWeight: 700 }}>Ranked 5v5</span>
               <span style={{ fontSize: '12px', fontWeight: 800, color: '#facc15' }}>4,210 waiting</span>
             </div>
             <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', background: '#f8fafc', padding: '10px 12px', borderRadius: '10px', border: '1px solid #e2e8f0' }}>
               <span style={{ fontSize: '12px', fontWeight: 700 }}>Casual TDM</span>
               <span style={{ fontSize: '12px', fontWeight: 800, color: '#22c55e' }}>1,804 waiting</span>
             </div>
          </div>
        </div>

        {/* Column 3: Performance & Virtual Economy */}
        <div style={{ display: 'flex', flexDirection: 'column', gap: '20px' }}>
          
          {/* API Throughput Widget */}
          <div className="card" style={{ display: 'flex', flexDirection: 'column', gap: '16px', minHeight: '280px' }}>
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'flex-start' }}>
              <span style={{ fontSize: '14px', fontWeight: 600, color: '#475569' }}>API Throughput</span>
              <div style={{ background: '#dcfce7', color: '#16a34a', padding: '4px 8px', borderRadius: '100px', fontSize: '11px', fontWeight: 700 }}>
                Stable
              </div>
            </div>

            <div>
              <div style={{ fontSize: '32px', fontWeight: 800, color: '#111827' }}>4,820</div>
              <div style={{ fontSize: '12px', fontWeight: 600, color: '#64748b' }}>Requests Per Second (RPS)</div>
            </div>

            <div style={{ display: 'flex', flexDirection: 'column', gap: '12px', marginTop: 'auto' }}>
              <span style={{ fontSize: '12px', fontWeight: 700, color: '#111827' }}>Top Endpoints</span>
              
              <div>
                <div style={{ display: 'flex', justifyContent: 'space-between', fontSize: '11px', marginBottom: '4px' }}>
                  <span style={{ color: '#64748b', fontWeight: 600 }}>/v2/matchmake</span>
                  <span style={{ fontWeight: 700 }}>1.2k req/s</span>
                </div>
                <div style={{ background: '#f1f5f9', height: '4px', borderRadius: '10px' }}>
                  <div style={{ width: '80%', height: '100%', background: '#facc15', borderRadius: '10px' }} />
                </div>
              </div>

              <div>
                <div style={{ display: 'flex', justifyContent: 'space-between', fontSize: '11px', marginBottom: '4px' }}>
                  <span style={{ color: '#64748b', fontWeight: 600 }}>/v2/account/auth</span>
                  <span style={{ fontWeight: 700 }}>850 req/s</span>
                </div>
                <div style={{ background: '#f1f5f9', height: '4px', borderRadius: '10px' }}>
                  <div style={{ width: '60%', height: '100%', background: '#3b82f6', borderRadius: '10px' }} />
                </div>
              </div>

              <div>
                <div style={{ display: 'flex', justifyContent: 'space-between', fontSize: '11px', marginBottom: '4px' }}>
                  <span style={{ color: '#64748b', fontWeight: 600 }}>/v2/leaderboard</span>
                  <span style={{ fontWeight: 700 }}>620 req/s</span>
                </div>
                <div style={{ background: '#f1f5f9', height: '4px', borderRadius: '10px' }}>
                  <div style={{ width: '40%', height: '100%', background: '#8b5cf6', borderRadius: '10px' }} />
                </div>
              </div>
            </div>
          </div>

          {/* Virtual Economy Analytics */}
          <div className="card" style={{ flex: 1, display: 'flex', flexDirection: 'column', gap: '16px' }}>
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
              <span style={{ fontSize: '15px', fontWeight: 700 }}>Virtual Economy</span>
              <span style={{ fontSize: '12px', color: '#16a34a', fontWeight: 700, background: '#dcfce7', padding: '4px 10px', borderRadius: '100px' }}>Healthy</span>
            </div>
            
            <div style={{ display: 'flex', flexDirection: 'column', gap: '14px' }}>
              <div>
                <div style={{ display: 'flex', justifyContent: 'space-between', marginBottom: '6px' }}>
                  <span style={{ fontSize: '12px', color: '#64748b', fontWeight: 600 }}>Gold Sink / Faucet Ratio</span>
                  <span style={{ fontSize: '12px', fontWeight: 800 }}>0.94</span>
                </div>
                <div style={{ background: '#f1f5f9', height: '6px', borderRadius: '100px' }}>
                  <div style={{ width: '94%', height: '100%', background: '#facc15', borderRadius: '100px' }} />
                </div>
              </div>

              <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', background: '#f8fafc', padding: '12px', borderRadius: '12px', border: '1px solid #e2e8f0' }}>
                <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
                  <div style={{ background: '#f3e8ff', padding: '6px', borderRadius: '8px' }}>
                    <ShoppingCart size={16} color="#9333ea" />
                  </div>
                  <span style={{ fontSize: '13px', fontWeight: 600 }}>IAP Revenue (24h)</span>
                </div>
                <span style={{ fontSize: '14px', fontWeight: 800 }}>$24,500</span>
              </div>

              <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', background: '#f8fafc', padding: '12px', borderRadius: '12px', border: '1px solid #e2e8f0' }}>
                <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
                  <div style={{ background: '#dbeafe', padding: '6px', borderRadius: '8px' }}>
                    <Users size={16} color="#2563eb" />
                  </div>
                  <span style={{ fontSize: '13px', fontWeight: 600 }}>Active Trading Posts</span>
                </div>
                <span style={{ fontSize: '14px', fontWeight: 800 }}>8,420</span>
              </div>
            </div>
          </div>

          {/* Top Plugins */}
          <div className="card" style={{ padding: '16px 20px', display: 'flex', flexDirection: 'column', gap: '14px' }}>
            <span style={{ fontSize: '14px', fontWeight: 600 }}>Loaded TS Modules</span>
            <div style={{ display: 'flex', flexDirection: 'column', gap: '10px' }}>
              <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
                <span style={{ fontSize: '12px', fontWeight: 600, color: '#475569' }}>anti_cheat.ts</span>
                <span style={{ fontSize: '11px', background: '#dcfce7', color: '#16a34a', padding: '2px 8px', borderRadius: '100px', fontWeight: 700 }}>Active</span>
              </div>
              <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
                <span style={{ fontSize: '12px', fontWeight: 600, color: '#475569' }}>economy_sync.ts</span>
                <span style={{ fontSize: '11px', background: '#dcfce7', color: '#16a34a', padding: '2px 8px', borderRadius: '100px', fontWeight: 700 }}>Active</span>
              </div>
              <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
                <span style={{ fontSize: '12px', fontWeight: 600, color: '#475569' }}>daily_rewards.ts</span>
                <span style={{ fontSize: '11px', background: '#dcfce7', color: '#16a34a', padding: '2px 8px', borderRadius: '100px', fontWeight: 700 }}>Active</span>
              </div>
            </div>
          </div>
        </div>

        {/* Column 4: Anteiku Pipeline & Live Logs */}
        <div style={{ display: 'flex', flexDirection: 'column', gap: '20px' }}>
          
          {/* Pipeline Card */}
          <div className="card" style={{ padding: '20px 24px' }}>
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
              <span style={{ fontSize: '14px', fontWeight: 700 }}>Backend Pipeline</span>
              <span style={{ fontSize: '20px', fontWeight: 800 }}>98.4%</span>
            </div>
            <div style={{ display: 'flex', gap: '6px', height: '24px', marginTop: '16px' }}>
              <div style={{ background: '#facc15', width: '45%', borderRadius: '100px', display: 'flex', alignItems: 'center', justifyContent: 'center', fontSize: '10px', fontWeight: 700 }}>RPC Core</div>
              <div style={{ background: '#1c1c1e', width: '35%', borderRadius: '100px', color: '#fff', display: 'flex', alignItems: 'center', justifyContent: 'center', fontSize: '10px', fontWeight: 700 }}>Sockets</div>
              <div style={{ background: '#cbd5e1', flex: 1, borderRadius: '100px' }} />
            </div>
          </div>

          {/* Anteiku Security Audit & Live Telemetry (Dark Panel) */}
          <div className="card-dark" style={{ flex: 1, display: 'flex', flexDirection: 'column', gap: '20px' }}>
            {/* Header */}
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
              <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
                <ShieldAlert size={17} color="#ef4444" />
                <span style={{ fontSize: '16px', fontWeight: 700, color: '#f8fafc' }}>Security Telemetry</span>
              </div>
              <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
                <button
                  type="button"
                  onClick={fetchFailedLogs}
                  title="Refresh Security Logs"
                  style={{
                    background: 'rgba(255,255,255,0.06)',
                    border: '1px solid rgba(255,255,255,0.1)',
                    borderRadius: '50%',
                    width: '28px',
                    height: '28px',
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'center',
                    cursor: 'pointer',
                    color: '#94a3b8',
                    transition: 'all 0.15s ease',
                  }}
                >
                  <RefreshCw size={13} className={loadingLogs ? 'spin-anim' : ''} />
                </button>
                <div style={{ display: 'flex', alignItems: 'center', gap: '6px', fontSize: '11px', fontWeight: 700, color: '#facc15' }}>
                  <span style={{ width: '6px', height: '6px', background: '#facc15', borderRadius: '50%' }} />
                  Live Sync
                </div>
              </div>
            </div>

            {/* View Mode Switcher Pills */}
            <div style={{
              display: 'flex',
              gap: '4px',
              background: 'rgba(255,255,255,0.04)',
              padding: '4px',
              borderRadius: '100px',
              border: '1px solid rgba(255,255,255,0.06)',
            }}>
              <button
                type="button"
                onClick={() => setActiveTelemetryTab('failed_logins')}
                style={{
                  flex: 1,
                  padding: '6px 14px',
                  borderRadius: '100px',
                  border: 'none',
                  background: activeTelemetryTab === 'failed_logins' ? '#ef4444' : 'transparent',
                  color: activeTelemetryTab === 'failed_logins' ? '#ffffff' : '#94a3b8',
                  fontSize: '11px',
                  fontWeight: 700,
                  cursor: 'pointer',
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'center',
                  gap: '6px',
                  transition: 'all 0.2s ease',
                }}
              >
                <ShieldAlert size={12} />
                <span>Failed Logins ({failedLogs.length})</span>
              </button>

              <button
                type="button"
                onClick={() => setActiveTelemetryTab('all_telemetry')}
                style={{
                  flex: 1,
                  padding: '6px 14px',
                  borderRadius: '100px',
                  border: 'none',
                  background: activeTelemetryTab === 'all_telemetry' ? 'rgba(255,255,255,0.1)' : 'transparent',
                  color: activeTelemetryTab === 'all_telemetry' ? '#ffffff' : '#94a3b8',
                  fontSize: '11px',
                  fontWeight: 700,
                  cursor: 'pointer',
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'center',
                  gap: '6px',
                  transition: 'all 0.2s ease',
                }}
              >
                <Server size={12} />
                <span>System Events</span>
              </button>
            </div>

            {/* Content List with spacious, elegant row layout */}
            {activeTelemetryTab === 'failed_logins' ? (
              <div style={{ display: 'flex', flexDirection: 'column', gap: '16px', flex: 1, marginTop: '2px' }}>
                {failedLogs.length === 0 ? (
                  <div style={{
                    padding: '36px 16px',
                    textAlign: 'center',
                    color: '#94a3b8',
                    fontSize: '12px',
                    display: 'flex',
                    flexDirection: 'column',
                    alignItems: 'center',
                    gap: '10px',
                  }}>
                    <ShieldCheck size={32} color="#22c55e" />
                    <span style={{ fontWeight: 700, color: '#f8fafc' }}>No Failed Logins</span>
                    <span style={{ fontSize: '11px', color: '#64748b', maxWidth: '240px', lineHeight: 1.5 }}>
                      All login attempts are passing security validation or rate limit is clear.
                    </span>
                  </div>
                ) : (
                  failedLogs.map((log) => {
                    const isLocked = log.isRateLimited;
                    return (
                      <div
                        key={log.id}
                        style={{
                          display: 'flex',
                          alignItems: 'flex-start',
                          justifyContent: 'space-between',
                          gap: '12px',
                          paddingBottom: '14px',
                          borderBottom: '1px solid rgba(255,255,255,0.05)',
                        }}
                      >
                        <div style={{ display: 'flex', alignItems: 'flex-start', gap: '12px', minWidth: 0 }}>
                          <div style={{
                            width: '32px',
                            height: '32px',
                            borderRadius: '10px',
                            background: isLocked ? 'rgba(239, 68, 68, 0.16)' : 'rgba(249, 115, 22, 0.14)',
                            display: 'flex',
                            alignItems: 'center',
                            justifyContent: 'center',
                            flexShrink: 0,
                          }}>
                            {isLocked ? <Lock size={15} color="#ef4444" /> : <ShieldAlert size={15} color="#f97316" />}
                          </div>

                          <div style={{ minWidth: 0, display: 'flex', flexDirection: 'column', gap: '4px' }}>
                            <div style={{ display: 'flex', alignItems: 'center', gap: '8px', flexWrap: 'wrap' }}>
                              <span style={{ fontSize: '13px', fontWeight: 700, color: '#f8fafc' }}>
                                {log.username}
                              </span>
                              <span style={{
                                fontSize: '10px',
                                fontWeight: 700,
                                padding: '1px 7px',
                                borderRadius: '100px',
                                background: isLocked ? 'rgba(239, 68, 68, 0.2)' : 'rgba(249, 115, 22, 0.18)',
                                color: isLocked ? '#fca5a5' : '#fdba74',
                                letterSpacing: '0.2px',
                              }}>
                                {isLocked ? '429 Locked' : `Attempt ${log.attempt}/${log.maxAttempts}`}
                              </span>
                            </div>

                            <div style={{ fontSize: '11px', color: '#94a3b8', lineHeight: 1.4 }}>
                              <span style={{ color: '#cbd5e1', fontFamily: 'monospace' }}>{log.ip || log.clientIp}</span>
                              <span style={{ color: '#475569', margin: '0 6px' }}>•</span>
                              <span style={{ color: '#64748b' }}>{log.reason}</span>
                            </div>
                          </div>
                        </div>

                        <span style={{ fontSize: '11px', color: '#64748b', fontWeight: 600, whiteSpace: 'nowrap', paddingTop: '1px' }}>
                          {log.formattedTime}
                        </span>
                      </div>
                    );
                  })
                )}
              </div>
            ) : (
              <div style={{ display: 'flex', flexDirection: 'column', gap: '16px', marginTop: '4px' }}>
                {[
                  { title: 'Leaderboard_Reset_Hook', desc: 'Lua script executed successfully', time: '14:00:02', icon: Trophy, status: 'success' },
                  { title: 'Matchmaker_Ticket_Timeout', desc: 'Player ID: 48f2a... dropped', time: '14:01:15', icon: AlertTriangle, status: 'warning' },
                  { title: 'Agones_Fleet_Allocated', desc: 'Server ID: eu-game-42 started', time: '14:02:45', icon: Server, status: 'success' },
                  { title: 'RPC_Custom_Match_Create', desc: 'Payload size: 2.4KB', time: '14:10:05', icon: Key, status: 'success' }
                ].map((item, i) => {
                  const IconComp = item.icon;
                  const statusColor = item.status === 'success' ? '#22c55e' : item.status === 'warning' ? '#facc15' : '#ef4444';
                  
                  return (
                    <div key={i} style={{ display: 'flex', alignItems: 'flex-start', justifyContent: 'space-between', gap: '12px' }}>
                      <div style={{ display: 'flex', alignItems: 'flex-start', gap: '12px' }}>
                        <div style={{ background: 'rgba(255,255,255,0.08)', width: '32px', height: '32px', borderRadius: '10px', display: 'flex', alignItems: 'center', justifyContent: 'center', flexShrink: 0 }}>
                          <IconComp size={15} color={statusColor} />
                        </div>
                        <div>
                          <div style={{ fontSize: '13px', fontWeight: 600, color: '#f8fafc' }}>{item.title}</div>
                          <div style={{ fontSize: '11px', color: '#94a3b8', marginTop: '2px' }}>{item.desc}</div>
                        </div>
                      </div>
                      <span style={{ fontSize: '11px', color: '#64748b', fontWeight: 600, whiteSpace: 'nowrap' }}>{item.time}</span>
                    </div>
                  );
                })}
              </div>
            )}
          </div>
        </div>
      </div>
    </div>
  );
}
