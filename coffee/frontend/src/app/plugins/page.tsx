'use client';

import { useState, useEffect, useRef } from 'react';
import {
  Package,
  Search,
  Folder,
  FolderPlus,
  FileCode,
  FilePlus,
  Save,
  Trash2,
  Settings,
  Plus,
  X,
  ChevronRight,
  ChevronDown,
  Check,
  AlertCircle,
  Code2,
  RefreshCw,
  FolderOpen,
  Sliders,
  Cpu,
  Layers,
  Sparkles,
  ArrowLeft,
  Copy,
  Terminal,
  Wand2,
} from 'lucide-react';
import RustCodeEditor from '@/components/RustCodeEditor';

interface PluginItem {
  id: string;
  name: string;
  path: string;
  endpoint: string;
  version: string;
  authority: string;
  active: number;
  description: string;
  pp: string;
  created: string;
  updated: string;
}

interface FileItem {
  plugin: string;
  id: string;
  name: string;
  upfolder: string | null;
  is_folder: boolean;
  created: string;
  updated: string;
}

export default function PluginsPage() {
  const apiUrl = process.env.NEXT_PUBLIC_API_URL || 'http://localhost:4000';

  // Plugins list state
  const [plugins, setPlugins] = useState<PluginItem[]>([]);
  const [loading, setLoading] = useState<boolean>(true);
  const [search, setSearch] = useState<string>('');
  const [errorBanner, setErrorBanner] = useState<string | null>(null);

  // Selected plugin for Workspace / Inspector
  const [activePlugin, setActivePlugin] = useState<PluginItem | null>(null);
  const [files, setFiles] = useState<FileItem[]>([]);
  const [loadingFiles, setLoadingFiles] = useState<boolean>(false);

  // Active folder / navigation in workspace
  const [currentFolderId, setCurrentFolderId] = useState<string | null>(null);

  // Selected script file & editor state
  const [selectedScriptFile, setSelectedScriptFile] = useState<FileItem | null>(null);
  const [scriptContent, setScriptContent] = useState<string>('');
  const [savedScriptContent, setSavedScriptContent] = useState<string>('');
  const [loadingContent, setLoadingContent] = useState<boolean>(false);
  const [isSaving, setIsSaving] = useState<boolean>(false);
  const [saveMessage, setSaveMessage] = useState<string | null>(null);
  const [copiedCode, setCopiedCode] = useState<boolean>(false);

  // Modals state
  const [showNewPluginModal, setShowNewPluginModal] = useState<boolean>(false);
  const [showSettingsModal, setShowSettingsModal] = useState<boolean>(false);
  const [showNewFolderModal, setShowNewFolderModal] = useState<boolean>(false);
  const [showNewScriptModal, setShowNewScriptModal] = useState<boolean>(false);

  // Custom Confirmation Modal state
  const [confirmModal, setConfirmModal] = useState<{
    isOpen: boolean;
    title: string;
    message: string;
    confirmLabel?: string;
    isDanger?: boolean;
    onConfirm: () => void;
  }>({
    isOpen: false,
    title: '',
    message: '',
    confirmLabel: 'Confirm',
    isDanger: true,
    onConfirm: () => {},
  });

  const openConfirmModal = (options: {
    title: string;
    message: string;
    confirmLabel?: string;
    isDanger?: boolean;
    onConfirm: () => void;
  }) => {
    setConfirmModal({
      isOpen: true,
      ...options,
    });
  };

  const closeConfirmModal = () => {
    setConfirmModal((prev) => ({ ...prev, isOpen: false }));
  };

  // New Plugin Form
  const [newPluginName, setNewPluginName] = useState('');
  const [newPluginPath, setNewPluginPath] = useState('');
  const [newPluginEndpoint, setNewPluginEndpoint] = useState('');
  const [newPluginDesc, setNewPluginDesc] = useState('');
  const [newPluginVersion, setNewPluginVersion] = useState('v1.0.0');
  const [newPluginAuthority, setNewPluginAuthority] = useState('DEVELOPER');
  const [creatingPlugin, setCreatingPlugin] = useState(false);

  // Plugin Settings Form
  const [editName, setEditName] = useState('');
  const [editEndpoint, setEditEndpoint] = useState('');
  const [editDesc, setEditDesc] = useState('');
  const [editVersion, setEditVersion] = useState('');
  const [editAuthority, setEditAuthority] = useState('');
  const [savingSettings, setSavingSettings] = useState(false);

  // New Folder Form
  const [newFolderName, setNewFolderName] = useState('');
  const [creatingFolder, setCreatingFolder] = useState(false);

  // New Script Form (STRICT RUST .rs)
  const [newScriptName, setNewScriptName] = useState('');
  const [scriptTemplate, setScriptTemplate] = useState<'module' | 'hook' | 'blank'>('module');
  const [creatingScript, setCreatingScript] = useState(false);
  const [scriptError, setScriptError] = useState<string | null>(null);

  const textareaRef = useRef<HTMLTextAreaElement>(null);

  // Fetch plugins on load
  const fetchPlugins = async () => {
    try {
      setLoading(true);
      setErrorBanner(null);
      const res = await fetch(`${apiUrl}/api/plugins`);
      if (!res.ok) throw new Error(`HTTP error ${res.status}`);
      const data = await res.json();
      if (data.success && Array.isArray(data.plugins)) {
        setPlugins(data.plugins);
      } else {
        throw new Error(data.error || 'Failed to load plugins.');
      }
    } catch (err: any) {
      console.error('Error fetching plugins:', err);
      setErrorBanner('Failed to fetch plugins from ScyllaDB. Ensure backend is running.');
    } finally {
      setLoading(false);
    }
  };

  useEffect(() => {
    fetchPlugins();
  }, []);

  // Fetch files when a plugin is opened
  const fetchPluginFiles = async (pluginId: string) => {
    try {
      setLoadingFiles(true);
      const res = await fetch(`${apiUrl}/api/plugins/${pluginId}/files`);
      if (!res.ok) throw new Error(`HTTP error ${res.status}`);
      const data = await res.json();
      if (data.success && Array.isArray(data.files)) {
        setFiles(data.files);
        // Automatically select main.rs if available
        const mainFile = data.files.find((f: FileItem) => !f.is_folder && f.name.toLowerCase() === 'main.rs');
        if (mainFile) {
          handleSelectScript(mainFile);
        } else {
          const firstFile = data.files.find((f: FileItem) => !f.is_folder);
          if (firstFile) handleSelectScript(firstFile);
        }
      }
    } catch (err) {
      console.error('Error fetching files:', err);
    } finally {
      setLoadingFiles(false);
    }
  };

  // Open Workspace for a plugin
  const openWorkspace = (plugin: PluginItem) => {
    setActivePlugin(plugin);
    setCurrentFolderId(null);
    setSelectedScriptFile(null);
    setScriptContent('');
    setSavedScriptContent('');
    setSaveMessage(null);
    fetchPluginFiles(plugin.id);
  };

  // Toggle active status
  const handleToggleActive = async (pluginId: string, e?: React.MouseEvent) => {
    if (e) e.stopPropagation();
    try {
      const res = await fetch(`${apiUrl}/api/plugins/${pluginId}/toggle`, {
        method: 'POST',
      });
      const data = await res.json();
      if (data.success && data.plugin) {
        setPlugins((prev) =>
          prev.map((p) => (p.id === pluginId ? { ...p, active: data.plugin.active } : p))
        );
        if (activePlugin && activePlugin.id === pluginId) {
          setActivePlugin((prev) => (prev ? { ...prev, active: data.plugin.active } : null));
        }
      }
    } catch (err) {
      console.error('Error toggling plugin:', err);
    }
  };

  // Delete plugin with custom confirmation modal
  const handleDeletePlugin = (pluginId: string, e?: React.MouseEvent) => {
    if (e) e.stopPropagation();
    const plugin = plugins.find((p) => p.id === pluginId);
    const pluginName = plugin ? plugin.name : 'this plugin';

    openConfirmModal({
      title: 'Delete Plugin',
      message: `Are you sure you want to delete "${pluginName}"? This will permanently delete the plugin, all its directories, and all associated Rust scripts from ScyllaDB.`,
      confirmLabel: 'Delete Plugin',
      isDanger: true,
      onConfirm: async () => {
        closeConfirmModal();
        try {
          const res = await fetch(`${apiUrl}/api/plugins/${pluginId}`, {
            method: 'DELETE',
          });
          const data = await res.json();
          if (data.success) {
            setPlugins((prev) => prev.filter((p) => p.id !== pluginId));
            if (activePlugin && activePlugin.id === pluginId) {
              setActivePlugin(null);
            }
          }
        } catch (err) {
          console.error('Error deleting plugin:', err);
        }
      },
    });
  };

  // Select script file and load content
  const handleSelectScript = async (file: FileItem) => {
    if (file.is_folder) return;
    try {
      setSelectedScriptFile(file);
      setLoadingContent(true);
      setSaveMessage(null);
      const res = await fetch(`${apiUrl}/api/plugins/${file.plugin}/files/${file.id}/content`);
      const data = await res.json();
      if (data.success) {
        setScriptContent(data.content || '');
        setSavedScriptContent(data.content || '');
      }
    } catch (err) {
      console.error('Error fetching script content:', err);
    } finally {
      setLoadingContent(false);
    }
  };

  // Save script content
  const handleSaveScript = async () => {
    if (!selectedScriptFile) return;
    try {
      setIsSaving(true);
      setSaveMessage(null);
      const res = await fetch(
        `${apiUrl}/api/plugins/${selectedScriptFile.plugin}/files/${selectedScriptFile.id}/content`,
        {
          method: 'PUT',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ content: scriptContent }),
        }
      );
      const data = await res.json();
      if (data.success) {
        setSavedScriptContent(scriptContent);
        setSaveMessage('Saved to ScyllaDB');
        setTimeout(() => setSaveMessage(null), 3000);
      }
    } catch (err) {
      console.error('Error saving script:', err);
      setSaveMessage('Failed to save');
    } finally {
      setIsSaving(false);
    }
  };

  // Copy code to clipboard
  const handleCopyCode = () => {
    if (!scriptContent) return;
    navigator.clipboard.writeText(scriptContent);
    setCopiedCode(true);
    setTimeout(() => setCopiedCode(false), 2000);
  };

  // Format Rust code using rustfmt
  const [isFormatting, setIsFormatting] = useState<boolean>(false);
  const [formatMessage, setFormatMessage] = useState<string | null>(null);

  const handleFormatRust = async () => {
    if (!scriptContent || !scriptContent.trim()) return;
    try {
      setIsFormatting(true);
      setFormatMessage(null);
      const res = await fetch(`${apiUrl}/api/plugins/format-rust`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ code: scriptContent }),
      });
      const data = await res.json();
      if (data.success && data.formatted) {
        setScriptContent(data.formatted);
        setFormatMessage('Formatted with rustfmt');
        setTimeout(() => setFormatMessage(null), 3000);
      } else if (data.error) {
        setFormatMessage('Syntax check failed in rustfmt');
        setTimeout(() => setFormatMessage(null), 4000);
      }
    } catch (err: any) {
      console.error('Format error:', err);
    } finally {
      setIsFormatting(false);
    }
  };

  // Handle Ctrl+S / Cmd+S in editor
  useEffect(() => {
    const handleKeyDown = (e: KeyboardEvent) => {
      if ((e.ctrlKey || e.metaKey) && e.key === 's') {
        if (selectedScriptFile && activePlugin) {
          e.preventDefault();
          handleSaveScript();
        }
      }
    };
    window.addEventListener('keydown', handleKeyDown);
    return () => window.removeEventListener('keydown', handleKeyDown);
  }, [selectedScriptFile, scriptContent]);

  // Tab key indent in textarea
  const handleEditorKeyDown = (e: React.KeyboardEvent<HTMLTextAreaElement>) => {
    if (e.key === 'Tab') {
      e.preventDefault();
      const target = e.currentTarget;
      const start = target.selectionStart;
      const end = target.selectionEnd;
      const value = target.value;
      const newValue = value.substring(0, start) + '    ' + value.substring(end);
      setScriptContent(newValue);
      setTimeout(() => {
        target.selectionStart = target.selectionEnd = start + 4;
      }, 0);
    }
  };

  // Create Folder
  const handleCreateFolder = async (e: React.FormEvent) => {
    e.preventDefault();
    if (!activePlugin || !newFolderName.trim()) return;
    try {
      setCreatingFolder(true);
      const res = await fetch(`${apiUrl}/api/plugins/${activePlugin.id}/folders`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          name: newFolderName.trim(),
          upfolder: currentFolderId,
        }),
      });
      const data = await res.json();
      if (data.success && data.folder) {
        setFiles((prev) => [...prev, data.folder]);
        setNewFolderName('');
        setShowNewFolderModal(false);
      } else {
        alert(data.error || 'Failed to create folder.');
      }
    } catch (err: any) {
      alert(err.message || 'Error creating folder');
    } finally {
      setCreatingFolder(false);
    }
  };

  // Create Script File - STRICT RUST .rs ENFORCEMENT
  const handleCreateScript = async (e: React.FormEvent) => {
    e.preventDefault();
    setScriptError(null);
    if (!activePlugin) return;

    let rawName = newScriptName.trim();
    if (!rawName) {
      setScriptError('Script name cannot be empty.');
      return;
    }

    // Strict Rust extension check:
    const lastDot = rawName.lastIndexOf('.');
    if (lastDot !== -1) {
      const ext = rawName.slice(lastDot).toLowerCase();
      if (ext !== '.rs') {
        setScriptError('Strict Rust requirement: Script files must strictly end with .rs (Rust).');
        return;
      }
    } else {
      // Auto-append .rs
      rawName = `${rawName}.rs`;
    }

    let defaultContent = '';
    if (scriptTemplate === 'module') {
      defaultContent = `// Anteiku Rust Module: ${rawName}\n\npub struct ModuleEngine {\n    name: &'static str,\n}\n\nimpl ModuleEngine {\n    pub fn init() -> Self {\n        println!("Module [${rawName}] loaded into Anteiku runtime.");\n        Self { name: "${rawName}" }\n    }\n}\n`;
    } else if (scriptTemplate === 'hook') {
      defaultContent = `// Anteiku Rust Event Hook: ${rawName}\n\npub fn on_event(payload: &[u8]) -> Result<(), Box<dyn std.error.Error>> {\n    println!("Handling Anteiku event dispatch in Rust (bytes: {})", payload.len());\n    Ok(())\n}\n`;
    } else {
      defaultContent = `// Anteiku Rust File: ${rawName}\n\npub fn run() {\n    // Code here\n}\n`;
    }

    try {
      setCreatingScript(true);
      const res = await fetch(`${apiUrl}/api/plugins/${activePlugin.id}/files`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          name: rawName,
          upfolder: currentFolderId,
          content: defaultContent,
        }),
      });
      const data = await res.json();
      if (data.success && data.file) {
        setFiles((prev) => [...prev, data.file]);
        setNewScriptName('');
        setShowNewScriptModal(false);
        handleSelectScript(data.file);
      } else {
        setScriptError(data.error || 'Failed to create Rust script.');
      }
    } catch (err: any) {
      setScriptError(err.message || 'Error creating script.');
    } finally {
      setCreatingScript(false);
    }
  };

  // Delete File or Folder with custom confirmation modal
  const handleDeleteFileOrFolder = (item: FileItem, e: React.MouseEvent) => {
    e.stopPropagation();
    const typeLabel = item.is_folder ? `folder "${item.name}" and all files inside it` : `Rust script "${item.name}"`;

    openConfirmModal({
      title: item.is_folder ? 'Delete Folder' : 'Delete Rust Script',
      message: `Are you sure you want to delete ${typeLabel}? This file and its code will be permanently removed from ScyllaDB.`,
      confirmLabel: 'Delete',
      isDanger: true,
      onConfirm: async () => {
        closeConfirmModal();
        try {
          const res = await fetch(`${apiUrl}/api/plugins/${item.plugin}/files/${item.id}`, {
            method: 'DELETE',
          });
          const data = await res.json();
          if (data.success) {
            setFiles((prev) => prev.filter((f) => f.id !== item.id && f.upfolder !== item.id));
            if (selectedScriptFile && selectedScriptFile.id === item.id) {
              setSelectedScriptFile(null);
              setScriptContent('');
              setSavedScriptContent('');
            }
          }
        } catch (err) {
          console.error('Error deleting item:', err);
        }
      },
    });
  };

  // Create Plugin
  const handleCreatePlugin = async (e: React.FormEvent) => {
    e.preventDefault();
    if (!newPluginName.trim()) return;

    try {
      setCreatingPlugin(true);
      const res = await fetch(`${apiUrl}/api/plugins`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          name: newPluginName.trim(),
          path: newPluginPath.trim() || undefined,
          endpoint: newPluginEndpoint.trim() || undefined,
          description: newPluginDesc.trim() || undefined,
          version: newPluginVersion.trim() || 'v1.0.0',
          authority: newPluginAuthority.trim() || 'DEVELOPER',
        }),
      });
      const data = await res.json();
      if (data.success && data.plugin) {
        setPlugins((prev) => [...prev, data.plugin]);
        setShowNewPluginModal(false);
        setNewPluginName('');
        setNewPluginPath('');
        setNewPluginEndpoint('');
        setNewPluginDesc('');
        openWorkspace(data.plugin);
      } else {
        alert(data.error || 'Failed to create plugin.');
      }
    } catch (err: any) {
      alert(err.message || 'Error creating plugin');
    } finally {
      setCreatingPlugin(false);
    }
  };

  // Open Edit Settings Modal
  const openEditSettings = () => {
    if (!activePlugin) return;
    setEditName(activePlugin.name);
    setEditEndpoint(activePlugin.endpoint);
    setEditDesc(activePlugin.description);
    setEditVersion(activePlugin.version);
    setEditAuthority(activePlugin.authority);
    setShowSettingsModal(true);
  };

  // Save Plugin Settings
  const handleSaveSettings = async (e: React.FormEvent) => {
    e.preventDefault();
    if (!activePlugin) return;
    try {
      setSavingSettings(true);
      const res = await fetch(`${apiUrl}/api/plugins/${activePlugin.id}`, {
        method: 'PATCH',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          name: editName.trim(),
          endpoint: editEndpoint.trim(),
          description: editDesc.trim(),
          version: editVersion.trim(),
          authority: editAuthority.trim(),
        }),
      });
      const data = await res.json();
      if (data.success && data.plugin) {
        setActivePlugin(data.plugin);
        setPlugins((prev) => prev.map((p) => (p.id === activePlugin.id ? data.plugin : p)));
        setShowSettingsModal(false);
      } else {
        alert(data.error || 'Failed to update plugin settings.');
      }
    } catch (err: any) {
      alert(err.message || 'Error updating settings');
    } finally {
      setSavingSettings(false);
    }
  };

  // Filter plugins
  const filteredPlugins = plugins.filter(
    (p) =>
      p.name.toLowerCase().includes(search.toLowerCase()) ||
      p.description.toLowerCase().includes(search.toLowerCase()) ||
      p.authority.toLowerCase().includes(search.toLowerCase())
  );

  // Filter current folder files
  const currentFolderFiles = files.filter((f) => f.upfolder === currentFolderId);
  const currentFolderObj = currentFolderId ? files.find((f) => f.id === currentFolderId) : null;

  // Has unsaved script changes
  const hasUnsavedChanges = selectedScriptFile && scriptContent !== savedScriptContent;
  const scriptLineCount = scriptContent ? scriptContent.split('\n').length : 0;
  const scriptCharCount = scriptContent ? scriptContent.length : 0;

  return (
    <div style={{ display: 'flex', flexDirection: 'column', gap: '28px', width: '100%' }}>
      {/* ==========================================================
          VIEW A: WORKSPACE / CODE STUDIO (WHEN A PLUGIN IS OPEN)
          ========================================================== */}
      {activePlugin ? (
        <div style={{ display: 'flex', flexDirection: 'column', gap: '24px', width: '100%' }}>
          {/* Spacious Workspace Header */}
          <div
            className="card"
            style={{
              padding: '26px 32px',
              display: 'flex',
              justifyContent: 'space-between',
              alignItems: 'center',
              flexWrap: 'wrap',
              gap: '24px',
            }}
          >
            {/* Left: Back button + Plugin Identity */}
            <div style={{ display: 'flex', alignItems: 'center', gap: '20px' }}>
              <button
                onClick={() => setActivePlugin(null)}
                style={{
                  display: 'flex',
                  alignItems: 'center',
                  gap: '8px',
                  padding: '12px 20px',
                  borderRadius: '16px',
                  border: '1px solid rgba(0,0,0,0.08)',
                  background: 'rgba(255,255,255,0.85)',
                  color: '#0f172a',
                  fontWeight: 700,
                  fontSize: '13px',
                  cursor: 'pointer',
                  transition: 'all 0.2s ease',
                  boxShadow: '0 2px 8px rgba(0,0,0,0.03)',
                }}
                onMouseEnter={(e) => {
                  e.currentTarget.style.transform = 'translateX(-2px)';
                  e.currentTarget.style.background = '#ffffff';
                }}
                onMouseLeave={(e) => {
                  e.currentTarget.style.transform = 'none';
                  e.currentTarget.style.background = 'rgba(255,255,255,0.85)';
                }}
              >
                <ArrowLeft size={16} />
                <span>All Plugins</span>
              </button>

              <div style={{ width: '1px', height: '40px', background: 'rgba(0,0,0,0.08)' }} />

              <div style={{ display: 'flex', alignItems: 'center', gap: '16px' }}>
                <div
                  style={{
                    width: '52px',
                    height: '52px',
                    borderRadius: '18px',
                    background: '#0f172a',
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'center',
                    color: '#fff',
                    boxShadow: '0 8px 18px rgba(15, 23, 42, 0.18)',
                  }}
                >
                  <Package size={26} />
                </div>

                <div>
                  <div style={{ display: 'flex', alignItems: 'center', gap: '12px', flexWrap: 'wrap' }}>
                    <h2 style={{ fontSize: '24px', fontWeight: 800, color: '#0f172a', letterSpacing: '-0.5px' }}>
                      {activePlugin.name}
                    </h2>

                    <span
                      style={{
                        background: 'rgba(15, 23, 42, 0.08)',
                        padding: '4px 12px',
                        borderRadius: '100px',
                        fontSize: '12px',
                        fontWeight: 700,
                        color: '#0f172a',
                      }}
                    >
                      {activePlugin.version}
                    </span>

                    <span
                      className={`badge ${activePlugin.active === 1 ? 'badge-green' : 'badge-yellow'}`}
                      style={{ fontSize: '12px', padding: '4px 14px' }}
                    >
                      {activePlugin.active === 1 ? 'Active' : 'Disabled'}
                    </span>

                    <span
                      style={{
                        background: 'linear-gradient(135deg, #ea580c 0%, #c2410c 100%)',
                        color: '#ffffff',
                        padding: '4px 14px',
                        borderRadius: '100px',
                        fontSize: '11px',
                        fontWeight: 800,
                        letterSpacing: '0.4px',
                        textTransform: 'uppercase',
                        boxShadow: '0 2px 8px rgba(234, 88, 12, 0.3)',
                      }}
                    >
                      Rust Engine
                    </span>
                  </div>

                  <div style={{ display: 'flex', alignItems: 'center', gap: '14px', marginTop: '6px', fontSize: '13px', color: '#64748b' }}>
                    <span>Path: <strong style={{ color: '#1e293b', fontFamily: 'monospace' }}>{activePlugin.path}</strong></span>
                    <span>•</span>
                    <span>Endpoint: <strong style={{ color: '#1e293b', fontFamily: 'monospace' }}>{activePlugin.endpoint}</strong></span>
                    <span>•</span>
                    <span>Authority: <strong style={{ color: '#1e293b' }}>{activePlugin.authority}</strong></span>
                  </div>
                </div>
              </div>
            </div>

            {/* Right: Actions */}
            <div style={{ display: 'flex', alignItems: 'center', gap: '12px' }}>
              <button
                onClick={() => handleToggleActive(activePlugin.id)}
                style={{
                  display: 'flex',
                  alignItems: 'center',
                  gap: '8px',
                  padding: '11px 20px',
                  borderRadius: '14px',
                  border: 'none',
                  background: activePlugin.active === 1 ? '#fee2e2' : '#0f172a',
                  color: activePlugin.active === 1 ? '#ef4444' : '#ffffff',
                  fontWeight: 700,
                  fontSize: '13px',
                  cursor: 'pointer',
                  transition: 'all 0.2s ease',
                  boxShadow: activePlugin.active === 1 ? 'none' : '0 4px 12px rgba(15,23,42,0.15)',
                }}
              >
                {activePlugin.active === 1 ? 'Deactivate Plugin' : 'Activate Plugin'}
              </button>

              <button
                onClick={openEditSettings}
                style={{
                  display: 'flex',
                  alignItems: 'center',
                  gap: '8px',
                  padding: '11px 20px',
                  borderRadius: '14px',
                  border: '1px solid rgba(0,0,0,0.1)',
                  background: 'rgba(255,255,255,0.85)',
                  color: '#334155',
                  fontWeight: 700,
                  fontSize: '13px',
                  cursor: 'pointer',
                  transition: 'all 0.2s ease',
                }}
              >
                <Sliders size={16} />
                Settings
              </button>
            </div>
          </div>

          {/* Spacious Split View: Explorer on left (340px), Rust Studio on right */}
          <div style={{ display: 'grid', gridTemplateColumns: '340px 1fr', gap: '28px', minHeight: '660px', width: '100%' }}>
            {/* LEFT COLUMN: File & Folder Explorer */}
            <div
              className="card"
              style={{
                display: 'flex',
                flexDirection: 'column',
                gap: '20px',
                padding: '26px 22px',
                background: 'rgba(255, 255, 255, 0.75)',
                boxShadow: '0 12px 30px rgba(0, 0, 0, 0.03)',
              }}
            >
              {/* Header */}
              <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
                <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
                  <FolderOpen size={20} color="#0f172a" />
                  <span style={{ fontSize: '16px', fontWeight: 800, color: '#0f172a' }}>Files & Folders</span>
                </div>
                <span
                  style={{
                    fontSize: '12px',
                    fontWeight: 700,
                    background: 'rgba(0,0,0,0.06)',
                    color: '#475569',
                    padding: '3px 10px',
                    borderRadius: '100px',
                  }}
                >
                  {files.length} items
                </span>
              </div>

              {/* Action Buttons: Spacious and clearly separated */}
              <div style={{ display: 'grid', gridTemplateColumns: '1fr 1fr', gap: '10px' }}>
                <button
                  onClick={() => setShowNewFolderModal(true)}
                  style={{
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'center',
                    gap: '8px',
                    padding: '11px 14px',
                    borderRadius: '14px',
                    border: '1px solid rgba(0,0,0,0.08)',
                    background: '#ffffff',
                    color: '#0f172a',
                    fontSize: '12px',
                    fontWeight: 700,
                    cursor: 'pointer',
                    boxShadow: '0 2px 6px rgba(0,0,0,0.02)',
                    transition: 'all 0.15s ease',
                  }}
                  onMouseEnter={(e) => (e.currentTarget.style.borderColor = '#94a3b8')}
                  onMouseLeave={(e) => (e.currentTarget.style.borderColor = 'rgba(0,0,0,0.08)')}
                >
                  <FolderPlus size={16} color="#f59e0b" />
                  <span>New Folder</span>
                </button>

                <button
                  onClick={() => {
                    setScriptError(null);
                    setShowNewScriptModal(true);
                  }}
                  style={{
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'center',
                    gap: '8px',
                    padding: '11px 14px',
                    borderRadius: '14px',
                    border: 'none',
                    background: 'linear-gradient(135deg, #ea580c 0%, #c2410c 100%)',
                    color: '#ffffff',
                    fontSize: '12px',
                    fontWeight: 700,
                    cursor: 'pointer',
                    boxShadow: '0 4px 12px rgba(234, 88, 12, 0.28)',
                    transition: 'all 0.15s ease',
                  }}
                  onMouseEnter={(e) => (e.currentTarget.style.transform = 'translateY(-1px)')}
                  onMouseLeave={(e) => (e.currentTarget.style.transform = 'none')}
                >
                  <FilePlus size={16} />
                  <span>+ Rust (.rs)</span>
                </button>
              </div>

              {/* Breadcrumb Path Bar */}
              <div
                style={{
                  display: 'flex',
                  alignItems: 'center',
                  gap: '8px',
                  fontSize: '13px',
                  color: '#64748b',
                  background: 'rgba(0,0,0,0.03)',
                  padding: '9px 14px',
                  borderRadius: '12px',
                  border: '1px solid rgba(0,0,0,0.03)',
                }}
              >
                <span
                  onClick={() => setCurrentFolderId(null)}
                  style={{
                    cursor: 'pointer',
                    fontWeight: currentFolderId === null ? 700 : 500,
                    color: currentFolderId === null ? '#0f172a' : '#64748b',
                  }}
                >
                  root
                </span>
                {currentFolderObj && (
                  <>
                    <ChevronRight size={14} color="#94a3b8" />
                    <span style={{ fontWeight: 700, color: '#0f172a' }}>{currentFolderObj.name}</span>
                  </>
                )}
              </div>

              {/* Items List */}
              <div style={{ flex: 1, overflowY: 'auto', display: 'flex', flexDirection: 'column', gap: '8px', paddingRight: '2px' }}>
                {currentFolderId !== null && (
                  <div
                    onClick={() => setCurrentFolderId(null)}
                    style={{
                      display: 'flex',
                      alignItems: 'center',
                      gap: '10px',
                      padding: '10px 14px',
                      borderRadius: '14px',
                      cursor: 'pointer',
                      color: '#475569',
                      fontSize: '13px',
                      fontWeight: 600,
                      background: 'rgba(0,0,0,0.02)',
                    }}
                  >
                    <ArrowLeft size={15} />
                    <span>Back to root folder</span>
                  </div>
                )}

                {loadingFiles ? (
                  <div style={{ padding: '36px', textAlign: 'center', color: '#94a3b8', fontSize: '13px' }}>
                    <RefreshCw size={20} className="spin-icon" style={{ margin: '0 auto 10px auto' }} />
                    Loading files...
                  </div>
                ) : currentFolderFiles.length === 0 ? (
                  <div style={{ padding: '48px 16px', textAlign: 'center', color: '#94a3b8', fontSize: '13px' }}>
                    <p style={{ fontWeight: 600, color: '#64748b' }}>Folder is empty</p>
                    <p style={{ fontSize: '12px', marginTop: '6px' }}>Click <strong>+ Rust (.rs)</strong> above to create a new script file.</p>
                  </div>
                ) : (
                  currentFolderFiles.map((item) => {
                    const isSelected = selectedScriptFile?.id === item.id;
                    return (
                      <div
                        key={item.id}
                        onClick={() => {
                          if (item.is_folder) {
                            setCurrentFolderId(item.id);
                          } else {
                            handleSelectScript(item);
                          }
                        }}
                        style={{
                          display: 'flex',
                          alignItems: 'center',
                          justifyContent: 'space-between',
                          padding: '12px 14px',
                          borderRadius: '14px',
                          cursor: 'pointer',
                          background: isSelected
                            ? '#0f172a'
                            : item.is_folder
                            ? 'rgba(0,0,0,0.025)'
                            : 'rgba(255,255,255,0.85)',
                          color: isSelected ? '#ffffff' : '#0f172a',
                          border: isSelected ? '1px solid #0f172a' : '1px solid rgba(0,0,0,0.05)',
                          boxShadow: isSelected ? '0 4px 12px rgba(15,23,42,0.15)' : 'none',
                          transition: 'all 0.15s ease',
                        }}
                      >
                        <div style={{ display: 'flex', alignItems: 'center', gap: '12px', overflow: 'hidden' }}>
                          {item.is_folder ? (
                            <Folder size={19} color="#f59e0b" style={{ flexShrink: 0 }} />
                          ) : (
                            <div
                              style={{
                                display: 'flex',
                                alignItems: 'center',
                                justifyContent: 'center',
                                width: '26px',
                                height: '26px',
                                borderRadius: '8px',
                                background: isSelected ? '#ea580c' : 'rgba(234, 88, 12, 0.12)',
                                color: isSelected ? '#ffffff' : '#ea580c',
                                fontSize: '11px',
                                fontWeight: 800,
                                flexShrink: 0,
                              }}
                            >
                              rs
                            </div>
                          )}

                          <span
                            style={{
                              fontSize: '13.5px',
                              fontWeight: item.is_folder ? 600 : 500,
                              whiteSpace: 'nowrap',
                              overflow: 'hidden',
                              textOverflow: 'ellipsis',
                              fontFamily: item.is_folder ? 'inherit' : "'JetBrains Mono', monospace",
                            }}
                          >
                            {item.name}
                          </span>
                        </div>

                        <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
                          {item.is_folder && <ChevronRight size={15} color="#94a3b8" />}
                          <button
                            onClick={(e) => handleDeleteFileOrFolder(item, e)}
                            title="Delete"
                            style={{
                              background: 'transparent',
                              border: 'none',
                              color: isSelected ? 'rgba(255,255,255,0.6)' : '#94a3b8',
                              cursor: 'pointer',
                              padding: '4px',
                              borderRadius: '6px',
                              transition: 'color 0.15s ease',
                            }}
                            onMouseEnter={(e) => (e.currentTarget.style.color = '#ef4444')}
                            onMouseLeave={(e) =>
                              (e.currentTarget.style.color = isSelected ? 'rgba(255,255,255,0.6)' : '#94a3b8')
                            }
                          >
                            <Trash2 size={14} />
                          </button>
                        </div>
                      </div>
                    );
                  })
                )}
              </div>

              {/* Clean Bottom Status Indicator */}
              <div
                style={{
                  paddingTop: '14px',
                  borderTop: '1px solid rgba(0,0,0,0.06)',
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'space-between',
                  fontSize: '11px',
                  color: '#64748b',
                }}
              >
                <div style={{ display: 'flex', alignItems: 'center', gap: '6px' }}>
                  <span style={{ width: '7px', height: '7px', borderRadius: '50%', background: '#10b981' }} />
                  <span>ScyllaDB Synced</span>
                </div>
                <span style={{ fontWeight: 600, color: '#ea580c' }}>Only .rs scripts</span>
              </div>
            </div>

            {/* RIGHT COLUMN: Rust Code Studio & Editor */}
            <div
              className="card-dark"
              style={{
                display: 'flex',
                flexDirection: 'column',
                gap: '0px',
                padding: '0px',
                overflow: 'hidden',
                background: '#0a0e17',
                border: '1px solid rgba(255,255,255,0.1)',
                borderRadius: '28px',
                boxShadow: '0 24px 50px rgba(0,0,0,0.25)',
              }}
            >
              {selectedScriptFile ? (
                <>
                  {/* Studio Toolbar Header */}
                  <div
                    style={{
                      display: 'flex',
                      justifyContent: 'space-between',
                      alignItems: 'center',
                      padding: '18px 26px',
                      background: 'rgba(255,255,255,0.025)',
                      borderBottom: '1px solid rgba(255,255,255,0.07)',
                    }}
                  >
                    <div style={{ display: 'flex', alignItems: 'center', gap: '16px' }}>
                      {/* Active File Tab */}
                      <div
                        style={{
                          display: 'flex',
                          alignItems: 'center',
                          gap: '10px',
                          background: '#131926',
                          padding: '8px 16px',
                          borderRadius: '12px',
                          border: '1px solid rgba(255,255,255,0.08)',
                        }}
                      >
                        <div
                          style={{
                            background: '#ea580c',
                            color: '#fff',
                            width: '22px',
                            height: '22px',
                            borderRadius: '6px',
                            display: 'flex',
                            alignItems: 'center',
                            justifyContent: 'center',
                            fontSize: '10px',
                            fontWeight: 800,
                          }}
                        >
                          rs
                        </div>
                        <span style={{ fontSize: '14px', fontWeight: 700, color: '#f8fafc', fontFamily: "'JetBrains Mono', monospace" }}>
                          {selectedScriptFile.name}
                        </span>
                        {hasUnsavedChanges && (
                          <span
                            title="Unsaved changes"
                            style={{
                              width: '8px',
                              height: '8px',
                              borderRadius: '50%',
                              background: '#f59e0b',
                              marginLeft: '2px',
                            }}
                          />
                        )}
                      </div>

                      <div style={{ display: 'flex', alignItems: 'center', gap: '10px', fontSize: '12px', color: '#64748b' }}>
                        <span>Rust Runtime Engine</span>
                        <span>•</span>
                        <span>UTF-8</span>
                      </div>
                    </div>

                    {/* Toolbar Actions */}
                    <div style={{ display: 'flex', alignItems: 'center', gap: '12px' }}>
                      {formatMessage && (
                        <span
                          style={{
                            fontSize: '12px',
                            fontWeight: 600,
                            color: '#38bdf8',
                            display: 'flex',
                            alignItems: 'center',
                            gap: '5px',
                            background: 'rgba(56, 189, 248, 0.1)',
                            padding: '6px 12px',
                            borderRadius: '10px',
                            border: '1px solid rgba(56, 189, 248, 0.25)',
                          }}
                        >
                          <Sparkles size={14} />
                          {formatMessage}
                        </span>
                      )}

                      {saveMessage && (
                        <span
                          style={{
                            fontSize: '12px',
                            fontWeight: 600,
                            color: '#10b981',
                            display: 'flex',
                            alignItems: 'center',
                            gap: '5px',
                            background: 'rgba(16, 185, 129, 0.1)',
                            padding: '6px 12px',
                            borderRadius: '10px',
                          }}
                        >
                          <Check size={14} />
                          {saveMessage}
                        </span>
                      )}

                      {/* Format Rust code with rustfmt */}
                      <button
                        onClick={handleFormatRust}
                        disabled={isFormatting}
                        title="Auto-format Rust code using rustfmt (Shift+Alt+F)"
                        style={{
                          display: 'flex',
                          alignItems: 'center',
                          gap: '6px',
                          padding: '9px 16px',
                          borderRadius: '12px',
                          border: '1px solid rgba(234, 88, 12, 0.35)',
                          background: 'rgba(234, 88, 12, 0.12)',
                          color: '#fb923c',
                          fontSize: '12px',
                          fontWeight: 700,
                          cursor: isFormatting ? 'not-allowed' : 'pointer',
                          transition: 'all 0.2s ease',
                        }}
                        onMouseEnter={(e) => (e.currentTarget.style.background = 'rgba(234, 88, 12, 0.2)')}
                        onMouseLeave={(e) => (e.currentTarget.style.background = 'rgba(234, 88, 12, 0.12)')}
                      >
                        <Wand2 size={14} className={isFormatting ? 'spin-icon' : ''} />
                        <span>{isFormatting ? 'Formatting...' : 'Format (rustfmt)'}</span>
                      </button>

                      <button
                        onClick={handleCopyCode}
                        title="Copy code to clipboard"
                        style={{
                          display: 'flex',
                          alignItems: 'center',
                          gap: '6px',
                          padding: '9px 14px',
                          borderRadius: '12px',
                          border: '1px solid rgba(255,255,255,0.1)',
                          background: 'rgba(255,255,255,0.05)',
                          color: '#94a3b8',
                          fontSize: '12px',
                          fontWeight: 600,
                          cursor: 'pointer',
                          transition: 'all 0.2s ease',
                        }}
                      >
                        <Copy size={14} />
                        {copiedCode ? 'Copied' : 'Copy'}
                      </button>

                      <button
                        onClick={handleSaveScript}
                        disabled={isSaving}
                        style={{
                          display: 'flex',
                          alignItems: 'center',
                          gap: '8px',
                          padding: '9px 20px',
                          borderRadius: '12px',
                          border: 'none',
                          background: hasUnsavedChanges
                            ? 'linear-gradient(135deg, #ea580c 0%, #c2410c 100%)'
                            : '#1e293b',
                          color: '#ffffff',
                          fontWeight: 700,
                          fontSize: '13px',
                          cursor: isSaving ? 'not-allowed' : 'pointer',
                          transition: 'all 0.2s ease',
                          boxShadow: hasUnsavedChanges ? '0 4px 14px rgba(234, 88, 12, 0.35)' : 'none',
                        }}
                      >
                        <Save size={15} />
                        <span>{isSaving ? 'Saving...' : 'Save Script (Ctrl+S)'}</span>
                      </button>
                    </div>
                  </div>

                  {/* Code Editor Body - Powered by Monaco */}
                  <div style={{ flex: 1, display: 'flex', position: 'relative', minHeight: '560px', background: '#090d16' }}>
                    {loadingContent ? (
                      <div
                        style={{
                          flex: 1,
                          display: 'flex',
                          alignItems: 'center',
                          justifyContent: 'center',
                          color: '#64748b',
                          fontSize: '14px',
                          gap: '10px',
                        }}
                      >
                        <RefreshCw size={20} className="spin-icon" />
                        Loading script from ScyllaDB...
                      </div>
                    ) : (
                      <RustCodeEditor
                        code={scriptContent}
                        onChange={setScriptContent}
                        onSave={handleSaveScript}
                        filename={selectedScriptFile.name}
                        apiUrl={apiUrl}
                      />
                    )}
                  </div>

                  {/* Editor Bottom Status Bar */}
                  <div
                    style={{
                      display: 'flex',
                      justifyContent: 'space-between',
                      alignItems: 'center',
                      padding: '10px 24px',
                      background: '#070a10',
                      borderTop: '1px solid rgba(255,255,255,0.06)',
                      fontSize: '12px',
                      color: '#64748b',
                    }}
                  >
                    <div style={{ display: 'flex', alignItems: 'center', gap: '16px' }}>
                      <span>Lines: <strong style={{ color: '#94a3b8' }}>{scriptLineCount}</strong></span>
                      <span>•</span>
                      <span>Length: <strong style={{ color: '#94a3b8' }}>{scriptCharCount} chars</strong></span>
                      <span>•</span>
                      <span>Encoding: <strong style={{ color: '#94a3b8' }}>UTF-8</strong></span>
                    </div>

                    <div style={{ display: 'flex', alignItems: 'center', gap: '14px' }}>
                      <span style={{ color: '#ea580c', fontWeight: 700 }}>Rust Language Mode (.rs)</span>
                      <span style={{ width: '6px', height: '6px', borderRadius: '50%', background: '#10b981' }} />
                    </div>
                  </div>
                </>
              ) : (
                /* Empty state when no script selected */
                <div
                  style={{
                    flex: 1,
                    display: 'flex',
                    flexDirection: 'column',
                    alignItems: 'center',
                    justifyContent: 'center',
                    gap: '20px',
                    padding: '60px 32px',
                    textAlign: 'center',
                  }}
                >
                  <div
                    style={{
                      width: '76px',
                      height: '76px',
                      borderRadius: '26px',
                      background: 'rgba(234, 88, 12, 0.1)',
                      border: '1px solid rgba(234, 88, 12, 0.25)',
                      display: 'flex',
                      alignItems: 'center',
                      justifyContent: 'center',
                      color: '#ea580c',
                    }}
                  >
                    <Code2 size={38} />
                  </div>

                  <div>
                    <h3 style={{ fontSize: '20px', fontWeight: 800, color: '#f8fafc' }}>
                      Anteiku Rust Code Studio
                    </h3>
                    <p style={{ color: '#64748b', fontSize: '14px', maxWidth: '420px', marginTop: '8px', lineHeight: '1.6' }}>
                      Select a Rust script (<code>.rs</code>) from the explorer on the left to start editing, or create a new script file.
                    </p>
                  </div>

                  <button
                    onClick={() => {
                      setScriptError(null);
                      setShowNewScriptModal(true);
                    }}
                    style={{
                      display: 'flex',
                      alignItems: 'center',
                      gap: '10px',
                      padding: '12px 24px',
                      borderRadius: '16px',
                      border: 'none',
                      background: 'linear-gradient(135deg, #ea580c 0%, #c2410c 100%)',
                      color: '#ffffff',
                      fontWeight: 700,
                      fontSize: '13px',
                      cursor: 'pointer',
                      boxShadow: '0 4px 16px rgba(234, 88, 12, 0.35)',
                    }}
                  >
                    <FilePlus size={17} />
                    Create New Rust Script (.rs)
                  </button>
                </div>
              )}
            </div>
          </div>
        </div>
      ) : (
        /* ==========================================================
           VIEW B: MAIN PLUGINS DASHBOARD & CARDS
           ========================================================== */
        <div style={{ display: 'flex', flexDirection: 'column', gap: '28px', width: '100%' }}>
          {/* Top Banner */}
          <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', flexWrap: 'wrap', gap: '20px' }}>
            <div>
              <div style={{ display: 'flex', alignItems: 'center', gap: '12px' }}>
                <h1 className="welcome-title">Plugin Management</h1>
                <span
                  style={{
                    fontSize: '11px',
                    fontWeight: 800,
                    letterSpacing: '0.5px',
                    textTransform: 'uppercase',
                    background: 'linear-gradient(135deg, #ea580c 0%, #c2410c 100%)',
                    color: '#fff',
                    padding: '5px 12px',
                    borderRadius: '100px',
                    boxShadow: '0 2px 8px rgba(234, 88, 12, 0.35)',
                  }}
                >
                  Rust Native Engine
                </span>
              </div>
              <p style={{ color: '#64748b', fontSize: '15px', marginTop: '6px' }}>
                Direct ScyllaDB-backed runtime extensions, folder tree management, and strict Rust (.rs) scripts.
              </p>
            </div>

            <div style={{ display: 'flex', alignItems: 'center', gap: '14px' }}>
              {/* Search */}
              <div
                style={{
                  display: 'flex',
                  alignItems: 'center',
                  gap: '10px',
                  background: 'rgba(255, 255, 255, 0.75)',
                  padding: '12px 20px',
                  borderRadius: '18px',
                  border: '1px solid rgba(255,255,255,0.85)',
                  boxShadow: '0 4px 12px rgba(0,0,0,0.03)',
                }}
              >
                <Search size={18} color="#64748b" />
                <input
                  type="text"
                  placeholder="Search plugins..."
                  value={search}
                  onChange={(e) => setSearch(e.target.value)}
                  style={{ border: 'none', background: 'transparent', outline: 'none', fontSize: '14px', width: '180px' }}
                />
              </div>

              {/* Refresh */}
              <button
                onClick={fetchPlugins}
                title="Refresh from ScyllaDB"
                style={{
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'center',
                  width: '46px',
                  height: '46px',
                  borderRadius: '16px',
                  border: '1px solid rgba(255,255,255,0.85)',
                  background: 'rgba(255,255,255,0.75)',
                  color: '#334155',
                  cursor: 'pointer',
                  transition: 'all 0.2s ease',
                }}
              >
                <RefreshCw size={18} className={loading ? 'spin-icon' : ''} />
              </button>

              {/* New Plugin */}
              <button
                onClick={() => setShowNewPluginModal(true)}
                style={{
                  display: 'flex',
                  alignItems: 'center',
                  gap: '8px',
                  padding: '12px 22px',
                  borderRadius: '18px',
                  border: 'none',
                  background: '#0f172a',
                  color: '#ffffff',
                  fontWeight: 700,
                  fontSize: '14px',
                  cursor: 'pointer',
                  boxShadow: '0 6px 18px rgba(15, 23, 42, 0.22)',
                  transition: 'all 0.2s ease',
                }}
              >
                <Plus size={18} />
                Create Plugin
              </button>
            </div>
          </div>

          {/* Error Banner */}
          {errorBanner && (
            <div
              style={{
                background: 'rgba(239, 68, 68, 0.1)',
                border: '1px solid rgba(239, 68, 68, 0.3)',
                padding: '14px 20px',
                borderRadius: '18px',
                display: 'flex',
                alignItems: 'center',
                gap: '12px',
                color: '#b91c1c',
                fontSize: '14px',
                fontWeight: 600,
              }}
            >
              <AlertCircle size={20} />
              <span>{errorBanner}</span>
            </div>
          )}

          {/* Cards Grid */}
          {loading ? (
            <div style={{ padding: '80px', textAlign: 'center', color: '#64748b' }}>
              <RefreshCw size={32} className="spin-icon" style={{ margin: '0 auto 16px auto' }} />
              <p style={{ fontWeight: 700, fontSize: '15px' }}>Loading plugins from ScyllaDB...</p>
            </div>
          ) : filteredPlugins.length === 0 ? (
            <div
              className="card"
              style={{
                padding: '70px 32px',
                textAlign: 'center',
                display: 'flex',
                flexDirection: 'column',
                alignItems: 'center',
                gap: '14px',
              }}
            >
              <Package size={48} color="#94a3b8" />
              <h3 style={{ fontSize: '20px', fontWeight: 800, color: '#0f172a' }}>No plugins found</h3>
              <p style={{ fontSize: '14px', color: '#64748b', maxWidth: '420px', lineHeight: '1.6' }}>
                There are no plugins matching your query in ScyllaDB. Create a new plugin to start managing runtime extensions.
              </p>
              <button
                onClick={() => setShowNewPluginModal(true)}
                style={{
                  display: 'flex',
                  alignItems: 'center',
                  gap: '8px',
                  padding: '12px 24px',
                  borderRadius: '16px',
                  border: 'none',
                  background: '#0f172a',
                  color: '#ffffff',
                  fontWeight: 700,
                  fontSize: '14px',
                  cursor: 'pointer',
                  marginTop: '12px',
                }}
              >
                <Plus size={18} />
                Create First Plugin
              </button>
            </div>
          ) : (
            <div style={{ display: 'grid', gridTemplateColumns: 'repeat(auto-fill, minmax(380px, 1fr))', gap: '28px' }}>
              {filteredPlugins.map((plugin) => (
                <div
                  key={plugin.id}
                  className="card"
                  style={{
                    display: 'flex',
                    flexDirection: 'column',
                    justifyContent: 'space-between',
                    gap: '20px',
                    padding: '28px',
                    cursor: 'pointer',
                    transition: 'all 0.2s ease',
                  }}
                  onClick={() => openWorkspace(plugin)}
                  onMouseEnter={(e) => (e.currentTarget.style.transform = 'translateY(-2px)')}
                  onMouseLeave={(e) => (e.currentTarget.style.transform = 'none')}
                >
                  <div>
                    {/* Card Top Row */}
                    <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'flex-start', marginBottom: '16px' }}>
                      <div style={{ display: 'flex', alignItems: 'center', gap: '14px' }}>
                        <div
                          style={{
                            background: '#0f172a',
                            padding: '12px',
                            borderRadius: '18px',
                            color: '#fff',
                            boxShadow: '0 6px 14px rgba(15,23,42,0.18)',
                          }}
                        >
                          <Package size={24} />
                        </div>
                        <div>
                          <h3 style={{ fontSize: '17px', fontWeight: 800, color: '#0f172a' }}>{plugin.name}</h3>
                          <div style={{ display: 'flex', alignItems: 'center', gap: '8px', marginTop: '3px' }}>
                            <span style={{ fontSize: '12px', color: '#64748b', fontWeight: 700 }}>{plugin.version}</span>
                            <span style={{ fontSize: '12px', color: '#cbd5e1' }}>•</span>
                            <span style={{ fontSize: '12px', color: '#64748b' }}>{plugin.authority}</span>
                          </div>
                        </div>
                      </div>

                      <span className={`badge ${plugin.active === 1 ? 'badge-green' : 'badge-yellow'}`} style={{ padding: '4px 12px' }}>
                        {plugin.active === 1 ? 'Active' : 'Disabled'}
                      </span>
                    </div>

                    <p style={{ fontSize: '13.5px', color: '#475569', lineHeight: '1.6' }}>
                      {plugin.description}
                    </p>

                    <div style={{ marginTop: '16px', display: 'flex', alignItems: 'center', gap: '10px' }}>
                      <span
                        style={{
                          background: 'rgba(234, 88, 12, 0.1)',
                          color: '#ea580c',
                          padding: '4px 10px',
                          borderRadius: '8px',
                          fontSize: '11px',
                          fontWeight: 800,
                        }}
                      >
                        Rust (.rs)
                      </span>
                      <span
                        style={{
                          background: 'rgba(0,0,0,0.04)',
                          color: '#64748b',
                          padding: '4px 10px',
                          borderRadius: '8px',
                          fontSize: '11px',
                          fontFamily: 'monospace',
                        }}
                      >
                        {plugin.path}
                      </span>
                    </div>
                  </div>

                  {/* Card Bottom Actions */}
                  <div
                    style={{
                      display: 'flex',
                      justifyContent: 'space-between',
                      alignItems: 'center',
                      borderTop: '1px solid rgba(0,0,0,0.06)',
                      paddingTop: '18px',
                    }}
                  >
                    <button
                      onClick={(e) => {
                        e.stopPropagation();
                        openWorkspace(plugin);
                      }}
                      style={{
                        display: 'flex',
                        alignItems: 'center',
                        gap: '8px',
                        padding: '10px 18px',
                        borderRadius: '14px',
                        border: 'none',
                        background: '#0f172a',
                        color: '#ffffff',
                        fontWeight: 700,
                        fontSize: '13px',
                        cursor: 'pointer',
                        transition: 'all 0.15s ease',
                      }}
                    >
                      <FolderOpen size={15} />
                      Files & Scripts
                    </button>

                    <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
                      <button
                        onClick={(e) => handleToggleActive(plugin.id, e)}
                        style={{
                          display: 'flex',
                          alignItems: 'center',
                          gap: '6px',
                          padding: '10px 16px',
                          borderRadius: '14px',
                          border: 'none',
                          background: plugin.active === 1 ? '#fee2e2' : 'rgba(15,23,42,0.08)',
                          color: plugin.active === 1 ? '#ef4444' : '#0f172a',
                          fontWeight: 700,
                          fontSize: '13px',
                          cursor: 'pointer',
                        }}
                      >
                        {plugin.active === 1 ? 'Disable' : 'Enable'}
                      </button>

                      <button
                        onClick={(e) => handleDeletePlugin(plugin.id, e)}
                        title="Delete Plugin"
                        style={{
                          background: 'transparent',
                          border: 'none',
                          color: '#94a3b8',
                          cursor: 'pointer',
                          padding: '8px',
                          borderRadius: '10px',
                        }}
                        onMouseEnter={(e) => (e.currentTarget.style.color = '#ef4444')}
                        onMouseLeave={(e) => (e.currentTarget.style.color = '#94a3b8')}
                      >
                        <Trash2 size={16} />
                      </button>
                    </div>
                  </div>
                </div>
              ))}
            </div>
          )}
        </div>
      )}

      {/* ==========================================================
          MODAL: CREATE NEW PLUGIN
          ========================================================== */}
      {showNewPluginModal && (
        <div
          style={{
            position: 'fixed',
            inset: 0,
            background: 'rgba(0, 0, 0, 0.45)',
            backdropFilter: 'blur(8px)',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
            zIndex: 999,
          }}
          onClick={() => setShowNewPluginModal(false)}
        >
          <div
            className="card"
            style={{
              width: '520px',
              maxWidth: '90vw',
              padding: '32px',
              background: '#ffffff',
              boxShadow: '0 24px 60px rgba(0, 0, 0, 0.22)',
              borderRadius: '28px',
            }}
            onClick={(e) => e.stopPropagation()}
          >
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginBottom: '22px' }}>
              <div style={{ display: 'flex', alignItems: 'center', gap: '12px' }}>
                <Package size={24} color="#0f172a" />
                <h3 style={{ fontSize: '20px', fontWeight: 800, color: '#0f172a' }}>Create New Plugin</h3>
              </div>
              <button
                onClick={() => setShowNewPluginModal(false)}
                style={{ background: 'transparent', border: 'none', cursor: 'pointer', color: '#64748b' }}
              >
                <X size={20} />
              </button>
            </div>

            <form onSubmit={handleCreatePlugin} style={{ display: 'flex', flexDirection: 'column', gap: '16px' }}>
              <div>
                <label style={{ fontSize: '13px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                  Plugin Name *
                </label>
                <input
                  type="text"
                  placeholder="e.g. Memory Watcher"
                  value={newPluginName}
                  onChange={(e) => {
                    setNewPluginName(e.target.value);
                    if (!newPluginPath) {
                      setNewPluginPath(e.target.value.toLowerCase().replace(/[^a-z0-9_-]/g, '-'));
                    }
                  }}
                  required
                  style={{
                    width: '100%',
                    padding: '12px 16px',
                    borderRadius: '14px',
                    border: '1px solid #cbd5e1',
                    fontSize: '14px',
                    outline: 'none',
                  }}
                />
              </div>

              <div>
                <label style={{ fontSize: '13px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                  Path / Slug
                </label>
                <input
                  type="text"
                  placeholder="e.g. memory-watcher"
                  value={newPluginPath}
                  onChange={(e) => setNewPluginPath(e.target.value)}
                  style={{
                    width: '100%',
                    padding: '12px 16px',
                    borderRadius: '14px',
                    border: '1px solid #cbd5e1',
                    fontSize: '14px',
                    outline: 'none',
                  }}
                />
              </div>

              <div>
                <label style={{ fontSize: '13px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                  Description
                </label>
                <textarea
                  placeholder="Plugin description..."
                  value={newPluginDesc}
                  onChange={(e) => setNewPluginDesc(e.target.value)}
                  rows={3}
                  style={{
                    width: '100%',
                    padding: '12px 16px',
                    borderRadius: '14px',
                    border: '1px solid #cbd5e1',
                    fontSize: '13.5px',
                    outline: 'none',
                    resize: 'none',
                    lineHeight: '1.5',
                  }}
                />
              </div>

              <div style={{ display: 'grid', gridTemplateColumns: '1fr 1fr', gap: '14px' }}>
                <div>
                  <label style={{ fontSize: '13px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                    Version
                  </label>
                  <input
                    type="text"
                    value={newPluginVersion}
                    onChange={(e) => setNewPluginVersion(e.target.value)}
                    style={{
                      width: '100%',
                      padding: '12px 16px',
                      borderRadius: '14px',
                      border: '1px solid #cbd5e1',
                      fontSize: '14px',
                      outline: 'none',
                    }}
                  />
                </div>
                <div>
                  <label style={{ fontSize: '13px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                    Authority
                  </label>
                  <input
                    type="text"
                    value={newPluginAuthority}
                    onChange={(e) => setNewPluginAuthority(e.target.value)}
                    style={{
                      width: '100%',
                      padding: '12px 16px',
                      borderRadius: '14px',
                      border: '1px solid #cbd5e1',
                      fontSize: '14px',
                      outline: 'none',
                    }}
                  />
                </div>
              </div>

              <div
                style={{
                  background: 'rgba(234, 88, 12, 0.08)',
                  padding: '12px 16px',
                  borderRadius: '14px',
                  fontSize: '12px',
                  color: '#9a3412',
                  lineHeight: '1.5',
                }}
              >
                Note: Creating this plugin will automatically initialize an entrypoint <code>main.rs</code> Rust script file.
              </div>

              <div style={{ display: 'flex', justifyContent: 'flex-end', gap: '12px', marginTop: '10px' }}>
                <button
                  type="button"
                  onClick={() => setShowNewPluginModal(false)}
                  style={{
                    padding: '12px 20px',
                    borderRadius: '14px',
                    border: 'none',
                    background: '#f1f5f9',
                    color: '#475569',
                    fontWeight: 700,
                    fontSize: '13.5px',
                    cursor: 'pointer',
                  }}
                >
                  Cancel
                </button>
                <button
                  type="submit"
                  disabled={creatingPlugin}
                  style={{
                    padding: '12px 24px',
                    borderRadius: '14px',
                    border: 'none',
                    background: '#0f172a',
                    color: '#ffffff',
                    fontWeight: 700,
                    fontSize: '13.5px',
                    cursor: creatingPlugin ? 'not-allowed' : 'pointer',
                  }}
                >
                  {creatingPlugin ? 'Creating...' : 'Create Plugin'}
                </button>
              </div>
            </form>
          </div>
        </div>
      )}

      {/* ==========================================================
          MODAL: PLUGIN SETTINGS
          ========================================================== */}
      {showSettingsModal && activePlugin && (
        <div
          style={{
            position: 'fixed',
            inset: 0,
            background: 'rgba(0, 0, 0, 0.45)',
            backdropFilter: 'blur(8px)',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
            zIndex: 999,
          }}
          onClick={() => setShowSettingsModal(false)}
        >
          <div
            className="card"
            style={{
              width: '520px',
              maxWidth: '90vw',
              padding: '32px',
              background: '#ffffff',
              boxShadow: '0 24px 60px rgba(0, 0, 0, 0.22)',
              borderRadius: '28px',
            }}
            onClick={(e) => e.stopPropagation()}
          >
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginBottom: '22px' }}>
              <div style={{ display: 'flex', alignItems: 'center', gap: '12px' }}>
                <Sliders size={22} color="#0f172a" />
                <h3 style={{ fontSize: '20px', fontWeight: 800, color: '#0f172a' }}>Plugin Configuration</h3>
              </div>
              <button
                onClick={() => setShowSettingsModal(false)}
                style={{ background: 'transparent', border: 'none', cursor: 'pointer', color: '#64748b' }}
              >
                <X size={20} />
              </button>
            </div>

            <form onSubmit={handleSaveSettings} style={{ display: 'flex', flexDirection: 'column', gap: '16px' }}>
              <div>
                <label style={{ fontSize: '13px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                  Plugin Name
                </label>
                <input
                  type="text"
                  value={editName}
                  onChange={(e) => setEditName(e.target.value)}
                  required
                  style={{
                    width: '100%',
                    padding: '12px 16px',
                    borderRadius: '14px',
                    border: '1px solid #cbd5e1',
                    fontSize: '14px',
                    outline: 'none',
                  }}
                />
              </div>

              <div>
                <label style={{ fontSize: '13px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                  Endpoint
                </label>
                <input
                  type="text"
                  value={editEndpoint}
                  onChange={(e) => setEditEndpoint(e.target.value)}
                  style={{
                    width: '100%',
                    padding: '12px 16px',
                    borderRadius: '14px',
                    border: '1px solid #cbd5e1',
                    fontSize: '14px',
                    outline: 'none',
                  }}
                />
              </div>

              <div>
                <label style={{ fontSize: '13px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                  Description
                </label>
                <textarea
                  value={editDesc}
                  onChange={(e) => setEditDesc(e.target.value)}
                  rows={3}
                  style={{
                    width: '100%',
                    padding: '12px 16px',
                    borderRadius: '14px',
                    border: '1px solid #cbd5e1',
                    fontSize: '13.5px',
                    outline: 'none',
                    resize: 'none',
                    lineHeight: '1.5',
                  }}
                />
              </div>

              <div style={{ display: 'grid', gridTemplateColumns: '1fr 1fr', gap: '14px' }}>
                <div>
                  <label style={{ fontSize: '13px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                    Version
                  </label>
                  <input
                    type="text"
                    value={editVersion}
                    onChange={(e) => setEditVersion(e.target.value)}
                    style={{
                      width: '100%',
                      padding: '12px 16px',
                      borderRadius: '14px',
                      border: '1px solid #cbd5e1',
                      fontSize: '14px',
                      outline: 'none',
                    }}
                  />
                </div>
                <div>
                  <label style={{ fontSize: '13px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                    Authority
                  </label>
                  <input
                    type="text"
                    value={editAuthority}
                    onChange={(e) => setEditAuthority(e.target.value)}
                    style={{
                      width: '100%',
                      padding: '12px 16px',
                      borderRadius: '14px',
                      border: '1px solid #cbd5e1',
                      fontSize: '14px',
                      outline: 'none',
                    }}
                  />
                </div>
              </div>

              <div style={{ display: 'flex', justifyContent: 'flex-end', gap: '12px', marginTop: '10px' }}>
                <button
                  type="button"
                  onClick={() => setShowSettingsModal(false)}
                  style={{
                    padding: '12px 20px',
                    borderRadius: '14px',
                    border: 'none',
                    background: '#f1f5f9',
                    color: '#475569',
                    fontWeight: 700,
                    fontSize: '13.5px',
                    cursor: 'pointer',
                  }}
                >
                  Cancel
                </button>
                <button
                  type="submit"
                  disabled={savingSettings}
                  style={{
                    padding: '12px 24px',
                    borderRadius: '14px',
                    border: 'none',
                    background: '#0f172a',
                    color: '#ffffff',
                    fontWeight: 700,
                    fontSize: '13.5px',
                    cursor: savingSettings ? 'not-allowed' : 'pointer',
                  }}
                >
                  {savingSettings ? 'Saving...' : 'Save Settings'}
                </button>
              </div>
            </form>
          </div>
        </div>
      )}

      {/* ==========================================================
          MODAL: CREATE NEW FOLDER
          ========================================================== */}
      {showNewFolderModal && activePlugin && (
        <div
          style={{
            position: 'fixed',
            inset: 0,
            background: 'rgba(0, 0, 0, 0.45)',
            backdropFilter: 'blur(8px)',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
            zIndex: 999,
          }}
          onClick={() => setShowNewFolderModal(false)}
        >
          <div
            className="card"
            style={{
              width: '440px',
              maxWidth: '90vw',
              padding: '28px',
              background: '#ffffff',
              boxShadow: '0 24px 60px rgba(0, 0, 0, 0.22)',
              borderRadius: '26px',
            }}
            onClick={(e) => e.stopPropagation()}
          >
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginBottom: '20px' }}>
              <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
                <FolderPlus size={20} color="#f59e0b" />
                <h3 style={{ fontSize: '18px', fontWeight: 800, color: '#0f172a' }}>New Folder</h3>
              </div>
              <button
                onClick={() => setShowNewFolderModal(false)}
                style={{ background: 'transparent', border: 'none', cursor: 'pointer', color: '#64748b' }}
              >
                <X size={18} />
              </button>
            </div>

            <form onSubmit={handleCreateFolder} style={{ display: 'flex', flexDirection: 'column', gap: '16px' }}>
              <div>
                <label style={{ fontSize: '13px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                  Folder Name
                </label>
                <input
                  type="text"
                  placeholder="e.g. modules, handlers, utils"
                  value={newFolderName}
                  onChange={(e) => setNewFolderName(e.target.value)}
                  autoFocus
                  required
                  style={{
                    width: '100%',
                    padding: '12px 16px',
                    borderRadius: '14px',
                    border: '1px solid #cbd5e1',
                    fontSize: '14px',
                    outline: 'none',
                  }}
                />
              </div>

              <div style={{ fontSize: '12.5px', color: '#64748b' }}>
                Creating inside: <strong>{currentFolderObj ? currentFolderObj.name : 'root directory'}</strong>
              </div>

              <div style={{ display: 'flex', justifyContent: 'flex-end', gap: '10px', marginTop: '8px' }}>
                <button
                  type="button"
                  onClick={() => setShowNewFolderModal(false)}
                  style={{
                    padding: '10px 18px',
                    borderRadius: '12px',
                    border: 'none',
                    background: '#f1f5f9',
                    color: '#475569',
                    fontWeight: 700,
                    fontSize: '13px',
                    cursor: 'pointer',
                  }}
                >
                  Cancel
                </button>
                <button
                  type="submit"
                  disabled={creatingFolder}
                  style={{
                    padding: '10px 22px',
                    borderRadius: '12px',
                    border: 'none',
                    background: '#0f172a',
                    color: '#ffffff',
                    fontWeight: 700,
                    fontSize: '13px',
                    cursor: creatingFolder ? 'not-allowed' : 'pointer',
                  }}
                >
                  {creatingFolder ? 'Creating...' : 'Create Folder'}
                </button>
              </div>
            </form>
          </div>
        </div>
      )}

      {/* ==========================================================
          MODAL: CREATE NEW RUST SCRIPT (.rs ONLY)
          ========================================================== */}
      {showNewScriptModal && activePlugin && (
        <div
          style={{
            position: 'fixed',
            inset: 0,
            background: 'rgba(0, 0, 0, 0.45)',
            backdropFilter: 'blur(8px)',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
            zIndex: 999,
          }}
          onClick={() => setShowNewScriptModal(false)}
        >
          <div
            className="card"
            style={{
              width: '500px',
              maxWidth: '90vw',
              padding: '30px',
              background: '#ffffff',
              boxShadow: '0 24px 60px rgba(0, 0, 0, 0.22)',
              borderRadius: '26px',
            }}
            onClick={(e) => e.stopPropagation()}
          >
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginBottom: '20px' }}>
              <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
                <div
                  style={{
                    width: '28px',
                    height: '28px',
                    borderRadius: '8px',
                    background: '#ea580c',
                    color: '#fff',
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'center',
                    fontSize: '11px',
                    fontWeight: 800,
                  }}
                >
                  rs
                </div>
                <h3 style={{ fontSize: '19px', fontWeight: 800, color: '#0f172a' }}>
                  New Rust Script (.rs)
                </h3>
              </div>
              <button
                onClick={() => setShowNewScriptModal(false)}
                style={{ background: 'transparent', border: 'none', cursor: 'pointer', color: '#64748b' }}
              >
                <X size={18} />
              </button>
            </div>

            {scriptError && (
              <div
                style={{
                  background: 'rgba(239, 68, 68, 0.1)',
                  border: '1px solid rgba(239, 68, 68, 0.3)',
                  padding: '10px 14px',
                  borderRadius: '12px',
                  color: '#b91c1c',
                  fontSize: '13px',
                  marginBottom: '14px',
                  display: 'flex',
                  alignItems: 'center',
                  gap: '8px',
                  fontWeight: 600,
                }}
              >
                <AlertCircle size={16} />
                <span>{scriptError}</span>
              </div>
            )}

            <form onSubmit={handleCreateScript} style={{ display: 'flex', flexDirection: 'column', gap: '16px' }}>
              <div>
                <label style={{ fontSize: '13px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                  Script Filename (Rust only) *
                </label>
                <div
                  style={{
                    display: 'flex',
                    alignItems: 'center',
                    border: '1px solid #cbd5e1',
                    borderRadius: '14px',
                    overflow: 'hidden',
                    background: '#f8fafc',
                  }}
                >
                  <input
                    type="text"
                    placeholder="e.g. processor, listener, engine"
                    value={newScriptName}
                    onChange={(e) => setNewScriptName(e.target.value)}
                    autoFocus
                    required
                    style={{
                      flex: 1,
                      padding: '12px 16px',
                      border: 'none',
                      background: 'transparent',
                      fontSize: '14.5px',
                      outline: 'none',
                      fontFamily: "'JetBrains Mono', monospace",
                    }}
                  />
                  <div
                    style={{
                      background: '#ea580c',
                      color: '#ffffff',
                      fontWeight: 800,
                      fontSize: '13px',
                      padding: '12px 18px',
                      letterSpacing: '0.5px',
                    }}
                  >
                    .rs
                  </div>
                </div>
                <span style={{ fontSize: '12px', color: '#64748b', marginTop: '6px', display: 'block' }}>
                  Strict rule: All script files must use the <strong>.rs</strong> extension. Non-Rust files will be rejected.
                </span>
              </div>

              <div>
                <label style={{ fontSize: '13px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '8px' }}>
                  Starter Template
                </label>
                <div style={{ display: 'grid', gridTemplateColumns: 'repeat(3, 1fr)', gap: '10px' }}>
                  {[
                    { id: 'module', label: 'Module Engine' },
                    { id: 'hook', label: 'Event Hook' },
                    { id: 'blank', label: 'Minimal / Blank' },
                  ].map((tpl) => (
                    <div
                      key={tpl.id}
                      onClick={() => setScriptTemplate(tpl.id as any)}
                      style={{
                        padding: '10px 12px',
                        borderRadius: '12px',
                        border: scriptTemplate === tpl.id ? '2px solid #ea580c' : '1px solid #e2e8f0',
                        background: scriptTemplate === tpl.id ? 'rgba(234, 88, 12, 0.06)' : '#ffffff',
                        textAlign: 'center',
                        fontSize: '12px',
                        fontWeight: 700,
                        cursor: 'pointer',
                        color: scriptTemplate === tpl.id ? '#ea580c' : '#475569',
                        transition: 'all 0.15s ease',
                      }}
                    >
                      {tpl.label}
                    </div>
                  ))}
                </div>
              </div>

              <div style={{ fontSize: '12.5px', color: '#64748b' }}>
                Destination: <strong>{currentFolderObj ? currentFolderObj.name : 'root directory'}</strong>
              </div>

              <div style={{ display: 'flex', justifyContent: 'flex-end', gap: '10px', marginTop: '8px' }}>
                <button
                  type="button"
                  onClick={() => setShowNewScriptModal(false)}
                  style={{
                    padding: '10px 18px',
                    borderRadius: '12px',
                    border: 'none',
                    background: '#f1f5f9',
                    color: '#475569',
                    fontWeight: 700,
                    fontSize: '13px',
                    cursor: 'pointer',
                  }}
                >
                  Cancel
                </button>
                <button
                  type="submit"
                  disabled={creatingScript}
                  style={{
                    padding: '10px 22px',
                    borderRadius: '12px',
                    border: 'none',
                    background: 'linear-gradient(135deg, #ea580c 0%, #c2410c 100%)',
                    color: '#ffffff',
                    fontWeight: 700,
                    fontSize: '13px',
                    cursor: creatingScript ? 'not-allowed' : 'pointer',
                    boxShadow: '0 4px 12px rgba(234, 88, 12, 0.3)',
                  }}
                >
                  {creatingScript ? 'Creating...' : 'Create Rust Script (.rs)'}
                </button>
              </div>
            </form>
          </div>
        </div>
      )}

      {/* ==========================================================
          MODAL: CONFIRMATION / DELETE DIALOG
          ========================================================== */}
      {confirmModal.isOpen && (
        <div
          style={{
            position: 'fixed',
            inset: 0,
            background: 'rgba(0, 0, 0, 0.45)',
            backdropFilter: 'blur(10px)',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
            zIndex: 1000,
          }}
          onClick={closeConfirmModal}
        >
          <div
            className="card"
            style={{
              width: '440px',
              maxWidth: '90vw',
              padding: '28px',
              background: '#ffffff',
              boxShadow: '0 25px 60px rgba(0, 0, 0, 0.25)',
              borderRadius: '26px',
              border: '1px solid rgba(255, 255, 255, 0.9)',
            }}
            onClick={(e) => e.stopPropagation()}
          >
            <div style={{ display: 'flex', alignItems: 'flex-start', gap: '16px', marginBottom: '16px' }}>
              <div
                style={{
                  width: '46px',
                  height: '46px',
                  borderRadius: '16px',
                  background: confirmModal.isDanger ? 'rgba(239, 68, 68, 0.12)' : 'rgba(15, 23, 42, 0.08)',
                  color: confirmModal.isDanger ? '#ef4444' : '#0f172a',
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'center',
                  flexShrink: 0,
                }}
              >
                <Trash2 size={22} />
              </div>
              <div>
                <h3 style={{ fontSize: '18px', fontWeight: 800, color: '#0f172a' }}>
                  {confirmModal.title}
                </h3>
                <p style={{ fontSize: '13.5px', color: '#64748b', marginTop: '6px', lineHeight: '1.55' }}>
                  {confirmModal.message}
                </p>
              </div>
            </div>

            <div style={{ display: 'flex', justifyContent: 'flex-end', gap: '10px', marginTop: '22px' }}>
              <button
                type="button"
                onClick={closeConfirmModal}
                style={{
                  padding: '10px 18px',
                  borderRadius: '12px',
                  border: 'none',
                  background: '#f1f5f9',
                  color: '#475569',
                  fontWeight: 700,
                  fontSize: '13px',
                  cursor: 'pointer',
                  transition: 'all 0.15s ease',
                }}
              >
                Cancel
              </button>
              <button
                type="button"
                onClick={confirmModal.onConfirm}
                style={{
                  padding: '10px 22px',
                  borderRadius: '12px',
                  border: 'none',
                  background: confirmModal.isDanger ? '#ef4444' : '#0f172a',
                  color: '#ffffff',
                  fontWeight: 700,
                  fontSize: '13px',
                  cursor: 'pointer',
                  boxShadow: confirmModal.isDanger ? '0 4px 14px rgba(239, 68, 68, 0.3)' : 'none',
                  transition: 'all 0.15s ease',
                }}
              >
                {confirmModal.confirmLabel || 'Confirm'}
              </button>
            </div>
          </div>
        </div>
      )}
    </div>
  );
}
