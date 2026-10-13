'use client';

import Link from 'next/link';
import { usePathname } from 'next/navigation';
import { useState, useRef, useEffect } from 'react';
import { useAuth } from '@/context/AuthContext';
import { getAvatarUrl } from '@/lib/avatar';
import { Settings, Bell, User as UserIcon, LogOut, ChevronDown } from 'lucide-react';

export default function Navbar() {
  const pathname = usePathname();
  const { user, logout } = useAuth();
  const [isMenuOpen, setIsMenuOpen] = useState(false);
  const menuRef = useRef<HTMLDivElement>(null);

  // Close dropdown on outside click
  useEffect(() => {
    const handleOutsideClick = (event: MouseEvent) => {
      if (menuRef.current && !menuRef.current.contains(event.target as Node)) {
        setIsMenuOpen(false);
      }
    };

    if (isMenuOpen) {
      document.addEventListener('mousedown', handleOutsideClick);
    }
    return () => {
      document.removeEventListener('mousedown', handleOutsideClick);
    };
  }, [isMenuOpen]);

  // Close dropdown when pathname changes
  useEffect(() => {
    setIsMenuOpen(false);
  }, [pathname]);

  const avatarUrl = getAvatarUrl(user?.pp);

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
          href="/database" 
          className={`nav-item ${pathname === '/database' ? 'active' : ''}`}
        >
          Database
        </Link>
        <Link 
          href="/plugins" 
          className={`nav-item ${pathname === '/plugins' ? 'active' : ''}`}
        >
          Plugins
        </Link>
        <span className="nav-item">Players</span>
        <span className="nav-item">Servers</span>
        <span className="nav-item">Reports</span>
      </div>

      <div className="nav-actions">
        {/* Notifications Icon Button */}
        <button className="icon-btn" title="Notifications">
          <Bell size={18} />
        </button>

        {/* Profile Dropdown Area */}
        <div className="profile-dropdown-container" ref={menuRef}>
          <button
            type="button"
            className={`profile-avatar-btn ${isMenuOpen ? 'active' : ''}`}
            onClick={() => setIsMenuOpen(!isMenuOpen)}
            title={user?.username || user?.name || 'Account'}
            style={{
              backgroundImage: `url("${avatarUrl}")`,
            }}
          >
            {!user?.pp && <UserIcon size={18} color="#475569" />}
          </button>

          {/* Popover Dropdown Menu */}
          {isMenuOpen && (
            <div className="profile-popover">
              {/* User Header Summary */}
              <div className="popover-user-info">
                <div
                  className="popover-user-avatar"
                  style={{
                    backgroundImage: `url("${avatarUrl}")`,
                  }}
                />
                <div style={{ flex: 1, minWidth: 0 }}>
                  <div className="popover-user-name">
                    {user?.name || user?.username || 'Staff'}
                  </div>
                  <div className="popover-user-email">
                    {user?.email || 'staff@anteiku.game'}
                  </div>
                </div>
              </div>

              {/* Menu Links */}
              <Link
                href="/profile"
                className="popover-item"
                onClick={() => setIsMenuOpen(false)}
              >
                <UserIcon size={16} />
                <span>Profile</span>
              </Link>

              <Link
                href="/settings"
                className="popover-item"
                onClick={() => setIsMenuOpen(false)}
              >
                <Settings size={16} />
                <span>Settings</span>
              </Link>

              <div className="popover-divider" />

              {/* Logout Button */}
              <button
                type="button"
                className="popover-item danger"
                onClick={() => {
                  setIsMenuOpen(false);
                  logout();
                }}
              >
                <LogOut size={16} />
                <span>Log Out</span>
              </button>
            </div>
          )}
        </div>
      </div>
    </nav>
  );
}
