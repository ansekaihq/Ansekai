'use client';

import { AuthProvider, useAuth } from '@/context/AuthContext';
import Navbar from '@/components/Navbar';
import { usePathname, useRouter } from 'next/navigation';
import { useEffect } from 'react';
import { Loader2 } from 'lucide-react';
import './globals.css';

function AppLayoutContent({ children }: { children: React.ReactNode }) {
  const pathname = usePathname();
  const router = useRouter();
  const { isAuthenticated, isLoading, needsInstall } = useAuth();

  useEffect(() => {
    if (!isLoading) {
      if (needsInstall && pathname !== '/install') {
        router.push('/install');
      } else if (!needsInstall && pathname === '/install') {
        router.push(isAuthenticated ? '/dashboard' : '/login');
      } else if (!needsInstall) {
        if (!isAuthenticated && pathname !== '/login') {
          router.push('/login');
        } else if (isAuthenticated && pathname === '/login') {
          router.push('/dashboard');
        }
      }
    }
  }, [isAuthenticated, isLoading, needsInstall, pathname, router]);

  const isStandalonePage = pathname === '/login' || pathname === '/install';

  if (isLoading) {
    return (
      <div className="app-outer-wrapper">
        <div
          className="app-container"
          style={{
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
            minHeight: '100vh',
          }}
        >
          <div
            style={{
              display: 'flex',
              flexDirection: 'column',
              alignItems: 'center',
              padding: '36px 44px',
              background: 'rgba(255, 255, 255, 0.72)',
              backdropFilter: 'blur(20px)',
              WebkitBackdropFilter: 'blur(20px)',
              borderRadius: '28px',
              border: '1px solid rgba(255, 255, 255, 0.85)',
              boxShadow: '0 25px 50px -12px rgba(15, 23, 42, 0.08), 0 0 0 1px rgba(255, 255, 255, 0.5)',
              gap: '18px',
              minWidth: '320px',
              textAlign: 'center',
            }}
          >
            {/* Spinner and Status Indicator */}
            <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
              <Loader2 size={16} className="spin-anim" style={{ color: '#0f172a' }} />
              <span
                style={{
                  fontSize: '13.5px',
                  fontWeight: 600,
                  color: '#1e293b',
                  letterSpacing: '-0.2px',
                }}
              >
                Initializing Environment
              </span>
            </div>

            {/* Shimmer Progress Track */}
            <div
              style={{
                width: '180px',
                height: '3px',
                background: 'rgba(15, 23, 42, 0.08)',
                borderRadius: '999px',
                overflow: 'hidden',
                position: 'relative',
              }}
            >
              <div
                className="progress-shimmer"
                style={{
                  position: 'absolute',
                  top: 0,
                  left: 0,
                  width: '100%',
                  height: '100%',
                  background:
                    'linear-gradient(90deg, transparent 0%, #0f172a 50%, transparent 100%)',
                  borderRadius: '999px',
                }}
              />
            </div>

            <div
              style={{
                fontSize: '11px',
                fontWeight: 500,
                color: '#64748b',
                letterSpacing: '0.2px',
              }}
            >
              Verifying system configuration & services
            </div>
          </div>
        </div>
      </div>
    );
  }

  return (
    <div className="app-outer-wrapper">
      <div className="app-container">
        {!isStandalonePage && <Navbar />}
        <main style={{ flex: 1, display: 'flex', flexDirection: 'column' }}>{children}</main>
      </div>
    </div>
  );
}

export default function RootLayout({
  children,
}: {
  children: React.ReactNode;
}) {
  return (
    <html lang="en">
      <head>
        <title>Anteiku - Management Dashboard</title>
        <meta name="description" content="Anteiku Game Backend & Plugins Management Dashboard" />
        <meta name="robots" content="noindex, nofollow, noarchive, nosnippet, noimageindex, nocache, notranslate" />
        <meta name="googlebot" content="noindex, nofollow, noarchive, nosnippet, noimageindex" />
        <meta name="bingbot" content="noindex, nofollow, noarchive, nosnippet" />
        <meta name="slurp" content="noindex, nofollow" />
        <meta name="referrer" content="no-referrer" />
      </head>
      <body>
        <AuthProvider>
          <AppLayoutContent>{children}</AppLayoutContent>
        </AuthProvider>
      </body>
    </html>
  );
}
