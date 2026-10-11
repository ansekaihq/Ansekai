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
} from 'lucide-react';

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

  // Modals state
  const [showNewPluginModal, setShowNewPluginModal] = useState<boolean>(false);
  const [showSettingsModal, setShowSettingsModal] = useState<boolean>(false);
  const [showNewFolderModal, setShowNewFolderModal] = useState<boolean>(false);
  const [showNewScriptModal, setShowNewScriptModal] = useState<boolean>(false);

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

  // Delete plugin
  const handleDeletePlugin = async (pluginId: string, e?: React.MouseEvent) => {
    if (e) e.stopPropagation();
    if (!confirm('Are you sure you want to delete this plugin and all its files and scripts?')) {
      return;
    }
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
        setSaveMessage('Saved to ScyllaDB successfully.');
        setTimeout(() => setSaveMessage(null), 3000);
      }
    } catch (err) {
      console.error('Error saving script:', err);
      setSaveMessage('Failed to save changes.');
    } finally {
      setIsSaving(false);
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

  // Delete File or Folder
  const handleDeleteFileOrFolder = async (item: FileItem, e: React.MouseEvent) => {
    e.stopPropagation();
    const typeLabel = item.is_folder ? 'folder and all its files' : `Rust script "${item.name}"`;
    if (!confirm(`Are you sure you want to delete this ${typeLabel}?`)) return;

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

  return (
    <div style={{ display: 'flex', flexDirection: 'column', gap: '24px' }}>
      {/* Top Banner / Navigation */}
      <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', flexWrap: 'wrap', gap: '16px' }}>
        <div>
          <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
            <h1 className="welcome-title">Plugin Management</h1>
            <span
              style={{
                fontSize: '11px',
                fontWeight: 700,
                letterSpacing: '0.5px',
                textTransform: 'uppercase',
                background: '#ea580c',
                color: '#fff',
                padding: '4px 10px',
                borderRadius: '100px',
                boxShadow: '0 2px 8px rgba(234, 88, 12, 0.35)',
              }}
            >
              Rust Native Engine
            </span>
          </div>
          <p style={{ color: '#64748b', fontSize: '14px', marginTop: '4px' }}>
            Direct ScyllaDB-backed extensions, folder hierarchies, and strictly Rust (.rs) runtime scripts.
          </p>
        </div>

        <div style={{ display: 'flex', alignItems: 'center', gap: '12px' }}>
          {/* Search bar */}
          <div
            style={{
              display: 'flex',
              alignItems: 'center',
              gap: '10px',
              background: 'rgba(255, 255, 255, 0.7)',
              padding: '10px 18px',
              borderRadius: '16px',
              border: '1px solid rgba(255,255,255,0.8)',
              boxShadow: '0 4px 12px rgba(0,0,0,0.03)',
            }}
          >
            <Search size={18} color="#64748b" />
            <input
              type="text"
              placeholder="Search plugins..."
              value={search}
              onChange={(e) => setSearch(e.target.value)}
              style={{ border: 'none', background: 'transparent', outline: 'none', fontSize: '14px', width: '160px' }}
            />
          </div>

          {/* Refresh button */}
          <button
            onClick={fetchPlugins}
            title="Refresh from ScyllaDB"
            style={{
              display: 'flex',
              alignItems: 'center',
              justifyContent: 'center',
              width: '42px',
              height: '42px',
              borderRadius: '14px',
              border: '1px solid rgba(255,255,255,0.8)',
              background: 'rgba(255,255,255,0.7)',
              color: '#334155',
              cursor: 'pointer',
              transition: 'all 0.2s ease',
            }}
          >
            <RefreshCw size={17} className={loading ? 'spin-icon' : ''} />
          </button>

          {/* New Plugin Button */}
          <button
            onClick={() => setShowNewPluginModal(true)}
            style={{
              display: 'flex',
              alignItems: 'center',
              gap: '8px',
              padding: '10px 20px',
              borderRadius: '16px',
              border: 'none',
              background: '#0f172a',
              color: '#ffffff',
              fontWeight: 600,
              fontSize: '13px',
              cursor: 'pointer',
              boxShadow: '0 4px 14px rgba(15, 23, 42, 0.2)',
              transition: 'all 0.2s ease',
            }}
          >
            <Plus size={16} />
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
            padding: '12px 18px',
            borderRadius: '16px',
            display: 'flex',
            alignItems: 'center',
            gap: '10px',
            color: '#b91c1c',
            fontSize: '13px',
            fontWeight: 500,
          }}
        >
          <AlertCircle size={18} />
          <span>{errorBanner}</span>
        </div>
      )}

      {/* Main Content: If a plugin is selected, show Workspace; otherwise show Plugin Grid */}
      {activePlugin ? (
        /* ==========================================================
           PLUGIN WORKSPACE & FILE EXPLORER VIEW
           ========================================================== */
        <div style={{ display: 'flex', flexDirection: 'column', gap: '20px' }}>
          {/* Workspace Top Bar */}
          <div
            className="card"
            style={{
              padding: '20px 28px',
              display: 'flex',
              justifyContent: 'space-between',
              alignItems: 'center',
              flexWrap: 'wrap',
              gap: '16px',
            }}
          >
            <div style={{ display: 'flex', alignItems: 'center', gap: '16px' }}>
              <div
                style={{
                  width: '48px',
                  height: '48px',
                  borderRadius: '16px',
                  background: '#0f172a',
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'center',
                  color: '#fff',
                  boxShadow: '0 8px 16px rgba(15, 23, 42, 0.15)',
                }}
              >
                <Package size={24} />
              </div>

              <div>
                <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
                  <h2 style={{ fontSize: '20px', fontWeight: 800, color: '#0f172a' }}>{activePlugin.name}</h2>
                  <span
                    style={{
                      background: 'rgba(15, 23, 42, 0.08)',
                      padding: '3px 10px',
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
                    style={{ fontSize: '11px', padding: '3px 10px' }}
                  >
                    {activePlugin.active === 1 ? 'Active' : 'Disabled'}
                  </span>
                  <span
                    style={{
                      background: 'rgba(234, 88, 12, 0.12)',
                      color: '#ea580c',
                      border: '1px solid rgba(234, 88, 12, 0.25)',
                      padding: '3px 10px',
                      borderRadius: '100px',
                      fontSize: '11px',
                      fontWeight: 700,
                    }}
                  >
                    Rust Runtime
                  </span>
                </div>
                <div style={{ display: 'flex', alignItems: 'center', gap: '12px', marginTop: '4px', fontSize: '12px', color: '#64748b' }}>
                  <span>Path: <strong style={{ color: '#334155' }}>{activePlugin.path}</strong></span>
                  <span>•</span>
                  <span>Endpoint: <strong style={{ color: '#334155' }}>{activePlugin.endpoint}</strong></span>
                  <span>•</span>
                  <span>Authority: <strong style={{ color: '#334155' }}>{activePlugin.authority}</strong></span>
                </div>
              </div>
            </div>

            <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
              <button
                onClick={() => handleToggleActive(activePlugin.id)}
                style={{
                  display: 'flex',
                  alignItems: 'center',
                  gap: '6px',
                  padding: '9px 16px',
                  borderRadius: '14px',
                  border: 'none',
                  background: activePlugin.active === 1 ? '#fee2e2' : '#0f172a',
                  color: activePlugin.active === 1 ? '#ef4444' : '#ffffff',
                  fontWeight: 600,
                  fontSize: '12px',
                  cursor: 'pointer',
                  transition: 'all 0.2s ease',
                }}
              >
                {activePlugin.active === 1 ? 'Deactivate' : 'Activate'}
              </button>

              <button
                onClick={openEditSettings}
                style={{
                  display: 'flex',
                  alignItems: 'center',
                  gap: '6px',
                  padding: '9px 16px',
                  borderRadius: '14px',
                  border: '1px solid rgba(0,0,0,0.1)',
                  background: 'rgba(255,255,255,0.7)',
                  color: '#334155',
                  fontWeight: 600,
                  fontSize: '12px',
                  cursor: 'pointer',
                }}
              >
                <Sliders size={14} />
                Plugin Settings
              </button>

              <button
                onClick={() => setActivePlugin(null)}
                style={{
                  display: 'flex',
                  alignItems: 'center',
                  gap: '6px',
                  padding: '9px 16px',
                  borderRadius: '14px',
                  border: 'none',
                  background: '#f1f5f9',
                  color: '#475569',
                  fontWeight: 600,
                  fontSize: '12px',
                  cursor: 'pointer',
                }}
              >
                <X size={15} />
                Back to Plugins
              </button>
            </div>
          </div>

          {/* Split View: Explorer on left, Rust Editor on right */}
          <div style={{ display: 'grid', gridTemplateColumns: '320px 1fr', gap: '20px', minHeight: '620px' }}>
            {/* LEFT COLUMN: File & Folder Explorer */}
            <div
              className="card"
              style={{
                display: 'flex',
                flexDirection: 'column',
                gap: '16px',
                padding: '20px',
                background: 'rgba(255, 255, 255, 0.75)',
              }}
            >
              {/* Explorer Header & Action Buttons */}
              <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', borderBottom: '1px solid rgba(0,0,0,0.06)', paddingBottom: '12px' }}>
                <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
                  <FolderOpen size={18} color="#0f172a" />
                  <span style={{ fontSize: '14px', fontWeight: 700, color: '#0f172a' }}>Files & Folders</span>
                </div>

                <div style={{ display: 'flex', alignItems: 'center', gap: '6px' }}>
                  {/* New Folder */}
                  <button
                    onClick={() => setShowNewFolderModal(true)}
                    title="Create New Folder"
                    style={{
                      display: 'flex',
                      alignItems: 'center',
                      gap: '4px',
                      padding: '6px 10px',
                      borderRadius: '10px',
                      border: '1px solid rgba(0,0,0,0.08)',
                      background: '#ffffff',
                      color: '#0f172a',
                      fontSize: '11px',
                      fontWeight: 600,
                      cursor: 'pointer',
                    }}
                  >
                    <FolderPlus size={13} />
                    Folder
                  </button>

                  {/* New Script (.rs) */}
                  <button
                    onClick={() => {
                      setScriptError(null);
                      setShowNewScriptModal(true);
                    }}
                    title="Create New Rust Script (.rs)"
                    style={{
                      display: 'flex',
                      alignItems: 'center',
                      gap: '4px',
                      padding: '6px 10px',
                      borderRadius: '10px',
                      border: 'none',
                      background: '#ea580c',
                      color: '#ffffff',
                      fontSize: '11px',
                      fontWeight: 700,
                      cursor: 'pointer',
                      boxShadow: '0 2px 6px rgba(234, 88, 12, 0.25)',
                    }}
                  >
                    <FilePlus size={13} />
                    + Rust (.rs)
                  </button>
                </div>
              </div>

              {/* Breadcrumbs Navigation */}
              <div
                style={{
                  display: 'flex',
                  alignItems: 'center',
                  gap: '6px',
                  fontSize: '12px',
                  color: '#64748b',
                  background: 'rgba(0,0,0,0.03)',
                  padding: '6px 12px',
                  borderRadius: '10px',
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
                    <ChevronRight size={13} />
                    <span style={{ fontWeight: 700, color: '#0f172a' }}>{currentFolderObj.name}</span>
                  </>
                )}
              </div>

              {/* Items List */}
              <div style={{ flex: 1, overflowY: 'auto', display: 'flex', flexDirection: 'column', gap: '6px' }}>
                {/* Back up to root button if inside a folder */}
                {currentFolderId !== null && (
                  <div
                    onClick={() => setCurrentFolderId(null)}
                    style={{
                      display: 'flex',
                      alignItems: 'center',
                      gap: '8px',
                      padding: '8px 12px',
                      borderRadius: '12px',
                      cursor: 'pointer',
                      color: '#64748b',
                      fontSize: '12px',
                      fontWeight: 600,
                      background: 'rgba(0,0,0,0.02)',
                    }}
                  >
                    <ChevronRight size={14} style={{ transform: 'rotate(180deg)' }} />
                    <span>Back to root</span>
                  </div>
                )}

                {loadingFiles ? (
                  <div style={{ padding: '24px', textAlign: 'center', color: '#94a3b8', fontSize: '13px' }}>
                    Loading plugin files...
                  </div>
                ) : currentFolderFiles.length === 0 ? (
                  <div style={{ padding: '32px 16px', textAlign: 'center', color: '#94a3b8', fontSize: '13px' }}>
                    <p>Folder is empty.</p>
                    <p style={{ fontSize: '11px', marginTop: '4px' }}>Click "+ Rust (.rs)" above to create a script.</p>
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
                          padding: '10px 12px',
                          borderRadius: '12px',
                          cursor: 'pointer',
                          background: isSelected
                            ? '#0f172a'
                            : item.is_folder
                            ? 'rgba(0,0,0,0.03)'
                            : 'rgba(255,255,255,0.7)',
                          color: isSelected ? '#ffffff' : '#0f172a',
                          border: isSelected ? '1px solid #0f172a' : '1px solid rgba(0,0,0,0.04)',
                          transition: 'all 0.15s ease',
                        }}
                      >
                        <div style={{ display: 'flex', alignItems: 'center', gap: '10px', overflow: 'hidden' }}>
                          {item.is_folder ? (
                            <Folder size={17} color="#f59e0b" />
                          ) : (
                            <div
                              style={{
                                display: 'flex',
                                alignItems: 'center',
                                justifyContent: 'center',
                                width: '22px',
                                height: '22px',
                                borderRadius: '6px',
                                background: isSelected ? '#ea580c' : 'rgba(234, 88, 12, 0.15)',
                                color: isSelected ? '#ffffff' : '#ea580c',
                                fontSize: '10px',
                                fontWeight: 800,
                              }}
                            >
                              rs
                            </div>
                          )}

                          <span
                            style={{
                              fontSize: '13px',
                              fontWeight: item.is_folder ? 600 : 500,
                              whiteSpace: 'nowrap',
                              overflow: 'hidden',
                              textOverflow: 'ellipsis',
                              fontFamily: item.is_folder ? 'inherit' : 'monospace',
                            }}
                          >
                            {item.name}
                          </span>
                        </div>

                        <div style={{ display: 'flex', alignItems: 'center', gap: '6px' }}>
                          {item.is_folder && <ChevronRight size={14} color="#94a3b8" />}
                          <button
                            onClick={(e) => handleDeleteFileOrFolder(item, e)}
                            title="Delete"
                            style={{
                              background: 'transparent',
                              border: 'none',
                              color: isSelected ? 'rgba(255,255,255,0.6)' : '#94a3b8',
                              cursor: 'pointer',
                              padding: '2px',
                              borderRadius: '4px',
                            }}
                            onMouseEnter={(e) => (e.currentTarget.style.color = '#ef4444')}
                            onMouseLeave={(e) =>
                              (e.currentTarget.style.color = isSelected ? 'rgba(255,255,255,0.6)' : '#94a3b8')
                            }
                          >
                            <Trash2 size={13} />
                          </button>
                        </div>
                      </div>
                    );
                  })
                )}
              </div>

              {/* Strict Rust notice banner in explorer bottom */}
              <div
                style={{
                  background: 'rgba(234, 88, 12, 0.08)',
                  border: '1px solid rgba(234, 88, 12, 0.2)',
                  padding: '10px 12px',
                  borderRadius: '12px',
                  fontSize: '11px',
                  color: '#9a3412',
                  display: 'flex',
                  alignItems: 'flex-start',
                  gap: '8px',
                }}
              >
                <Cpu size={14} style={{ marginTop: '2px', flexShrink: 0 }} />
                <span>
                  <strong>Strict Policy:</strong> All script files must strictly be Rust (<code>.rs</code>). Non-Rust scripts are rejected by the engine.
                </span>
              </div>
            </div>

            {/* RIGHT COLUMN: Rust Code Editor & Viewer */}
            <div
              className="card-dark"
              style={{
                display: 'flex',
                flexDirection: 'column',
                gap: '0px',
                padding: '0px',
                overflow: 'hidden',
                background: '#090d16',
                border: '1px solid rgba(255,255,255,0.1)',
                boxShadow: '0 20px 40px rgba(0,0,0,0.3)',
              }}
            >
              {selectedScriptFile ? (
                <>
                  {/* Editor Toolbar Header */}
                  <div
                    style={{
                      display: 'flex',
                      justifyContent: 'space-between',
                      alignItems: 'center',
                      padding: '16px 20px',
                      background: 'rgba(255,255,255,0.03)',
                      borderBottom: '1px solid rgba(255,255,255,0.08)',
                    }}
                  >
                    <div style={{ display: 'flex', alignItems: 'center', gap: '12px' }}>
                      <div
                        style={{
                          background: '#ea580c',
                          color: '#fff',
                          width: '26px',
                          height: '26px',
                          borderRadius: '8px',
                          display: 'flex',
                          alignItems: 'center',
                          justifyContent: 'center',
                          fontSize: '11px',
                          fontWeight: 800,
                        }}
                      >
                        rs
                      </div>
                      <div>
                        <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
                          <span style={{ fontSize: '14px', fontWeight: 700, color: '#f8fafc', fontFamily: 'monospace' }}>
                            {selectedScriptFile.name}
                          </span>
                          <span
                            style={{
                              background: 'rgba(234, 88, 12, 0.2)',
                              color: '#fb923c',
                              fontSize: '11px',
                              fontWeight: 700,
                              padding: '2px 8px',
                              borderRadius: '100px',
                            }}
                          >
                            Rust Script
                          </span>
                          {hasUnsavedChanges && (
                            <span
                              style={{
                                color: '#f59e0b',
                                fontSize: '11px',
                                fontWeight: 600,
                                display: 'flex',
                                alignItems: 'center',
                                gap: '4px',
                              }}
                            >
                              • Unsaved Changes
                            </span>
                          )}
                        </div>
                        <span style={{ fontSize: '11px', color: '#64748b' }}>
                          Last synchronized: {selectedScriptFile.updated || 'Today'}
                        </span>
                      </div>
                    </div>

                    <div style={{ display: 'flex', alignItems: 'center', gap: '12px' }}>
                      {saveMessage && (
                        <span style={{ fontSize: '12px', color: '#10b981', display: 'flex', alignItems: 'center', gap: '4px' }}>
                          <Check size={14} />
                          {saveMessage}
                        </span>
                      )}

                      <button
                        onClick={handleSaveScript}
                        disabled={isSaving}
                        style={{
                          display: 'flex',
                          alignItems: 'center',
                          gap: '6px',
                          padding: '8px 16px',
                          borderRadius: '12px',
                          border: 'none',
                          background: hasUnsavedChanges ? '#ea580c' : '#334155',
                          color: '#ffffff',
                          fontWeight: 600,
                          fontSize: '12px',
                          cursor: isSaving ? 'not-allowed' : 'pointer',
                          transition: 'all 0.2s ease',
                          boxShadow: hasUnsavedChanges ? '0 4px 12px rgba(234, 88, 12, 0.3)' : 'none',
                        }}
                      >
                        <Save size={14} />
                        {isSaving ? 'Saving...' : 'Save Script (Ctrl+S)'}
                      </button>
                    </div>
                  </div>

                  {/* Editor Code Area with Line Numbers */}
                  <div style={{ flex: 1, display: 'flex', position: 'relative', minHeight: '520px', background: '#090d16' }}>
                    {loadingContent ? (
                      <div
                        style={{
                          flex: 1,
                          display: 'flex',
                          alignItems: 'center',
                          justifyContent: 'center',
                          color: '#64748b',
                          fontSize: '14px',
                        }}
                      >
                        Loading script from ScyllaDB...
                      </div>
                    ) : (
                      <div style={{ display: 'flex', width: '100%', height: '100%', position: 'relative' }}>
                        {/* Line Numbers Column */}
                        <div
                          style={{
                            width: '48px',
                            background: '#070a10',
                            borderRight: '1px solid rgba(255,255,255,0.06)',
                            padding: '16px 8px',
                            textAlign: 'right',
                            color: '#334155',
                            fontFamily: 'monospace',
                            fontSize: '13px',
                            lineHeight: '1.6',
                            userSelect: 'none',
                          }}
                        >
                          {scriptContent.split('\n').map((_, i) => (
                            <div key={i}>{i + 1}</div>
                          ))}
                        </div>

                        {/* Textarea code editor */}
                        <textarea
                          ref={textareaRef}
                          value={scriptContent}
                          onChange={(e) => setScriptContent(e.target.value)}
                          onKeyDown={handleEditorKeyDown}
                          spellCheck={false}
                          style={{
                            flex: 1,
                            background: 'transparent',
                            color: '#e2e8f0',
                            border: 'none',
                            outline: 'none',
                            padding: '16px',
                            fontFamily: "'JetBrains Mono', 'Fira Code', 'Menlo', monospace",
                            fontSize: '13px',
                            lineHeight: '1.6',
                            resize: 'none',
                            tabSize: 4,
                            whiteSpace: 'pre',
                            overflowWrap: 'normal',
                            overflowX: 'auto',
                          }}
                        />
                      </div>
                    )}
                  </div>
                </>
              ) : (
                /* Empty state when no script is selected */
                <div
                  style={{
                    flex: 1,
                    display: 'flex',
                    flexDirection: 'column',
                    alignItems: 'center',
                    justifyContent: 'center',
                    gap: '16px',
                    padding: '48px',
                    textAlign: 'center',
                  }}
                >
                  <div
                    style={{
                      width: '64px',
                      height: '64px',
                      borderRadius: '24px',
                      background: 'rgba(234, 88, 12, 0.1)',
                      border: '1px solid rgba(234, 88, 12, 0.2)',
                      display: 'flex',
                      alignItems: 'center',
                      justifyContent: 'center',
                      color: '#ea580c',
                    }}
                  >
                    <Code2 size={32} />
                  </div>

                  <div>
                    <h3 style={{ fontSize: '18px', fontWeight: 700, color: '#f8fafc' }}>
                      Rust Script Editor
                    </h3>
                    <p style={{ color: '#64748b', fontSize: '13px', maxWidth: '360px', marginTop: '6px', lineHeight: '1.5' }}>
                      Select a Rust script (<code>.rs</code>) from the explorer on the left to inspect and edit its code, or create a new file or folder.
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
                      gap: '8px',
                      padding: '10px 20px',
                      borderRadius: '14px',
                      border: 'none',
                      background: '#ea580c',
                      color: '#ffffff',
                      fontWeight: 600,
                      fontSize: '13px',
                      cursor: 'pointer',
                      marginTop: '8px',
                      boxShadow: '0 4px 14px rgba(234, 88, 12, 0.3)',
                    }}
                  >
                    <FilePlus size={16} />
                    Create New Rust Script (.rs)
                  </button>
                </div>
              )}
            </div>
          </div>
        </div>
      ) : (
        /* ==========================================================
           MAIN PLUGIN DASHBOARD & CARDS VIEW
           ========================================================== */
        <div>
          {loading ? (
            <div style={{ padding: '60px', textAlign: 'center', color: '#64748b' }}>
              <RefreshCw size={28} className="spin-icon" style={{ margin: '0 auto 12px auto' }} />
              <p style={{ fontWeight: 600 }}>Loading plugins from ScyllaDB...</p>
            </div>
          ) : filteredPlugins.length === 0 ? (
            <div
              className="card"
              style={{
                padding: '60px 24px',
                textAlign: 'center',
                display: 'flex',
                flexDirection: 'column',
                alignItems: 'center',
                gap: '12px',
              }}
            >
              <Package size={42} color="#94a3b8" />
              <h3 style={{ fontSize: '18px', fontWeight: 700, color: '#0f172a' }}>No plugins found</h3>
              <p style={{ fontSize: '13px', color: '#64748b', maxWidth: '380px' }}>
                There are no plugins matching your query in ScyllaDB. Create a new plugin to start managing runtime extensions.
              </p>
              <button
                onClick={() => setShowNewPluginModal(true)}
                style={{
                  display: 'flex',
                  alignItems: 'center',
                  gap: '8px',
                  padding: '10px 20px',
                  borderRadius: '14px',
                  border: 'none',
                  background: '#0f172a',
                  color: '#ffffff',
                  fontWeight: 600,
                  fontSize: '13px',
                  cursor: 'pointer',
                  marginTop: '12px',
                }}
              >
                <Plus size={16} />
                Create First Plugin
              </button>
            </div>
          ) : (
            <div style={{ display: 'grid', gridTemplateColumns: 'repeat(auto-fill, minmax(360px, 1fr))', gap: '24px' }}>
              {filteredPlugins.map((plugin) => (
                <div
                  key={plugin.id}
                  className="card"
                  style={{
                    display: 'flex',
                    flexDirection: 'column',
                    justifyContent: 'space-between',
                    gap: '18px',
                    cursor: 'pointer',
                    transition: 'all 0.2s ease',
                  }}
                  onClick={() => openWorkspace(plugin)}
                >
                  <div>
                    {/* Card Top Row */}
                    <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'flex-start', marginBottom: '14px' }}>
                      <div style={{ display: 'flex', alignItems: 'center', gap: '12px' }}>
                        <div
                          style={{
                            background: '#0f172a',
                            padding: '10px',
                            borderRadius: '16px',
                            color: '#fff',
                            boxShadow: '0 4px 10px rgba(15,23,42,0.15)',
                          }}
                        >
                          <Package size={22} />
                        </div>
                        <div>
                          <h3 style={{ fontSize: '16px', fontWeight: 800, color: '#0f172a' }}>{plugin.name}</h3>
                          <div style={{ display: 'flex', alignItems: 'center', gap: '6px', marginTop: '2px' }}>
                            <span style={{ fontSize: '12px', color: '#64748b', fontWeight: 600 }}>{plugin.version}</span>
                            <span style={{ fontSize: '12px', color: '#94a3b8' }}>•</span>
                            <span style={{ fontSize: '11px', color: '#64748b' }}>{plugin.authority}</span>
                          </div>
                        </div>
                      </div>

                      <span className={`badge ${plugin.active === 1 ? 'badge-green' : 'badge-yellow'}`}>
                        {plugin.active === 1 ? 'Active' : 'Disabled'}
                      </span>
                    </div>

                    <p style={{ fontSize: '13px', color: '#475569', lineHeight: '1.6' }}>
                      {plugin.description}
                    </p>

                    <div style={{ marginTop: '14px', display: 'flex', alignItems: 'center', gap: '8px' }}>
                      <span
                        style={{
                          background: 'rgba(234, 88, 12, 0.1)',
                          color: '#ea580c',
                          padding: '3px 8px',
                          borderRadius: '8px',
                          fontSize: '11px',
                          fontWeight: 700,
                        }}
                      >
                        Rust (.rs)
                      </span>
                      <span
                        style={{
                          background: 'rgba(0,0,0,0.04)',
                          color: '#64748b',
                          padding: '3px 8px',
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
                      paddingTop: '16px',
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
                        gap: '6px',
                        padding: '8px 14px',
                        borderRadius: '12px',
                        border: 'none',
                        background: '#0f172a',
                        color: '#ffffff',
                        fontWeight: 600,
                        fontSize: '12px',
                        cursor: 'pointer',
                      }}
                    >
                      <FolderOpen size={14} />
                      Files & Scripts
                    </button>

                    <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
                      <button
                        onClick={(e) => handleToggleActive(plugin.id, e)}
                        style={{
                          display: 'flex',
                          alignItems: 'center',
                          gap: '6px',
                          padding: '8px 14px',
                          borderRadius: '12px',
                          border: 'none',
                          background: plugin.active === 1 ? '#fee2e2' : 'rgba(15,23,42,0.08)',
                          color: plugin.active === 1 ? '#ef4444' : '#0f172a',
                          fontWeight: 600,
                          fontSize: '12px',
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
                          padding: '6px',
                          borderRadius: '8px',
                        }}
                        onMouseEnter={(e) => (e.currentTarget.style.color = '#ef4444')}
                        onMouseLeave={(e) => (e.currentTarget.style.color = '#94a3b8')}
                      >
                        <Trash2 size={15} />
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
            background: 'rgba(0, 0, 0, 0.4)',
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
              width: '480px',
              maxWidth: '90vw',
              padding: '28px',
              background: '#ffffff',
              boxShadow: '0 24px 48px rgba(0, 0, 0, 0.2)',
            }}
            onClick={(e) => e.stopPropagation()}
          >
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginBottom: '18px' }}>
              <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
                <Package size={20} color="#0f172a" />
                <h3 style={{ fontSize: '18px', fontWeight: 800, color: '#0f172a' }}>Create New Plugin</h3>
              </div>
              <button
                onClick={() => setShowNewPluginModal(false)}
                style={{ background: 'transparent', border: 'none', cursor: 'pointer', color: '#64748b' }}
              >
                <X size={18} />
              </button>
            </div>

            <form onSubmit={handleCreatePlugin} style={{ display: 'flex', flexDirection: 'column', gap: '14px' }}>
              <div>
                <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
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
                    padding: '10px 14px',
                    borderRadius: '12px',
                    border: '1px solid #cbd5e1',
                    fontSize: '14px',
                    outline: 'none',
                  }}
                />
              </div>

              <div>
                <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                  Path / Identifier
                </label>
                <input
                  type="text"
                  placeholder="e.g. memory-watcher"
                  value={newPluginPath}
                  onChange={(e) => setNewPluginPath(e.target.value)}
                  style={{
                    width: '100%',
                    padding: '10px 14px',
                    borderRadius: '12px',
                    border: '1px solid #cbd5e1',
                    fontSize: '14px',
                    outline: 'none',
                  }}
                />
              </div>

              <div>
                <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                  Description
                </label>
                <textarea
                  placeholder="Plugin description..."
                  value={newPluginDesc}
                  onChange={(e) => setNewPluginDesc(e.target.value)}
                  rows={3}
                  style={{
                    width: '100%',
                    padding: '10px 14px',
                    borderRadius: '12px',
                    border: '1px solid #cbd5e1',
                    fontSize: '13px',
                    outline: 'none',
                    resize: 'none',
                  }}
                />
              </div>

              <div style={{ display: 'grid', gridTemplateColumns: '1fr 1fr', gap: '12px' }}>
                <div>
                  <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                    Version
                  </label>
                  <input
                    type="text"
                    value={newPluginVersion}
                    onChange={(e) => setNewPluginVersion(e.target.value)}
                    style={{
                      width: '100%',
                      padding: '10px 14px',
                      borderRadius: '12px',
                      border: '1px solid #cbd5e1',
                      fontSize: '14px',
                      outline: 'none',
                    }}
                  />
                </div>
                <div>
                  <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                    Authority
                  </label>
                  <input
                    type="text"
                    value={newPluginAuthority}
                    onChange={(e) => setNewPluginAuthority(e.target.value)}
                    style={{
                      width: '100%',
                      padding: '10px 14px',
                      borderRadius: '12px',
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
                  padding: '10px 14px',
                  borderRadius: '12px',
                  fontSize: '12px',
                  color: '#9a3412',
                }}
              >
                Note: Creating this plugin will automatically initialize a default <code>main.rs</code> Rust script entrypoint.
              </div>

              <div style={{ display: 'flex', justifyContent: 'flex-end', gap: '10px', marginTop: '10px' }}>
                <button
                  type="button"
                  onClick={() => setShowNewPluginModal(false)}
                  style={{
                    padding: '10px 18px',
                    borderRadius: '12px',
                    border: 'none',
                    background: '#f1f5f9',
                    color: '#475569',
                    fontWeight: 600,
                    fontSize: '13px',
                    cursor: 'pointer',
                  }}
                >
                  Cancel
                </button>
                <button
                  type="submit"
                  disabled={creatingPlugin}
                  style={{
                    padding: '10px 20px',
                    borderRadius: '12px',
                    border: 'none',
                    background: '#0f172a',
                    color: '#ffffff',
                    fontWeight: 600,
                    fontSize: '13px',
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
            background: 'rgba(0, 0, 0, 0.4)',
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
              width: '480px',
              maxWidth: '90vw',
              padding: '28px',
              background: '#ffffff',
              boxShadow: '0 24px 48px rgba(0, 0, 0, 0.2)',
            }}
            onClick={(e) => e.stopPropagation()}
          >
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginBottom: '18px' }}>
              <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
                <Sliders size={20} color="#0f172a" />
                <h3 style={{ fontSize: '18px', fontWeight: 800, color: '#0f172a' }}>Plugin Configuration</h3>
              </div>
              <button
                onClick={() => setShowSettingsModal(false)}
                style={{ background: 'transparent', border: 'none', cursor: 'pointer', color: '#64748b' }}
              >
                <X size={18} />
              </button>
            </div>

            <form onSubmit={handleSaveSettings} style={{ display: 'flex', flexDirection: 'column', gap: '14px' }}>
              <div>
                <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                  Plugin Name
                </label>
                <input
                  type="text"
                  value={editName}
                  onChange={(e) => setEditName(e.target.value)}
                  required
                  style={{
                    width: '100%',
                    padding: '10px 14px',
                    borderRadius: '12px',
                    border: '1px solid #cbd5e1',
                    fontSize: '14px',
                    outline: 'none',
                  }}
                />
              </div>

              <div>
                <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                  Endpoint
                </label>
                <input
                  type="text"
                  value={editEndpoint}
                  onChange={(e) => setEditEndpoint(e.target.value)}
                  style={{
                    width: '100%',
                    padding: '10px 14px',
                    borderRadius: '12px',
                    border: '1px solid #cbd5e1',
                    fontSize: '14px',
                    outline: 'none',
                  }}
                />
              </div>

              <div>
                <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                  Description
                </label>
                <textarea
                  value={editDesc}
                  onChange={(e) => setEditDesc(e.target.value)}
                  rows={3}
                  style={{
                    width: '100%',
                    padding: '10px 14px',
                    borderRadius: '12px',
                    border: '1px solid #cbd5e1',
                    fontSize: '13px',
                    outline: 'none',
                    resize: 'none',
                  }}
                />
              </div>

              <div style={{ display: 'grid', gridTemplateColumns: '1fr 1fr', gap: '12px' }}>
                <div>
                  <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                    Version
                  </label>
                  <input
                    type="text"
                    value={editVersion}
                    onChange={(e) => setEditVersion(e.target.value)}
                    style={{
                      width: '100%',
                      padding: '10px 14px',
                      borderRadius: '12px',
                      border: '1px solid #cbd5e1',
                      fontSize: '14px',
                      outline: 'none',
                    }}
                  />
                </div>
                <div>
                  <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                    Authority
                  </label>
                  <input
                    type="text"
                    value={editAuthority}
                    onChange={(e) => setEditAuthority(e.target.value)}
                    style={{
                      width: '100%',
                      padding: '10px 14px',
                      borderRadius: '12px',
                      border: '1px solid #cbd5e1',
                      fontSize: '14px',
                      outline: 'none',
                    }}
                  />
                </div>
              </div>

              <div style={{ display: 'flex', justifyContent: 'flex-end', gap: '10px', marginTop: '10px' }}>
                <button
                  type="button"
                  onClick={() => setShowSettingsModal(false)}
                  style={{
                    padding: '10px 18px',
                    borderRadius: '12px',
                    border: 'none',
                    background: '#f1f5f9',
                    color: '#475569',
                    fontWeight: 600,
                    fontSize: '13px',
                    cursor: 'pointer',
                  }}
                >
                  Cancel
                </button>
                <button
                  type="submit"
                  disabled={savingSettings}
                  style={{
                    padding: '10px 20px',
                    borderRadius: '12px',
                    border: 'none',
                    background: '#0f172a',
                    color: '#ffffff',
                    fontWeight: 600,
                    fontSize: '13px',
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
            background: 'rgba(0, 0, 0, 0.4)',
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
              width: '400px',
              maxWidth: '90vw',
              padding: '24px',
              background: '#ffffff',
              boxShadow: '0 24px 48px rgba(0, 0, 0, 0.2)',
            }}
            onClick={(e) => e.stopPropagation()}
          >
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginBottom: '16px' }}>
              <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
                <FolderPlus size={18} color="#f59e0b" />
                <h3 style={{ fontSize: '16px', fontWeight: 800, color: '#0f172a' }}>New Folder</h3>
              </div>
              <button
                onClick={() => setShowNewFolderModal(false)}
                style={{ background: 'transparent', border: 'none', cursor: 'pointer', color: '#64748b' }}
              >
                <X size={16} />
              </button>
            </div>

            <form onSubmit={handleCreateFolder} style={{ display: 'flex', flexDirection: 'column', gap: '14px' }}>
              <div>
                <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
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
                    padding: '10px 14px',
                    borderRadius: '12px',
                    border: '1px solid #cbd5e1',
                    fontSize: '14px',
                    outline: 'none',
                  }}
                />
              </div>

              <div style={{ fontSize: '12px', color: '#64748b' }}>
                Creating inside: <strong>{currentFolderObj ? currentFolderObj.name : 'root'}</strong>
              </div>

              <div style={{ display: 'flex', justifyContent: 'flex-end', gap: '8px', marginTop: '6px' }}>
                <button
                  type="button"
                  onClick={() => setShowNewFolderModal(false)}
                  style={{
                    padding: '8px 16px',
                    borderRadius: '12px',
                    border: 'none',
                    background: '#f1f5f9',
                    color: '#475569',
                    fontWeight: 600,
                    fontSize: '12px',
                    cursor: 'pointer',
                  }}
                >
                  Cancel
                </button>
                <button
                  type="submit"
                  disabled={creatingFolder}
                  style={{
                    padding: '8px 18px',
                    borderRadius: '12px',
                    border: 'none',
                    background: '#0f172a',
                    color: '#ffffff',
                    fontWeight: 600,
                    fontSize: '12px',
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
            background: 'rgba(0, 0, 0, 0.4)',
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
              width: '460px',
              maxWidth: '90vw',
              padding: '24px',
              background: '#ffffff',
              boxShadow: '0 24px 48px rgba(0, 0, 0, 0.2)',
            }}
            onClick={(e) => e.stopPropagation()}
          >
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginBottom: '16px' }}>
              <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
                <div
                  style={{
                    width: '24px',
                    height: '24px',
                    borderRadius: '6px',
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
                <h3 style={{ fontSize: '16px', fontWeight: 800, color: '#0f172a' }}>
                  New Rust Script File
                </h3>
              </div>
              <button
                onClick={() => setShowNewScriptModal(false)}
                style={{ background: 'transparent', border: 'none', cursor: 'pointer', color: '#64748b' }}
              >
                <X size={16} />
              </button>
            </div>

            {scriptError && (
              <div
                style={{
                  background: 'rgba(239, 68, 68, 0.1)',
                  border: '1px solid rgba(239, 68, 68, 0.3)',
                  padding: '8px 12px',
                  borderRadius: '10px',
                  color: '#b91c1c',
                  fontSize: '12px',
                  marginBottom: '12px',
                  display: 'flex',
                  alignItems: 'center',
                  gap: '6px',
                }}
              >
                <AlertCircle size={14} />
                <span>{scriptError}</span>
              </div>
            )}

            <form onSubmit={handleCreateScript} style={{ display: 'flex', flexDirection: 'column', gap: '14px' }}>
              <div>
                <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                  Script Filename (Rust only) *
                </label>
                <div
                  style={{
                    display: 'flex',
                    alignItems: 'center',
                    border: '1px solid #cbd5e1',
                    borderRadius: '12px',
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
                      padding: '10px 14px',
                      border: 'none',
                      background: 'transparent',
                      fontSize: '14px',
                      outline: 'none',
                      fontFamily: 'monospace',
                    }}
                  />
                  <div
                    style={{
                      background: '#ea580c',
                      color: '#ffffff',
                      fontWeight: 800,
                      fontSize: '12px',
                      padding: '10px 14px',
                      letterSpacing: '0.5px',
                    }}
                  >
                    .rs
                  </div>
                </div>
                <span style={{ fontSize: '11px', color: '#64748b', marginTop: '4px', display: 'block' }}>
                  Strict rule: All script files must use the <strong>.rs</strong> extension. If omitted, it will be automatically attached.
                </span>
              </div>

              <div>
                <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                  Starter Template
                </label>
                <div style={{ display: 'grid', gridTemplateColumns: 'repeat(3, 1fr)', gap: '8px' }}>
                  {[
                    { id: 'module', label: 'Module Engine' },
                    { id: 'hook', label: 'Event Hook' },
                    { id: 'blank', label: 'Minimal / Blank' },
                  ].map((tpl) => (
                    <div
                      key={tpl.id}
                      onClick={() => setScriptTemplate(tpl.id as any)}
                      style={{
                        padding: '8px 10px',
                        borderRadius: '10px',
                        border: scriptTemplate === tpl.id ? '2px solid #ea580c' : '1px solid #e2e8f0',
                        background: scriptTemplate === tpl.id ? 'rgba(234, 88, 12, 0.05)' : '#ffffff',
                        textAlign: 'center',
                        fontSize: '11px',
                        fontWeight: 600,
                        cursor: 'pointer',
                        color: scriptTemplate === tpl.id ? '#ea580c' : '#475569',
                      }}
                    >
                      {tpl.label}
                    </div>
                  ))}
                </div>
              </div>

              <div style={{ fontSize: '12px', color: '#64748b' }}>
                Destination: <strong>{currentFolderObj ? currentFolderObj.name : 'root directory'}</strong>
              </div>

              <div style={{ display: 'flex', justifyContent: 'flex-end', gap: '8px', marginTop: '6px' }}>
                <button
                  type="button"
                  onClick={() => setShowNewScriptModal(false)}
                  style={{
                    padding: '8px 16px',
                    borderRadius: '12px',
                    border: 'none',
                    background: '#f1f5f9',
                    color: '#475569',
                    fontWeight: 600,
                    fontSize: '12px',
                    cursor: 'pointer',
                  }}
                >
                  Cancel
                </button>
                <button
                  type="submit"
                  disabled={creatingScript}
                  style={{
                    padding: '8px 18px',
                    borderRadius: '12px',
                    border: 'none',
                    background: '#ea580c',
                    color: '#ffffff',
                    fontWeight: 700,
                    fontSize: '12px',
                    cursor: creatingScript ? 'not-allowed' : 'pointer',
                    boxShadow: '0 2px 8px rgba(234, 88, 12, 0.3)',
                  }}
                >
                  {creatingScript ? 'Creating...' : 'Create Rust Script (.rs)'}
                </button>
              </div>
            </form>
          </div>
        </div>
      )}
    </div>
  );
}
