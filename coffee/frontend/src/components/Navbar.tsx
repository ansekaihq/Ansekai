'use client';

import Link from 'next/link';
import { usePathname } from 'next/navigation';
import { useAuth } from '@/context/AuthContext';
import { Settings, Bell, User as UserIcon, LogOut } from 'lucide-react';

export default function Navbar() {
  const pathname = usePathname();
  const { logout } = useAuth();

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
        <span className="nav-item">Oyuncular</span>
        <span className="nav-item">Sunucular</span>
        <span className="nav-item">Ekonomi</span>
        <span className="nav-item">Raporlar</span>
      </div>

      <div className="nav-actions">
        <button className="icon-btn" title="Ayarlar">
          <Settings size={18} />
        </button>
        <button className="icon-btn" title="Bildirimler">
          <Bell size={18} />
        </button>
        <button className="icon-btn" onClick={logout} title="Çıkış Yap">
          <LogOut size={18} color="#ef4444" />
        </button>
      </div>
    </nav>
  );
}
