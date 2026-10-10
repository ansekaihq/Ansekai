'use client';

import { Activity, ArrowUpRight, Cpu, Clock, CheckCircle2, Circle } from 'lucide-react';

export default function ServerStatsCard() {
  return (
    <div style={{ display: 'grid', gridTemplateColumns: 'repeat(2, 1fr)', gap: '20px' }}>
      <div className="card">
        <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginBottom: '12px' }}>
          <span style={{ fontSize: '14px', fontWeight: 600, color: '#64748b' }}>Server Load</span>
          <ArrowUpRight size={18} color="#64748b" />
        </div>
        <div style={{ fontSize: '28px', fontWeight: 800, color: '#0f172a' }}>42.5%</div>
        <div style={{ display: 'flex', gap: '8px', alignItems: 'flex-end', height: '60px', marginTop: '16px' }}>
          {[30, 45, 25, 60, 40, 75, 42].map((height, i) => (
            <div 
              key={i} 
              style={{ 
                flex: 1, 
                height: `${height}%`, 
                background: i === 6 ? '#fbbf24' : '#0f172a',
                borderRadius: '6px' 
              }} 
            />
          ))}
        </div>
      </div>

      <div className="card">
        <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginBottom: '12px' }}>
          <span style={{ fontSize: '14px', fontWeight: 600, color: '#64748b' }}>Average Latency</span>
          <Clock size={18} color="#64748b" />
        </div>
        <div style={{ fontSize: '28px', fontWeight: 800, color: '#0f172a' }}>18 ms</div>
        <div style={{ display: 'flex', alignItems: 'center', justifyContent: 'center', height: '60px', marginTop: '16px' }}>
          <div style={{ 
            width: '70px', 
            height: '70px', 
            borderRadius: '50%', 
            border: '6px solid #fef08a', 
            borderTopColor: '#0f172a',
            display: 'flex', 
            alignItems: 'center', 
            justifyContent: 'center',
            fontSize: '12px',
            fontWeight: 700
          }}>
            Optimal
          </div>
        </div>
      </div>
    </div>
  );
}
