'use client';

import { useState, useEffect } from 'react';
import Link from 'next/link';
import { useAuth } from '@/context/AuthContext';
import { getAvatarUrl } from '@/lib/avatar';
import {
  ShieldAlert,
  KeyRound,
  AlertTriangle,
  X,
  User,
  ArrowRight,
  Shield,
  Layers,
  Server,
  Lock,
  CheckCircle2,
  AlertCircle,
  Loader2,
  Sliders,
  Clock,
  FileText,
} from 'lucide-react';

interface SecuritySettings {
  maxAttempts: number;
  windowMinutes: number;
  enableLogs: boolean;
}

export default function SettingsPage() {
  const { user, token, resetToInstall } = useAuth();
  const apiUrl = process.env.NEXT_PUBLIC_API_URL || 'http://localhost:4000';

  const [activeTab, setActiveTab] = useState<'security' | 'purge'>('security');

  // Security Policy State (Matching Step 4 of the Install Wizard)
  const [maxAttempts, setMaxAttempts] = useState<number>(5);
  const [windowMinutes, setWindowMinutes] = useState<number>(60);
  const [enableLogs, setEnableLogs] = useState<boolean>(true);
  const [loadingSecurity, setLoadingSecurity] = useState<boolean>(false);
  const [savingSecurity, setSavingSecurity] = useState<boolean>(false);
  const [securitySuccessMsg, setSecuritySuccessMsg] = useState<string>('');
  const [securityErrorMsg, setSecurityErrorMsg] = useState<string>('');

  // Database Purge State
  const [password, setPassword] = useState('');
  const [showConfirmModal, setShowConfirmModal] = useState(false);
  const [submittingPurge, setSubmittingPurge] = useState(false);
  const [purgeErrorMsg, setPurgeErrorMsg] = useState('');
  const [purgeSuccessMsg, setPurgeSuccessMsg] = useState('');

  // Fetch security settings from API
  useEffect(() => {
    const fetchSecuritySettings = async () => {
      setLoadingSecurity(true);
      try {
        const res = await fetch(`${apiUrl}/api/settings/security`);
        if (res.ok) {
          const data = await res.json();
          if (data.success && data.settings) {
            setMaxAttempts(data.settings.maxAttempts ?? 5);
            setWindowMinutes(data.settings.windowMinutes ?? 60);
            setEnableLogs(data.settings.enableLogs !== false);
          }
        }
      } catch (err) {
        console.warn('Failed to load security settings:', err);
      } finally {
        setLoadingSecurity(false);
      }
    };

    fetchSecuritySettings();
  }, [apiUrl]);

  // Save security policies to ScyllaDB 'settings' table
  const handleSaveSecurity = async () => {
    setSavingSecurity(true);
    setSecurityErrorMsg('');
    setSecuritySuccessMsg('');

    try {
      const headers: Record<string, string> = {
        'Content-Type': 'application/json',
      };
      if (token) {
        headers['Authorization'] = `Bearer ${token}`;
      }

      const res = await fetch(`${apiUrl}/api/settings/security`, {
        method: 'POST',
        headers,
        body: JSON.stringify({
          maxAttempts,
          windowMinutes,
          enableLogs,
        }),
      });

      const data = await res.json();
      if (!res.ok || !data.success) {
        setSecurityErrorMsg(data.error || 'Failed to persist security policies.');
        setSavingSecurity(false);
        return;
      }

      setSecuritySuccessMsg('Security and rate-limiting policies successfully updated!');
    } catch (err: any) {
      setSecurityErrorMsg(err?.message || 'Network error while saving security settings.');
    } finally {
      setSavingSecurity(false);
    }
  };

  // Open confirmation modal for database purge
  const handleOpenPurgeModal = (e: React.FormEvent) => {
    e.preventDefault();
    setPurgeErrorMsg('');
    if (!password) {
      setPurgeErrorMsg('Administrator password is required to authorize purge.');
      return;
    }
    setShowConfirmModal(true);
  };

  // Execute database purge
  const handleConfirmReset = async () => {
    setSubmittingPurge(true);
    setPurgeErrorMsg('');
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
        setPurgeErrorMsg(data.error || 'Failed to reset database.');
        setSubmittingPurge(false);
        return;
      }

      setPurgeSuccessMsg('Database purge complete. Redirecting to initialization wizard...');
      setTimeout(() => {
        resetToInstall();
      }, 1500);
    } catch (err: any) {
      setPurgeErrorMsg(err?.message || 'Network communication error.');
      setSubmittingPurge(false);
    }
  };

  return (
    <div style={{ maxWidth: '1080px', margin: '0 auto', width: '100%', display: 'flex', flexDirection: 'column', gap: '24px' }}>
      {/* Header Banner - Matching Setup Install Wizard Style */}
      <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'flex-start', flexWrap: 'wrap', gap: '16px' }}>
        <div>
          <h1 style={{ fontSize: '28px', fontWeight: 800, color: '#111827', letterSpacing: '-0.6px', lineHeight: 1.25 }}>
            Site Settings
          </h1>
          <p style={{ fontSize: '14px', color: '#64748b', fontWeight: 600, marginTop: '6px' }}>
            Authentication rate-limiting, security policies, and administrative maintenance operations.
          </p>
        </div>

        <div style={{
          display: 'flex',
          alignItems: 'center',
          gap: '8px',
          background: 'rgba(255, 255, 255, 0.7)',
          backdropFilter: 'blur(10px)',
          border: '1px solid rgba(255, 255, 255, 0.9)',
          borderRadius: '100px',
          padding: '8px 18px',
          boxShadow: '0 2px 8px rgba(0,0,0,0.03)',
        }}>
          <span style={{ fontSize: '13px', fontWeight: 800, color: '#0f172a' }}>System Management</span>
          <span style={{ color: '#cbd5e1' }}>•</span>
          <span style={{ fontSize: '13px', fontWeight: 600, color: '#64748b' }}>Admin Portal</span>
        </div>
      </div>

      {/* Segmented Stepper / Navigation Tabs - Matching Setup Wizard Style */}
      <div style={{
        display: 'grid',
        gridTemplateColumns: 'repeat(2, 1fr)',
        gap: '12px',
        background: 'rgba(255, 255, 255, 0.55)',
        backdropFilter: 'blur(12px)',
        padding: '8px',
        borderRadius: '18px',
        border: '1px solid rgba(255, 255, 255, 0.8)',
      }}>
        {[
          { id: 'security', title: 'Security Policies', desc: 'Rate Limits & Audit Logs', icon: Shield },
          { id: 'purge', title: 'Database Purge', desc: 'Reset & Re-initialize', icon: ShieldAlert },
        ].map((tab) => {
          const isActive = activeTab === tab.id;
          const Icon = tab.icon;
          return (
            <div
              key={tab.id}
              onClick={() => setActiveTab(tab.id as any)}
              style={{
                display: 'flex',
                alignItems: 'center',
                gap: '12px',
                padding: '12px 18px',
                borderRadius: '14px',
                background: isActive ? '#1c1c1e' : 'transparent',
                color: isActive ? '#ffffff' : '#334155',
                cursor: 'pointer',
                transition: 'all 0.2s ease',
                boxShadow: isActive ? '0 4px 14px rgba(0, 0, 0, 0.15)' : 'none',
              }}
            >
              <div
                style={{
                  width: '32px',
                  height: '32px',
                  borderRadius: '10px',
                  background: isActive ? (tab.id === 'purge' ? '#ef4444' : '#facc15') : '#f1f5f9',
                  color: isActive ? '#ffffff' : '#64748b',
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'center',
                  fontWeight: 800,
                  flexShrink: 0,
                }}
              >
                <Icon size={16} color={isActive && tab.id !== 'purge' ? '#0f172a' : undefined} />
              </div>
              <div style={{ display: 'flex', flexDirection: 'column' }}>
                <span style={{ fontSize: '13.5px', fontWeight: 700, lineHeight: 1.2 }}>{tab.title}</span>
                <span style={{ fontSize: '11px', color: isActive ? '#94a3b8' : '#64748b', marginTop: '2px' }}>
                  {tab.desc}
                </span>
              </div>
            </div>
          );
        })}
      </div>

      {/* Main Grid Content */}
      <div style={{ display: 'grid', gridTemplateColumns: '1.25fr 0.75fr', gap: '24px', alignItems: 'start' }}>
        
        {/* Left Column: Active Tab Content */}
        <div>

          {/* TAB 2: Security Policies (Rate Limiting & Audit Logging) */}
          {activeTab === 'security' && (
            <div
              style={{
                background: 'rgba(255, 255, 255, 0.75)',
                backdropFilter: 'blur(20px)',
                borderRadius: '24px',
                border: '1px solid rgba(255, 255, 255, 0.85)',
                padding: '32px',
                boxShadow: '0 20px 45px -10px rgba(15, 23, 42, 0.08)',
                display: 'flex',
                flexDirection: 'column',
                gap: '24px',
              }}
            >
              <div style={{ display: 'flex', alignItems: 'center', gap: '14px' }}>
                <div
                  style={{
                    width: '46px',
                    height: '46px',
                    borderRadius: '14px',
                    background: '#0f172a',
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'center',
                    color: '#facc15',
                  }}
                >
                  <Shield size={22} />
                </div>
                <div>
                  <h3 style={{ fontSize: '18px', fontWeight: 800, color: '#0f172a', margin: 0 }}>
                    Authentication & Security Policies
                  </h3>
                  <p style={{ fontSize: '13px', color: '#64748b', margin: '2px 0 0 0' }}>
                    Configure brute-force defense thresholds and security audit logging.
                  </p>
                </div>
              </div>

              {/* Max Attempts Control */}
              <div style={{ background: '#ffffff', padding: '20px', borderRadius: '18px', border: '1px solid #e2e8f0', display: 'flex', flexDirection: 'column', gap: '12px' }}>
                <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
                  <div>
                    <span style={{ fontSize: '14px', fontWeight: 800, color: '#0f172a' }}>Maximum Failed Login Attempts</span>
                    <p style={{ fontSize: '12px', color: '#64748b', margin: '2px 0 0 0' }}>
                      Consecutive incorrect passwords allowed before temporary lockout.
                    </p>
                  </div>
                  <span style={{ fontSize: '18px', fontWeight: 800, color: '#0f172a', background: '#f1f5f9', padding: '4px 14px', borderRadius: '10px' }}>
                    {maxAttempts} attempts
                  </span>
                </div>
                <input
                  type="range"
                  min="2"
                  max="20"
                  value={maxAttempts}
                  onChange={(e) => setMaxAttempts(Number(e.target.value))}
                  style={{ width: '100%', accentColor: '#0f172a', cursor: 'pointer' }}
                />
              </div>

              {/* Lockout Window Control */}
              <div style={{ background: '#ffffff', padding: '20px', borderRadius: '18px', border: '1px solid #e2e8f0', display: 'flex', flexDirection: 'column', gap: '12px' }}>
                <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
                  <div>
                    <span style={{ fontSize: '14px', fontWeight: 800, color: '#0f172a' }}>Rate Limiting Lockout Window</span>
                    <p style={{ fontSize: '12px', color: '#64748b', margin: '2px 0 0 0' }}>
                      Duration an offending IP address remains blocked after exceeding the limit.
                    </p>
                  </div>
                  <span style={{ fontSize: '18px', fontWeight: 800, color: '#0f172a', background: '#f1f5f9', padding: '4px 14px', borderRadius: '10px' }}>
                    {windowMinutes} min
                  </span>
                </div>
                <input
                  type="range"
                  min="5"
                  max="1440"
                  step="5"
                  value={windowMinutes}
                  onChange={(e) => setWindowMinutes(Number(e.target.value))}
                  style={{ width: '100%', accentColor: '#0f172a', cursor: 'pointer' }}
                />
              </div>

              {/* Audit Logging Toggle */}
              <div
                onClick={() => setEnableLogs(!enableLogs)}
                style={{
                  background: '#ffffff',
                  padding: '20px',
                  borderRadius: '18px',
                  border: '1px solid #e2e8f0',
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'space-between',
                  cursor: 'pointer',
                }}
              >
                <div>
                  <span style={{ fontSize: '14px', fontWeight: 800, color: '#0f172a' }}>Audit Logging for Failed Logins</span>
                  <p style={{ fontSize: '12px', color: '#64748b', margin: '2px 0 0 0' }}>
                    Automatically log rejected attempts with remote IP, username, and timestamp for auditing.
                  </p>
                </div>
                <div
                  style={{
                    width: '48px',
                    height: '26px',
                    borderRadius: '100px',
                    background: enableLogs ? '#0f172a' : '#cbd5e1',
                    position: 'relative',
                    transition: 'all 0.2s',
                  }}
                >
                  <div
                    style={{
                      width: '20px',
                      height: '20px',
                      borderRadius: '50%',
                      background: '#ffffff',
                      position: 'absolute',
                      top: '3px',
                      left: enableLogs ? '25px' : '3px',
                      transition: 'all 0.2s',
                    }}
                  />
                </div>
              </div>

              {/* Status Alerts */}
              {securitySuccessMsg && (
                <div style={{ display: 'flex', alignItems: 'center', gap: '10px', padding: '14px 18px', background: '#f0fdf4', border: '1px solid #bbf7d0', borderRadius: '14px', color: '#166534', fontSize: '13.5px', fontWeight: 600 }}>
                  <CheckCircle2 size={18} />
                  <span>{securitySuccessMsg}</span>
                </div>
              )}

              {securityErrorMsg && (
                <div style={{ display: 'flex', alignItems: 'center', gap: '10px', padding: '14px 18px', background: '#fef2f2', border: '1px solid #fecaca', borderRadius: '14px', color: '#991b1b', fontSize: '13.5px', fontWeight: 600 }}>
                  <AlertCircle size={18} />
                  <span>{securityErrorMsg}</span>
                </div>
              )}

              <button
                type="button"
                onClick={handleSaveSecurity}
                disabled={savingSecurity}
                style={{
                  padding: '15px 24px',
                  borderRadius: '14px',
                  background: '#0f172a',
                  color: '#ffffff',
                  border: 'none',
                  fontSize: '14px',
                  fontWeight: 800,
                  cursor: savingSecurity ? 'not-allowed' : 'pointer',
                  opacity: savingSecurity ? 0.7 : 1,
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'center',
                  gap: '10px',
                  boxShadow: '0 8px 20px rgba(15, 23, 42, 0.15)',
                  transition: 'all 0.2s',
                }}
              >
                {savingSecurity ? <Loader2 size={18} className="spin-anim" /> : <Shield size={18} />}
                <span>Save Security Policies</span>
              </button>
            </div>
          )}

          {/* TAB 3: Database Purge */}
          {activeTab === 'purge' && (
            <div
              style={{
                background: '#ffffff',
                borderRadius: '24px',
                padding: '32px',
                boxShadow: '0 4px 24px rgba(0,0,0,0.04)',
                border: '1px solid rgba(239, 68, 68, 0.25)',
                display: 'flex',
                flexDirection: 'column',
                gap: '24px',
              }}
            >
              <div style={{ display: 'flex', alignItems: 'center', gap: '16px' }}>
                <div
                  style={{
                    width: '48px',
                    height: '48px',
                    borderRadius: '16px',
                    background: '#fef2f2',
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'center',
                    color: '#dc2626',
                    flexShrink: 0,
                  }}
                >
                  <ShieldAlert size={26} />
                </div>
                <div>
                  <h3 style={{ fontSize: '18px', fontWeight: 800, color: '#dc2626', margin: 0 }}>
                    Danger Zone: Purge Database Instance
                  </h3>
                  <p style={{ fontSize: '13px', color: '#64748b', margin: '4px 0 0 0' }}>
                    Irreversibly delete all data and restart the initial installation setup wizard.
                  </p>
                </div>
              </div>

              <div
                style={{
                  background: '#fff1f2',
                  border: '1px solid #fecdd3',
                  borderRadius: '16px',
                  padding: '20px',
                  color: '#9f1239',
                  fontSize: '13px',
                  lineHeight: '1.6',
                }}
              >
                <strong>Warning:</strong> Executing a purge will permanently execute <code>DROP KEYSPACE anteiku</code>. All staff credentials, configuration parameters, and audit logs will be permanently deleted.
              </div>

              <form onSubmit={handleOpenPurgeModal} style={{ display: 'flex', flexDirection: 'column', gap: '16px' }}>
                <div>
                  <label style={{ display: 'block', fontSize: '12.5px', fontWeight: 800, color: '#334155', textTransform: 'uppercase', letterSpacing: '0.4px', marginBottom: '8px' }}>
                    Administrator Password Authorization
                  </label>
                  <input
                    type="password"
                    value={password}
                    onChange={(e) => setPassword(e.target.value)}
                    placeholder="Enter your administrative password to proceed"
                    style={{
                      width: '100%',
                      padding: '13px 18px',
                      borderRadius: '14px',
                      border: '1px solid #cbd5e1',
                      background: '#ffffff',
                      color: '#0f172a',
                      fontSize: '14px',
                      boxSizing: 'border-box',
                      outline: 'none',
                    }}
                  />
                </div>

                {purgeErrorMsg && (
                  <div style={{ display: 'flex', alignItems: 'center', gap: '10px', padding: '14px 18px', background: '#fef2f2', border: '1px solid #fecaca', borderRadius: '14px', color: '#991b1b', fontSize: '13.5px', fontWeight: 600 }}>
                    <AlertCircle size={18} />
                    <span>{purgeErrorMsg}</span>
                  </div>
                )}

                {purgeSuccessMsg && (
                  <div style={{ display: 'flex', alignItems: 'center', gap: '10px', padding: '14px 18px', background: '#f0fdf4', border: '1px solid #bbf7d0', borderRadius: '14px', color: '#166534', fontSize: '13.5px', fontWeight: 600 }}>
                    <CheckCircle2 size={18} />
                    <span>{purgeSuccessMsg}</span>
                  </div>
                )}

                <button
                  type="submit"
                  disabled={submittingPurge}
                  style={{
                    padding: '15px 24px',
                    borderRadius: '14px',
                    background: '#dc2626',
                    color: '#ffffff',
                    border: 'none',
                    fontSize: '14px',
                    fontWeight: 800,
                    cursor: submittingPurge ? 'not-allowed' : 'pointer',
                    opacity: submittingPurge ? 0.7 : 1,
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'center',
                    gap: '10px',
                    boxShadow: '0 8px 20px rgba(220, 38, 38, 0.2)',
                    transition: 'all 0.2s',
                  }}
                >
                  <ShieldAlert size={18} />
                  <span>Purge Database & Reset Instance</span>
                </button>
              </form>
            </div>
          )}
        </div>

        {/* Right Column: Quick Navigation */}
        <div style={{ display: 'flex', flexDirection: 'column', gap: '20px' }}>

          {/* User Settings Separation Callout Card */}
          <div
            style={{
              background: '#ffffff',
              borderRadius: '24px',
              padding: '24px',
              border: '1px solid rgba(0,0,0,0.06)',
              boxShadow: '0 4px 20px rgba(0,0,0,0.03)',
              display: 'flex',
              flexDirection: 'column',
              gap: '12px',
            }}
          >
            <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
              <div
                style={{
                  width: '36px',
                  height: '36px',
                  borderRadius: '10px',
                  background: '#f1f5f9',
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'center',
                  color: '#0f172a',
                }}
              >
                <User size={18} />
              </div>
              <div>
                <h4 style={{ fontSize: '15px', fontWeight: 800, color: '#0f172a', margin: 0 }}>
                  Personal Profile & Avatar
                </h4>
                <span style={{ fontSize: '12px', color: '#64748b' }}>
                  User settings have been separated from site settings
                </span>
              </div>
            </div>

            <p style={{ fontSize: '13px', color: '#475569', lineHeight: 1.5, margin: 0 }}>
              To upload a custom profile picture or change your personal password, visit your dedicated Profile page.
            </p>

            <Link
              href="/profile"
              style={{
                display: 'inline-flex',
                alignItems: 'center',
                justifyContent: 'center',
                gap: '8px',
                padding: '12px 18px',
                borderRadius: '12px',
                background: '#0f172a',
                color: '#ffffff',
                fontSize: '13px',
                fontWeight: 700,
                textDecoration: 'none',
                marginTop: '4px',
                boxShadow: '0 4px 14px rgba(15, 23, 42, 0.12)',
                transition: 'all 0.15s ease',
              }}
            >
              <span>Go to My Profile</span>
              <ArrowRight size={14} />
            </Link>
          </div>
        </div>
      </div>

      {/* Confirmation Modal - Exact Style as Before */}
      {showConfirmModal && (
        <div
          style={{
            position: 'fixed',
            top: 0,
            left: 0,
            right: 0,
            bottom: 0,
            background: 'rgba(15, 23, 42, 0.65)',
            backdropFilter: 'blur(8px)',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
            zIndex: 9999,
            padding: '20px',
          }}
        >
          <div
            style={{
              background: '#ffffff',
              borderRadius: '28px',
              padding: '36px',
              maxWidth: '460px',
              width: '100%',
              display: 'flex',
              flexDirection: 'column',
              gap: '20px',
              boxShadow: '0 25px 50px -12px rgba(0, 0, 0, 0.25)',
            }}
          >
            <div style={{ display: 'flex', alignItems: 'center', gap: '14px' }}>
              <div
                style={{
                  width: '44px',
                  height: '44px',
                  borderRadius: '14px',
                  background: '#fef2f2',
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'center',
                  color: '#dc2626',
                }}
              >
                <AlertTriangle size={24} />
              </div>
              <div>
                <h4 style={{ fontSize: '18px', fontWeight: 800, color: '#0f172a', margin: 0 }}>
                  Confirm Database Purge
                </h4>
                <span style={{ fontSize: '13px', color: '#64748b' }}>Permanent reset of database</span>
              </div>
            </div>

            <p style={{ fontSize: '13.5px', color: '#475569', lineHeight: 1.6, margin: 0 }}>
              Are you completely sure you want to purge the database? This will permanently erase all data and reset the system. This action cannot be reversed.
            </p>

            <div style={{ display: 'flex', gap: '12px', marginTop: '8px' }}>
              <button
                type="button"
                onClick={() => setShowConfirmModal(false)}
                style={{
                  flex: 1,
                  padding: '13px',
                  borderRadius: '12px',
                  border: '1px solid #cbd5e1',
                  background: '#f8fafc',
                  color: '#334155',
                  fontSize: '13.5px',
                  fontWeight: 700,
                  cursor: 'pointer',
                }}
              >
                Cancel
              </button>
              <button
                type="button"
                onClick={handleConfirmReset}
                disabled={submittingPurge}
                style={{
                  flex: 1,
                  padding: '13px',
                  borderRadius: '12px',
                  border: 'none',
                  background: '#dc2626',
                  color: '#ffffff',
                  fontSize: '13.5px',
                  fontWeight: 800,
                  cursor: submittingPurge ? 'not-allowed' : 'pointer',
                }}
              >
                {submittingPurge ? 'Purging...' : 'Yes, Purge Database'}
              </button>
            </div>
          </div>
        </div>
      )}
    </div>
  );
}
