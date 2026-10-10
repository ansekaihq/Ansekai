'use client';

import Link from 'next/link';
import { usePathname } from 'next/navigation';
import { useAuth } from '@/context/AuthContext';
import { Settings, Bell, User as UserIcon, LogOut } from 'lucide-react';

export default function Navbar() {
  const pathname = usePathname();
  const { user, logout } = useAuth();

  return (
    <nav className="navbar">
      <div className="brand-logo">
        <span>Anteiku</span>
      </div>

      <div className="nav-links">
        <Link 
          href="/dashboard" 
          className={`nav-item ${pathname === '/dashboard' ? 'active' : ''}`}
        >
          Dashboard
        </Link>
        <Link 
          href="/plugins" 
          className={`nav-item ${pathname === '/plugins' ? 'active' : ''}`}
        >
          Plugins
        </Link>
        <span className="nav-item">Players</span>
        <span className="nav-item">Servers</span>
        <span className="nav-item">Economy</span>
        <span className="nav-item">Reports</span>
      </div>

      <div className="nav-actions">
        {user?.pp ? (
          <Link 
            href="/settings"
            title={user.username || user.name}
            style={{ 
              width: '36px', 
              height: '36px', 
              borderRadius: '10px', 
              backgroundImage: `url(${user.pp})`, 
              backgroundSize: 'cover',
              backgroundPosition: 'center',
              border: '1.5px solid rgba(255, 255, 255, 0.8)',
              boxShadow: '0 2px 8px rgba(0, 0, 0, 0.08)',
              display: 'inline-block',
              flexShrink: 0,
              cursor: 'pointer',
              transition: 'transform 0.15s ease',
            }} 
          />
        ) : (
          <button className="icon-btn" title="User Profile" style={{ borderRadius: '10px' }}>
            <UserIcon size={18} />
          </button>
        )}
        <Link
          href="/settings"
          className={`icon-btn ${pathname === '/settings' ? 'active' : ''}`}
          title="Settings"
          style={{ textDecoration: 'none' }}
        >
          <Settings size={18} />
        </Link>
        <button className="icon-btn" title="Notifications">
          <Bell size={18} />
        </button>
        <button className="icon-btn" onClick={logout} title="Sign Out">
          <LogOut size={18} color="#ef4444" />
        </button>
      </div>
    </nav>
  );
}
