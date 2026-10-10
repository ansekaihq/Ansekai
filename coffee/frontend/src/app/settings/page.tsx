'use client';

import { useState } from 'react';
import Link from 'next/link';
import { useAuth } from '@/context/AuthContext';
import { getAvatarUrl } from '@/lib/avatar';
import { Database, ShieldAlert, KeyRound, AlertTriangle, X, User, ArrowRight } from 'lucide-react';

export default function SettingsPage() {
  const { user, token, resetToInstall } = useAuth();

  const [password, setPassword] = useState('');
  const [showConfirmModal, setShowConfirmModal] = useState(false);
  const [submitting, setSubmitting] = useState(false);
  const [errorMsg, setErrorMsg] = useState('');
  const [successMsg, setSuccessMsg] = useState('');

  const apiUrl = process.env.NEXT_PUBLIC_API_URL || 'http://localhost:4000';

  const handleOpenModal = (e: React.FormEvent) => {
    e.preventDefault();
    setErrorMsg('');
    if (!password) {
      setErrorMsg('Administrator password is required to authorize this action.');
      return;
    }
    setShowConfirmModal(true);
  };

  const handleConfirmReset = async () => {
    setSubmitting(true);
    setErrorMsg('');
    setShowConfirmModal(false);

    try {
      const headers: Record<string, string> = {
        'Content-Type': 'application/json',
      };
      if (token) {
        headers['Authorization'] = `Bearer ${token}`;
      }

      const res = await fetch(`${apiUrl}/api/settings/reset`, {
        method: 'POST',
        headers,
        body: JSON.stringify({ password }),
      });

      const data = await res.json();

      if (!res.ok || !data.success) {
        setErrorMsg(data.error || 'Failed to reset database.');
        setSubmitting(false);
        return;
      }

      setSuccessMsg('Database purge complete. Redirecting to initialization wizard...');
      setTimeout(() => {
        resetToInstall();
      }, 1500);
    } catch (err: any) {
      setErrorMsg(err?.message || 'Network communication error.');
      setSubmitting(false);
    }
  };

  return (
    <div style={{ display: 'flex', flexDirection: 'column', gap: '24px' }}>
      {/* Banner */}
      <div>
        <div className="header-banner">
          <div>
            <h1 className="welcome-title">System & Database Settings</h1>
            <p style={{ fontSize: '13px', color: '#64748b', fontWeight: 600, marginTop: '2px' }}>
              Cluster configuration, storage endpoints, and administrative management
            </p>
          </div>

          <div className="quick-stats-row">
            <div className="quick-stat-item">
              <span className="quick-stat-val">ScyllaDB</span>
              <span className="quick-stat-lbl">Primary Storage</span>
            </div>
            <div className="quick-stat-item">
              <span className="quick-stat-val">anteiku</span>
              <span className="quick-stat-lbl">Keyspace</span>
            </div>
            <div className="quick-stat-item">
              <span className="quick-stat-val">Argon2id</span>
              <span className="quick-stat-lbl">Security Hash</span>
            </div>
          </div>
        </div>

        {/* Progress pills customized */}
        <div className="progress-bar-row">
          <div className="progress-pill progress-pill-dark">Keyspace: anteiku</div>
          <div className="progress-pill progress-pill-yellow">Storage Engine: ScyllaDB CQL</div>
          <div className="progress-pill progress-pill-stripe">Cluster Status: Verified</div>
          <div className="progress-pill progress-pill-outline">Schema Table: staff</div>
        </div>
      </div>

      {/* Main Grid */}
      <div style={{ display: 'grid', gridTemplateColumns: '1fr 1.3fr', gap: '24px', alignItems: 'start' }}>
        
        {/* Left Column: Cluster & Profile Info */}
        <div style={{ display: 'flex', flexDirection: 'column', gap: '20px' }}>
          
          {/* Dark Card - Cluster Info */}
          <div style={{
            background: 'linear-gradient(180deg, #18181b 0%, #0f172a 100%)',
            borderRadius: '24px',
            padding: '28px',
            color: '#fff',
            display: 'flex',
            flexDirection: 'column',
            gap: '18px',
            boxShadow: '0 10px 30px rgba(0,0,0,0.1)',
          }}>
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
              <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
                <span style={{ width: '8px', height: '8px', borderRadius: '50%', background: '#22c55e', display: 'inline-block' }} />
                <span style={{ fontSize: '11px', fontWeight: 800, color: '#4ade80', letterSpacing: '0.8px' }}>
                  SCYLLADB CLUSTER
                </span>
              </div>
              <span style={{
                background: 'rgba(255,255,255,0.1)',
                padding: '4px 10px',
                borderRadius: '100px',
                fontSize: '11px',
                fontWeight: 700,
                color: '#cbd5e1'
              }}>v2.4.0</span>
            </div>

            <div>
              <div style={{ fontSize: '20px', fontWeight: 800, color: '#fff' }}>Anteiku Primary Keyspace</div>
              <div style={{ fontSize: '12px', color: '#94a3b8', marginTop: '4px' }}>
                Replication: NetworkTopologyStrategy / SimpleStrategy
              </div>
            </div>

            <div style={{
              background: 'rgba(255,255,255,0.06)',
              borderRadius: '16px',
              padding: '16px',
              display: 'flex',
              flexDirection: 'column',
              gap: '10px',
              fontSize: '12px',
            }}>
              <div style={{ display: 'flex', justifyContent: 'space-between' }}>
                <span style={{ color: '#94a3b8' }}>Endpoint Port:</span>
                <span style={{ fontWeight: 700, color: '#facc15' }}>9042 (CQL)</span>
              </div>
              <div style={{ display: 'flex', justifyContent: 'space-between' }}>
                <span style={{ color: '#94a3b8' }}>Managed Tables:</span>
                <span style={{ fontWeight: 700, color: '#fff' }}>staff</span>
              </div>
              <div style={{ display: 'flex', justifyContent: 'space-between' }}>
                <span style={{ color: '#94a3b8' }}>Hash Algorithm:</span>
                <span style={{ fontWeight: 700, color: '#38bdf8' }}>Argon2id</span>
              </div>
            </div>
          </div>

          {/* White Card - Admin User Profile */}
          <div style={{
            background: '#ffffff',
            borderRadius: '24px',
            padding: '24px',
            display: 'flex',
            alignItems: 'center',
            gap: '18px',
            boxShadow: '0 4px 20px rgba(0,0,0,0.03)',
            border: '1px solid rgba(0,0,0,0.04)',
          }}>
            <div style={{
              width: '64px',
              height: '64px',
              borderRadius: '20px',
              backgroundImage: user?.pp ? `url(${getAvatarUrl(user.pp)})` : 'none',
              backgroundSize: 'cover',
              backgroundPosition: 'center',
              backgroundColor: '#f1f5f9',
              display: 'flex',
              alignItems: 'center',
              justifyContent: 'center',
              flexShrink: 0,
              boxShadow: '0 4px 12px rgba(0,0,0,0.06)',
            }}>
              {!user?.pp && <User size={28} color="#64748b" />}
            </div>

            <div style={{ flex: 1, minWidth: 0 }}>
              <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
                <span style={{ fontSize: '16px', fontWeight: 800, color: '#0f172a' }}>
                  {user?.username || user?.name || 'Administrator'}
                </span>
                <span style={{
                  fontSize: '10px',
                  fontWeight: 800,
                  background: '#fef3c7',
                  color: '#92400e',
                  padding: '2px 8px',
                  borderRadius: '100px',
                }}>ROOT</span>
              </div>
              <div style={{ fontSize: '13px', color: '#64748b', marginTop: '2px' }}>
                {user?.email || 'admin@anteiku.game'}
              </div>
              <Link
                href="/profile"
                style={{
                  display: 'inline-flex',
                  alignItems: 'center',
                  gap: '5px',
                  fontSize: '12px',
                  fontWeight: 700,
                  color: '#0f172a',
                  textDecoration: 'none',
                  marginTop: '8px',
                }}
              >
                <span>Profilim & Şifre Değiştir</span>
                <ArrowRight size={13} />
              </Link>
            </div>
          </div>

        </div>

        {/* Right Column: Danger Zone / Reset Database */}
        <div style={{
          background: '#ffffff',
          borderRadius: '24px',
          padding: '32px',
          boxShadow: '0 4px 24px rgba(0,0,0,0.04)',
          border: '1px solid rgba(239, 68, 68, 0.2)',
          display: 'flex',
          flexDirection: 'column',
          gap: '24px',
        }}>
          {/* Header */}
          <div style={{ display: 'flex', alignItems: 'flex-start', justifyContent: 'space-between' }}>
            <div>
              <div style={{ display: 'flex', alignItems: 'center', gap: '8px', marginBottom: '6px' }}>
                <span style={{
                  background: '#fef2f2',
                  color: '#dc2626',
                  fontSize: '11px',
                  fontWeight: 800,
                  padding: '4px 10px',
                  borderRadius: '100px',
                  letterSpacing: '0.5px',
                  display: 'flex',
                  alignItems: 'center',
                  gap: '4px',
                }}>
                  <AlertTriangle size={12} />
                  DANGER ZONE
                </span>
              </div>
              <h2 style={{ fontSize: '20px', fontWeight: 800, color: '#0f172a' }}>
                Purge & Reset Database
              </h2>
              <p style={{ fontSize: '13px', color: '#64748b', marginTop: '6px', lineHeight: '1.5' }}>
                Drops the <strong>anteiku</strong> keyspace, purges all managed tables, and deletes all administrative identities.
                Upon completion, the environment reverts to the <strong>Setup Wizard</strong>.
              </p>
            </div>
          </div>

          {/* Warning Box */}
          <div style={{
            background: '#fff1f2',
            border: '1px solid #fecdd3',
            borderRadius: '16px',
            padding: '16px 20px',
            display: 'flex',
            gap: '12px',
            alignItems: 'flex-start',
          }}>
            <ShieldAlert size={22} color="#e11d48" style={{ flexShrink: 0, marginTop: '2px' }} />
            <div style={{ fontSize: '13px', color: '#9f1239', lineHeight: '1.4' }}>
              <strong>Warning:</strong> This operation is irreversible. All persistent storage within the keyspace will be purged permanently.
            </div>
          </div>

          {errorMsg && (
            <div style={{
              background: '#fef2f2',
              border: '1px solid #fecaca',
              color: '#dc2626',
              borderRadius: '12px',
              padding: '12px 16px',
              fontSize: '13px',
              fontWeight: 600,
            }}>
              {errorMsg}
            </div>
          )}

          {successMsg && (
            <div style={{
              background: '#f0fdf4',
              border: '1px solid #bbf7d0',
              color: '#16a34a',
              borderRadius: '12px',
              padding: '12px 16px',
              fontSize: '13px',
              fontWeight: 600,
            }}>
              {successMsg}
            </div>
          )}

          {/* Password Form */}
          <form onSubmit={handleOpenModal} style={{ display: 'flex', flexDirection: 'column', gap: '16px' }}>
            <div style={{ display: 'flex', flexDirection: 'column', gap: '8px' }}>
              <label style={{ fontSize: '13px', fontWeight: 700, color: '#334155' }}>
                Confirm with Administrator Password:
              </label>
              <div style={{ position: 'relative', display: 'flex', alignItems: 'center' }}>
                <KeyRound size={16} color="#94a3b8" style={{ position: 'absolute', left: '16px' }} />
                <input
                  type="password"
                  value={password}
                  onChange={(e) => setPassword(e.target.value)}
                  placeholder="••••••••"
                  required
                  style={{
                    width: '100%',
                    padding: '14px 16px 14px 44px',
                    borderRadius: '14px',
                    border: '1px solid #e2e8f0',
                    outline: 'none',
                    fontSize: '14px',
                    fontWeight: 600,
                    color: '#0f172a',
                    background: '#f8fafc',
                  }}
                />
              </div>
            </div>

            <button
              type="submit"
              disabled={submitting}
              style={{
                marginTop: '8px',
                padding: '16px 24px',
                borderRadius: '100px',
                border: 'none',
                background: '#e11d48',
                color: '#ffffff',
                fontSize: '14px',
                fontWeight: 800,
                cursor: submitting ? 'not-allowed' : 'pointer',
                opacity: submitting ? 0.7 : 1,
                boxShadow: '0 4px 14px rgba(225, 29, 72, 0.3)',
                transition: 'all 0.2s',
                display: 'flex',
                alignItems: 'center',
                justifyContent: 'center',
                gap: '8px',
              }}
            >
              <Database size={16} />
              {submitting ? 'Purging Storage...' : 'Purge Keyspace & Reset Environment'}
            </button>
          </form>

        </div>

      </div>

      {/* Confirmation Modal */}
      {showConfirmModal && (
        <div style={{
          position: 'fixed',
          top: 0,
          left: 0,
          width: '100vw',
          height: '100vh',
          background: 'rgba(15, 23, 42, 0.65)',
          backdropFilter: 'blur(8px)',
          display: 'flex',
          alignItems: 'center',
          justifyContent: 'center',
          zIndex: 99999,
          padding: '20px',
        }}>
          <div style={{
            width: '100%',
            maxWidth: '480px',
            background: '#ffffff',
            borderRadius: '24px',
            padding: '32px',
            boxShadow: '0 25px 50px -12px rgba(0, 0, 0, 0.3)',
            display: 'flex',
            flexDirection: 'column',
            gap: '20px',
          }}>
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'flex-start' }}>
              <div style={{
                width: '44px',
                height: '44px',
                borderRadius: '50%',
                background: '#fef2f2',
                display: 'flex',
                alignItems: 'center',
                justifyContent: 'center',
              }}>
                <AlertTriangle size={24} color="#dc2626" />
              </div>
              <button
                onClick={() => setShowConfirmModal(false)}
                style={{ background: 'none', border: 'none', cursor: 'pointer', color: '#94a3b8' }}
              >
                <X size={20} />
              </button>
            </div>

            <div>
              <h3 style={{ fontSize: '18px', fontWeight: 800, color: '#0f172a' }}>
                Confirm Keyspace Deletion
              </h3>
              <p style={{ fontSize: '13px', color: '#64748b', marginTop: '8px', lineHeight: '1.5' }}>
                The <strong>anteiku</strong> keyspace and all associated database records will be dropped permanently.
                Your current session will terminate and the system will return to the <strong>Setup Wizard</strong>.
              </p>
            </div>

            <div style={{ display: 'flex', gap: '12px', marginTop: '8px' }}>
              <button
                type="button"
                onClick={() => setShowConfirmModal(false)}
                style={{
                  flex: 1,
                  padding: '12px 18px',
                  borderRadius: '100px',
                  border: '1px solid #e2e8f0',
                  background: '#f8fafc',
                  color: '#475569',
                  fontWeight: 700,
                  fontSize: '14px',
                  cursor: 'pointer',
                }}
              >
                Cancel
              </button>
              <button
                type="button"
                onClick={handleConfirmReset}
                disabled={submitting}
                style={{
                  flex: 1,
                  padding: '12px 18px',
                  borderRadius: '100px',
                  border: 'none',
                  background: '#dc2626',
                  color: '#ffffff',
                  fontWeight: 700,
                  fontSize: '14px',
                  cursor: submitting ? 'not-allowed' : 'pointer',
                  boxShadow: '0 4px 12px rgba(220, 38, 38, 0.3)',
                }}
              >
                Confirm Deletion
              </button>
            </div>
          </div>
        </div>
      )}
    </div>
  );
}
