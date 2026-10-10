'use client';

import { useState, useEffect, useRef } from 'react';
import { useAuth } from '@/context/AuthContext';
import { getAvatarUrl } from '@/lib/avatar';
import {
  User,
  Shield,
  KeyRound,
  Upload,
  CheckCircle2,
  AlertCircle,
  Lock,
  Eye,
  EyeOff,
  Image as ImageIcon,
  Loader2,
  RefreshCw,
  Sparkles,
} from 'lucide-react';

export default function ProfilePage() {
  const { user, token, refreshUser } = useAuth();
  const apiUrl = process.env.NEXT_PUBLIC_API_URL || 'http://localhost:4000';

  // Avatar state
  const [availablePresets, setAvailablePresets] = useState<string[]>([]);
  const [selectedAvatar, setSelectedAvatar] = useState<string>(user?.pp || '');
  const [avatarPreview, setAvatarPreview] = useState<string | null>(null);
  const [avatarFile, setAvatarFile] = useState<File | null>(null);
  const [uploadingAvatar, setUploadingAvatar] = useState(false);
  const [avatarSuccessMsg, setAvatarSuccessMsg] = useState('');
  const [avatarErrorMsg, setAvatarErrorMsg] = useState('');
  const fileInputRef = useRef<HTMLInputElement>(null);

  // Password state
  const [oldPassword, setOldPassword] = useState('');
  const [newPassword, setNewPassword] = useState('');
  const [confirmPassword, setConfirmPassword] = useState('');
  const [showOldPass, setShowOldPass] = useState(false);
  const [showNewPass, setShowNewPass] = useState(false);
  const [showConfirmPass, setShowConfirmPass] = useState(false);
  const [passwordSubmitting, setPasswordSubmitting] = useState(false);
  const [passwordSuccessMsg, setPasswordSuccessMsg] = useState('');
  const [passwordErrorMsg, setPasswordErrorMsg] = useState('');

  // Sync selected avatar with user profile
  useEffect(() => {
    if (user?.pp) {
      setSelectedAvatar(user.pp);
    }
  }, [user?.pp]);

  // Fetch available preset avatars from API
  useEffect(() => {
    const fetchAvatars = async () => {
      try {
        const res = await fetch(`${apiUrl}/api/user/avatars`);
        if (res.ok) {
          const data = await res.json();
          if (data.success && Array.isArray(data.avatars)) {
            setAvailablePresets(data.avatars);
          }
        }
      } catch (err) {
        console.warn('Avatarlar yüklenirken hata oluştu:', err);
      }
    };

    fetchAvatars();
  }, [apiUrl]);

  // Handle local file selection for custom PP
  const handleFileChange = (e: React.ChangeEvent<HTMLInputElement>) => {
    setAvatarErrorMsg('');
    setAvatarSuccessMsg('');
    const file = e.target.files?.[0];
    if (!file) return;

    if (!file.type.startsWith('image/')) {
      setAvatarErrorMsg('Lütfen geçerli bir resim dosyası seçin (PNG, JPG, WEBP, GIF).');
      return;
    }

    if (file.size > 5 * 1024 * 1024) {
      setAvatarErrorMsg('Dosya boyutu 5 MB\'tan küçük olmalıdır.');
      return;
    }

    setAvatarFile(file);
    const objectUrl = URL.createObjectURL(file);
    setAvatarPreview(objectUrl);
  };

  // Upload custom avatar or save preset avatar
  const handleSaveAvatar = async () => {
    setUploadingAvatar(true);
    setAvatarErrorMsg('');
    setAvatarSuccessMsg('');

    try {
      const headers: Record<string, string> = {};
      if (token) {
        headers['Authorization'] = `Bearer ${token}`;
      }

      let res: Response;

      if (avatarFile) {
        // Upload custom image via FormData
        const formData = new FormData();
        formData.append('avatar', avatarFile);

        res = await fetch(`${apiUrl}/api/user/avatar`, {
          method: 'POST',
          headers,
          body: formData,
        });
      } else if (selectedAvatar && selectedAvatar !== user?.pp) {
        // Update to selected preset
        headers['Content-Type'] = 'application/json';
        res = await fetch(`${apiUrl}/api/user/avatar`, {
          method: 'POST',
          headers,
          body: JSON.stringify({ preset: selectedAvatar }),
        });
      } else {
        setAvatarErrorMsg('Lütfen yeni bir resim yükleyin veya galeriden farklı bir avatar seçin.');
        setUploadingAvatar(false);
        return;
      }

      const data = await res.json();
      if (!res.ok || !data.success) {
        setAvatarErrorMsg(data.error || 'Avatar güncellenemedi.');
        setUploadingAvatar(false);
        return;
      }

      setAvatarSuccessMsg('Profil fotoğrafınız başarıyla güncellendi!');
      setAvatarFile(null);
      setAvatarPreview(null);
      if (data.pp) {
        setSelectedAvatar(data.pp);
      }
      await refreshUser();
    } catch (err: any) {
      setAvatarErrorMsg(err?.message || 'Avatar yüklenirken bağlantı hatası oluştu.');
    } finally {
      setUploadingAvatar(false);
    }
  };

  // Handle password change
  const handleChangePassword = async (e: React.FormEvent) => {
    e.preventDefault();
    setPasswordErrorMsg('');
    setPasswordSuccessMsg('');

    if (!oldPassword) {
      setPasswordErrorMsg('Mevcut şifrenizi girmelisiniz.');
      return;
    }

    if (!newPassword) {
      setPasswordErrorMsg('Yeni şifre belirlemelisiniz.');
      return;
    }

    if (newPassword !== confirmPassword) {
      setPasswordErrorMsg('Yeni şifreler birbiriyle eşleşmiyor.');
      return;
    }

    if (oldPassword === newPassword) {
      setPasswordErrorMsg('Yeni şifreniz mevcut şifrenizle aynı olamaz.');
      return;
    }

    setPasswordSubmitting(true);

    try {
      const headers: Record<string, string> = {
        'Content-Type': 'application/json',
      };
      if (token) {
        headers['Authorization'] = `Bearer ${token}`;
      }

      const res = await fetch(`${apiUrl}/api/user/change-password`, {
        method: 'POST',
        headers,
        body: JSON.stringify({
          oldPassword,
          newPassword,
        }),
      });

      const data = await res.json();
      if (!res.ok || !data.success) {
        setPasswordErrorMsg(data.error || 'Şifre değiştirme işlemi başarısız oldu.');
        setPasswordSubmitting(false);
        return;
      }

      setPasswordSuccessMsg('Şifreniz başarıyla güncellendi. Yeni şifreniz artık geçerlidir.');
      setOldPassword('');
      setNewPassword('');
      setConfirmPassword('');
    } catch (err: any) {
      setPasswordErrorMsg(err?.message || 'Sunucuyla iletişim kurulurken bir hata oluştu.');
    } finally {
      setPasswordSubmitting(false);
    }
  };

  // Password rules validation for visual checklist
  const hasMinLen = newPassword.length >= 8;
  const hasUpper = /[A-Z]/.test(newPassword);
  const hasLower = /[a-z]/.test(newPassword);
  const hasNumber = /[0-9]/.test(newPassword);
  const hasSpecial = /[^A-Za-z0-9]/.test(newPassword);
  const isMatch = newPassword.length > 0 && newPassword === confirmPassword;

  const currentDisplayAvatar = avatarPreview || getAvatarUrl(selectedAvatar || user?.pp);

  return (
    <div style={{ display: 'flex', flexDirection: 'column', gap: '28px', maxWidth: '1080px', margin: '0 auto', width: '100%' }}>
      {/* Top Banner Header */}
      <div className="header-banner">
        <div>
          <h1 className="welcome-title">Kullanıcı Profili</h1>
          <p style={{ fontSize: '13.5px', color: '#64748b', fontWeight: 600, marginTop: '2px' }}>
            Hesap kimliği, profil fotoğrafı ve güvenlik ayarlarınızı yönetin
          </p>
        </div>

        <div className="quick-stats-row">
          <div className="quick-stat-item">
            <span className="quick-stat-val">{user?.username || 'Staff'}</span>
            <span className="quick-stat-lbl">Kullanıcı Adı</span>
          </div>
          <div className="quick-stat-item">
            <span className="quick-stat-val">Aktif</span>
            <span className="quick-stat-lbl">JWT Oturumu</span>
          </div>
          <div className="quick-stat-item">
            <span className="quick-stat-val">ScyllaDB</span>
            <span className="quick-stat-lbl">Canlı Veri</span>
          </div>
        </div>
      </div>

      <div style={{ display: 'grid', gridTemplateColumns: 'repeat(auto-fit, minmax(360px, 1fr))', gap: '24px' }}>
        
        {/* Left Column: Profile Picture & Account Information */}
        <div style={{ display: 'flex', flexDirection: 'column', gap: '24px' }}>
          
          {/* Section: Profile Picture (Custom PP) */}
          <div
            style={{
              background: 'rgba(255, 255, 255, 0.75)',
              backdropFilter: 'blur(20px)',
              WebkitBackdropFilter: 'blur(20px)',
              borderRadius: '24px',
              border: '1px solid rgba(255, 255, 255, 0.85)',
              padding: '24px',
              boxShadow: '0 10px 30px rgba(0, 0, 0, 0.04)',
            }}
          >
            <div style={{ display: 'flex', alignItems: 'center', gap: '10px', marginBottom: '16px' }}>
              <div
                style={{
                  width: '36px',
                  height: '36px',
                  borderRadius: '10px',
                  background: '#0f172a',
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'center',
                  color: '#ffffff',
                }}
              >
                <ImageIcon size={18} />
              </div>
              <div>
                <h3 style={{ fontSize: '16px', fontWeight: 700, color: '#0f172a', margin: 0 }}>
                  Profil Fotoğrafı
                </h3>
                <span style={{ fontSize: '12px', color: '#64748b' }}>
                  Kendi fotoğrafınızı yükleyin veya hazır avatarlardan seçin
                </span>
              </div>
            </div>

            {/* Current Active Avatar Preview */}
            <div
              style={{
                display: 'flex',
                alignItems: 'center',
                gap: '20px',
                padding: '16px',
                background: 'rgba(241, 245, 249, 0.65)',
                borderRadius: '18px',
                border: '1px solid rgba(226, 232, 240, 0.8)',
                marginBottom: '20px',
              }}
            >
              <div
                style={{
                  width: '76px',
                  height: '76px',
                  borderRadius: '20px',
                  backgroundImage: `url("${currentDisplayAvatar}")`,
                  backgroundSize: 'cover',
                  backgroundPosition: 'center',
                  border: '2.5px solid #ffffff',
                  boxShadow: '0 8px 20px rgba(0, 0, 0, 0.1)',
                  flexShrink: 0,
                }}
              />
              <div style={{ flex: 1 }}>
                <div style={{ fontSize: '14.5px', fontWeight: 700, color: '#0f172a' }}>
                  {user?.name || user?.username}
                </div>
                <div style={{ fontSize: '12px', color: '#64748b', marginTop: '2px' }}>
                  {avatarPreview ? 'Önizleme (Kaydedilmedi)' : 'Mevcut Profil Fotoğrafı'}
                </div>
                <div
                  style={{
                    display: 'inline-flex',
                    alignItems: 'center',
                    gap: '5px',
                    fontSize: '11px',
                    fontWeight: 600,
                    color: '#059669',
                    marginTop: '6px',
                    background: '#d1fae5',
                    padding: '3px 8px',
                    borderRadius: '6px',
                  }}
                >
                  <Sparkles size={11} /> API Depolama
                </div>
              </div>
            </div>

            {/* Custom Upload Controls */}
            <div style={{ marginBottom: '20px' }}>
              <input
                type="file"
                ref={fileInputRef}
                onChange={handleFileChange}
                accept="image/png,image/jpeg,image/webp,image/gif"
                style={{ display: 'none' }}
              />

              <div style={{ display: 'flex', gap: '10px' }}>
                <button
                  type="button"
                  onClick={() => fileInputRef.current?.click()}
                  style={{
                    flex: 1,
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'center',
                    gap: '8px',
                    padding: '11px 16px',
                    borderRadius: '12px',
                    background: '#f8fafc',
                    border: '1.5px dashed #cbd5e1',
                    color: '#1e293b',
                    fontSize: '13px',
                    fontWeight: 600,
                    cursor: 'pointer',
                    transition: 'all 0.2s',
                  }}
                  onMouseEnter={(e) => (e.currentTarget.style.borderColor = '#0f172a')}
                  onMouseLeave={(e) => (e.currentTarget.style.borderColor = '#cbd5e1')}
                >
                  <Upload size={16} />
                  <span>Özel Fotoğraf Yükle</span>
                </button>

                {(avatarFile || (selectedAvatar && selectedAvatar !== user?.pp)) && (
                  <button
                    type="button"
                    onClick={handleSaveAvatar}
                    disabled={uploadingAvatar}
                    style={{
                      display: 'flex',
                      alignItems: 'center',
                      gap: '8px',
                      padding: '11px 18px',
                      borderRadius: '12px',
                      background: '#0f172a',
                      color: '#ffffff',
                      border: 'none',
                      fontSize: '13px',
                      fontWeight: 600,
                      cursor: uploadingAvatar ? 'not-allowed' : 'pointer',
                      opacity: uploadingAvatar ? 0.7 : 1,
                    }}
                  >
                    {uploadingAvatar ? <Loader2 size={16} className="spin-anim" /> : <CheckCircle2 size={16} />}
                    <span>Kaydet</span>
                  </button>
                )}
              </div>

              {avatarFile && (
                <div style={{ fontSize: '11.5px', color: '#059669', fontWeight: 600, marginTop: '8px' }}>
                  ✓ Seçilen dosya: {avatarFile.name} (Kaydetmek için yukarıdaki butona tıklayın)
                </div>
              )}
            </div>

            {/* Presets Gallery */}
            <div>
              <div style={{ fontSize: '12px', fontWeight: 700, color: '#475569', marginBottom: '10px', textTransform: 'uppercase', letterSpacing: '0.4px' }}>
                Hazır Avatarlar Galerisi
              </div>
              <div
                style={{
                  display: 'grid',
                  gridTemplateColumns: 'repeat(5, 1fr)',
                  gap: '10px',
                  maxHeight: '180px',
                  overflowY: 'auto',
                  padding: '4px',
                }}
              >
                {availablePresets.map((preset, idx) => {
                  const isSelected = selectedAvatar === preset && !avatarFile;
                  return (
                    <div
                      key={idx}
                      onClick={() => {
                        setAvatarFile(null);
                        setAvatarPreview(null);
                        setSelectedAvatar(preset);
                      }}
                      style={{
                        width: '100%',
                        aspectRatio: '1',
                        borderRadius: '14px',
                        backgroundImage: `url("${getAvatarUrl(preset)}")`,
                        backgroundSize: 'cover',
                        backgroundPosition: 'center',
                        cursor: 'pointer',
                        border: isSelected ? '3px solid #0f172a' : '2px solid transparent',
                        boxShadow: isSelected ? '0 4px 12px rgba(15, 23, 42, 0.25)' : 'none',
                        transition: 'transform 0.15s ease',
                      }}
                      onMouseEnter={(e) => (e.currentTarget.style.transform = 'scale(1.05)')}
                      onMouseLeave={(e) => (e.currentTarget.style.transform = 'scale(1)')}
                      title={`Avatar ${idx + 1}`}
                    />
                  );
                })}
              </div>
            </div>

            {/* Alerts */}
            {avatarSuccessMsg && (
              <div
                style={{
                  marginTop: '16px',
                  display: 'flex',
                  alignItems: 'center',
                  gap: '10px',
                  padding: '12px 16px',
                  background: '#f0fdf4',
                  border: '1px solid #bbf7d0',
                  borderRadius: '12px',
                  color: '#166534',
                  fontSize: '13px',
                  fontWeight: 600,
                }}
              >
                <CheckCircle2 size={16} />
                <span>{avatarSuccessMsg}</span>
              </div>
            )}

            {avatarErrorMsg && (
              <div
                style={{
                  marginTop: '16px',
                  display: 'flex',
                  alignItems: 'center',
                  gap: '10px',
                  padding: '12px 16px',
                  background: '#fef2f2',
                  border: '1px solid #fecaca',
                  borderRadius: '12px',
                  color: '#991b1b',
                  fontSize: '13px',
                  fontWeight: 600,
                }}
              >
                <AlertCircle size={16} />
                <span>{avatarErrorMsg}</span>
              </div>
            )}
          </div>

          {/* Section: Account Information (Read-only Username) */}
          <div
            style={{
              background: 'rgba(255, 255, 255, 0.75)',
              backdropFilter: 'blur(20px)',
              WebkitBackdropFilter: 'blur(20px)',
              borderRadius: '24px',
              border: '1px solid rgba(255, 255, 255, 0.85)',
              padding: '24px',
              boxShadow: '0 10px 30px rgba(0, 0, 0, 0.04)',
            }}
          >
            <div style={{ display: 'flex', alignItems: 'center', gap: '10px', marginBottom: '18px' }}>
              <div
                style={{
                  width: '36px',
                  height: '36px',
                  borderRadius: '10px',
                  background: '#0f172a',
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'center',
                  color: '#ffffff',
                }}
              >
                <User size={18} />
              </div>
              <div>
                <h3 style={{ fontSize: '16px', fontWeight: 700, color: '#0f172a', margin: 0 }}>
                  Hesap Bilgileri
                </h3>
                <span style={{ fontSize: '12px', color: '#64748b' }}>
                  Sabit sistem kimliği ve iletişim detayları
                </span>
              </div>
            </div>

            <div style={{ display: 'flex', flexDirection: 'column', gap: '16px' }}>
              {/* Username (Fixed & Read-only as required) */}
              <div>
                <label
                  style={{
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'space-between',
                    fontSize: '12.5px',
                    fontWeight: 600,
                    color: '#475569',
                    marginBottom: '6px',
                  }}
                >
                  <span>Kullanıcı Adı</span>
                  <span
                    style={{
                      display: 'inline-flex',
                      alignItems: 'center',
                      gap: '4px',
                      fontSize: '11px',
                      color: '#64748b',
                      background: '#f1f5f9',
                      padding: '2px 8px',
                      borderRadius: '6px',
                      fontWeight: 600,
                    }}
                  >
                    <Lock size={11} /> Değiştirilemez
                  </span>
                </label>
                <div style={{ position: 'relative' }}>
                  <input
                    type="text"
                    value={user?.username || ''}
                    disabled
                    style={{
                      width: '100%',
                      padding: '12px 16px',
                      paddingRight: '40px',
                      borderRadius: '12px',
                      border: '1px solid #e2e8f0',
                      background: '#f8fafc',
                      color: '#0f172a',
                      fontSize: '14px',
                      fontWeight: 700,
                      cursor: 'not-allowed',
                      boxSizing: 'border-box',
                    }}
                  />
                  <Lock
                    size={16}
                    color="#94a3b8"
                    style={{ position: 'absolute', right: '14px', top: '50%', transform: 'translateY(-50%)' }}
                  />
                </div>
                <p style={{ fontSize: '11.5px', color: '#64748b', marginTop: '6px', marginBottom: 0 }}>
                  Anteiku altyapısında güvenlik ve ScyllaDB tutarlılığı sebebiyle kullanıcı adı sabittir.
                </p>
              </div>

              {/* Email */}
              <div>
                <label
                  style={{
                    display: 'block',
                    fontSize: '12.5px',
                    fontWeight: 600,
                    color: '#475569',
                    marginBottom: '6px',
                  }}
                >
                  E-posta Adresi
                </label>
                <input
                  type="email"
                  value={user?.email || `${user?.username}@anteiku.game`}
                  disabled
                  style={{
                    width: '100%',
                    padding: '12px 16px',
                    borderRadius: '12px',
                    border: '1px solid #e2e8f0',
                    background: '#f8fafc',
                    color: '#334155',
                    fontSize: '13.5px',
                    fontWeight: 500,
                    cursor: 'not-allowed',
                    boxSizing: 'border-box',
                  }}
                />
              </div>
            </div>
          </div>
        </div>

        {/* Right Column: Password Change Form */}
        <div
          style={{
            background: 'rgba(255, 255, 255, 0.75)',
            backdropFilter: 'blur(20px)',
            WebkitBackdropFilter: 'blur(20px)',
            borderRadius: '24px',
            border: '1px solid rgba(255, 255, 255, 0.85)',
            padding: '24px',
            boxShadow: '0 10px 30px rgba(0, 0, 0, 0.04)',
            display: 'flex',
            flexDirection: 'column',
          }}
        >
          <div style={{ display: 'flex', alignItems: 'center', gap: '10px', marginBottom: '20px' }}>
            <div
              style={{
                width: '36px',
                height: '36px',
                borderRadius: '10px',
                background: '#0f172a',
                display: 'flex',
                alignItems: 'center',
                justifyContent: 'center',
                color: '#ffffff',
              }}
            >
              <KeyRound size={18} />
            </div>
            <div>
              <h3 style={{ fontSize: '16px', fontWeight: 700, color: '#0f172a', margin: 0 }}>
                Şifre Değiştir
              </h3>
              <span style={{ fontSize: '12px', color: '#64748b' }}>
                Mevcut şifrenizi doğrulayarak yeni şifre belirleyin
              </span>
            </div>
          </div>

          <form onSubmit={handleChangePassword} style={{ display: 'flex', flexDirection: 'column', gap: '18px', flex: 1 }}>
            {/* Old Password */}
            <div>
              <label
                style={{
                  display: 'block',
                  fontSize: '12.5px',
                  fontWeight: 600,
                  color: '#475569',
                  marginBottom: '6px',
                }}
              >
                Mevcut Şifre
              </label>
              <div style={{ position: 'relative' }}>
                <input
                  type={showOldPass ? 'text' : 'password'}
                  value={oldPassword}
                  onChange={(e) => setOldPassword(e.target.value)}
                  placeholder="Şu anki şifrenizi girin"
                  required
                  style={{
                    width: '100%',
                    padding: '12px 16px',
                    paddingRight: '42px',
                    borderRadius: '12px',
                    border: '1px solid #cbd5e1',
                    background: '#ffffff',
                    color: '#0f172a',
                    fontSize: '13.5px',
                    boxSizing: 'border-box',
                    outline: 'none',
                  }}
                />
                <button
                  type="button"
                  onClick={() => setShowOldPass(!showOldPass)}
                  style={{
                    position: 'absolute',
                    right: '12px',
                    top: '50%',
                    transform: 'translateY(-50%)',
                    background: 'none',
                    border: 'none',
                    cursor: 'pointer',
                    color: '#94a3b8',
                  }}
                >
                  {showOldPass ? <EyeOff size={16} /> : <Eye size={16} />}
                </button>
              </div>
            </div>

            {/* New Password */}
            <div>
              <label
                style={{
                  display: 'block',
                  fontSize: '12.5px',
                  fontWeight: 600,
                  color: '#475569',
                  marginBottom: '6px',
                }}
              >
                Yeni Şifre
              </label>
              <div style={{ position: 'relative' }}>
                <input
                  type={showNewPass ? 'text' : 'password'}
                  value={newPassword}
                  onChange={(e) => setNewPassword(e.target.value)}
                  placeholder="Güçlü bir yeni şifre belirleyin"
                  required
                  style={{
                    width: '100%',
                    padding: '12px 16px',
                    paddingRight: '42px',
                    borderRadius: '12px',
                    border: '1px solid #cbd5e1',
                    background: '#ffffff',
                    color: '#0f172a',
                    fontSize: '13.5px',
                    boxSizing: 'border-box',
                    outline: 'none',
                  }}
                />
                <button
                  type="button"
                  onClick={() => setShowNewPass(!showNewPass)}
                  style={{
                    position: 'absolute',
                    right: '12px',
                    top: '50%',
                    transform: 'translateY(-50%)',
                    background: 'none',
                    border: 'none',
                    cursor: 'pointer',
                    color: '#94a3b8',
                  }}
                >
                  {showNewPass ? <EyeOff size={16} /> : <Eye size={16} />}
                </button>
              </div>
            </div>

            {/* Confirm New Password */}
            <div>
              <label
                style={{
                  display: 'block',
                  fontSize: '12.5px',
                  fontWeight: 600,
                  color: '#475569',
                  marginBottom: '6px',
                }}
              >
                Yeni Şifre (Tekrar)
              </label>
              <div style={{ position: 'relative' }}>
                <input
                  type={showConfirmPass ? 'text' : 'password'}
                  value={confirmPassword}
                  onChange={(e) => setConfirmPassword(e.target.value)}
                  placeholder="Yeni şifrenizi tekrar yazın"
                  required
                  style={{
                    width: '100%',
                    padding: '12px 16px',
                    paddingRight: '42px',
                    borderRadius: '12px',
                    border: '1px solid #cbd5e1',
                    background: '#ffffff',
                    color: '#0f172a',
                    fontSize: '13.5px',
                    boxSizing: 'border-box',
                    outline: 'none',
                  }}
                />
                <button
                  type="button"
                  onClick={() => setShowConfirmPass(!showConfirmPass)}
                  style={{
                    position: 'absolute',
                    right: '12px',
                    top: '50%',
                    transform: 'translateY(-50%)',
                    background: 'none',
                    border: 'none',
                    cursor: 'pointer',
                    color: '#94a3b8',
                  }}
                >
                  {showConfirmPass ? <EyeOff size={16} /> : <Eye size={16} />}
                </button>
              </div>
            </div>

            {/* Password Security Rules Checklist */}
            <div
              style={{
                padding: '14px 16px',
                borderRadius: '14px',
                background: '#f8fafc',
                border: '1px solid #e2e8f0',
                display: 'flex',
                flexDirection: 'column',
                gap: '8px',
              }}
            >
              <span style={{ fontSize: '12px', fontWeight: 700, color: '#334155' }}>
                Şifre Güvenlik Kriterleri:
              </span>
              <div style={{ display: 'grid', gridTemplateColumns: '1fr 1fr', gap: '6px', fontSize: '11.5px' }}>
                <div style={{ color: hasMinLen ? '#16a34a' : '#64748b', display: 'flex', alignItems: 'center', gap: '5px' }}>
                  {hasMinLen ? '✓' : '•'} En az 8 karakter
                </div>
                <div style={{ color: hasUpper ? '#16a34a' : '#64748b', display: 'flex', alignItems: 'center', gap: '5px' }}>
                  {hasUpper ? '✓' : '•'} Büyük harf (A-Z)
                </div>
                <div style={{ color: hasLower ? '#16a34a' : '#64748b', display: 'flex', alignItems: 'center', gap: '5px' }}>
                  {hasLower ? '✓' : '•'} Küçük harf (a-z)
                </div>
                <div style={{ color: hasNumber ? '#16a34a' : '#64748b', display: 'flex', alignItems: 'center', gap: '5px' }}>
                  {hasNumber ? '✓' : '•'} Rakam (0-9)
                </div>
                <div style={{ color: hasSpecial ? '#16a34a' : '#64748b', display: 'flex', alignItems: 'center', gap: '5px' }}>
                  {hasSpecial ? '✓' : '•'} Özel karakter (!@#$%)
                </div>
                <div style={{ color: isMatch ? '#16a34a' : '#64748b', display: 'flex', alignItems: 'center', gap: '5px' }}>
                  {isMatch ? '✓' : '•'} Şifreler eşleşiyor
                </div>
              </div>
            </div>

            {/* Error Message */}
            {passwordErrorMsg && (
              <div
                style={{
                  display: 'flex',
                  alignItems: 'center',
                  gap: '10px',
                  padding: '12px 16px',
                  background: '#fef2f2',
                  border: '1px solid #fecaca',
                  borderRadius: '12px',
                  color: '#991b1b',
                  fontSize: '13px',
                  fontWeight: 600,
                }}
              >
                <AlertCircle size={16} />
                <span>{passwordErrorMsg}</span>
              </div>
            )}

            {/* Success Message */}
            {passwordSuccessMsg && (
              <div
                style={{
                  display: 'flex',
                  alignItems: 'center',
                  gap: '10px',
                  padding: '12px 16px',
                  background: '#f0fdf4',
                  border: '1px solid #bbf7d0',
                  borderRadius: '12px',
                  color: '#166534',
                  fontSize: '13px',
                  fontWeight: 600,
                }}
              >
                <CheckCircle2 size={16} />
                <span>{passwordSuccessMsg}</span>
              </div>
            )}

            {/* Submit Button */}
            <div style={{ marginTop: 'auto', paddingTop: '10px' }}>
              <button
                type="submit"
                disabled={passwordSubmitting}
                style={{
                  width: '100%',
                  padding: '13px 20px',
                  borderRadius: '14px',
                  background: '#0f172a',
                  color: '#ffffff',
                  border: 'none',
                  fontSize: '14px',
                  fontWeight: 700,
                  cursor: passwordSubmitting ? 'not-allowed' : 'pointer',
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'center',
                  gap: '10px',
                  boxShadow: '0 8px 20px rgba(15, 23, 42, 0.15)',
                  transition: 'background 0.2s',
                  opacity: passwordSubmitting ? 0.7 : 1,
                }}
              >
                {passwordSubmitting ? <Loader2 size={18} className="spin-anim" /> : <Shield size={18} />}
                <span>Şifreyi Güncelle</span>
              </button>
            </div>
          </form>
        </div>
      </div>
    </div>
  );
}
