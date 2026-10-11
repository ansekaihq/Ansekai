import cassandra from 'cassandra-driver';
import { getKeyspaceClient } from '../../db/scylla.js';

export interface PluginRecord {
  id: string;
  path: string;
  endpoint: string;
  name: string;
  description: string;
  pp: string;
  version: string;
  created: string;
  updated: string;
  authority: string;
  active: number;
}

export interface FileRecord {
  plugin: string;
  id: string;
  name: string;
  upfolder: string | null;
  is_folder: boolean;
  created: string;
  updated: string;
}

export interface ScriptRecord {
  file: string;
  content: string;
  created: string;
  updated: string;
}

/**
 * Validates that a script file strictly possesses the .rs (Rust) extension.
 * Rejects any non-Rust extension. Auto-appends .rs if no extension was provided.
 */
export function validateAndNormalizeRustFilename(rawName: string): string {
  const trimmed = rawName.trim();
  if (!trimmed) {
    throw new Error('Filename cannot be empty.');
  }

  // Check if filename contains invalid path characters
  if (/[/\\?%*:|"<>]/g.test(trimmed)) {
    throw new Error('Filename contains illegal characters.');
  }

  const lastDotIndex = trimmed.lastIndexOf('.');
  if (lastDotIndex === -1) {
    // No extension provided, auto-append .rs
    return `${trimmed}.rs`;
  }

  const ext = trimmed.slice(lastDotIndex).toLowerCase();
  if (ext !== '.rs') {
    throw new Error('Invalid script file extension. All script files must strictly use the .rs (Rust) extension.');
  }

  const baseName = trimmed.slice(0, lastDotIndex).trim();
  if (!baseName) {
    throw new Error('Filename must have a base name before .rs extension.');
  }

  return `${baseName}.rs`;
}

/**
 * Validates folder name
 */
export function validateFolderName(rawName: string): string {
  const trimmed = rawName.trim();
  if (!trimmed) {
    throw new Error('Folder name cannot be empty.');
  }
  if (/[/\\?%*:|"<>]/g.test(trimmed)) {
    throw new Error('Folder name contains illegal characters.');
  }
  return trimmed;
}

/**
 * Seed starter plugins with Rust scripts if plugins table is completely empty
 */
export async function seedStarterPlugins(): Promise<void> {
  const client = await getKeyspaceClient();
  const check = await client.execute('SELECT id FROM plugins LIMIT 1');
  if (check.rowLength && check.rowLength > 0) {
    return; // Already initialized
  }

  const now = cassandra.types.LocalDate.now();

  const starterPlugins = [
    {
      name: 'Anteiku Anti-Cheat Core',
      path: 'anteiku-anticheat',
      endpoint: '/api/plugins/anticheat',
      description: 'Heuristic anomaly detection engine, memory scanner, and automated quarantine policy written in Rust.',
      pp: '/pp/default.webp',
      version: 'v3.1.0',
      authority: 'ANTEIKU_CORE',
      active: 1,
      folders: ['src', 'filters'],
      scripts: [
        {
          name: 'main.rs',
          folder: null,
          content: `// Anteiku Anti-Cheat Core Entrypoint
use std::collections::HashMap;

pub struct SecurityManager {
    rules_count: usize,
}

impl SecurityManager {
    pub fn new() -> Self {
        println!("[Anteiku Anti-Cheat] Initializing heuristic memory scan hooks...");
        Self { rules_count: 128 }
    }

    pub fn scan_process(&self, pid: u32) -> Result<bool, &'static str> {
        println!("[Anteiku Anti-Cheat] Scanning process PID: {}", pid);
        Ok(true)
    }
}

pub fn main() {
    let manager = SecurityManager::new();
    let _ = manager.scan_process(1337);
}
`,
        },
        {
          name: 'detector.rs',
          folder: 'src',
          content: `// Anomaly Detector Module
pub struct AnomalyDetector {
    threshold: f32,
}

impl AnomalyDetector {
    pub fn new(threshold: f32) -> Self {
        Self { threshold }
    }

    pub fn check_packet_jitter(&self, jitter_ms: f32) -> bool {
        jitter_ms <= self.threshold
    }
}
`,
        },
      ],
    },
    {
      name: 'Economy & Trading Manager',
      path: 'economy-manager',
      endpoint: '/api/plugins/economy',
      description: 'Peer-to-peer exchange mechanisms, marketplace order books, and high-performance virtual currency ledger in Rust.',
      pp: '/pp/default.webp',
      version: 'v1.8.4',
      authority: 'ANTEIKU_CORE',
      active: 1,
      folders: ['src', 'contracts'],
      scripts: [
        {
          name: 'main.rs',
          folder: null,
          content: `// Economy & Trading Manager
pub struct Ledger {
    total_supply: u64,
}

impl Ledger {
    pub fn new(initial_supply: u64) -> Self {
        Self { total_supply: initial_supply }
    }

    pub fn transfer(&mut self, from: &str, to: &str, amount: u64) -> bool {
        println!("[Economy] Transferring {} credits from {} to {}", amount, from, to);
        true
    }
}

pub fn main() {
    println!("[Economy Plugin] Bootstrapping transactional order book...");
}
`,
        },
        {
          name: 'orderbook.rs',
          folder: 'src',
          content: `// High-frequency order book engine
pub struct OrderBook {
    bids: Vec<u64>,
    asks: Vec<u64>,
}

impl OrderBook {
    pub fn new() -> Self {
        Self { bids: vec![], asks: vec![] }
    }
}
`,
        },
      ],
    },
    {
      name: 'Discord Live Sync',
      path: 'discord-sync',
      endpoint: '/api/plugins/discord',
      description: 'Guild role synchronization, audit event dispatching, and webhook notifications implemented in Rust.',
      pp: '/pp/default.webp',
      version: 'v1.4.0',
      authority: 'COMMUNITY',
      active: 0,
      folders: ['src'],
      scripts: [
        {
          name: 'main.rs',
          folder: null,
          content: `// Discord Live Sync Plugin
pub struct DiscordBridge {
    guild_id: u64,
}

impl DiscordBridge {
    pub fn init(&self) {
        println!("[Discord Sync] Listening for server event dispatches...");
    }
}

pub fn main() {
    let bridge = DiscordBridge { guild_id: 1092837465 };
    bridge.init();
}
`,
        },
      ],
    },
  ];

  for (const p of starterPlugins) {
    const pluginId = cassandra.types.Uuid.random();
    await client.execute(
      `INSERT INTO plugins (id, path, endpoint, name, description, pp, version, created, updated, authority, active)
       VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)`,
      [
        pluginId,
        p.path,
        p.endpoint,
        p.name,
        p.description,
        p.pp,
        p.version,
        now,
        now,
        p.authority,
        p.active,
      ],
      { prepare: true }
    );

    const folderMap: Record<string, cassandra.types.Uuid> = {};
    for (const folderName of p.folders) {
      const folderId = cassandra.types.Uuid.random();
      folderMap[folderName] = folderId;
      await client.execute(
        `INSERT INTO files (plugin, id, name, upfolder, is_folder, created, updated)
         VALUES (?, ?, ?, ?, ?, ?, ?)`,
        [pluginId, folderId, folderName, null, true, now, now],
        { prepare: true }
      );
    }

    for (const script of p.scripts) {
      const fileId = cassandra.types.Uuid.random();
      const upfolderId = script.folder && folderMap[script.folder] ? folderMap[script.folder] : null;
      await client.execute(
        `INSERT INTO files (plugin, id, name, upfolder, is_folder, created, updated)
         VALUES (?, ?, ?, ?, ?, ?, ?)`,
        [pluginId, fileId, script.name, upfolderId, false, now, now],
        { prepare: true }
      );

      await client.execute(
        `INSERT INTO scripts (file, content, created, updated)
         VALUES (?, ?, ?, ?)`,
        [fileId, Buffer.from(script.content, 'utf-8'), now, now],
        { prepare: true }
      );
    }
  }
}

/**
 * List all plugins from database. Auto-seeds starter plugins if table is empty.
 */
export async function listPlugins(): Promise<PluginRecord[]> {
  const client = await getKeyspaceClient();
  let res = await client.execute('SELECT * FROM plugins');

  if (!res.rowLength || res.rowLength === 0) {
    await seedStarterPlugins();
    res = await client.execute('SELECT * FROM plugins');
  }

  return res.rows.map((r) => ({
    id: r.id.toString(),
    path: r.path || '',
    endpoint: r.endpoint || '',
    name: r.name || '',
    description: r.description || '',
    pp: r.pp || '',
    version: r.version || '1.0.0',
    created: r.created ? r.created.toString() : '',
    updated: r.updated ? r.updated.toString() : '',
    authority: r.authority || 'ADMIN',
    active: typeof r.active === 'number' ? r.active : 1,
  }));
}

/**
 * Find a plugin by id
 */
export async function getPluginById(idStr: string): Promise<PluginRecord | null> {
  const client = await getKeyspaceClient();
  const pluginUuid = cassandra.types.Uuid.fromString(idStr);
  const res = await client.execute('SELECT * FROM plugins WHERE id = ? ALLOW FILTERING', [pluginUuid], {
    prepare: true,
  });

  if (!res.rowLength || res.rowLength === 0) {
    return null;
  }

  const r = res.rows[0];
  return {
    id: r.id.toString(),
    path: r.path || '',
    endpoint: r.endpoint || '',
    name: r.name || '',
    description: r.description || '',
    pp: r.pp || '',
    version: r.version || '1.0.0',
    created: r.created ? r.created.toString() : '',
    updated: r.updated ? r.updated.toString() : '',
    authority: r.authority || 'ADMIN',
    active: typeof r.active === 'number' ? r.active : 1,
  };
}

/**
 * Create a new plugin along with default main.rs
 */
export async function createPlugin(data: {
  name: string;
  description?: string;
  path?: string;
  endpoint?: string;
  version?: string;
  authority?: string;
  pp?: string;
  active?: number;
}): Promise<PluginRecord> {
  const client = await getKeyspaceClient();
  const pluginId = cassandra.types.Uuid.random();
  const now = cassandra.types.LocalDate.now();

  const name = data.name.trim();
  if (!name) {
    throw new Error('Plugin name is required.');
  }

  const slug = data.path?.trim() || name.toLowerCase().replace(/[^a-z0-9_-]/g, '-').replace(/-+/g, '-').replace(/^-|-$/g, '') || `plugin-${Date.now()}`;
  const endpoint = data.endpoint?.trim() || `/api/plugins/${slug}`;
  const description = data.description?.trim() || 'Custom Anteiku runtime extension.';
  const version = data.version?.trim() || 'v1.0.0';
  const authority = data.authority?.trim() || 'DEVELOPER';
  const pp = data.pp?.trim() || '/pp/default.webp';
  const active = typeof data.active === 'number' ? data.active : 1;

  await client.execute(
    `INSERT INTO plugins (id, path, endpoint, name, description, pp, version, created, updated, authority, active)
     VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)`,
    [pluginId, slug, endpoint, name, description, pp, version, now, now, authority, active],
    { prepare: true }
  );

  // Automatically create a default main.rs file in the root of the plugin
  const scriptFileId = cassandra.types.Uuid.random();
  await client.execute(
    `INSERT INTO files (plugin, id, name, upfolder, is_folder, created, updated)
     VALUES (?, ?, ?, ?, ?, ?, ?)`,
    [pluginId, scriptFileId, 'main.rs', null, false, now, now],
    { prepare: true }
  );

  const defaultRustCode = `// Anteiku Plugin Engine - Rust Runtime\n// Plugin: ${name}\n\npub fn init() {\n    println!("Anteiku Plugin [${name}] initialized successfully.");\n}\n\npub fn main() {\n    init();\n}\n`;

  await client.execute(
    `INSERT INTO scripts (file, content, created, updated)
     VALUES (?, ?, ?, ?)`,
    [scriptFileId, Buffer.from(defaultRustCode, 'utf-8'), now, now],
    { prepare: true }
  );

  return {
    id: pluginId.toString(),
    path: slug,
    endpoint,
    name,
    description,
    pp,
    version,
    created: now.toString(),
    updated: now.toString(),
    authority,
    active,
  };
}

/**
 * Toggle plugin active status
 */
export async function togglePluginActive(idStr: string): Promise<PluginRecord> {
  const plugin = await getPluginById(idStr);
  if (!plugin) {
    throw new Error(`Plugin not found with ID: ${idStr}`);
  }

  const client = await getKeyspaceClient();
  const newActive = plugin.active === 1 ? 0 : 1;
  const now = cassandra.types.LocalDate.now();
  const pluginUuid = cassandra.types.Uuid.fromString(plugin.id);

  await client.execute(
    `UPDATE plugins SET active = ?, updated = ? WHERE path = ? AND id = ?`,
    [newActive, now, plugin.path, pluginUuid],
    { prepare: true }
  );

  plugin.active = newActive;
  plugin.updated = now.toString();
  return plugin;
}

/**
 * Update plugin settings/metadata
 */
export async function updatePlugin(
  idStr: string,
  updates: Partial<Pick<PluginRecord, 'name' | 'description' | 'version' | 'authority' | 'endpoint' | 'pp'>>
): Promise<PluginRecord> {
  const plugin = await getPluginById(idStr);
  if (!plugin) {
    throw new Error(`Plugin not found with ID: ${idStr}`);
  }

  const client = await getKeyspaceClient();
  const now = cassandra.types.LocalDate.now();
  const pluginUuid = cassandra.types.Uuid.fromString(plugin.id);

  const name = updates.name !== undefined ? updates.name.trim() : plugin.name;
  const description = updates.description !== undefined ? updates.description.trim() : plugin.description;
  const version = updates.version !== undefined ? updates.version.trim() : plugin.version;
  const authority = updates.authority !== undefined ? updates.authority.trim() : plugin.authority;
  const endpoint = updates.endpoint !== undefined ? updates.endpoint.trim() : plugin.endpoint;
  const pp = updates.pp !== undefined ? updates.pp.trim() : plugin.pp;

  await client.execute(
    `UPDATE plugins SET name = ?, description = ?, version = ?, authority = ?, endpoint = ?, pp = ?, updated = ?
     WHERE path = ? AND id = ?`,
    [name, description, version, authority, endpoint, pp, now, plugin.path, pluginUuid],
    { prepare: true }
  );

  return {
    ...plugin,
    name,
    description,
    version,
    authority,
    endpoint,
    pp,
    updated: now.toString(),
  };
}

/**
 * Delete a plugin and all its files & scripts
 */
export async function deletePlugin(idStr: string): Promise<boolean> {
  const plugin = await getPluginById(idStr);
  if (!plugin) {
    return false;
  }

  const client = await getKeyspaceClient();
  const pluginUuid = cassandra.types.Uuid.fromString(idStr);

  // Fetch all files
  const files = await listPluginFiles(idStr);
  for (const f of files) {
    if (!f.is_folder) {
      const fileUuid = cassandra.types.Uuid.fromString(f.id);
      await client.execute('DELETE FROM scripts WHERE file = ?', [fileUuid], { prepare: true });
    }
    const fUuid = cassandra.types.Uuid.fromString(f.id);
    await client.execute('DELETE FROM files WHERE plugin = ? AND id = ?', [pluginUuid, fUuid], { prepare: true });
  }

  // Delete plugin entry
  await client.execute('DELETE FROM plugins WHERE path = ? AND id = ?', [plugin.path, pluginUuid], { prepare: true });
  return true;
}

/**
 * List all files and folders for a given plugin
 */
export async function listPluginFiles(pluginIdStr: string): Promise<FileRecord[]> {
  const client = await getKeyspaceClient();
  const pluginUuid = cassandra.types.Uuid.fromString(pluginIdStr);
  const res = await client.execute('SELECT * FROM files WHERE plugin = ?', [pluginUuid], { prepare: true });

  return res.rows.map((r) => ({
    plugin: r.plugin.toString(),
    id: r.id.toString(),
    name: r.name || '',
    upfolder: r.upfolder ? r.upfolder.toString() : null,
    is_folder: Boolean(r.is_folder),
    created: r.created ? r.created.toString() : '',
    updated: r.updated ? r.updated.toString() : '',
  }));
}

/**
 * Create a new folder inside a plugin
 */
export async function createFolder(
  pluginIdStr: string,
  folderName: string,
  upfolderIdStr?: string | null
): Promise<FileRecord> {
  const client = await getKeyspaceClient();
  const pluginUuid = cassandra.types.Uuid.fromString(pluginIdStr);
  const folderId = cassandra.types.Uuid.random();
  const now = cassandra.types.LocalDate.now();

  const validatedName = validateFolderName(folderName);
  const upfolderUuid = upfolderIdStr ? cassandra.types.Uuid.fromString(upfolderIdStr) : null;

  await client.execute(
    `INSERT INTO files (plugin, id, name, upfolder, is_folder, created, updated)
     VALUES (?, ?, ?, ?, ?, ?, ?)`,
    [pluginUuid, folderId, validatedName, upfolderUuid, true, now, now],
    { prepare: true }
  );

  return {
    plugin: pluginIdStr,
    id: folderId.toString(),
    name: validatedName,
    upfolder: upfolderIdStr || null,
    is_folder: true,
    created: now.toString(),
    updated: now.toString(),
  };
}

/**
 * Create a new script file inside a plugin.
 * STRICT ENFORCEMENT: All script files must strictly have .rs extension.
 */
export async function createScript(
  pluginIdStr: string,
  filename: string,
  upfolderIdStr?: string | null,
  content?: string
): Promise<FileRecord> {
  const client = await getKeyspaceClient();
  const pluginUuid = cassandra.types.Uuid.fromString(pluginIdStr);
  const fileId = cassandra.types.Uuid.random();
  const now = cassandra.types.LocalDate.now();

  // Validate and normalize to strict .rs extension
  const normalizedFilename = validateAndNormalizeRustFilename(filename);
  const upfolderUuid = upfolderIdStr ? cassandra.types.Uuid.fromString(upfolderIdStr) : null;

  await client.execute(
    `INSERT INTO files (plugin, id, name, upfolder, is_folder, created, updated)
     VALUES (?, ?, ?, ?, ?, ?, ?)`,
    [pluginUuid, fileId, normalizedFilename, upfolderUuid, false, now, now],
    { prepare: true }
  );

  const initialCode =
    content !== undefined && content !== null
      ? content
      : `// Anteiku Rust Module: ${normalizedFilename}\n\npub fn run() {\n    // Implementation logic here\n}\n`;

  await client.execute(
    `INSERT INTO scripts (file, content, created, updated)
     VALUES (?, ?, ?, ?)`,
    [fileId, Buffer.from(initialCode, 'utf-8'), now, now],
    { prepare: true }
  );

  return {
    plugin: pluginIdStr,
    id: fileId.toString(),
    name: normalizedFilename,
    upfolder: upfolderIdStr || null,
    is_folder: false,
    created: now.toString(),
    updated: now.toString(),
  };
}

/**
 * Read script content from scripts table
 */
export async function getScriptContent(fileIdStr: string): Promise<{ file: string; content: string }> {
  const client = await getKeyspaceClient();
  const fileUuid = cassandra.types.Uuid.fromString(fileIdStr);
  const res = await client.execute('SELECT content FROM scripts WHERE file = ?', [fileUuid], { prepare: true });

  if (!res.rowLength || res.rowLength === 0) {
    return { file: fileIdStr, content: '' };
  }

  const row = res.rows[0];
  const content = row.content
    ? Buffer.isBuffer(row.content)
      ? row.content.toString('utf-8')
      : String(row.content)
    : '';

  return { file: fileIdStr, content };
}

/**
 * Update script content in scripts table
 */
export async function updateScriptContent(fileIdStr: string, content: string): Promise<boolean> {
  const client = await getKeyspaceClient();
  const fileUuid = cassandra.types.Uuid.fromString(fileIdStr);
  const now = cassandra.types.LocalDate.now();

  await client.execute(
    `INSERT INTO scripts (file, content, updated)
     VALUES (?, ?, ?)`,
    [fileUuid, Buffer.from(content, 'utf-8'), now],
    { prepare: true }
  );

  return true;
}

/**
 * Delete a file or folder (and cascade delete scripts and children if folder)
 */
export async function deleteFileOrFolder(pluginIdStr: string, fileIdStr: string): Promise<boolean> {
  const client = await getKeyspaceClient();
  const pluginUuid = cassandra.types.Uuid.fromString(pluginIdStr);
  const targetUuid = cassandra.types.Uuid.fromString(fileIdStr);

  const allFiles = await listPluginFiles(pluginIdStr);
  const target = allFiles.find((f) => f.id === fileIdStr);
  if (!target) {
    return false;
  }

  const toDeleteIds: string[] = [fileIdStr];

  if (target.is_folder) {
    // Collect all descendants recursively
    const collectDescendants = (parentId: string) => {
      const children = allFiles.filter((f) => f.upfolder === parentId);
      for (const child of children) {
        toDeleteIds.push(child.id);
        if (child.is_folder) {
          collectDescendants(child.id);
        }
      }
    };
    collectDescendants(fileIdStr);
  }

  for (const id of toDeleteIds) {
    const item = allFiles.find((f) => f.id === id);
    const itemUuid = cassandra.types.Uuid.fromString(id);
    if (item && !item.is_folder) {
      await client.execute('DELETE FROM scripts WHERE file = ?', [itemUuid], { prepare: true });
    }
    await client.execute('DELETE FROM files WHERE plugin = ? AND id = ?', [pluginUuid, itemUuid], { prepare: true });
  }

  return true;
}

/**
 * Format Rust source code using system rustfmt
 */
export async function formatRustCode(
  code: string
): Promise<{ success: boolean; formatted?: string; error?: string }> {
  const trimmed = code.trim();
  if (!trimmed) {
    return { success: true, formatted: code };
  }

  return new Promise((resolve) => {
    try {
      const { spawn } = require('child_process');
      const child = spawn('/usr/bin/rustfmt', ['--emit', 'stdout']);
      let stdout = '';
      let stderr = '';

      child.stdout.on('data', (chunk: Buffer) => {
        stdout += chunk.toString('utf-8');
      });

      child.stderr.on('data', (chunk: Buffer) => {
        stderr += chunk.toString('utf-8');
      });

      child.on('error', (err: any) => {
        resolve({ success: false, error: `rustfmt error: ${err?.message || 'not found'}` });
      });

      child.on('close', (exitCode: number) => {
        if (exitCode === 0 && stdout) {
          resolve({ success: true, formatted: stdout });
        } else {
          resolve({
            success: false,
            error: stderr ? stderr.trim() : 'rustfmt syntax check failed.',
          });
        }
      });

      child.stdin.write(code);
      child.stdin.end();
    } catch (err: any) {
      resolve({ success: false, error: err?.message || 'Failed to execute rustfmt' });
    }
  });
}
