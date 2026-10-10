'use client';

import { useState, useEffect, useMemo, useRef, useLayoutEffect } from 'react';
import { useRouter } from 'next/navigation';
import { useAuth } from '@/context/AuthContext';
import { getAvatarUrl } from '@/lib/avatar';
import {
  Database,
  Shield,
  ShieldCheck,
  ShieldAlert,
  User,
  Mail,
  Lock,
  Check,
  AlertCircle,
  AlertTriangle,
  RefreshCw,
  Layers,
  ArrowRight,
  ArrowLeft,
  Server,
  KeyRound,
  CheckCircle2,
  Terminal,
  Table,
  Sliders,
  Clock,
  FileText,
  XCircle,
} from 'lucide-react';
import { parseCqlSchema, type ParsedSchema } from '@/lib/cqlSchema';

interface InstallStatus {
  connected: boolean;
  keyspaceExists: boolean;
  tableExists: boolean;
  allTablesExist?: boolean;
  missingTables?: string[];
  requiredTables?: string[];
  existingTables?: string[];
  staffCount: number;
  needsInstall: boolean;
  error?: string;
  avatars: string[];
  metadataSql: string;
  parsedSchema?: ParsedSchema;
  isLocal?: boolean;
}

export default function InstallPage() {
  const router = useRouter();
  const { completeInstall, isAuthenticated } = useAuth();

  // Wizard steps: 1 (Overview), 2 (Database Check), 3 (Schema Review & Init), 4 (Administrator Account)
  const [step, setStep] = useState<number>(1);

  // Localhost access enforcement state
  const [isClientLocalhost, setIsClientLocalhost] = useState<boolean>(true);
  const [clientHostname, setClientHostname] = useState<string>('');

  useEffect(() => {
    if (typeof window !== 'undefined') {
      const host = window.location.hostname;
      setClientHostname(host);
      const isLocal =
        host === 'localhost' ||
        host === '127.0.0.1' ||
        host === '[::1]' ||
        host === '::1';
      setIsClientLocalhost(isLocal);
    }
  }, []);

  const [status, setStatus] = useState<InstallStatus | null>(null);
  const [loadingStatus, setLoadingStatus] = useState(true);

  // Step 2: Live test state
  const [testingDb, setTestingDb] = useState(false);
  const [dbTestResult, setDbTestResult] = useState<{ ok: boolean; host?: string; port?: number; error?: string } | null>(null);

  // Step 3: Schema initialization state
  const [initializingSchema, setInitializingSchema] = useState(false);
  const [schemaInitialized, setSchemaInitialized] = useState(false);
  const [schemaError, setSchemaError] = useState('');

  // Step 4: Security policy state (Rate Limiting & Logging in settings table)
  const [rateLimitPreset, setRateLimitPreset] = useState<'1h-5' | '1h-10' | '10m-5' | 'custom'>('1h-5');
  const [maxAttempts, setMaxAttempts] = useState<number>(5);
  const [windowMinutes, setWindowMinutes] = useState<number>(60);
  const [enableLogs, setEnableLogs] = useState<boolean>(true);
  const [securitySaved, setSecuritySaved] = useState<boolean>(false);
  const [savingSecurity, setSavingSecurity] = useState<boolean>(false);
  const [securityError, setSecurityError] = useState<string>('');

  // Step 5: Admin form state
  const [username, setUsername] = useState('');
  const [email, setEmail] = useState('');
  const [password, setPassword] = useState('');
  const [confirmPassword, setConfirmPassword] = useState('');
  const [selectedAvatar, setSelectedAvatar] = useState('/pp/1791626085933.webp');

  const [submitting, setSubmitting] = useState(false);
  const [errorMsg, setErrorMsg] = useState('');
  const [successMsg, setSuccessMsg] = useState('');

  // Real-time password strength analyzer
  const passwordValidation = useMemo(() => {
    const hasMinLength = password.length >= 8;
    const hasUpper = /[A-Z]/.test(password);
    const hasLower = /[a-z]/.test(password);
    const hasNumber = /[0-9]/.test(password);
    const hasSpecial = /[^A-Za-z0-9]/.test(password);

    let score = 0;
    if (hasMinLength) score++;
    if (password.length >= 12) score++;
    if (hasUpper && hasLower) score++;
    if (hasNumber) score++;
    if (hasSpecial) score++;

    const isValid = hasMinLength && hasUpper && hasLower && hasNumber && hasSpecial;

    let label = 'Very Weak';
    let color = '#ef4444';
    if (score >= 4 && isValid) {
      label = 'Strong';
      color = '#22c55e';
    } else if (score >= 3) {
      label = 'Moderate';
      color = '#f59e0b';
    } else if (score >= 2) {
      label = 'Weak';
      color = '#ef4444';
    }

    return {
      isValid,
      score,
      label,
      color,
      hasMinLength,
      hasUpper,
      hasLower,
      hasNumber,
      hasSpecial,
    };
  }, [password]);

  const apiUrl = process.env.NEXT_PUBLIC_API_URL || 'http://localhost:4000';

  const fetchStatus = async () => {
    setLoadingStatus(true);
    try {
      const res = await fetch(`${apiUrl}/api/install/status`);
      if (res.ok) {
        const data: InstallStatus = await res.json();
        setStatus(data);
        if (data.avatars && data.avatars.length > 0) {
          setSelectedAvatar(data.avatars[0]);
        }
        if (data.connected) {
          setDbTestResult({ ok: true });
        }
        if (data.allTablesExist) {
          setSchemaInitialized(true);
        } else {
          setSchemaInitialized(false);
        }
      }
    } catch (err) {
      console.warn('Status fetch error:', err);
    } finally {
      setLoadingStatus(false);
    }
  };

  useEffect(() => {
    fetchStatus();
  }, []);

  // Always derived from the live metadata.sql content
  const activeSchema: ParsedSchema = useMemo(() => {
    if (status?.metadataSql) return parseCqlSchema(status.metadataSql);
    if (status?.parsedSchema) return status.parsedSchema;
    return { keyspace: 'anteiku', replicationStrategy: 'NetworkTopologyStrategy', tables: [] };
  }, [status?.parsedSchema, status?.metadataSql]);

  interface DiagramPoint {
    x: number;
    y: number;
  }

  interface DiagramTableRect {
    left: number;
    right: number;
    top: number;
    bottom: number;
  }

  function buildSvgPath(points: DiagramPoint[], cornerRadius = 8): string {
    if (points.length < 2) return '';

    // 1. Filter out consecutive duplicate points
    const dedup: DiagramPoint[] = [points[0]];
    for (let i = 1; i < points.length; i++) {
      const prev = dedup[dedup.length - 1];
      const curr = points[i];
      if (Math.abs(prev.x - curr.x) > 0.5 || Math.abs(prev.y - curr.y) > 0.5) {
        dedup.push(curr);
      }
    }

    // 2. Remove collinear intermediate points (vertical -> vertical or horizontal -> horizontal)
    const clean: DiagramPoint[] = [dedup[0]];
    for (let i = 1; i < dedup.length - 1; i++) {
      const prev = clean[clean.length - 1];
      const curr = dedup[i];
      const next = dedup[i + 1];

      const isCollinearX = Math.abs(prev.x - curr.x) < 0.5 && Math.abs(curr.x - next.x) < 0.5;
      const isCollinearY = Math.abs(prev.y - curr.y) < 0.5 && Math.abs(curr.y - next.y) < 0.5;

      if (!isCollinearX && !isCollinearY) {
        clean.push(curr);
      }
    }
    if (dedup.length > 1) {
      clean.push(dedup[dedup.length - 1]);
    }

    if (clean.length < 2) return '';
    if (clean.length === 2) {
      return `M ${clean[0].x.toFixed(1)} ${clean[0].y.toFixed(1)} L ${clean[1].x.toFixed(1)} ${clean[1].y.toFixed(1)}`;
    }

    let d = `M ${clean[0].x.toFixed(1)} ${clean[0].y.toFixed(1)}`;

    for (let i = 1; i < clean.length - 1; i++) {
      const pPrev = clean[i - 1];
      const pCurr = clean[i];
      const pNext = clean[i + 1];

      const dxIn = pCurr.x - pPrev.x;
      const dyIn = pCurr.y - pPrev.y;
      const dxOut = pNext.x - pCurr.x;
      const dyOut = pNext.y - pCurr.y;

      const lenIn = Math.hypot(dxIn, dyIn);
      const lenOut = Math.hypot(dxOut, dyOut);

      if (lenIn < 2 || lenOut < 2) {
        d += ` L ${pCurr.x.toFixed(1)} ${pCurr.y.toFixed(1)}`;
        continue;
      }

      const r = Math.min(cornerRadius, lenIn / 2, lenOut / 2);

      const cIn = {
        x: pCurr.x - (dxIn / lenIn) * r,
        y: pCurr.y - (dyIn / lenIn) * r,
      };
      const cOut = {
        x: pCurr.x + (dxOut / lenOut) * r,
        y: pCurr.y + (dyOut / lenOut) * r,
      };

      d += ` L ${cIn.x.toFixed(1)} ${cIn.y.toFixed(1)}`;
      d += ` Q ${pCurr.x.toFixed(1)} ${pCurr.y.toFixed(1)}, ${cOut.x.toFixed(1)} ${cOut.y.toFixed(1)}`;
    }

    const last = clean[clean.length - 1];
    d += ` L ${last.x.toFixed(1)} ${last.y.toFixed(1)}`;
    return d;
  }

  // Schema diagram connectors: measured from the real DOM so each path lands on its card
  const diagramRef = useRef<HTMLDivElement>(null);
  const keyspaceNodeRef = useRef<HTMLDivElement>(null);
  const tableNodeRefs = useRef<(HTMLDivElement | null)[]>([]);
  const [connectors, setConnectors] = useState<{ d: string; x0: number; y0: number; x1: number; y1: number }[]>([]);

  useLayoutEffect(() => {
    if (step !== 3) return;
    const root = diagramRef.current;
    const ks = keyspaceNodeRef.current;
    if (!root || !ks) return;

    const compute = () => {
      const r = root.getBoundingClientRect();
      const k = ks.getBoundingClientRect();
      const validElements = tableNodeRefs.current
        .slice(0, activeSchema.tables.length)
        .filter((el): el is HTMLDivElement => Boolean(el));
      const count = validElements.length;
      if (count === 0) {
        setConnectors([]);
        return;
      }

      const tableRects: DiagramTableRect[] = validElements.map((el) => {
        const b = el.getBoundingClientRect();
        return {
          left: b.left - r.left,
          right: b.right - r.left,
          top: b.top - r.top,
          bottom: b.bottom - r.top,
        };
      });

      const ksCenter = k.left + k.width / 2 - r.left;
      const y0 = k.bottom - r.top;
      const minTableTop = Math.min(...tableRects.map((tr) => tr.top));

      // Separate start anchors on the Keyspace card bottom
      const spread = count <= 1 ? 0 : Math.min(k.width * 0.45, Math.max(60, (count - 1) * 44));

      // Dedicated horizontal bus corridor strictly above all tables
      const corridorHeight = Math.max(36, minTableTop - y0);
      // Guarantee that no two ways share the same horizontal Y: each line gets its own staggered level
      const laneStep = count <= 1 ? 0 : Math.min(10, Math.max(7, (corridorHeight - 24) / (count - 1)));

      const next = tableRects.map((t, idx) => {
        const x1 = (t.left + t.right) / 2;
        const y1 = t.top;

        const x0 =
          count <= 1
            ? ksCenter
            : ksCenter - spread / 2 + (idx / (count - 1)) * spread;

        // Dedicated horizontal bus lane strictly above all tables; each table has its own unique Y level
        const busY = y0 + 14 + idx * laneStep;

        // Only tables on lower rows (Row 2, etc.) can be blocked by another table sitting directly above them
        const isLowerRow = t.top > minTableTop + 30;
        const blockingTable = isLowerRow
          ? tableRects.find((other, oi) => {
            if (oi === idx) return false;
            if (other.bottom >= t.top - 8) return false; // not above this table
            return x1 >= other.left - 6 && x1 <= other.right + 6;
          })
          : null;

        let points: DiagramPoint[] = [];
        if (!blockingTable) {
          if (Math.abs(x1 - x0) <= 4) {
            // Directly vertical path when X coordinates align
            points = [
              { x: x1, y: y0 },
              { x: x1, y: y1 },
            ];
          } else {
            // Strictly orthogonal path: vertical down to dedicated bus lane -> horizontal -> vertical down to table top
            points = [
              { x: x0, y: y0 },
              { x: x0, y: busY },
              { x: x1, y: busY },
              { x: x1, y: y1 },
            ];
          }
        } else {
          // Bypass around blocking table through the alleyway between cards
          const goLeft = x1 < (blockingTable.left + blockingTable.right) / 2;
          const xBypass = goLeft ? blockingTable.left - 18 : blockingTable.right + 18;
          // Stagger row gap Y as well so lines on the second row don't overlap either
          const yGap = (blockingTable.bottom + y1) / 2 + (idx % 2 === 0 ? -4 : 4);
          points = [
            { x: x0, y: y0 },
            { x: x0, y: busY },
            { x: xBypass, y: busY },
            { x: xBypass, y: yGap },
            { x: x1, y: yGap },
            { x: x1, y: y1 },
          ];
        }

        const d = buildSvgPath(points, 8);
        return { d, x0, y0, x1, y1 };
      });

      setConnectors(next);
    };

    compute();
    const ro = new ResizeObserver(compute);
    ro.observe(root);
    window.addEventListener('resize', compute);
    return () => {
      ro.disconnect();
      window.removeEventListener('resize', compute);
    };
  }, [step, activeSchema]);

  // Step completion criteria
  const isStep1Completed = true;
  const isStep2Completed = Boolean(dbTestResult?.ok || status?.connected);
  const isStep3Completed = Boolean(schemaInitialized || (status?.keyspaceExists && status?.allTablesExist));
  const isStep4Completed = Boolean(securitySaved || isStep3Completed);

  const canAccessStep = (targetStep: number): boolean => {
    if (targetStep === 1) return true;
    if (targetStep === 2) return isStep1Completed;
    if (targetStep === 3) return isStep1Completed && isStep2Completed;
    if (targetStep === 4) return isStep1Completed && isStep2Completed && isStep3Completed;
    if (targetStep === 5) return isStep1Completed && isStep2Completed && isStep3Completed && isStep4Completed;
    return false;
  };

  // Guard against direct step jumps if prior step requirements are not satisfied
  useEffect(() => {
    if (step === 3 && !isStep2Completed) {
      setStep(2);
    } else if (step === 4 && (!isStep2Completed || !isStep3Completed)) {
      setStep(isStep2Completed ? 3 : 2);
    } else if (step === 5 && (!isStep2Completed || !isStep3Completed || !isStep4Completed)) {
      setStep(isStep3Completed ? 4 : isStep2Completed ? 3 : 2);
    }
  }, [step, isStep2Completed, isStep3Completed, isStep4Completed]);

  const handleTestScylla = async () => {
    setTestingDb(true);
    setDbTestResult(null);
    try {
      const res = await fetch(`${apiUrl}/api/install/test-db`);
      const data = await res.json();
      setDbTestResult(data);
      if (data.ok) {
        await fetchStatus();
      }
    } catch (err: any) {
      setDbTestResult({ ok: false, error: err?.message || 'Connection failed' });
    } finally {
      setTestingDb(false);
    }
  };

  const handleCreateSchema = async () => {
    setInitializingSchema(true);
    setSchemaError('');
    try {
      const res = await fetch(`${apiUrl}/api/install/init-schema`, {
        method: 'POST',
      });
      const data = await res.json();
      if (!res.ok || !data.success) {
        setSchemaError(data.error || 'Failed to initialize schema.');
        setInitializingSchema(false);
        return;
      }
      setSchemaInitialized(true);
      await fetchStatus();
    } catch (err: any) {
      setSchemaError(err?.message || 'Request failed');
    } finally {
      setInitializingSchema(false);
    }
  };

  const handleSelectPreset = (preset: '1h-5' | '1h-10' | '10m-5' | 'custom') => {
    setRateLimitPreset(preset);
    if (preset === '1h-5') {
      setMaxAttempts(5);
      setWindowMinutes(60);
    } else if (preset === '1h-10') {
      setMaxAttempts(10);
      setWindowMinutes(60);
    } else if (preset === '10m-5') {
      setMaxAttempts(5);
      setWindowMinutes(10);
    }
  };

  const handleSaveSecuritySettings = async () => {
    setSavingSecurity(true);
    setSecurityError('');
    try {
      const res = await fetch(`${apiUrl}/api/install/security-settings`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          maxAttempts,
          windowMinutes,
          enableLogs,
        }),
      });
      const data = await res.json();
      if (!res.ok || !data.success) {
        setSecurityError(data.error || 'Failed to save security settings.');
        setSavingSecurity(false);
        return;
      }
      setSecuritySaved(true);
      setStep(5);
    } catch (err: any) {
      setSecurityError(err?.message || 'Failed to connect to API server.');
    } finally {
      setSavingSecurity(false);
    }
  };

  const handleSubmitAdmin = async (e: React.FormEvent) => {
    e.preventDefault();
    setErrorMsg('');
    setSuccessMsg('');

    if (!username.trim()) {
      setErrorMsg('Please specify a username.');
      return;
    }
    if (!password) {
      setErrorMsg('Please specify a password.');
      return;
    }
    // Strict password strength enforcement: refuse to submit if weak!
    if (!passwordValidation.isValid) {
      setErrorMsg('Password is too weak. Please fulfill all security requirements before proceeding.');
      return;
    }
    if (password !== confirmPassword) {
      setErrorMsg('Passwords do not match.');
      return;
    }

    setSubmitting(true);

    try {
      const res = await fetch(`${apiUrl}/api/install/setup`, {
        method: 'POST',
        headers: {
          'Content-Type': 'application/json',
        },
        body: JSON.stringify({
          username: username.trim(),
          email: email.trim() || `${username.trim()}@anteiku.game`,
          password,
          pp: selectedAvatar,
          securitySettings: {
            maxAttempts,
            windowMinutes,
            enableLogs,
          },
        }),
      });

      const data = await res.json();

      if (!res.ok || !data.success) {
        setErrorMsg(data.error || 'Failed to create administrator account.');
        setSubmitting(false);
        return;
      }

      setSuccessMsg('Initialization complete. Redirecting to management dashboard...');
      setTimeout(() => {
        completeInstall(
          {
            name: data.user.username,
            username: data.user.username,
            email: data.user.email,
            pp: data.user.pp,
          },
          data.token
        );
      }, 1200);
    } catch (err: any) {
      setErrorMsg(err?.message || 'Network error during configuration.');
      setSubmitting(false);
    }
  };

  // Restrict setup interface to local host access only
  const isLocalAccess = isClientLocalhost && status?.isLocal !== false;

  if (!isLocalAccess) {
    return (
      <div className="app-outer-wrapper">
        <div
          className="app-container"
          style={{
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
            minHeight: '100vh',
            padding: '40px 24px',
          }}
        >
          <div
            style={{
              width: '100%',
              maxWidth: '540px',
              background: 'rgba(255, 255, 255, 0.85)',
              backdropFilter: 'blur(20px)',
              WebkitBackdropFilter: 'blur(20px)',
              borderRadius: '28px',
              border: '1px solid rgba(255, 255, 255, 0.95)',
              boxShadow: '0 25px 60px rgba(0, 0, 0, 0.08), 0 0 0 1px rgba(220, 38, 38, 0.1)',
              padding: '44px 40px',
              display: 'flex',
              flexDirection: 'column',
              alignItems: 'center',
              textAlign: 'center',
              gap: '22px',
            }}
          >
            {/* Header Badge */}
            <div
              style={{
                display: 'inline-flex',
                alignItems: 'center',
                gap: '8px',
                padding: '6px 16px',
                borderRadius: '100px',
                background: '#fef2f2',
                border: '1px solid #fee2e2',
                color: '#dc2626',
                fontSize: '12px',
                fontWeight: 700,
                letterSpacing: '0.4px',
                textTransform: 'uppercase',
              }}
            >
              <ShieldAlert size={14} color="#dc2626" />
              <span>Security Restriction</span>
            </div>

            {/* Warning Icon Container */}
            <div
              style={{
                width: '68px',
                height: '68px',
                borderRadius: '22px',
                background: 'linear-gradient(135deg, #fee2e2 0%, #fef2f2 100%)',
                border: '1px solid #fca5a5',
                display: 'flex',
                alignItems: 'center',
                justifyContent: 'center',
                boxShadow: '0 12px 24px -6px rgba(220, 38, 38, 0.15)',
              }}
            >
              <Lock size={30} color="#dc2626" />
            </div>

            {/* Title & Description */}
            <div style={{ display: 'flex', flexDirection: 'column', gap: '8px' }}>
              <h1
                style={{
                  fontSize: '22px',
                  fontWeight: 800,
                  color: '#0f172a',
                  letterSpacing: '-0.5px',
                  margin: 0,
                }}
              >
                Localhost Access Required
              </h1>
              <p
                style={{
                  fontSize: '13.5px',
                  color: '#64748b',
                  lineHeight: '1.6',
                  margin: 0,
                }}
              >
                Initial environment setup involves sensitive database credentials and schema creation. For system protection, this setup wizard can only be accessed directly from the host device.
              </p>
            </div>

            {/* Action Instruction Box */}
            <div
              style={{
                width: '100%',
                background: '#f8fafc',
                border: '1px solid #e2e8f0',
                borderRadius: '18px',
                padding: '20px 22px',
                textAlign: 'left',
                display: 'flex',
                flexDirection: 'column',
                gap: '12px',
              }}
            >
              <div style={{ fontSize: '11px', fontWeight: 800, color: '#334155', textTransform: 'uppercase', letterSpacing: '0.6px' }}>
                Required Action
              </div>
              <p style={{ fontSize: '13px', color: '#475569', lineHeight: '1.5', margin: 0 }}>
                Please access this installation portal locally on the machine hosting the Anteiku instance:
              </p>
              <div
                style={{
                  background: '#0f172a',
                  borderRadius: '12px',
                  padding: '12px 16px',
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'space-between',
                }}
              >
                <code
                  style={{
                    color: '#facc15',
                    fontSize: '13px',
                    fontWeight: 700,
                    fontFamily: 'monospace',
                  }}
                >
                  http://localhost:3000/install
                </code>
                <span style={{ fontSize: '11px', color: '#94a3b8', fontWeight: 600 }}>Localhost Only</span>
              </div>
            </div>

            {/* Diagnostics details */}
            <div
              style={{
                width: '100%',
                display: 'flex',
                justifyContent: 'space-between',
                alignItems: 'center',
                padding: '12px 16px',
                background: 'rgba(241, 245, 249, 0.7)',
                borderRadius: '12px',
                fontSize: '12px',
                color: '#64748b',
              }}
            >
              <span>Detected Host: <strong style={{ color: '#0f172a' }}>{clientHostname || 'Remote Endpoint'}</strong></span>
              <span style={{ color: '#dc2626', fontWeight: 700 }}>403 Forbidden</span>
            </div>

            {/* Refresh / Retry Button */}
            <button
              type="button"
              onClick={() => window.location.reload()}
              style={{
                padding: '14px 28px',
                borderRadius: '100px',
                border: '1px solid #cbd5e1',
                background: '#ffffff',
                color: '#0f172a',
                fontSize: '13.5px',
                fontWeight: 700,
                cursor: 'pointer',
                boxShadow: '0 2px 8px rgba(0,0,0,0.04)',
                display: 'flex',
                alignItems: 'center',
                gap: '8px',
              }}
            >
              <RefreshCw size={14} />
              <span>Retry Connection</span>
            </button>
          </div>
        </div>
      </div>
    );
  }

  return (
    <div style={{
      width: '100%',
      minHeight: '100vh',
      background: 'linear-gradient(135deg, #e4e7eb 0%, #ecefe6 45%, #fbe8af 100%)',
      padding: '32px 48px',
      display: 'flex',
      flexDirection: 'column',
      gap: '28px',
    }}>
      {/* Top Navbar */}
      <nav className="navbar">
        <div className="brand-logo">
          <span>Anteiku</span>
          <span className="brand-pill">Setup Wizard</span>
        </div>

        <div className="nav-actions">
          <button className="icon-btn" onClick={fetchStatus} title="Refresh Status">
            <RefreshCw size={18} className={loadingStatus ? 'spin-anim' : ''} />
          </button>
        </div>
      </nav>

      {/* Header Banner */}
      <div style={{ maxWidth: '1080px', margin: '0 auto', width: '100%', display: 'flex', flexDirection: 'column', gap: '20px' }}>
        <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'flex-start', flexWrap: 'wrap', gap: '16px' }}>
          <div>
            <h1 style={{ fontSize: '28px', fontWeight: 800, color: '#111827', letterSpacing: '-0.6px', lineHeight: 1.25 }}>
              {step === 1 && 'System Setup Wizard'}
              {step === 2 && 'Database Connectivity Verification'}
              {step === 3 && 'Schema & Table Initialization'}
              {step === 4 && 'Security Governance & Policies'}
              {step === 5 && 'Master Administrator Setup'}
            </h1>
            <p style={{ fontSize: '14px', color: '#64748b', fontWeight: 600, marginTop: '6px' }}>
              {step === 1 && 'Configure ScyllaDB cluster storage and define initial administrative credentials.'}
              {step === 2 && 'Validating connection to ScyllaDB CQL endpoint (port 9042).'}
              {step === 3 && 'Review CQL schema from metadata.sql and initialize cluster tables.'}
              {step === 4 && 'Configure login rate limiting and failed attempt audit logging in ScyllaDB settings.'}
              {step === 5 && 'Create primary administrative identity secured by Argon2id password hashing.'}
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
            <span style={{ fontSize: '13px', fontWeight: 800, color: '#0f172a' }}>Step {step} of 5</span>
            <span style={{ color: '#cbd5e1' }}>•</span>
            <span style={{ fontSize: '13px', fontWeight: 600, color: '#64748b' }}>
              {step === 1 && 'Overview'}
              {step === 2 && 'Database'}
              {step === 3 && 'Schema'}
              {step === 4 && 'Security'}
              {step === 5 && 'Credentials'}
            </span>
          </div>
        </div>

        {/* Stepper Progress Bar */}
        <div style={{
          display: 'grid',
          gridTemplateColumns: 'repeat(5, 1fr)',
          gap: '12px',
          background: 'rgba(255, 255, 255, 0.55)',
          backdropFilter: 'blur(12px)',
          padding: '8px',
          borderRadius: '18px',
          border: '1px solid rgba(255, 255, 255, 0.8)',
        }}>
          {[
            { id: 1, title: 'Overview', desc: 'Prerequisites' },
            { id: 2, title: 'ScyllaDB', desc: 'Connectivity' },
            { id: 3, title: 'Schema', desc: 'Table Migration' },
            { id: 4, title: 'Security', desc: 'Policies & Limits' },
            { id: 5, title: 'Credentials', desc: 'Admin Account' },
          ].map((s) => {
            const isActive = step === s.id;
            const isAccessible = canAccessStep(s.id);
            const isPassed =
              (s.id === 1 && step > 1) ||
              (s.id === 2 && isStep2Completed && step > 2) ||
              (s.id === 3 && isStep3Completed && step > 3) ||
              (s.id === 4 && isStep4Completed && step > 4);

            return (
              <div
                key={s.id}
                onClick={() => {
                  if (isAccessible) {
                    setStep(s.id);
                  }
                }}
                title={!isAccessible ? 'Complete previous steps to unlock' : undefined}
                style={{
                  display: 'flex',
                  alignItems: 'center',
                  gap: '12px',
                  padding: '10px 16px',
                  borderRadius: '14px',
                  background: isActive
                    ? '#1c1c1e'
                    : isPassed
                      ? 'rgba(255, 255, 255, 0.85)'
                      : 'transparent',
                  color: isActive ? '#ffffff' : isAccessible ? '#334155' : '#94a3b8',
                  cursor: isAccessible ? 'pointer' : 'not-allowed',
                  opacity: isAccessible ? 1 : 0.45,
                  transition: 'all 0.2s ease',
                  boxShadow: isActive ? '0 4px 14px rgba(0, 0, 0, 0.15)' : 'none',
                }}
              >
                <div style={{
                  width: '28px',
                  height: '28px',
                  borderRadius: '50%',
                  background: isActive
                    ? '#facc15'
                    : isPassed
                      ? '#22c55e'
                      : isAccessible
                        ? '#e2e8f0'
                        : '#f1f5f9',
                  color: isActive
                    ? '#1c1c1e'
                    : isPassed
                      ? '#ffffff'
                      : isAccessible
                        ? '#64748b'
                        : '#cbd5e1',
                  fontSize: '12px',
                  fontWeight: 800,
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'center',
                  flexShrink: 0,
                }}>
                  {isPassed ? <Check size={14} /> : !isAccessible ? <Lock size={12} /> : s.id}
                </div>
                <div style={{ display: 'flex', flexDirection: 'column', minWidth: 0 }}>
                  <span style={{ fontSize: '13px', fontWeight: 800, whiteSpace: 'nowrap', overflow: 'hidden', textOverflow: 'ellipsis' }}>
                    {s.title}
                  </span>
                  <span style={{ fontSize: '11px', color: isActive ? '#94a3b8' : isAccessible ? '#64748b' : '#94a3b8', whiteSpace: 'nowrap' }}>
                    {s.desc}
                  </span>
                </div>
              </div>
            );
          })}
        </div>
      </div>

      {/* Main Container */}
      <div style={{ maxWidth: '1080px', margin: '0 auto', width: '100%' }}>

        {/* ================= STEP 1: OVERVIEW ================= */}
        {step === 1 && (
          <div style={{
            background: '#ffffff',
            borderRadius: '24px',
            padding: '40px 48px',
            boxShadow: '0 4px 24px rgba(0,0,0,0.04)',
            border: '1px solid rgba(0,0,0,0.04)',
            display: 'flex',
            flexDirection: 'column',
            gap: '28px',
          }}>
            <div>
              <h2 style={{ fontSize: '24px', fontWeight: 800, color: '#0f172a' }}>
                Anteiku Environment Initialization
              </h2>
              <p style={{ fontSize: '14px', color: '#64748b', marginTop: '4px' }}>
                This wizard automates ScyllaDB keyspace deployment, schema verification, and primary administrative identity setup.
              </p>
            </div>

            {/* Missing Tables Notice for Existing Deployments */}
            {status?.missingTables && status.missingTables.length > 0 && (
              <div
                style={{
                  background: '#fef3c7',
                  border: '1px solid #fde68a',
                  borderRadius: '16px',
                  padding: '18px 22px',
                  display: 'flex',
                  alignItems: 'center',
                  gap: '16px',
                  color: '#92400e',
                }}
              >
                <AlertTriangle size={24} color="#d97706" style={{ flexShrink: 0 }} />
                <div style={{ flex: 1 }}>
                  <div style={{ fontSize: '15px', fontWeight: 800 }}>
                    Missing Database Tables Detected
                  </div>
                  <div style={{ fontSize: '13px', marginTop: '3px', color: '#b45309' }}>
                    New table(s) declared in <code>metadata.sql</code> are missing from ScyllaDB: <strong>{status.missingTables.join(', ')}</strong>.
                    Deploy schema to synchronize your database. Existing staff accounts and data will be preserved.
                  </div>
                </div>
                <button
                  type="button"
                  onClick={() => setStep(3)}
                  style={{
                    padding: '10px 18px',
                    borderRadius: '10px',
                    background: '#d97706',
                    color: '#ffffff',
                    border: 'none',
                    fontSize: '13px',
                    fontWeight: 700,
                    cursor: 'pointer',
                    whiteSpace: 'nowrap',
                  }}
                >
                  Synchronize in Step 3 →
                </button>
              </div>
            )}

            <div style={{ display: 'grid', gridTemplateColumns: '1fr 1fr 1fr', gap: '20px' }}>
              <div style={{
                background: '#f8fafc',
                borderRadius: '18px',
                padding: '22px',
                border: '1px solid #e2e8f0',
                display: 'flex',
                flexDirection: 'column',
                gap: '10px',
              }}>
                <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
                  <span style={{
                    width: '28px',
                    height: '28px',
                    borderRadius: '50%',
                    background: '#1c1c1e',
                    color: '#fff',
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'center',
                    fontSize: '12px',
                    fontWeight: 800
                  }}>1</span>
                  <span style={{ fontSize: '14px', fontWeight: 800, color: '#0f172a' }}>Database Connectivity</span>
                </div>
                <p style={{ fontSize: '12px', color: '#64748b', lineHeight: '1.5', margin: 0 }}>
                  Validates cluster contact points, port bindings, and authentication credentials defined in the environment.
                </p>
              </div>

              <div style={{
                background: '#f8fafc',
                borderRadius: '18px',
                padding: '22px',
                border: '1px solid #e2e8f0',
                display: 'flex',
                flexDirection: 'column',
                gap: '10px',
              }}>
                <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
                  <span style={{
                    width: '28px',
                    height: '28px',
                    borderRadius: '50%',
                    background: '#1c1c1e',
                    color: '#fff',
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'center',
                    fontSize: '12px',
                    fontWeight: 800
                  }}>2</span>
                  <span style={{ fontSize: '14px', fontWeight: 800, color: '#0f172a' }}>Schema Deployment</span>
                </div>
                <p style={{ fontSize: '12px', color: '#64748b', lineHeight: '1.5', margin: 0 }}>
                  Executes keyspace creation and staff table definitions declared in db/metadata.sql.
                </p>
              </div>

              <div style={{
                background: '#f8fafc',
                borderRadius: '18px',
                padding: '22px',
                border: '1px solid #e2e8f0',
                display: 'flex',
                flexDirection: 'column',
                gap: '10px',
              }}>
                <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
                  <span style={{
                    width: '28px',
                    height: '28px',
                    borderRadius: '50%',
                    background: '#1c1c1e',
                    color: '#fff',
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'center',
                    fontSize: '12px',
                    fontWeight: 800
                  }}>3</span>
                  <span style={{ fontSize: '14px', fontWeight: 800, color: '#0f172a' }}>Root Identity</span>
                </div>
                <p style={{ fontSize: '12px', color: '#64748b', lineHeight: '1.5', margin: 0 }}>
                  Provisions master administrative credentials with Argon2id cryptographic hash protection.
                </p>
              </div>
            </div>

            <div style={{ display: 'flex', justifyContent: 'flex-end', marginTop: '10px' }}>
              <button
                type="button"
                onClick={() => setStep(2)}
                style={{
                  padding: '16px 36px',
                  borderRadius: '100px',
                  border: 'none',
                  background: '#facc15',
                  color: '#1c1c1e',
                  fontSize: '15px',
                  fontWeight: 800,
                  cursor: 'pointer',
                  boxShadow: '0 8px 24px -4px rgba(250, 204, 21, 0.5)',
                  display: 'flex',
                  alignItems: 'center',
                  gap: '10px',
                  transition: 'all 0.2s',
                }}
              >
                <span>Continue to Database Verification</span>
                <ArrowRight size={18} />
              </button>
            </div>
          </div>
        )}

        {/* ================= STEP 2: DATABASE CHECK ================= */}
        {step === 2 && (
          <div style={{
            background: '#ffffff',
            borderRadius: '24px',
            padding: '40px 48px',
            boxShadow: '0 4px 24px rgba(0,0,0,0.04)',
            border: '1px solid rgba(0,0,0,0.04)',
            display: 'flex',
            flexDirection: 'column',
            gap: '28px',
          }}>
            <div>
              <div style={{ display: 'flex', alignItems: 'center', gap: '8px', marginBottom: '6px' }}>
                <span style={{
                  background: '#fef3c7',
                  color: '#92400e',
                  fontSize: '11px',
                  fontWeight: 800,
                  padding: '4px 10px',
                  borderRadius: '100px',
                }}>STEP 2</span>
              </div>
              <h2 style={{ fontSize: '22px', fontWeight: 800, color: '#0f172a' }}>
                ScyllaDB Cluster Connectivity
              </h2>
              <p style={{ fontSize: '13px', color: '#64748b', marginTop: '4px' }}>
                Probes the database service endpoint over CQL native binary protocol.
              </p>
            </div>

            <div style={{
              background: '#f8fafc',
              border: '1px solid #e2e8f0',
              borderRadius: '20px',
              padding: '28px',
              display: 'flex',
              flexDirection: 'column',
              gap: '20px',
            }}>
              <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
                <div style={{ display: 'flex', alignItems: 'center', gap: '12px' }}>
                  <Server size={24} color="#0f172a" />
                  <div>
                    <div style={{ fontSize: '15px', fontWeight: 800, color: '#0f172a' }}>ScyllaDB Contact Node</div>
                    <div style={{ fontSize: '12px', color: '#64748b' }}>Endpoint: 127.0.0.1 • Port: 9042 • Protocol: CQL</div>
                  </div>
                </div>

                <button
                  type="button"
                  onClick={handleTestScylla}
                  disabled={testingDb}
                  style={{
                    padding: '10px 20px',
                    borderRadius: '100px',
                    border: '1px solid #cbd5e1',
                    background: '#ffffff',
                    color: '#0f172a',
                    fontWeight: 700,
                    fontSize: '13px',
                    cursor: testingDb ? 'not-allowed' : 'pointer',
                    display: 'flex',
                    alignItems: 'center',
                    gap: '8px',
                  }}
                >
                  <RefreshCw size={14} className={testingDb ? 'spin-anim' : ''} />
                  <span>{testingDb ? 'Testing Connection...' : 'Re-test Connectivity'}</span>
                </button>
              </div>

              {dbTestResult?.ok ? (
                <div style={{
                  background: '#f0fdf4',
                  border: '1px solid #bbf7d0',
                  borderRadius: '14px',
                  padding: '16px 20px',
                  display: 'flex',
                  alignItems: 'center',
                  gap: '12px',
                }}>
                  <CheckCircle2 size={24} color="#16a34a" />
                  <div>
                    <div style={{ fontSize: '14px', fontWeight: 800, color: '#166534' }}>
                      Connection Established
                    </div>
                    <div style={{ fontSize: '12px', color: '#15803d' }}>
                      The ScyllaDB cluster node is operational and accepting CQL queries.
                    </div>
                  </div>
                </div>
              ) : (
                <div style={{
                  background: '#fffbeb',
                  border: '1px solid #fde68a',
                  borderRadius: '14px',
                  padding: '16px 20px',
                  display: 'flex',
                  alignItems: 'flex-start',
                  gap: '12px',
                }}>
                  <AlertCircle size={24} color="#d97706" style={{ marginTop: '2px', flexShrink: 0 }} />
                  <div>
                    <div style={{ fontSize: '14px', fontWeight: 800, color: '#92400e' }}>
                      Cluster Standby / Unreachable
                    </div>
                    <div style={{ fontSize: '12px', color: '#b45309', marginTop: '4px', lineHeight: '1.5' }}>
                      {dbTestResult?.error
                        ? `Diagnostics: ${dbTestResult.error}. `
                        : 'No response received on 127.0.0.1:9042. '}
                      Ensure ScyllaDB is active and configured in your environment file. You may re-test once online or continue configuration.
                    </div>
                  </div>
                </div>
              )}
            </div>

            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
              <button
                type="button"
                onClick={() => setStep(1)}
                style={{
                  padding: '14px 24px',
                  borderRadius: '100px',
                  border: '1px solid #cbd5e1',
                  background: '#ffffff',
                  color: '#475569',
                  fontWeight: 700,
                  fontSize: '14px',
                  cursor: 'pointer',
                  display: 'flex',
                  alignItems: 'center',
                  gap: '8px',
                }}
              >
                <ArrowLeft size={16} />
                <span>Back</span>
              </button>

              <div style={{ display: 'flex', alignItems: 'center', gap: '14px' }}>
                {!isStep2Completed && (
                  <span style={{ fontSize: '12px', color: '#64748b', fontWeight: 600 }}>
                    Successful database connection required
                  </span>
                )}
                <button
                  type="button"
                  disabled={!isStep2Completed}
                  onClick={() => {
                    if (isStep2Completed) setStep(3);
                  }}
                  style={{
                    padding: '16px 36px',
                    borderRadius: '100px',
                    border: 'none',
                    background: isStep2Completed ? '#facc15' : '#e2e8f0',
                    color: isStep2Completed ? '#1c1c1e' : '#94a3b8',
                    fontSize: '15px',
                    fontWeight: 800,
                    cursor: isStep2Completed ? 'pointer' : 'not-allowed',
                    boxShadow: isStep2Completed ? '0 8px 24px -4px rgba(250, 204, 21, 0.5)' : 'none',
                    display: 'flex',
                    alignItems: 'center',
                    gap: '10px',
                    transition: 'all 0.2s',
                  }}
                >
                  <span>Continue to Schema Review</span>
                  <ArrowRight size={18} />
                </button>
              </div>
            </div>
          </div>
        )}

        {/* ================= STEP 3: SCHEMA REVIEW ================= */}
        {step === 3 && (
          <div style={{
            background: '#ffffff',
            borderRadius: '24px',
            padding: '40px 48px',
            boxShadow: '0 4px 24px rgba(0,0,0,0.04)',
            border: '1px solid rgba(0,0,0,0.04)',
            display: 'flex',
            flexDirection: 'column',
            gap: '24px',
          }}>
            <div>
              <div style={{ display: 'flex', alignItems: 'center', gap: '8px', marginBottom: '6px' }}>
                <span style={{
                  background: '#fef3c7',
                  color: '#92400e',
                  fontSize: '11px',
                  fontWeight: 800,
                  padding: '4px 10px',
                  borderRadius: '100px',
                }}>STEP 3</span>
              </div>
              <h2 style={{ fontSize: '22px', fontWeight: 800, color: '#0f172a' }}>
                Database Schema & Table Architecture
              </h2>
              <p style={{ fontSize: '13px', color: '#64748b', marginTop: '4px' }}>
                Review keyspace specifications and table schema structures before deploying to the ScyllaDB cluster.
              </p>
            </div>

            {/* Connected Schema Hierarchy (Keyspace -> Tables) */}
            <div
              ref={diagramRef}
              style={{
                position: 'relative',
                display: 'flex',
                flexDirection: 'column',
                alignItems: 'center',
                width: '100%',
                margin: '12px auto',
              }}
            >
              {/* Connectors (measured, stepped/orthogonal with smooth corner radius, dotted line) */}
              <svg
                aria-hidden="true"
                style={{ position: 'absolute', inset: 0, width: '100%', height: '100%', overflow: 'visible', pointerEvents: 'none', zIndex: 2 }}
              >
                {connectors.map((c, i) => (
                  <g key={`${activeSchema.tables[i]?.name ?? 'table'}-${i}`}>
                    <path
                      d={c.d}
                      className="schema-connector"
                      strokeDasharray="4 5"
                      stroke="#94a3b8"
                      strokeWidth={2}
                      strokeLinecap="round"
                    />
                    {/* Separate start anchor dot on the Keyspace card bottom */}
                    <circle cx={c.x0} cy={c.y0} r={3} fill="#1c1c1e" />
                    {/* End anchor dot on the Table card top */}
                    <circle cx={c.x1} cy={c.y1} r={3.5} fill="#ffffff" stroke="#94a3b8" strokeWidth={1.5} />
                  </g>
                ))}
              </svg>

              {/* Top Node: Keyspace Block */}
              <div
                ref={keyspaceNodeRef}
                style={{
                  position: 'relative',
                  zIndex: 1,
                  display: 'inline-flex',
                  alignItems: 'center',
                  gap: '14px',
                  padding: '12px 24px',
                  background: '#ffffff',
                  border: '1.5px solid #e2e8f0',
                  borderRadius: '16px',
                  boxShadow: '0 4px 16px rgba(0, 0, 0, 0.04)',
                }}
              >
                <div
                  style={{
                    width: '32px',
                    height: '32px',
                    borderRadius: '9px',
                    background: '#1c1c1e',
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'center',
                    boxShadow: '0 2px 6px rgba(0,0,0,0.15)',
                  }}
                >
                  <Database size={16} color="#facc15" />
                </div>
                <div style={{ display: 'flex', flexDirection: 'column' }}>
                  <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
                    <span style={{ fontSize: '10px', fontWeight: 800, color: '#94a3b8', textTransform: 'uppercase', letterSpacing: '0.6px' }}>
                      KEYSPACE
                    </span>
                  </div>
                  <span style={{ fontSize: '15.5px', fontWeight: 800, color: '#0f172a', fontFamily: 'monospace' }}>
                    {activeSchema.keyspace}
                  </span>
                </div>
                <div style={{ width: '1px', height: '26px', background: '#e2e8f0', margin: '0 4px' }} />
                <div style={{ display: 'flex', flexDirection: 'column', gap: '2px' }}>
                  <span style={{ fontSize: '11px', color: '#64748b', fontWeight: 700 }}>
                    Replication: <span style={{ color: '#0f172a' }}>{activeSchema.replicationStrategy}</span>
                  </span>
                  <span style={{ fontSize: '11px', color: '#64748b', fontWeight: 700 }}>
                    Cluster Storage: <span style={{ color: '#0f172a' }}>ScyllaDB</span>
                  </span>
                </div>
              </div>

              {/* Vertical room for the connectors */}
              <div style={{ height: '76px' }} />

              {/* Connected Dynamic Table Entity Cards (Fit-Content & Comfortable Padding) */}
              <div
                style={{
                  display: 'flex',
                  flexWrap: 'wrap',
                  justifyContent: 'center',
                  alignItems: 'flex-start',
                  gap: '24px',
                  width: '100%',
                  maxWidth:
                    activeSchema.tables.length <= 1
                      ? '480px'
                      : activeSchema.tables.length === 2
                        ? '820px'
                        : '1100px',
                  margin: '0 auto',
                }}
              >
                {activeSchema.tables.map((table, tIdx) => (
                  <div
                    key={`${table.name}-${tIdx}`}
                    ref={(el) => {
                      tableNodeRefs.current[tIdx] = el;
                    }}
                    style={{
                      position: 'relative',
                      zIndex: 1,
                      flex: '0 1 auto',
                      width: 'fit-content',
                      minWidth: '320px',
                      maxWidth: '380px',
                      background: '#ffffff',
                      borderRadius: '18px',
                      border: '1.5px solid #e2e8f0',
                      boxShadow: '0 4px 20px rgba(0, 0, 0, 0.05)',
                      overflow: 'hidden',
                    }}
                  >
                    {/* SQL Table Header Bar */}
                    <div
                      style={{
                        background: '#1c1c1e',
                        padding: '14px 20px',
                        display: 'flex',
                        alignItems: 'center',
                        gap: '10px',
                      }}
                    >
                      <div
                        style={{
                          width: '28px',
                          height: '28px',
                          borderRadius: '8px',
                          background: 'rgba(255, 255, 255, 0.1)',
                          display: 'flex',
                          alignItems: 'center',
                          justifyContent: 'center',
                        }}
                      >
                        <Table size={15} color="#facc15" />
                      </div>
                      <span style={{ fontSize: '15px', fontWeight: 800, color: '#ffffff', fontFamily: 'monospace' }}>
                        {table.name}
                      </span>
                      <span
                        style={{
                          background: 'rgba(255, 255, 255, 0.12)',
                          color: '#cbd5e1',
                          padding: '2px 8px',
                          borderRadius: '6px',
                          fontSize: '11px',
                          fontWeight: 600,
                          fontFamily: 'monospace',
                        }}
                      >
                        {activeSchema.keyspace}
                      </span>
                      {status?.missingTables?.includes(table.name.toLowerCase()) ? (
                        <span
                          style={{
                            marginLeft: 'auto',
                            background: '#ef4444',
                            color: '#ffffff',
                            padding: '3px 10px',
                            borderRadius: '100px',
                            fontSize: '11px',
                            fontWeight: 800,
                            letterSpacing: '0.4px',
                          }}
                        >
                          MISSING IN DB
                        </span>
                      ) : (
                        <span
                          style={{
                            marginLeft: 'auto',
                            background: 'rgba(34, 197, 94, 0.2)',
                            color: '#4ade80',
                            padding: '3px 10px',
                            borderRadius: '100px',
                            fontSize: '11px',
                            fontWeight: 800,
                            letterSpacing: '0.4px',
                          }}
                        >
                          SYNCHRONIZED
                        </span>
                      )}
                    </div>

                    {/* SQL Table Schema Columns with Comfortable Padding */}
                    <div style={{ background: '#ffffff' }}>
                      {table.columns.map((col, cIdx) => (
                        <div
                          key={`${col.name}-${cIdx}`}
                          style={{
                            padding: '12px 18px',
                            display: 'flex',
                            alignItems: 'center',
                            justifyContent: 'space-between',
                            gap: '20px',
                            borderBottom: cIdx < table.columns.length - 1 ? '1px solid #f1f5f9' : 'none',
                            background: col.isPrimaryKey ? '#fefce8' : '#ffffff',
                          }}
                        >
                          <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
                            {col.isPrimaryKey ? (
                              <KeyRound size={15} color="#d97706" />
                            ) : (
                              <div style={{ width: '15px' }} />
                            )}
                            <span
                              style={{
                                fontFamily: 'monospace',
                                fontWeight: col.isPrimaryKey ? 800 : 700,
                                fontSize: '14px',
                                color: col.isPrimaryKey ? '#0f172a' : '#334155',
                              }}
                            >
                              {col.name}
                            </span>
                          </div>

                          <div style={{ display: 'flex', alignItems: 'center', gap: '6px', flexShrink: 0 }}>
                            <span
                              style={{
                                background: '#f1f5f9',
                                color: '#334155',
                                border: '1px solid #e2e8f0',
                                padding: '3px 8px',
                                borderRadius: '6px',
                                fontSize: '11px',
                                fontWeight: 700,
                                fontFamily: 'monospace',
                                whiteSpace: 'nowrap',
                                flexShrink: 0,
                              }}
                            >
                              {col.type}
                            </span>
                            {col.isPrimaryKey && (
                              <span
                                style={{
                                  background: '#fef3c7',
                                  color: '#92400e',
                                  border: '1px solid #fde68a',
                                  padding: '3px 8px',
                                  borderRadius: '6px',
                                  fontSize: '10.5px',
                                  fontWeight: 800,
                                  whiteSpace: 'nowrap',
                                  flexShrink: 0,
                                }}
                              >
                                PRIMARY KEY
                              </span>
                            )}
                            {col.isPartitionKey && (
                              <span
                                style={{
                                  background: '#f8fafc',
                                  color: '#64748b',
                                  border: '1px solid #e2e8f0',
                                  padding: '3px 8px',
                                  borderRadius: '6px',
                                  fontSize: '10.5px',
                                  fontWeight: 700,
                                  whiteSpace: 'nowrap',
                                  flexShrink: 0,
                                }}
                              >
                                PARTITION
                              </span>
                            )}
                            {col.isClusteringKey && (
                              <span
                                style={{
                                  background: '#f8fafc',
                                  color: '#64748b',
                                  border: '1px solid #e2e8f0',
                                  padding: '3px 8px',
                                  borderRadius: '6px',
                                  fontSize: '10.5px',
                                  fontWeight: 700,
                                  whiteSpace: 'nowrap',
                                  flexShrink: 0,
                                }}
                              >
                                CLUSTERING
                              </span>
                            )}
                          </div>
                        </div>
                      ))}
                    </div>

                    {/* Table Bottom Metadata Bar */}
                    <div
                      style={{
                        padding: '12px 24px',
                        background: '#f8fafc',
                        borderTop: '1px solid #f1f5f9',
                        display: 'flex',
                        alignItems: 'center',
                        justifyContent: 'space-between',
                        fontSize: '12px',
                        color: '#64748b',
                        fontWeight: 600,
                      }}
                    >
                      <span>
                        Target Keyspace: <strong style={{ color: '#0f172a' }}>{activeSchema.keyspace}</strong>
                      </span>
                    </div>
                  </div>
                ))}
              </div>
            </div>

            {schemaInitialized ? (
              <div style={{
                background: '#f0fdf4',
                border: '1px solid #bbf7d0',
                borderRadius: '14px',
                padding: '16px 20px',
                display: 'flex',
                alignItems: 'center',
                gap: '12px',
              }}>
                <CheckCircle2 size={24} color="#16a34a" />
                <div>
                  <div style={{ fontSize: '14px', fontWeight: 800, color: '#166534' }}>
                    Schema Successfully Deployed
                  </div>
                  <div style={{ fontSize: '12px', color: '#15803d' }}>
                    Keyspace <code>anteiku</code> and table <code>staff</code> are ready.
                  </div>
                </div>
              </div>
            ) : schemaError ? (
              <div style={{
                background: '#fef2f2',
                border: '1px solid #fecaca',
                borderRadius: '14px',
                padding: '16px 20px',
                display: 'flex',
                alignItems: 'center',
                gap: '12px',
              }}>
                <AlertCircle size={24} color="#dc2626" />
                <div>
                  <div style={{ fontSize: '14px', fontWeight: 800, color: '#991b1b' }}>
                    Deployment Error: {schemaError}
                  </div>
                  <div style={{ fontSize: '12px', color: '#b91c1c' }}>
                    Verify database availability before applying DDL operations.
                  </div>
                </div>
              </div>
            ) : null}

            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
              <button
                type="button"
                onClick={() => setStep(2)}
                style={{
                  padding: '14px 24px',
                  borderRadius: '100px',
                  border: '1px solid #cbd5e1',
                  background: '#ffffff',
                  color: '#475569',
                  fontWeight: 700,
                  fontSize: '14px',
                  cursor: 'pointer',
                  display: 'flex',
                  alignItems: 'center',
                  gap: '8px',
                }}
              >
                <ArrowLeft size={16} />
                <span>Back</span>
              </button>

              <div style={{ display: 'flex', gap: '14px', alignItems: 'center' }}>
                {!isStep3Completed && (
                  <span style={{ fontSize: '12px', color: '#64748b', fontWeight: 600 }}>
                    Deploy schema before proceeding
                  </span>
                )}
                {!schemaInitialized && (
                  <button
                    type="button"
                    onClick={handleCreateSchema}
                    disabled={initializingSchema}
                    style={{
                      padding: '16px 30px',
                      borderRadius: '100px',
                      border: 'none',
                      background: '#1c1c1e',
                      color: '#ffffff',
                      fontSize: '14px',
                      fontWeight: 800,
                      cursor: initializingSchema ? 'not-allowed' : 'pointer',
                      display: 'flex',
                      alignItems: 'center',
                      gap: '8px',
                    }}
                  >
                    <Layers size={16} color="#facc15" />
                    <span>{initializingSchema ? 'Deploying Schema...' : 'Apply DDL Schema'}</span>
                  </button>
                )}

                {status?.staffCount && status.staffCount > 0 ? (
                  <button
                    type="button"
                    disabled={!isStep3Completed}
                    onClick={() => {
                      if (isStep3Completed) {
                        router.push(isAuthenticated ? '/dashboard' : '/login');
                      }
                    }}
                    style={{
                      padding: '16px 36px',
                      borderRadius: '100px',
                      border: 'none',
                      background: isStep3Completed ? '#10b981' : '#e2e8f0',
                      color: isStep3Completed ? '#ffffff' : '#94a3b8',
                      fontSize: '15px',
                      fontWeight: 800,
                      cursor: isStep3Completed ? 'pointer' : 'not-allowed',
                      boxShadow: isStep3Completed ? '0 8px 24px -4px rgba(16, 185, 129, 0.4)' : 'none',
                      display: 'flex',
                      alignItems: 'center',
                      gap: '10px',
                      transition: 'all 0.2s',
                    }}
                  >
                    <span>{isStep3Completed ? 'Schema Synchronized — Return to App' : 'Deploy Schema to Continue'}</span>
                    <ArrowRight size={18} />
                  </button>
                ) : (
                  <button
                    type="button"
                    disabled={!isStep3Completed}
                    onClick={() => {
                      if (isStep3Completed) setStep(4);
                    }}
                    style={{
                      padding: '16px 36px',
                      borderRadius: '100px',
                      border: 'none',
                      background: isStep3Completed ? '#facc15' : '#e2e8f0',
                      color: isStep3Completed ? '#1c1c1e' : '#94a3b8',
                      fontSize: '15px',
                      fontWeight: 800,
                      cursor: isStep3Completed ? 'pointer' : 'not-allowed',
                      boxShadow: isStep3Completed ? '0 8px 24px -4px rgba(250, 204, 21, 0.5)' : 'none',
                      display: 'flex',
                      alignItems: 'center',
                      gap: '10px',
                      transition: 'all 0.2s',
                    }}
                  >
                    <span>Continue to Security Setup</span>
                    <ArrowRight size={18} />
                  </button>
                )}
              </div>
            </div>
          </div>
        )}

        {/* ================= STEP 4: SECURITY POLICIES ================= */}
        {step === 4 && (
          <div style={{
            background: '#ffffff',
            borderRadius: '24px',
            padding: '40px 48px',
            boxShadow: '0 4px 24px rgba(0,0,0,0.04)',
            border: '1px solid rgba(0,0,0,0.04)',
            display: 'flex',
            flexDirection: 'column',
            gap: '26px',
          }}>
            <div>
              <div style={{ display: 'flex', alignItems: 'center', gap: '8px', marginBottom: '6px' }}>
                <span style={{
                  background: '#fef3c7',
                  color: '#92400e',
                  fontSize: '11px',
                  fontWeight: 800,
                  padding: '4px 10px',
                  borderRadius: '100px',
                  letterSpacing: '0.4px',
                }}>STEP 4 • SECURITY POLICIES</span>
              </div>
              <h2 style={{ fontSize: '22px', fontWeight: 800, color: '#0f172a' }}>
                Security Governance & Brute-Force Protection
              </h2>
              <p style={{ fontSize: '13px', color: '#64748b', marginTop: '4px', lineHeight: 1.5 }}>
                Configure rate limiting rules and failed login auditing policies. These settings are persisted directly in ScyllaDB's <code>settings</code> table.
              </p>
            </div>

            {securityError && (
              <div style={{
                background: '#fef2f2',
                border: '1px solid #fecaca',
                color: '#dc2626',
                borderRadius: '14px',
                padding: '12px 18px',
                fontSize: '13px',
                fontWeight: 600,
                display: 'flex',
                alignItems: 'center',
                gap: '8px',
              }}>
                <AlertCircle size={18} />
                <span>{securityError}</span>
              </div>
            )}

            {/* Rate Limiting Card */}
            <div style={{
              background: '#f8fafc',
              border: '1px solid #e2e8f0',
              borderRadius: '18px',
              padding: '24px',
              display: 'flex',
              flexDirection: 'column',
              gap: '16px',
            }}>
              <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'flex-start', flexWrap: 'wrap', gap: '10px' }}>
                <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
                  <div style={{
                    width: '36px',
                    height: '36px',
                    borderRadius: '10px',
                    background: '#e0e7ff',
                    color: '#4338ca',
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'center',
                  }}>
                    <Clock size={20} />
                  </div>
                  <div>
                    <h3 style={{ fontSize: '15px', fontWeight: 800, color: '#0f172a', margin: 0 }}>
                      Rate Limiting For Login Attempts
                    </h3>
                    <p style={{ fontSize: '12px', color: '#64748b', margin: '2px 0 0 0' }}>
                      Mitigate automated credential guessing and brute-force attacks by limiting login attempts per IP.
                    </p>
                  </div>
                </div>

                <span style={{
                  fontSize: '11px',
                  fontWeight: 700,
                  color: '#475569',
                  background: '#ffffff',
                  border: '1px solid #cbd5e1',
                  borderRadius: '100px',
                  padding: '4px 10px',
                }}>
                  Target Table: settings
                </span>
              </div>

              {/* Preset selector pills */}
              <div style={{
                display: 'grid',
                gridTemplateColumns: 'repeat(auto-fit, minmax(210px, 1fr))',
                gap: '12px',
                marginTop: '4px',
              }}>
                {[
                  {
                    id: '1h-5' as const,
                    title: '1 Hour / 5 Attempts',
                    desc: 'Default recommended security policy',
                    badge: 'Default',
                    highlight: true,
                  },
                  {
                    id: '1h-10' as const,
                    title: '1 Hour / 10 Attempts',
                    desc: 'Moderate threshold for dynamic teams',
                    badge: 'Moderate',
                    highlight: false,
                  },
                  {
                    id: '10m-5' as const,
                    title: '10 Mins / 5 Attempts',
                    desc: 'Rapid lockout for strict security',
                    badge: 'Strict',
                    highlight: false,
                  },
                  {
                    id: 'custom' as const,
                    title: 'Custom Configuration',
                    desc: 'Set custom attempt limits & window',
                    badge: 'Custom',
                    highlight: false,
                  },
                ].map((item) => {
                  const isSelected = rateLimitPreset === item.id;
                  return (
                    <div
                      key={item.id}
                      onClick={() => handleSelectPreset(item.id)}
                      style={{
                        padding: '16px',
                        borderRadius: '14px',
                        background: isSelected ? '#ffffff' : '#f1f5f9',
                        border: isSelected ? '2px solid #facc15' : '1px solid #e2e8f0',
                        boxShadow: isSelected ? '0 4px 14px rgba(250, 204, 21, 0.25)' : 'none',
                        cursor: 'pointer',
                        transition: 'all 0.15s ease',
                        display: 'flex',
                        flexDirection: 'column',
                        gap: '6px',
                      }}
                    >
                      <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
                        <span style={{ fontSize: '13px', fontWeight: 800, color: '#0f172a' }}>{item.title}</span>
                        <span style={{
                          fontSize: '10px',
                          fontWeight: 800,
                          padding: '2px 6px',
                          borderRadius: '6px',
                          background: item.highlight ? '#fef3c7' : '#e2e8f0',
                          color: item.highlight ? '#92400e' : '#475569',
                        }}>
                          {item.badge}
                        </span>
                      </div>
                      <span style={{ fontSize: '11.5px', color: '#64748b' }}>{item.desc}</span>
                    </div>
                  );
                })}
              </div>

              {/* Custom Input Controls */}
              <div style={{
                display: 'grid',
                gridTemplateColumns: '1fr 1fr',
                gap: '16px',
                marginTop: '6px',
                background: '#ffffff',
                padding: '16px 20px',
                borderRadius: '14px',
                border: '1px solid #e2e8f0',
              }}>
                <div style={{ display: 'flex', flexDirection: 'column', gap: '6px' }}>
                  <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155' }}>
                    Max Failed Attempts
                  </label>
                  <input
                    type="number"
                    min="1"
                    max="100"
                    value={maxAttempts}
                    onChange={(e) => {
                      setRateLimitPreset('custom');
                      setMaxAttempts(Math.max(1, parseInt(e.target.value) || 1));
                    }}
                    style={{
                      padding: '10px 14px',
                      borderRadius: '10px',
                      border: '1px solid #cbd5e1',
                      fontSize: '13.5px',
                      fontWeight: 700,
                      color: '#0f172a',
                      outline: 'none',
                    }}
                  />
                  <span style={{ fontSize: '11px', color: '#94a3b8' }}>
                    Threshold before client receives 429 Too Many Requests
                  </span>
                </div>

                <div style={{ display: 'flex', flexDirection: 'column', gap: '6px' }}>
                  <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155' }}>
                    Rate Limit Window (Minutes)
                  </label>
                  <input
                    type="number"
                    min="1"
                    max="1440"
                    value={windowMinutes}
                    onChange={(e) => {
                      setRateLimitPreset('custom');
                      setWindowMinutes(Math.max(1, parseInt(e.target.value) || 1));
                    }}
                    style={{
                      padding: '10px 14px',
                      borderRadius: '10px',
                      border: '1px solid #cbd5e1',
                      fontSize: '13.5px',
                      fontWeight: 700,
                      color: '#0f172a',
                      outline: 'none',
                    }}
                  />
                  <span style={{ fontSize: '11px', color: '#94a3b8' }}>
                    Duration before failed attempt counter resets
                  </span>
                </div>
              </div>

              {/* Summary pill */}
              <div style={{
                display: 'flex',
                alignItems: 'center',
                gap: '8px',
                fontSize: '12px',
                color: '#475569',
                fontWeight: 600,
                background: '#f1f5f9',
                padding: '8px 14px',
                borderRadius: '8px',
              }}>
                <ShieldCheck size={16} color="#059669" />
                <span>
                  Active Policy: <strong>{maxAttempts} failed attempts</strong> allowed per <strong>{windowMinutes} minutes</strong> window.
                </span>
              </div>
            </div>

            {/* Failed Attempts Logging Card */}
            <div style={{
              background: '#f8fafc',
              border: '1px solid #e2e8f0',
              borderRadius: '18px',
              padding: '24px',
              display: 'flex',
              flexDirection: 'column',
              gap: '14px',
            }}>
              <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
                <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
                  <div style={{
                    width: '36px',
                    height: '36px',
                    borderRadius: '10px',
                    background: '#fef3c7',
                    color: '#b45309',
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'center',
                  }}>
                    <FileText size={20} />
                  </div>
                  <div>
                    <h3 style={{ fontSize: '15px', fontWeight: 800, color: '#0f172a', margin: 0 }}>
                      Audit Logging for Failed Login Attempts
                    </h3>
                    <p style={{ fontSize: '12px', color: '#64748b', margin: '2px 0 0 0' }}>
                      Automatically write all rejected login attempts with remote IP, username, and timestamp to server audit logs.
                    </p>
                  </div>
                </div>

                {/* Toggle Switch */}
                <label style={{
                  position: 'relative',
                  display: 'inline-block',
                  width: '52px',
                  height: '28px',
                  cursor: 'pointer',
                  flexShrink: 0,
                }}>
                  <input
                    type="checkbox"
                    checked={enableLogs}
                    onChange={(e) => setEnableLogs(e.target.checked)}
                    style={{ opacity: 0, width: 0, height: 0 }}
                  />
                  <span style={{
                    position: 'absolute',
                    top: 0,
                    left: 0,
                    right: 0,
                    bottom: 0,
                    backgroundColor: enableLogs ? '#22c55e' : '#cbd5e1',
                    borderRadius: '28px',
                    transition: '0.2s',
                  }}>
                    <span style={{
                      position: 'absolute',
                      height: '20px',
                      width: '20px',
                      left: enableLogs ? '28px' : '4px',
                      bottom: '4px',
                      backgroundColor: 'white',
                      borderRadius: '50%',
                      transition: '0.2s',
                      boxShadow: '0 2px 4px rgba(0,0,0,0.2)',
                    }} />
                  </span>
                </label>
              </div>

              <div style={{
                fontSize: '12px',
                color: enableLogs ? '#15803d' : '#64748b',
                background: enableLogs ? '#f0fdf4' : '#ffffff',
                border: enableLogs ? '1px solid #bbf7d0' : '1px solid #e2e8f0',
                padding: '10px 14px',
                borderRadius: '10px',
                fontWeight: 600,
                display: 'flex',
                alignItems: 'center',
                gap: '8px',
              }}>
                {enableLogs ? (
                  <>
                    <CheckCircle2 size={16} color="#16a34a" />
                    <span>Failed attempt auditing is <strong>ENABLED</strong>: Rejected attempts are recorded to security logs.</span>
                  </>
                ) : (
                  <>
                    <AlertCircle size={16} color="#94a3b8" />
                    <span>Failed attempt auditing is <strong>DISABLED</strong>: Failed logins will not be logged.</span>
                  </>
                )}
              </div>
            </div>


            {/* Actions */}
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginTop: '8px' }}>
              <button
                type="button"
                onClick={() => setStep(3)}
                style={{
                  padding: '14px 24px',
                  borderRadius: '100px',
                  border: '1px solid #cbd5e1',
                  background: '#ffffff',
                  color: '#475569',
                  fontWeight: 700,
                  fontSize: '14px',
                  cursor: 'pointer',
                  display: 'flex',
                  alignItems: 'center',
                  gap: '8px',
                }}
              >
                <ArrowLeft size={16} />
                <span>Back</span>
              </button>

              <button
                type="button"
                onClick={handleSaveSecuritySettings}
                disabled={savingSecurity}
                style={{
                  padding: '16px 36px',
                  borderRadius: '100px',
                  border: 'none',
                  background: '#facc15',
                  color: '#1c1c1e',
                  fontSize: '15px',
                  fontWeight: 800,
                  cursor: savingSecurity ? 'not-allowed' : 'pointer',
                  boxShadow: '0 8px 24px -4px rgba(250, 204, 21, 0.5)',
                  display: 'flex',
                  alignItems: 'center',
                  gap: '10px',
                  transition: 'all 0.2s',
                  opacity: savingSecurity ? 0.7 : 1,
                }}
              >
                <span>{savingSecurity ? 'Saving Settings...' : 'Continue to Admin Setup'}</span>
                <ArrowRight size={18} />
              </button>
            </div>
          </div>
        )}

        {/* ================= STEP 5: ADMIN CREDENTIALS ================= */}
        {step === 5 && (
          <div style={{
            background: '#ffffff',
            borderRadius: '24px',
            padding: '40px 48px',
            boxShadow: '0 4px 24px rgba(0,0,0,0.04)',
            border: '1px solid rgba(0,0,0,0.04)',
            display: 'flex',
            flexDirection: 'column',
            gap: '24px',
          }}>
            <div>
              <div style={{ display: 'flex', alignItems: 'center', gap: '8px', marginBottom: '6px' }}>
                <span style={{
                  background: '#fef3c7',
                  color: '#92400e',
                  fontSize: '11px',
                  fontWeight: 800,
                  padding: '4px 10px',
                  borderRadius: '100px',
                }}>STEP 5</span>
              </div>
              <h2 style={{ fontSize: '22px', fontWeight: 800, color: '#0f172a' }}>
                Master Administrator Provisioning
              </h2>
              <p style={{ fontSize: '13px', color: '#64748b', marginTop: '4px' }}>
                Configure the primary identity. The password will be secured using <strong>Argon2id</strong> hashing.
              </p>
            </div>

            <form onSubmit={handleSubmitAdmin} style={{ display: 'flex', flexDirection: 'column', gap: '20px' }}>
              {errorMsg && (
                <div style={{
                  background: '#fef2f2',
                  border: '1px solid #fecaca',
                  color: '#dc2626',
                  borderRadius: '14px',
                  padding: '12px 18px',
                  fontSize: '13px',
                  fontWeight: 600,
                  display: 'flex',
                  alignItems: 'center',
                  gap: '8px',
                }}>
                  <AlertCircle size={18} />
                  <span>{errorMsg}</span>
                </div>
              )}

              {successMsg && (
                <div style={{
                  background: '#f0fdf4',
                  border: '1px solid #bbf7d0',
                  color: '#16a34a',
                  borderRadius: '14px',
                  padding: '12px 18px',
                  fontSize: '13px',
                  fontWeight: 600,
                  display: 'flex',
                  alignItems: 'center',
                  gap: '8px',
                }}>
                  <Check size={18} />
                  <span>{successMsg}</span>
                </div>
              )}

              <div style={{ display: 'grid', gridTemplateColumns: '1fr 1fr', gap: '18px' }}>
                {/* Username */}
                <div style={{ display: 'flex', flexDirection: 'column', gap: '6px' }}>
                  <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155' }}>
                    Username <span style={{ color: '#ef4444' }}>*</span>
                  </label>
                  <div style={{ position: 'relative', display: 'flex', alignItems: 'center' }}>
                    <User size={16} color="#94a3b8" style={{ position: 'absolute', left: '16px' }} />
                    <input
                      type="text"
                      value={username}
                      onChange={(e) => setUsername(e.target.value)}
                      required
                      placeholder="e.g. administrator"
                      style={{
                        width: '100%',
                        padding: '12px 16px 12px 42px',
                        borderRadius: '100px',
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

                {/* Email */}
                <div style={{ display: 'flex', flexDirection: 'column', gap: '6px' }}>
                  <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155' }}>
                    Email Address
                  </label>
                  <div style={{ position: 'relative', display: 'flex', alignItems: 'center' }}>
                    <Mail size={16} color="#94a3b8" style={{ position: 'absolute', left: '16px' }} />
                    <input
                      type="email"
                      value={email}
                      onChange={(e) => setEmail(e.target.value)}
                      placeholder="admin@anteiku.game"
                      style={{
                        width: '100%',
                        padding: '12px 16px 12px 42px',
                        borderRadius: '100px',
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

                {/* Password */}
                <div style={{ display: 'flex', flexDirection: 'column', gap: '6px' }}>
                  <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155' }}>
                    Password (Argon2id) <span style={{ color: '#ef4444' }}>*</span>
                  </label>
                  <div style={{ position: 'relative', display: 'flex', alignItems: 'center' }}>
                    <Lock size={16} color="#94a3b8" style={{ position: 'absolute', left: '16px' }} />
                    <input
                      type="password"
                      value={password}
                      onChange={(e) => setPassword(e.target.value)}
                      required
                      placeholder="••••••••"
                      style={{
                        width: '100%',
                        padding: '12px 16px 12px 42px',
                        borderRadius: '100px',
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

                {/* Confirm Password */}
                <div style={{ display: 'flex', flexDirection: 'column', gap: '6px' }}>
                  <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155' }}>
                    Confirm Password <span style={{ color: '#ef4444' }}>*</span>
                  </label>
                  <div style={{ position: 'relative', display: 'flex', alignItems: 'center' }}>
                    <Lock size={16} color="#94a3b8" style={{ position: 'absolute', left: '16px' }} />
                    <input
                      type="password"
                      value={confirmPassword}
                      onChange={(e) => setConfirmPassword(e.target.value)}
                      required
                      placeholder="••••••••"
                      style={{
                        width: '100%',
                        padding: '12px 16px 12px 42px',
                        borderRadius: '100px',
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

                {/* Password Strength Meter & Complexity Guard */}
                {password && (
                  <div style={{
                    gridColumn: '1 / -1',
                    background: '#f8fafc',
                    border: '1px solid #e2e8f0',
                    borderRadius: '14px',
                    padding: '16px 18px',
                    display: 'flex',
                    flexDirection: 'column',
                    gap: '12px',
                  }}>
                    <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
                      <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
                        <Shield size={16} color={passwordValidation.color} />
                        <span style={{ fontSize: '12.5px', fontWeight: 800, color: '#1e293b' }}>
                          Password Security Analysis:
                        </span>
                        <span style={{
                          fontSize: '12px',
                          fontWeight: 800,
                          color: passwordValidation.color,
                        }}>
                          {passwordValidation.label}
                        </span>
                      </div>

                      <span style={{
                        fontSize: '11px',
                        fontWeight: 700,
                        padding: '3px 8px',
                        borderRadius: '6px',
                        background: passwordValidation.isValid ? '#dcfce7' : '#fee2e2',
                        color: passwordValidation.isValid ? '#15803d' : '#b91c1c',
                      }}>
                        {passwordValidation.isValid ? 'Sufficient Complexity' : 'Complexity Insufficient'}
                      </span>
                    </div>

                    {/* Progress Bar Gauge */}
                    <div style={{
                      display: 'grid',
                      gridTemplateColumns: 'repeat(4, 1fr)',
                      gap: '6px',
                      width: '100%',
                    }}>
                      {[1, 2, 3, 4].map((barIndex) => {
                        const filled = passwordValidation.score >= barIndex;
                        return (
                          <div
                            key={barIndex}
                            style={{
                              height: '6px',
                              borderRadius: '4px',
                              background: filled ? passwordValidation.color : '#e2e8f0',
                              transition: 'all 0.25s ease',
                            }}
                          />
                        );
                      })}
                    </div>

                    {/* Requirement Checklist */}
                    <div style={{
                      display: 'grid',
                      gridTemplateColumns: 'repeat(auto-fit, minmax(180px, 1fr))',
                      gap: '8px',
                      fontSize: '11.5px',
                      fontWeight: 600,
                      marginTop: '2px',
                    }}>
                      <div style={{
                        display: 'flex',
                        alignItems: 'center',
                        gap: '6px',
                        color: passwordValidation.hasMinLength ? '#16a34a' : '#94a3b8',
                      }}>
                        {passwordValidation.hasMinLength ? <Check size={14} /> : <XCircle size={14} />}
                        <span>At least 8 characters</span>
                      </div>

                      <div style={{
                        display: 'flex',
                        alignItems: 'center',
                        gap: '6px',
                        color: passwordValidation.hasUpper ? '#16a34a' : '#94a3b8',
                      }}>
                        {passwordValidation.hasUpper ? <Check size={14} /> : <XCircle size={14} />}
                        <span>Uppercase letter (A-Z)</span>
                      </div>

                      <div style={{
                        display: 'flex',
                        alignItems: 'center',
                        gap: '6px',
                        color: passwordValidation.hasLower ? '#16a34a' : '#94a3b8',
                      }}>
                        {passwordValidation.hasLower ? <Check size={14} /> : <XCircle size={14} />}
                        <span>Lowercase letter (a-z)</span>
                      </div>

                      <div style={{
                        display: 'flex',
                        alignItems: 'center',
                        gap: '6px',
                        color: passwordValidation.hasNumber ? '#16a34a' : '#94a3b8',
                      }}>
                        {passwordValidation.hasNumber ? <Check size={14} /> : <XCircle size={14} />}
                        <span>Number (0-9)</span>
                      </div>

                      <div style={{
                        display: 'flex',
                        alignItems: 'center',
                        gap: '6px',
                        color: passwordValidation.hasSpecial ? '#16a34a' : '#94a3b8',
                      }}>
                        {passwordValidation.hasSpecial ? <Check size={14} /> : <XCircle size={14} />}
                        <span>Special character (!@#$...)</span>
                      </div>
                    </div>

                    {/* Weak Password Warning Banner */}
                    {!passwordValidation.isValid && (
                      <div style={{
                        background: '#fef2f2',
                        border: '1px solid #fee2e2',
                        borderRadius: '8px',
                        padding: '8px 12px',
                        display: 'flex',
                        alignItems: 'center',
                        gap: '8px',
                        fontSize: '12px',
                        color: '#b91c1c',
                        fontWeight: 600,
                      }}>
                        <AlertCircle size={15} />
                        <span>Weak password: Admin account creation is blocked until all security complexity rules are satisfied.</span>
                      </div>
                    )}
                  </div>
                )}
              </div>

              {/* Avatar Selector */}
              {status?.avatars && status.avatars.length > 0 && (
                <div style={{ display: 'flex', flexDirection: 'column', gap: '10px', marginTop: '6px' }}>
                  <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155' }}>
                    Select Profile Avatar (/pp/)
                  </label>
                  <div style={{ display: 'flex', gap: '14px', alignItems: 'center' }}>
                    {status.avatars.map((av) => {
                      const isSelected = selectedAvatar === av;
                      return (
                        <div
                          key={av}
                          onClick={() => setSelectedAvatar(av)}
                          style={{
                            width: '56px',
                            height: '56px',
                            borderRadius: '18px',
                            backgroundImage: `url(${getAvatarUrl(av)})`,
                            backgroundSize: 'cover',
                            backgroundPosition: 'center',
                            cursor: 'pointer',
                            border: isSelected ? '3px solid #facc15' : '2px solid #e2e8f0',
                            boxShadow: isSelected ? '0 0 0 3px rgba(250, 204, 21, 0.4)' : 'none',
                            transform: isSelected ? 'scale(1.06)' : 'scale(1)',
                            transition: 'all 0.15s ease',
                            display: 'flex',
                            alignItems: 'flex-end',
                            justifyContent: 'flex-end',
                            padding: '4px',
                          }}
                        >
                          {isSelected && (
                            <div style={{
                              background: '#facc15',
                              borderRadius: '50%',
                              width: '18px',
                              height: '18px',
                              display: 'flex',
                              alignItems: 'center',
                              justifyContent: 'center',
                              boxShadow: '0 2px 4px rgba(0,0,0,0.2)',
                            }}>
                              <Check size={12} color="#0f172a" />
                            </div>
                          )}
                        </div>
                      );
                    })}
                  </div>
                </div>
              )}

              {/* Actions */}
              <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginTop: '12px' }}>
                <button
                  type="button"
                  onClick={() => setStep(4)}
                  style={{
                    padding: '14px 24px',
                    borderRadius: '100px',
                    border: '1px solid #cbd5e1',
                    background: '#ffffff',
                    color: '#475569',
                    fontWeight: 700,
                    fontSize: '14px',
                    cursor: 'pointer',
                    display: 'flex',
                    alignItems: 'center',
                    gap: '8px',
                  }}
                >
                  <ArrowLeft size={16} />
                  <span>Back</span>
                </button>

                <button
                  type="submit"
                  disabled={submitting || !passwordValidation.isValid}
                  style={{
                    padding: '16px 38px',
                    borderRadius: '100px',
                    border: 'none',
                    background: (!passwordValidation.isValid || submitting) ? '#e2e8f0' : '#facc15',
                    color: (!passwordValidation.isValid || submitting) ? '#94a3b8' : '#1c1c1e',
                    fontSize: '15px',
                    fontWeight: 800,
                    cursor: (!passwordValidation.isValid || submitting) ? 'not-allowed' : 'pointer',
                    boxShadow: (!passwordValidation.isValid || submitting) ? 'none' : '0 8px 24px -4px rgba(250, 204, 21, 0.5)',
                    display: 'flex',
                    alignItems: 'center',
                    gap: '10px',
                    opacity: submitting ? 0.7 : 1,
                    transition: 'all 0.2s',
                  }}
                  title={!passwordValidation.isValid ? 'Password must satisfy all security requirements' : undefined}
                >
                  <span>{submitting ? 'Provisioning Account...' : 'Complete Configuration'}</span>
                  <ArrowRight size={18} />
                </button>
              </div>
            </form>
          </div>
        )}

      </div>
    </div>
  );
}
