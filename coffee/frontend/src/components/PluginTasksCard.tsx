'use client';

import { CheckCircle2, Circle } from 'lucide-react';

export default function PluginTasksCard() {
  const tasks = [
    { title: 'Anti-Cheat Module Updated', time: '14:20', completed: true },
    { title: 'Economy Engine Configured', time: '12:15', completed: true },
    { title: 'PvP Rating Pipeline Integration', time: 'Pending', completed: false },
    { title: 'Discord Webhook Dispatcher', time: 'Running', completed: false },
  ];

  return (
    <div className="card card-dark" style={{ display: 'flex', flexDirection: 'column', height: '100%', gap: '16px' }}>
      <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
        <span style={{ fontWeight: '700', fontSize: '16px' }}>Plugin Runtime Tasks</span>
        <span className="badge badge-yellow">2 / 4</span>
      </div>

      <div style={{ display: 'flex', flexDirection: 'column', gap: '12px', marginTop: '8px' }}>
        {tasks.map((task, idx) => (
          <div key={idx} style={{ 
            display: 'flex', 
            alignItems: 'center', 
            justifyContent: 'space-between',
            background: 'rgba(255, 255, 255, 0.07)', 
            padding: '12px 14px', 
            borderRadius: '14px' 
          }}>
            <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
              {task.completed ? (
                <CheckCircle2 size={18} color="#fef08a" />
              ) : (
                <Circle size={18} color="#6b7280" />
              )}
              <span style={{ fontSize: '13px', fontWeight: 500 }}>{task.title}</span>
            </div>
            <span style={{ fontSize: '11px', color: '#9ca3af' }}>{task.time}</span>
          </div>
        ))}
      </div>
    </div>
  );
}
