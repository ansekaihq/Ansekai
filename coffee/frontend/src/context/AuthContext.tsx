'use client';

import { createContext, useContext, useState, useEffect, ReactNode } from 'react';
import { useRouter, usePathname } from 'next/navigation';
import NProgress from 'nprogress';

export interface UserSession {
  name: string;
  username?: string;
  email: string;
  pp?: string;
}

interface AuthContextType {
  isAuthenticated: boolean;
  isLoading: boolean;
  needsInstall: boolean;
  user: UserSession | null;
  login: (username: string, password: string) => Promise<boolean>;
  logout: () => void;
  checkInstallStatus: () => Promise<boolean>;
  completeInstall: (user: UserSession) => void;
  resetToInstall: () => void;
}

const AuthContext = createContext<AuthContextType | undefined>(undefined);

export function AuthProvider({ children }: { children: ReactNode }) {
  const [isAuthenticated, setIsAuthenticated] = useState<boolean>(false);
  const [isLoading, setIsLoading] = useState<boolean>(true);
  const [needsInstall, setNeedsInstall] = useState<boolean>(false);
  const [user, setUser] = useState<UserSession | null>(null);
  const router = useRouter();
  const pathname = usePathname();

  const apiUrl = process.env.NEXT_PUBLIC_API_URL || 'http://localhost:4000';

  const checkInstallStatus = async (): Promise<boolean> => {
    try {
      const res = await fetch(`${apiUrl}/api/install/status`);
      if (res.ok) {
        const data = await res.json();
        const required = Boolean(data.needsInstall);
        setNeedsInstall(required);
        return required;
      }
    } catch (err) {
      console.warn('Install status check warning:', err);
    }
    return false;
  };

  useEffect(() => {
    // Check local storage for session on mount
    const session = localStorage.getItem('anteiku_session');
    if (session) {
      try {
        const parsed = JSON.parse(session);
        setIsAuthenticated(true);
        setUser(parsed);
      } catch (e) {
        localStorage.removeItem('anteiku_session');
      }
    }

    // Check if the system requires installation
    checkInstallStatus().finally(() => {
      setIsLoading(false);
    });
  }, []);

  useEffect(() => {
    NProgress.done();
    return () => {
      NProgress.start();
    };
  }, [pathname]);

  const login = async (username: string, password: string): Promise<boolean> => {
    try {
      const res = await fetch(`${apiUrl}/api/login`, {
        method: 'POST',
        headers: {
          'Content-Type': 'application/json',
        },
        body: JSON.stringify({ username, password }),
      });

      if (!res.ok) {
        return false;
      }

      const data = await res.json();
      if (data.success) {
        const userObj: UserSession = data.user || {
          name: username,
          username,
          email: `${username}@anteiku.game`,
          pp: '/pp/1791626085933.webp',
        };
        localStorage.setItem('anteiku_session', JSON.stringify(userObj));
        setIsAuthenticated(true);
        setUser(userObj);
        router.push('/dashboard');
        return true;
      }
      return false;
    } catch (err) {
      console.error('Login error:', err);
      return false;
    }
  };

  const completeInstall = (userObj: UserSession) => {
    localStorage.setItem('anteiku_session', JSON.stringify(userObj));
    setIsAuthenticated(true);
    setUser(userObj);
    setNeedsInstall(false);
    router.push('/dashboard');
  };

  const resetToInstall = () => {
    localStorage.removeItem('anteiku_session');
    setIsAuthenticated(false);
    setUser(null);
    setNeedsInstall(true);
    router.push('/install');
  };

  const logout = () => {
    localStorage.removeItem('anteiku_session');
    setIsAuthenticated(false);
    setUser(null);
    router.push('/login');
  };

  return (
    <AuthContext.Provider
      value={{
        isAuthenticated,
        isLoading,
        needsInstall,
        user,
        login,
        logout,
        checkInstallStatus,
        completeInstall,
        resetToInstall,
      }}
    >
      {children}
    </AuthContext.Provider>
  );
}

export function useAuth() {
  const context = useContext(AuthContext);
  if (!context) {
    throw new Error('useAuth must be used within an AuthProvider');
  }
  return context;
}
