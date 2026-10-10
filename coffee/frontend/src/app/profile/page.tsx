'use client';

import { useState, useEffect, useRef, useMemo } from 'react';
import Link from 'next/link';
import { useAuth } from '@/context/AuthContext';
import { getAvatarUrl } from '@/lib/avatar';
import {
  User,
  Shield,
  KeyRound,
  Upload,
  Check,
  CheckCircle2,
  AlertCircle,
  Lock,
  Eye,
  EyeOff,
  Image as ImageIcon,
  Loader2,
  Sparkles,
  Settings,
  ArrowRight,
  HardDrive,
} from 'lucide-react';

export default function ProfilePage() {
  const { user, token, refreshUser } = useAuth();
  const apiUrl = process.env.NEXT_PUBLIC_API_URL || 'http://localhost:4000';

  // Navigation tab inside Profile
  const [activeTab, setActiveTab] = useState<'avatar' | 'security' | 'identity'>('avatar');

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
        console.warn('Failed to fetch avatar library:', err);
      }
    };

    fetchAvatars();
  }, [apiUrl]);

  // Handle local file selection for custom avatar
  const handleFileChange = (e: React.ChangeEvent<HTMLInputElement>) => {
    setAvatarErrorMsg('');
    setAvatarSuccessMsg('');
    const file = e.target.files?.[0];
    if (!file) return;

    if (!file.type.startsWith('image/')) {
      setAvatarErrorMsg('Please select a valid image file (PNG, JPG, WEBP, GIF).');
      return;
    }

    if (file.size > 5 * 1024 * 1024) {
      setAvatarErrorMsg('Image file size must be less than 5 MB.');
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
        // Upload custom image via FormData to API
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
        setAvatarErrorMsg('Please select a new image to upload or pick a different avatar from the library.');
        setUploadingAvatar(false);
        return;
      }

      const data = await res.json();
      if (!res.ok || !data.success) {
        setAvatarErrorMsg(data.error || 'Failed to update avatar.');
        setUploadingAvatar(false);
        return;
      }

      setAvatarSuccessMsg('Profile picture updated and synchronized across all nodes!');
      setAvatarFile(null);
      setAvatarPreview(null);
      if (data.pp) {
        setSelectedAvatar(data.pp);
      }
      await refreshUser();
    } catch (err: any) {
      setAvatarErrorMsg(err?.message || 'Network error occurred while uploading avatar.');
    } finally {
      setUploadingAvatar(false);
    }
  };

  // Password rules validation (matching install wizard calculation)
  const passwordStrength = useMemo(() => {
    const hasMinLength = newPassword.length >= 8;
    const hasUpper = /[A-Z]/.test(newPassword);
    const hasLower = /[a-z]/.test(newPassword);
    const hasNumber = /[0-9]/.test(newPassword);
    const hasSpecial = /[^A-Za-z0-9]/.test(newPassword);

    let score = 0;
    if (newPassword.length >= 8) score++;
    if (newPassword.length >= 12) score++;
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
      isMatch: newPassword.length > 0 && newPassword === confirmPassword,
    };
  }, [newPassword, confirmPassword]);

  // Handle password change submission
  const handleChangePassword = async (e: React.FormEvent) => {
    e.preventDefault();
    setPasswordErrorMsg('');
    setPasswordSuccessMsg('');

    if (!oldPassword) {
      setPasswordErrorMsg('Current password is required.');
      return;
    }

    if (!newPassword) {
      setPasswordErrorMsg('New password cannot be empty.');
      return;
    }

    if (newPassword !== confirmPassword) {
      setPasswordErrorMsg('New passwords do not match.');
      return;
    }

    if (oldPassword === newPassword) {
      setPasswordErrorMsg('New password cannot be the same as your current password.');
      return;
    }

    if (!passwordStrength.isValid) {
      setPasswordErrorMsg('New password does not meet the complexity requirements.');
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
        setPasswordErrorMsg(data.error || 'Failed to change password.');
        setPasswordSubmitting(false);
        return;
      }

      setPasswordSuccessMsg('Password successfully changed.');
      setOldPassword('');
      setNewPassword('');
      setConfirmPassword('');
    } catch (err: any) {
      setPasswordErrorMsg(err?.message || 'Network error occurred while changing password.');
    } finally {
      setPasswordSubmitting(false);
    }
  };

  const currentDisplayAvatar = avatarPreview || getAvatarUrl(selectedAvatar || user?.pp);

  return (
    <div style={{ maxWidth: '1080px', margin: '0 auto', width: '100%', display: 'flex', flexDirection: 'column', gap: '24px' }}>
      {/* Header Banner - Matching Setup Install Style */}
      <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'flex-start', flexWrap: 'wrap', gap: '16px' }}>
        <div>
          <h1 style={{ fontSize: '28px', fontWeight: 800, color: '#111827', letterSpacing: '-0.6px', lineHeight: 1.25 }}>
            User Profile & Credentials
          </h1>
          <p style={{ fontSize: '14px', color: '#64748b', fontWeight: 600, marginTop: '6px' }}>
            Manage staff profile pictures, account identity, and cryptographic authentication credentials.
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
          <span style={{ fontSize: '13px', fontWeight: 800, color: '#0f172a' }}>{user?.username || 'Staff'}</span>
          <span style={{ color: '#cbd5e1' }}>•</span>
          <span style={{ fontSize: '13px', fontWeight: 600, color: '#64748b' }}>Staff Account</span>
        </div>
      </div>

      {/* Segmented Stepper / Navigation Tabs - Matching Setup Wizard Style */}
      <div style={{
        display: 'grid',
        gridTemplateColumns: 'repeat(3, 1fr)',
        gap: '12px',
        background: 'rgba(255, 255, 255, 0.55)',
        backdropFilter: 'blur(12px)',
        padding: '8px',
        borderRadius: '18px',
        border: '1px solid rgba(255, 255, 255, 0.8)',
      }}>
        {[
          { id: 'avatar', title: 'Profile Picture', desc: 'Custom Upload & Presets', icon: ImageIcon },
          { id: 'security', title: 'Password & Security', desc: 'Change Password', icon: KeyRound },
          { id: 'identity', title: 'Account Identity', desc: 'Staff Account Details', icon: User },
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
                  background: isActive ? '#facc15' : '#f1f5f9',
                  color: isActive ? '#0f172a' : '#64748b',
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'center',
                  fontWeight: 800,
                  flexShrink: 0,
                }}
              >
                <Icon size={16} />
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

      {/* Main Content Area */}
      <div style={{ display: 'grid', gridTemplateColumns: '1.25fr 0.75fr', gap: '24px', alignItems: 'start' }}>
        
        {/* Left Column: Active Tab Content */}
        <div>
          {/* TAB 1: Profile Picture (Custom PP + Preset Gallery) */}
          {activeTab === 'avatar' && (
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
              {/* Header */}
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
                  <ImageIcon size={22} />
                </div>
                <div>
                  <h3 style={{ fontSize: '18px', fontWeight: 800, color: '#0f172a', margin: 0 }}>
                    Profile Picture Management
                  </h3>
                  <p style={{ fontSize: '13px', color: '#64748b', margin: '2px 0 0 0' }}>
                    Upload your custom image to the API storage or choose an avatar from the server library.
                  </p>
                </div>
              </div>

              {/* Active Avatar Display Banner */}
              <div
                style={{
                  display: 'flex',
                  alignItems: 'center',
                  gap: '20px',
                  padding: '20px',
                  background: 'rgba(241, 245, 249, 0.7)',
                  borderRadius: '20px',
                  border: '1px solid #e2e8f0',
                }}
              >
                <div
                  style={{
                    width: '84px',
                    height: '84px',
                    borderRadius: '22px',
                    backgroundImage: `url("${currentDisplayAvatar}")`,
                    backgroundSize: 'cover',
                    backgroundPosition: 'center',
                    border: '3px solid #ffffff',
                    boxShadow: '0 8px 24px rgba(0, 0, 0, 0.1)',
                    flexShrink: 0,
                  }}
                />
                <div style={{ flex: 1 }}>
                  <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
                    <span style={{ fontSize: '16px', fontWeight: 800, color: '#0f172a' }}>
                      {user?.name || user?.username}
                    </span>
                    <span
                      style={{
                        fontSize: '10px',
                        fontWeight: 800,
                        background: '#fef3c7',
                        color: '#92400e',
                        padding: '2px 8px',
                        borderRadius: '100px',
                      }}
                    >
                      ACTIVE IDENTITY
                    </span>
                  </div>
                  <div style={{ fontSize: '12.5px', color: '#64748b', marginTop: '3px' }}>
                    {avatarPreview ? 'Preview Mode (Unsaved changes)' : 'Current Staff Avatar'}
                  </div>
                </div>
              </div>

              {/* Custom File Upload Box */}
              <div>
                <label style={{ fontSize: '12.5px', fontWeight: 800, color: '#334155', textTransform: 'uppercase', letterSpacing: '0.4px', marginBottom: '8px', display: 'block' }}>
                  Custom Avatar Upload
                </label>
                <input
                  type="file"
                  ref={fileInputRef}
                  onChange={handleFileChange}
                  accept="image/png,image/jpeg,image/webp,image/gif"
                  style={{ display: 'none' }}
                />

                <div
                  onClick={() => fileInputRef.current?.click()}
                  style={{
                    width: '100%',
                    padding: '28px 20px',
                    borderRadius: '18px',
                    background: '#ffffff',
                    border: '2px dashed #cbd5e1',
                    display: 'flex',
                    flexDirection: 'column',
                    alignItems: 'center',
                    justifyContent: 'center',
                    gap: '10px',
                    cursor: 'pointer',
                    transition: 'all 0.2s ease',
                    boxSizing: 'border-box',
                  }}
                  onMouseEnter={(e) => (e.currentTarget.style.borderColor = '#0f172a')}
                  onMouseLeave={(e) => (e.currentTarget.style.borderColor = '#cbd5e1')}
                >
                  <div
                    style={{
                      width: '44px',
                      height: '44px',
                      borderRadius: '12px',
                      background: '#f1f5f9',
                      display: 'flex',
                      alignItems: 'center',
                      justifyContent: 'center',
                      color: '#0f172a',
                    }}
                  >
                    <Upload size={20} />
                  </div>
                  <div style={{ textAlign: 'center' }}>
                    <span style={{ fontSize: '14px', fontWeight: 700, color: '#0f172a' }}>
                      Click to choose an image or drag & drop
                    </span>
                    <p style={{ fontSize: '12px', color: '#64748b', margin: '4px 0 0 0' }}>
                      Supports PNG, JPG, WEBP, or GIF up to 5 MB
                    </p>
                  </div>
                </div>

                {avatarFile && (
                  <div
                    style={{
                      marginTop: '12px',
                      display: 'flex',
                      alignItems: 'center',
                      justifyContent: 'space-between',
                      padding: '10px 14px',
                      background: '#f0fdf4',
                      border: '1px solid #bbf7d0',
                      borderRadius: '12px',
                      fontSize: '12.5px',
                      color: '#166534',
                      fontWeight: 600,
                    }}
                  >
                    <span>Selected File: <strong>{avatarFile.name}</strong> ({Math.round(avatarFile.size / 1024)} KB)</span>
                    <span style={{ fontSize: '11px', textTransform: 'uppercase', color: '#15803d' }}>Ready to upload</span>
                  </div>
                )}
              </div>

              {/* Preset Avatars Library */}
              <div>
                <label style={{ fontSize: '12.5px', fontWeight: 800, color: '#334155', textTransform: 'uppercase', letterSpacing: '0.4px', marginBottom: '10px', display: 'block' }}>
                  Or Choose from Server Library ({availablePresets.length})
                </label>
                <div
                  style={{
                    display: 'grid',
                    gridTemplateColumns: 'repeat(5, 1fr)',
                    gap: '14px',
                    padding: '4px',
                  }}
                >
                  {availablePresets.map((av, idx) => {
                    const isSelected = selectedAvatar === av && !avatarFile;
                    return (
                      <div
                        key={av}
                        onClick={() => {
                          setAvatarFile(null);
                          setAvatarPreview(null);
                          setSelectedAvatar(av);
                        }}
                        style={{
                          aspectRatio: '1',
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
                        title={`Server Avatar ${idx + 1}`}
                      >
                        {isSelected && (
                          <div
                            style={{
                              background: '#facc15',
                              borderRadius: '50%',
                              width: '18px',
                              height: '18px',
                              display: 'flex',
                              alignItems: 'center',
                              justifyContent: 'center',
                              boxShadow: '0 2px 4px rgba(0,0,0,0.2)',
                            }}
                          >
                            <Check size={12} color="#0f172a" />
                          </div>
                        )}
                      </div>
                    );
                  })}
                </div>
              </div>

              {/* Status Messages */}
              {avatarSuccessMsg && (
                <div
                  style={{
                    display: 'flex',
                    alignItems: 'center',
                    gap: '10px',
                    padding: '14px 18px',
                    background: '#f0fdf4',
                    border: '1px solid #bbf7d0',
                    borderRadius: '14px',
                    color: '#166534',
                    fontSize: '13.5px',
                    fontWeight: 600,
                  }}
                >
                  <CheckCircle2 size={18} />
                  <span>{avatarSuccessMsg}</span>
                </div>
              )}

              {avatarErrorMsg && (
                <div
                  style={{
                    display: 'flex',
                    alignItems: 'center',
                    gap: '10px',
                    padding: '14px 18px',
                    background: '#fef2f2',
                    border: '1px solid #fecaca',
                    borderRadius: '14px',
                    color: '#991b1b',
                    fontSize: '13.5px',
                    fontWeight: 600,
                  }}
                >
                  <AlertCircle size={18} />
                  <span>{avatarErrorMsg}</span>
                </div>
              )}

              {/* Action Save Button */}
              <button
                type="button"
                onClick={handleSaveAvatar}
                disabled={uploadingAvatar || (!avatarFile && selectedAvatar === user?.pp)}
                style={{
                  padding: '15px 24px',
                  borderRadius: '14px',
                  background: '#0f172a',
                  color: '#ffffff',
                  border: 'none',
                  fontSize: '14px',
                  fontWeight: 800,
                  cursor: uploadingAvatar || (!avatarFile && selectedAvatar === user?.pp) ? 'not-allowed' : 'pointer',
                  opacity: uploadingAvatar || (!avatarFile && selectedAvatar === user?.pp) ? 0.6 : 1,
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'center',
                  gap: '10px',
                  boxShadow: '0 8px 20px rgba(15, 23, 42, 0.15)',
                  transition: 'all 0.2s ease',
                }}
              >
                {uploadingAvatar ? <Loader2 size={18} className="spin-anim" /> : <CheckCircle2 size={18} />}
                <span>Save Profile Picture</span>
              </button>
            </div>
          )}

          {/* TAB 2: Security & Password Change */}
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
              {/* Header */}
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
                  <KeyRound size={22} />
                </div>
                <div>
                  <h3 style={{ fontSize: '18px', fontWeight: 800, color: '#0f172a', margin: 0 }}>
                    Change Authentication Password
                  </h3>
                  <p style={{ fontSize: '13px', color: '#64748b', margin: '2px 0 0 0' }}>
                    Verify your current password and establish a new high-entropy credential hashed with Argon2id.
                  </p>
                </div>
              </div>

              <form onSubmit={handleChangePassword} style={{ display: 'flex', flexDirection: 'column', gap: '20px' }}>
                {/* Current Password */}
                <div>
                  <label style={{ display: 'block', fontSize: '12.5px', fontWeight: 800, color: '#334155', textTransform: 'uppercase', letterSpacing: '0.4px', marginBottom: '8px' }}>
                    Current Password
                  </label>
                  <div style={{ position: 'relative' }}>
                    <input
                      type={showOldPass ? 'text' : 'password'}
                      value={oldPassword}
                      onChange={(e) => setOldPassword(e.target.value)}
                      placeholder="Enter current password to verify identity"
                      required
                      style={{
                        width: '100%',
                        padding: '13px 18px',
                        paddingRight: '44px',
                        borderRadius: '14px',
                        border: '1px solid #cbd5e1',
                        background: '#ffffff',
                        color: '#0f172a',
                        fontSize: '14px',
                        boxSizing: 'border-box',
                        outline: 'none',
                      }}
                    />
                    <button
                      type="button"
                      onClick={() => setShowOldPass(!showOldPass)}
                      style={{
                        position: 'absolute',
                        right: '14px',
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
                  <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginBottom: '8px' }}>
                    <label style={{ fontSize: '12.5px', fontWeight: 800, color: '#334155', textTransform: 'uppercase', letterSpacing: '0.4px' }}>
                      New Password
                    </label>
                    {newPassword && (
                      <span style={{ fontSize: '12px', fontWeight: 700, color: passwordStrength.color }}>
                        {passwordStrength.label} ({passwordStrength.score}/5)
                      </span>
                    )}
                  </div>
                  <div style={{ position: 'relative' }}>
                    <input
                      type={showNewPass ? 'text' : 'password'}
                      value={newPassword}
                      onChange={(e) => setNewPassword(e.target.value)}
                      placeholder="Enter strong replacement password"
                      required
                      style={{
                        width: '100%',
                        padding: '13px 18px',
                        paddingRight: '44px',
                        borderRadius: '14px',
                        border: '1px solid #cbd5e1',
                        background: '#ffffff',
                        color: '#0f172a',
                        fontSize: '14px',
                        boxSizing: 'border-box',
                        outline: 'none',
                      }}
                    />
                    <button
                      type="button"
                      onClick={() => setShowNewPass(!showNewPass)}
                      style={{
                        position: 'absolute',
                        right: '14px',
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

                  {/* Password Strength Meter - Exact Setup Wizard Style */}
                  <div style={{ display: 'flex', gap: '4px', marginTop: '8px', height: '4px' }}>
                    {[1, 2, 3, 4, 5].map((level) => (
                      <div
                        key={level}
                        style={{
                          flex: 1,
                          borderRadius: '2px',
                          background: level <= passwordStrength.score ? passwordStrength.color : '#e2e8f0',
                          transition: 'all 0.2s',
                        }}
                      />
                    ))}
                  </div>
                </div>

                {/* Confirm New Password */}
                <div>
                  <label style={{ display: 'block', fontSize: '12.5px', fontWeight: 800, color: '#334155', textTransform: 'uppercase', letterSpacing: '0.4px', marginBottom: '8px' }}>
                    Confirm New Password
                  </label>
                  <div style={{ position: 'relative' }}>
                    <input
                      type={showConfirmPass ? 'text' : 'password'}
                      value={confirmPassword}
                      onChange={(e) => setConfirmPassword(e.target.value)}
                      placeholder="Repeat new password"
                      required
                      style={{
                        width: '100%',
                        padding: '13px 18px',
                        paddingRight: '44px',
                        borderRadius: '14px',
                        border: '1px solid #cbd5e1',
                        background: '#ffffff',
                        color: '#0f172a',
                        fontSize: '14px',
                        boxSizing: 'border-box',
                        outline: 'none',
                      }}
                    />
                    <button
                      type="button"
                      onClick={() => setShowConfirmPass(!showConfirmPass)}
                      style={{
                        position: 'absolute',
                        right: '14px',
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

                {/* Password Requirements Checklist - Matching Setup Install Style */}
                <div
                  style={{
                    background: '#f8fafc',
                    border: '1px solid #e2e8f0',
                    borderRadius: '16px',
                    padding: '16px 20px',
                    display: 'flex',
                    flexDirection: 'column',
                    gap: '10px',
                  }}
                >
                  <span style={{ fontSize: '11px', fontWeight: 800, color: '#475569', textTransform: 'uppercase', letterSpacing: '0.6px' }}>
                    Password Complexity Standards
                  </span>
                  <div style={{ display: 'grid', gridTemplateColumns: 'repeat(2, 1fr)', gap: '8px', fontSize: '12.5px' }}>
                    <div style={{ color: passwordStrength.hasMinLength ? '#16a34a' : '#64748b', display: 'flex', alignItems: 'center', gap: '6px' }}>
                      {passwordStrength.hasMinLength ? '✓' : '•'} At least 8 characters
                    </div>
                    <div style={{ color: passwordStrength.hasUpper ? '#16a34a' : '#64748b', display: 'flex', alignItems: 'center', gap: '6px' }}>
                      {passwordStrength.hasUpper ? '✓' : '•'} Uppercase letter (A-Z)
                    </div>
                    <div style={{ color: passwordStrength.hasLower ? '#16a34a' : '#64748b', display: 'flex', alignItems: 'center', gap: '6px' }}>
                      {passwordStrength.hasLower ? '✓' : '•'} Lowercase letter (a-z)
                    </div>
                    <div style={{ color: passwordStrength.hasNumber ? '#16a34a' : '#64748b', display: 'flex', alignItems: 'center', gap: '6px' }}>
                      {passwordStrength.hasNumber ? '✓' : '•'} Numeric digit (0-9)
                    </div>
                    <div style={{ color: passwordStrength.hasSpecial ? '#16a34a' : '#64748b', display: 'flex', alignItems: 'center', gap: '6px' }}>
                      {passwordStrength.hasSpecial ? '✓' : '•'} Special symbol (!@#$%^&*)
                    </div>
                    <div style={{ color: passwordStrength.isMatch ? '#16a34a' : '#64748b', display: 'flex', alignItems: 'center', gap: '6px' }}>
                      {passwordStrength.isMatch ? '✓' : '•'} Passwords match
                    </div>
                  </div>
                </div>

                {/* Feedback Alerts */}
                {passwordSuccessMsg && (
                  <div
                    style={{
                      display: 'flex',
                      alignItems: 'center',
                      gap: '10px',
                      padding: '14px 18px',
                      background: '#f0fdf4',
                      border: '1px solid #bbf7d0',
                      borderRadius: '14px',
                      color: '#166534',
                      fontSize: '13.5px',
                      fontWeight: 600,
                    }}
                  >
                    <CheckCircle2 size={18} />
                    <span>{passwordSuccessMsg}</span>
                  </div>
                )}

                {passwordErrorMsg && (
                  <div
                    style={{
                      display: 'flex',
                      alignItems: 'center',
                      gap: '10px',
                      padding: '14px 18px',
                      background: '#fef2f2',
                      border: '1px solid #fecaca',
                      borderRadius: '14px',
                      color: '#991b1b',
                      fontSize: '13.5px',
                      fontWeight: 600,
                    }}
                  >
                    <AlertCircle size={18} />
                    <span>{passwordErrorMsg}</span>
                  </div>
                )}

                {/* Submit Button */}
                <button
                  type="submit"
                  disabled={passwordSubmitting}
                  style={{
                    padding: '15px 24px',
                    borderRadius: '14px',
                    background: '#0f172a',
                    color: '#ffffff',
                    border: 'none',
                    fontSize: '14px',
                    fontWeight: 800,
                    cursor: passwordSubmitting ? 'not-allowed' : 'pointer',
                    opacity: passwordSubmitting ? 0.7 : 1,
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'center',
                    gap: '10px',
                    boxShadow: '0 8px 20px rgba(15, 23, 42, 0.15)',
                    transition: 'all 0.2s ease',
                  }}
                >
                  {passwordSubmitting ? <Loader2 size={18} className="spin-anim" /> : <Shield size={18} />}
                  <span>Update Password</span>
                </button>
              </form>
            </div>
          )}

          {/* TAB 3: Account Identity Details */}
          {activeTab === 'identity' && (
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
              {/* Header */}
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
                  <User size={22} />
                </div>
                <div>
                  <h3 style={{ fontSize: '18px', fontWeight: 800, color: '#0f172a', margin: 0 }}>
                    Staff Account Identity
                  </h3>
                  <p style={{ fontSize: '13px', color: '#64748b', margin: '2px 0 0 0' }}>
                    System credentials and immutable administrative records.
                  </p>
                </div>
              </div>

              {/* Read-Only Username */}
              <div>
                <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginBottom: '8px' }}>
                  <label style={{ fontSize: '12.5px', fontWeight: 800, color: '#334155', textTransform: 'uppercase', letterSpacing: '0.4px' }}>
                    Username (Identity Key)
                  </label>
                  <span
                    style={{
                      display: 'inline-flex',
                      alignItems: 'center',
                      gap: '4px',
                      fontSize: '11px',
                      fontWeight: 800,
                      background: '#f1f5f9',
                      color: '#475569',
                      padding: '2px 8px',
                      borderRadius: '6px',
                    }}
                  >
                    <Lock size={11} /> Immutable Key
                  </span>
                </div>
                <div style={{ position: 'relative' }}>
                  <input
                    type="text"
                    value={user?.username || ''}
                    disabled
                    style={{
                      width: '100%',
                      padding: '13px 18px',
                      borderRadius: '14px',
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
                <p style={{ fontSize: '12px', color: '#64748b', marginTop: '6px' }}>
                  Staff usernames are permanent and cannot be modified.
                </p>
              </div>

              {/* Email Address */}
              <div>
                <label style={{ display: 'block', fontSize: '12.5px', fontWeight: 800, color: '#334155', textTransform: 'uppercase', letterSpacing: '0.4px', marginBottom: '8px' }}>
                  Staff Email
                </label>
                <input
                  type="email"
                  value={user?.email || `${user?.username}@anteiku.game`}
                  disabled
                  style={{
                    width: '100%',
                    padding: '13px 18px',
                    borderRadius: '14px',
                    border: '1px solid #e2e8f0',
                    background: '#f8fafc',
                    color: '#334155',
                    fontSize: '14px',
                    fontWeight: 600,
                    cursor: 'not-allowed',
                    boxSizing: 'border-box',
                  }}
                />
              </div>
            </div>
          )}
        </div>

        {/* Right Column: Quick Navigation */}
        <div style={{ display: 'flex', flexDirection: 'column', gap: '20px' }}>
          
          {/* Quick Link Card to Site Settings */}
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
                <Settings size={18} />
              </div>
              <div>
                <h4 style={{ fontSize: '15px', fontWeight: 800, color: '#0f172a', margin: 0 }}>
                  System & Site Settings
                </h4>
                <span style={{ fontSize: '12px', color: '#64748b' }}>
                  Manage server and instance configurations
                </span>
              </div>
            </div>

            <p style={{ fontSize: '13px', color: '#475569', lineHeight: 1.5, margin: 0 }}>
              Need to configure rate limits, audit logs, or manage security policies?
            </p>

            <Link
              href="/settings"
              style={{
                display: 'inline-flex',
                alignItems: 'center',
                justifyContent: 'center',
                gap: '8px',
                padding: '12px 18px',
                borderRadius: '12px',
                background: '#f8fafc',
                border: '1px solid #cbd5e1',
                color: '#0f172a',
                fontSize: '13px',
                fontWeight: 700,
                textDecoration: 'none',
                marginTop: '4px',
                transition: 'all 0.15s ease',
              }}
            >
              <span>Go to Site Settings</span>
              <ArrowRight size={14} />
            </Link>
          </div>
        </div>
      </div>
    </div>
  );
}
