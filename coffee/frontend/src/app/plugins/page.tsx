'use client';

import { useState } from 'react';
import { Package, Download, CheckCircle, AlertCircle, ToggleLeft, ToggleRight, Search } from 'lucide-react';

interface PluginItem {
  id: string;
  name: string;
  category: string;
  version: string;
  author: string;
  status: 'active' | 'inactive';
  downloads: number;
  description: string;
}

export default function PluginsPage() {
  const [plugins, setPlugins] = useState<PluginItem[]>([
    {
      id: '1',
      name: 'Anteiku Anti-Cheat Core',
      category: 'Güvenlik',
      version: 'v3.1.0',
      author: 'Anteiku Dev Team',
      status: 'active',
      downloads: 4850,
      description: 'Hile tespit motoru, hafıza tarayıcı ve otomatik ban sistemi.'
    },
    {
      id: '2',
      name: 'Economy & Trading Manager',
      category: 'Ekonomi',
      version: 'v1.8.4',
      author: 'Anteiku Dev Team',
      status: 'active',
      downloads: 3200,
      description: 'Oyuncular arası takas, pazar yeri ve sanal para birimi yönetimi.'
    },
    {
      id: '3',
      name: 'Custom Inventory & Loot',
      category: 'Oynanış',
      version: 'v2.0.1',
      author: 'Community',
      status: 'inactive',
      downloads: 1940,
      description: 'Özelleştirilebilir envanter slotları ve dinamik loot kutuları.'
    },
    {
      id: '4',
      name: 'Discord Live Sync',
      category: 'Entegrasyon',
      version: 'v1.4.0',
      author: 'Anteiku Dev Team',
      status: 'active',
      downloads: 5120,
      description: 'Discord sunucusu ile rol eşitleme ve anlık log yayınlama.'
    },
    {
      id: '5',
      name: 'Leaderboard & Ranking',
      category: 'İstatistik',
      version: 'v2.2.0',
      author: 'Community',
      status: 'inactive',
      downloads: 2890,
      description: 'Sezonluk liderlik tablosu ve sıralama ödülleri dağıtım aracı.'
    }
  ]);

  const [search, setSearch] = useState('');

  const togglePlugin = (id: string) => {
    setPlugins(prev => prev.map(p => p.id === id ? { ...p, status: p.status === 'active' ? 'inactive' : 'active' } : p));
  };

  const filteredPlugins = plugins.filter(p => p.name.toLowerCase().includes(search.toLowerCase()) || p.category.toLowerCase().includes(search.toLowerCase()));

  return (
    <div style={{ display: 'flex', flexDirection: 'column', gap: '24px' }}>
      <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
        <div>
          <h1 className="welcome-title">Plugins Yönetimi</h1>
          <p style={{ color: '#64748b', fontSize: '14px', marginTop: '4px' }}>
            Oyun sunucunuza yüklü olan eklentileri aktif/pasif edin veya yönetin.
          </p>
        </div>

        <div style={{ display: 'flex', alignItems: 'center', gap: '12px', background: 'rgba(255, 255, 255, 0.7)', padding: '8px 16px', borderRadius: '16px', border: '1px solid rgba(255,255,255,0.8)' }}>
          <Search size={18} color="#64748b" />
          <input 
            type="text" 
            placeholder="Plugin ara..." 
            value={search}
            onChange={(e) => setSearch(e.target.value)}
            style={{ border: 'none', background: 'transparent', outline: 'none', fontSize: '14px' }}
          />
        </div>
      </div>

      <div style={{ display: 'grid', gridTemplateColumns: 'repeat(auto-fill, minmax(340px, 1fr))', gap: '20px' }}>
        {filteredPlugins.map(plugin => (
          <div key={plugin.id} className="card" style={{ display: 'flex', flexDirection: 'column', justifyContent: 'space-between', gap: '16px' }}>
            <div>
              <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'flex-start', marginBottom: '12px' }}>
                <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
                  <div style={{ background: '#0f172a', padding: '8px', borderRadius: '12px', color: '#fff' }}>
                    <Package size={20} />
                  </div>
                  <div>
                    <h3 style={{ fontSize: '16px', fontWeight: 700, color: '#0f172a' }}>{plugin.name}</h3>
                    <span style={{ fontSize: '12px', color: '#64748b' }}>{plugin.category} • {plugin.version}</span>
                  </div>
                </div>

                <span className={`badge ${plugin.status === 'active' ? 'badge-green' : 'badge-yellow'}`}>
                  {plugin.status === 'active' ? 'Aktif' : 'Pasif'}
                </span>
              </div>

              <p style={{ fontSize: '13px', color: '#475569', lineHeight: '1.5' }}>
                {plugin.description}
              </p>
            </div>

            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', borderTop: '1px solid rgba(0,0,0,0.06)', paddingTop: '14px', marginTop: '8px' }}>
              <div style={{ display: 'flex', alignItems: 'center', gap: '6px', fontSize: '12px', color: '#64748b' }}>
                <Download size={14} />
                <span>{plugin.downloads} İndirme</span>
              </div>

              <button 
                onClick={() => togglePlugin(plugin.id)}
                style={{ 
                  display: 'flex', 
                  alignItems: 'center', 
                  gap: '6px', 
                  padding: '8px 14px', 
                  borderRadius: '12px', 
                  border: 'none',
                  background: plugin.status === 'active' ? '#ef4444' : '#0f172a',
                  color: '#ffffff',
                  fontWeight: 600,
                  fontSize: '12px',
                  cursor: 'pointer',
                  transition: 'all 0.2s ease'
                }}
              >
                {plugin.status === 'active' ? 'Devre Dışı Bırak' : 'Etkinleştir'}
              </button>
            </div>
          </div>
        ))}
      </div>
    </div>
  );
}
