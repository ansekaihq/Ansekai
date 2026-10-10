'use client';

import { useState } from 'react';
import { useAuth } from '@/context/AuthContext';

export default function LoginPage() {
  const [username, setUsername] = useState('');
  const [password, setPassword] = useState('');
  const [error, setError] = useState('');
  const [submitting, setSubmitting] = useState(false);
  const { login } = useAuth();

  const handleSubmit = async (e: React.FormEvent) => {
    e.preventDefault();
    setError('');
    setSubmitting(true);
    try {
      const success = await login(username, password);
      if (!success) {
        setError('Invalid username or password');
      }
    } catch {
      setError('An error occurred during sign in');
    } finally {
      setSubmitting(false);
    }
  };

  return (
    <div style={{ 
      position: 'fixed', top: 0, left: 0, width: '100vw', height: '100vh', zIndex: 9999, 
      background: '#8a94a6', display: 'flex', alignItems: 'center', justifyContent: 'center', padding: '40px' 
    }}>
      <div style={{ 
        width: '100%', maxWidth: '1000px', height: '620px', background: '#fff', 
        borderRadius: '24px', display: 'flex', overflow: 'hidden', boxShadow: '0 30px 60px rgba(0,0,0,0.2)' 
      }}>
        
        {/* Left Panel - Login Form */}
        <div style={{ flex: '0.8', background: 'linear-gradient(180deg, #f8fafc 0%, #fef3c7 100%)', padding: '40px 48px', display: 'flex', flexDirection: 'column' }}>
          
          {/* Brand Logo */}
          <div style={{ alignSelf: 'flex-start', background: 'rgba(255,255,255,0.6)', border: '1px solid rgba(255,255,255,0.8)', padding: '8px 20px', borderRadius: '100px', fontSize: '15px', fontWeight: 800, color: '#334155', backdropFilter: 'blur(10px)', letterSpacing: '-0.5px' }}>
            Anteiku
          </div>

          <div style={{ flex: 1, display: 'flex', flexDirection: 'column', justifyContent: 'center', alignItems: 'center', maxWidth: '320px', margin: '0 auto', width: '100%' }}>
            <h2 style={{ fontSize: '24px', fontWeight: 800, color: '#1e293b', marginBottom: '8px' }}>Sign in to account</h2>
            <p style={{ fontSize: '13px', color: '#64748b', fontWeight: 600, marginBottom: '32px' }}>Enter your details to access panel</p>

            <form onSubmit={handleSubmit} style={{ width: '100%', display: 'flex', flexDirection: 'column', gap: '20px' }}>
              {error && <div style={{ color: '#ef4444', fontSize: '12px', fontWeight: 600, textAlign: 'center' }}>{error}</div>}
              
              <div style={{ display: 'flex', flexDirection: 'column', gap: '8px' }}>
                <label style={{ fontSize: '12px', fontWeight: 700, color: '#475569', marginLeft: '12px' }}>Username</label>
                <input 
                  type="text" 
                  value={username} onChange={(e) => setUsername(e.target.value)} required
                  style={{ width: '100%', padding: '16px 20px', borderRadius: '100px', border: '1px solid rgba(0,0,0,0.05)', outline: 'none', fontSize: '14px', background: 'rgba(255,255,255,0.9)', color: '#1e293b', fontWeight: 600, boxShadow: 'inset 0 2px 4px rgba(0,0,0,0.02)' }}
                  placeholder="Enter username"
                />
              </div>

              <div style={{ display: 'flex', flexDirection: 'column', gap: '8px' }}>
                <label style={{ fontSize: '12px', fontWeight: 700, color: '#475569', marginLeft: '12px' }}>Password</label>
                <input 
                  type="password" 
                  value={password} onChange={(e) => setPassword(e.target.value)} required
                  style={{ width: '100%', padding: '16px 20px', borderRadius: '100px', border: '1px solid rgba(0,0,0,0.05)', outline: 'none', fontSize: '14px', background: 'rgba(255,255,255,0.9)', color: '#1e293b', fontWeight: 600, boxShadow: 'inset 0 2px 4px rgba(0,0,0,0.02)' }}
                  placeholder="••••••••"
                />
              </div>

              <button type="submit" disabled={submitting} style={{ width: '100%', padding: '16px', borderRadius: '100px', border: 'none', background: '#facc15', color: '#1e293b', fontWeight: 800, fontSize: '15px', cursor: submitting ? 'not-allowed' : 'pointer', opacity: submitting ? 0.7 : 1, marginTop: '12px', boxShadow: '0 4px 14px rgba(250, 204, 21, 0.4)', transition: 'all 0.2s' }}>
                {submitting ? 'Signing in...' : 'Submit'}
              </button>
            </form>
          </div>


        </div>

        {/* Right Panel - Image & Glass Elements */}
        <div style={{ flex: '1.2', position: 'relative', background: 'url("https://images.unsplash.com/photo-1618005182384-a83a8bd57fbe?auto=format&fit=crop&w=1200&q=80") center/cover', padding: '32px' }}>
          
          <div style={{ position: 'absolute', top: 0, left: 0, right: 0, bottom: 0, background: 'rgba(0,0,0,0.2)' }} />


          


          {/* Floating Glass Box: Center */}
          <div style={{ position: 'absolute', bottom: '160px', left: '80px', right: '80px', background: 'rgba(255,255,255,0.2)', backdropFilter: 'blur(16px)', border: '1px solid rgba(255,255,255,0.4)', padding: '24px', borderRadius: '24px', color: '#fff', zIndex: 10 }}>
            <div style={{ display: 'flex', justifyContent: 'space-between', marginBottom: '16px' }}>
              <span style={{ fontSize: '13px', fontWeight: 700, opacity: 0.9 }}>CCU Forecast</span>
              <span style={{ fontSize: '13px', fontWeight: 700, opacity: 0.9 }}>Oct 2026</span>
            </div>
            <div style={{ display: 'flex', justifyContent: 'space-between', gap: '8px' }}>
              {[22, 23, 24, 25, 26, 27, 28].map((day, i) => (
                <div key={i} style={{ display: 'flex', flexDirection: 'column', alignItems: 'center', gap: '6px' }}>
                  <span style={{ fontSize: '11px', opacity: 0.8, fontWeight: 600 }}>{['Sun', 'Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat'][i]}</span>
                  <span style={{ fontSize: '18px', fontWeight: 800 }}>{day}</span>
                </div>
              ))}
            </div>
          </div>

          {/* Floating Card: Bottom Left overlapping */}
          <div style={{ position: 'absolute', bottom: '100px', left: '100px', background: '#fff', padding: '16px 20px', borderRadius: '16px', boxShadow: '0 10px 30px rgba(0,0,0,0.15)', display: 'flex', flexDirection: 'column', gap: '14px', zIndex: 11 }}>
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'flex-start' }}>
              <div>
                <div style={{ fontSize: '13px', fontWeight: 800, color: '#1e293b' }}>Peak Players</div>
                <div style={{ fontSize: '11px', fontWeight: 600, color: '#64748b', marginTop: '2px' }}>14,200 Online</div>
              </div>
            </div>
            <div style={{ display: 'flex' }}>
              {[1,2,3,4].map((v) => (
                 <div key={v} style={{ width: '28px', height: '28px', borderRadius: '50%', background: '#cbd5e1', border: '2px solid #fff', marginLeft: v === 1 ? 0 : '-8px', backgroundImage: `url("https://i.pravatar.cc/100?img=${v+10}")`, backgroundSize: 'cover' }} />
              ))}
            </div>
          </div>
          
        </div>
      </div>
    </div>
  );
}
