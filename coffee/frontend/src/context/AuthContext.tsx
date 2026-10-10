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
  token: string | null;
  login: (username: string, password: string) => Promise<boolean>;
  logout: () => void;
  checkInstallStatus: () => Promise<boolean>;
  refreshUser: () => Promise<UserSession | null>;
  completeInstall: (user: UserSession, token?: string) => void;
  resetToInstall: () => void;
}

const AuthContext = createContext<AuthContextType | undefined>(undefined);

export function AuthProvider({ children }: { children: ReactNode }) {
  const [isAuthenticated, setIsAuthenticated] = useState<boolean>(false);
  const [isLoading, setIsLoading] = useState<boolean>(true);
  const [needsInstall, setNeedsInstall] = useState<boolean>(false);
  const [user, setUser] = useState<UserSession | null>(null);
  const [token, setToken] = useState<string | null>(null);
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

  /**
   * Verify session with JWT and fetch fresh user details directly from database
   */
  const verifySessionWithToken = async (authToken: string): Promise<UserSession | null> => {
    try {
      const res = await fetch(`${apiUrl}/api/auth/me`, {
        headers: {
          Authorization: `Bearer ${authToken}`,
        },
      });

      if (!res.ok) {
        if (res.status === 428) {
          setNeedsInstall(true);
        }
        return null;
      }

      const data = await res.json();
      if (data.needsInstall) {
        setNeedsInstall(true);
        return null;
      }

      if (data.success && data.user) {
        return data.user;
      }
      return null;
    } catch (err) {
      console.warn('Session verification network error:', err);
      return null;
    }
  };

  useEffect(() => {
    const initializeAuth = async () => {
      // Clean legacy unverified session data
      localStorage.removeItem('anteiku_session');

      // Check if system requires initial setup
      const isInstallNeeded = await checkInstallStatus();

      // Check for JWT token
      const savedToken = localStorage.getItem('anteiku_token');
      if (savedToken && !isInstallNeeded) {
        // ALWAYS fetch fresh user details from database ("her seferinde db'den al verileri")
        const freshUser = await verifySessionWithToken(savedToken);
        if (freshUser) {
          setToken(savedToken);
          setUser(freshUser);
          setIsAuthenticated(true);
        } else {
          // Token expired or invalid, or user removed from DB
          localStorage.removeItem('anteiku_token');
          setToken(null);
          setUser(null);
          setIsAuthenticated(false);
        }
      } else {
        setToken(null);
        setUser(null);
        setIsAuthenticated(false);
      }

      setIsLoading(false);
    };

    initializeAuth();
  }, []);

  useEffect(() => {
    if (pathname !== '/install') {
      checkInstallStatus();
    }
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
        const data = await res.json().catch(() => ({}));
        if (data.needsInstall || res.status === 428) {
          setNeedsInstall(true);
        }
        return false;
      }

      const data = await res.json();
      if (data.success && data.token) {
        const receivedToken = data.token;
        localStorage.setItem('anteiku_token', receivedToken);
        localStorage.removeItem('anteiku_session');
        setToken(receivedToken);

        const userObj: UserSession = data.user || {
          name: username,
          username,
          email: `${username}@anteiku.game`,
          pp: '/pp/1791626085933.webp',
        };
        setUser(userObj);
        setIsAuthenticated(true);
        router.push('/dashboard');
        return true;
      }
      return false;
    } catch (err) {
      console.error('Login error:', err);
      return false;
    }
  };

  const refreshUser = async (): Promise<UserSession | null> => {
    const currentToken = token || localStorage.getItem('anteiku_token');
    if (!currentToken) return null;
    const freshUser = await verifySessionWithToken(currentToken);
    if (freshUser) {
      setUser(freshUser);
      setIsAuthenticated(true);
      return freshUser;
    } else {
      logout();
      return null;
    }
  };

  const completeInstall = (userObj: UserSession, initialToken?: string) => {
    if (initialToken) {
      localStorage.setItem('anteiku_token', initialToken);
      setToken(initialToken);
    }
    localStorage.removeItem('anteiku_session');
    setIsAuthenticated(true);
    setUser(userObj);
    setNeedsInstall(false);
    router.push('/dashboard');
  };

  const resetToInstall = () => {
    localStorage.removeItem('anteiku_token');
    localStorage.removeItem('anteiku_session');
    setToken(null);
    setIsAuthenticated(false);
    setUser(null);
    setNeedsInstall(true);
    router.push('/install');
  };

  const logout = () => {
    localStorage.removeItem('anteiku_token');
    localStorage.removeItem('anteiku_session');
    setToken(null);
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
        token,
        login,
        logout,
        checkInstallStatus,
        refreshUser,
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
