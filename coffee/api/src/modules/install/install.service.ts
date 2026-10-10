import fs from 'fs/promises';
import path from 'path';
import cassandra from 'cassandra-driver';
import {
  checkDatabaseState,
  initializeMetadataSchema,
  readMetadataSql,
  parseMetadataSql,
} from '../../db/metadata.js';
import { getKeyspaceClient } from '../../db/scylla.js';
import { hashPassword } from '../../utils/crypto.js';
import { signUserToken } from '../../utils/jwt.js';

export interface SecuritySettings {
  maxAttempts: number;
  windowMinutes: number;
  enableLogs: boolean;
}

export interface SetupInput {
  username: string;
  email?: string;
  password: string;
  pp?: string;
  securitySettings?: SecuritySettings;
}

/**
 * List available profile pictures from the frontend/public/pp directory
 */
export async function getAvailableAvatars(): Promise<string[]> {
  const possibleDirs = [
    path.resolve(process.cwd(), '../frontend/public/pp'),
    path.resolve(process.cwd(), 'frontend/public/pp'),
    path.resolve(process.cwd(), '../../coffee/frontend/public/pp'),
  ];

  for (const dir of possibleDirs) {
    try {
      const files = await fs.readdir(dir);
      const avatars = files
        .filter((file) => !file.startsWith('.') && /\.(webp|png|jpg|jpeg|svg)$/i.test(file))
        .map((file) => `/pp/${file}`);
      if (avatars.length > 0) {
        return avatars;
      }
    } catch {
      // directory might not exist at this path
    }
  }

  return ['/pp/1791626085933.webp', '/pp/1791626097908.webp', '/pp/1791626107577.webp'];
}

/**
 * Check install status and return environment info for the install wizard
 */
export async function getInstallStatus() {
  const dbState = await checkDatabaseState();
  const avatars = await getAvailableAvatars();
  const sqlContent = await readMetadataSql();
  const parsedSchema = parseMetadataSql(sqlContent);

  return {
    ...dbState,
    avatars,
    metadataSql: sqlContent,
    parsedSchema,
  };
}

/**
 * Test ScyllaDB connection on demand
 */
export async function testConnectionOnDemand() {
  const { testScyllaConnection } = await import('../../db/scylla.js');
  const { config } = await import('../../config/env.js');
  const result = await testScyllaConnection();

  return {
    ok: result.ok,
    host: config.scylla.host,
    port: config.scylla.port,
    keyspace: config.scylla.keyspace,
    error: result.error,
  };
}

/**
 * Initialize only the keyspace and tables from metadata.sql
 */
export async function createSchemaOnly() {
  await initializeMetadataSchema();
  return {
    success: true,
    message: 'Keyspace anteiku and staff table successfully created.',
  };
}

/**
 * Validate password strength: minimum 8 chars, uppercase, lowercase, number, symbol
 */
export function validatePasswordStrength(password: string): { valid: boolean; error?: string; score: number } {
  if (!password || password.length < 8) {
    return { valid: false, error: 'Password must be at least 8 characters long.', score: 1 };
  }

  const hasLower = /[a-z]/.test(password);
  const hasUpper = /[A-Z]/.test(password);
  const hasNumber = /[0-9]/.test(password);
  const hasSpecial = /[^A-Za-z0-9]/.test(password);

  let score = 0;
  if (password.length >= 8) score++;
  if (password.length >= 12) score++;
  if (hasLower && hasUpper) score++;
  if (hasNumber) score++;
  if (hasSpecial) score++;

  if (!hasLower || !hasUpper) {
    return { valid: false, error: 'Password must include both uppercase and lowercase letters.', score };
  }
  if (!hasNumber) {
    return { valid: false, error: 'Password must include at least one number (0-9).', score };
  }
  if (!hasSpecial) {
    return { valid: false, error: 'Password must include at least one special symbol (!@#$%^&*).', score };
  }

  return { valid: true, score };
}

/**
 * Save rate limit and logging configuration to ScyllaDB 'settings' table
 */
export async function saveSecuritySettings(settings: Partial<SecuritySettings>) {
  const maxAttempts = Math.max(1, settings.maxAttempts ?? 5);
  const windowMinutes = Math.max(1, settings.windowMinutes ?? 60);
  const enableLogs = settings.enableLogs !== false;

  const keyspaceClient = await getKeyspaceClient();
  const today = cassandra.types.LocalDate.now();

  const entries = [
    { key: 'rate_limit_login_attempts', value: String(maxAttempts) },
    { key: 'rate_limit_login_window_minutes', value: String(windowMinutes) },
    { key: 'enable_failed_login_logs', value: enableLogs ? 'true' : 'false' },
  ];

  for (const item of entries) {
    await keyspaceClient.execute(
      'INSERT INTO settings (key, value, created, updated) VALUES (?, ?, ?, ?)',
      [item.key, item.value, today, today],
      { prepare: true }
    );
  }

  return {
    success: true,
    settings: {
      maxAttempts,
      windowMinutes,
      enableLogs,
    },
  };
}

/**
 * Retrieve rate limiting and failed login logging configuration from 'settings' table
 */
export async function getSecuritySettings(): Promise<SecuritySettings> {
  const defaults: SecuritySettings = {
    maxAttempts: 5,
    windowMinutes: 60,
    enableLogs: true,
  };

  try {
    const keyspaceClient = await getKeyspaceClient();
    const result = await keyspaceClient.execute(
      "SELECT key, value FROM settings WHERE key IN ('rate_limit_login_attempts', 'rate_limit_login_window_minutes', 'enable_failed_login_logs')"
    );

    const map = new Map<string, string>();
    for (const row of result.rows) {
      map.set(row['key'], row['value']);
    }

    return {
      maxAttempts: map.has('rate_limit_login_attempts')
        ? parseInt(map.get('rate_limit_login_attempts')!, 10) || defaults.maxAttempts
        : defaults.maxAttempts,
      windowMinutes: map.has('rate_limit_login_window_minutes')
        ? parseInt(map.get('rate_limit_login_window_minutes')!, 10) || defaults.windowMinutes
        : defaults.windowMinutes,
      enableLogs: map.has('enable_failed_login_logs')
        ? map.get('enable_failed_login_logs') === 'true'
        : defaults.enableLogs,
    };
  } catch {
    return defaults;
  }
}

/**
 * Perform initial database installation and developer account creation
 */
export async function performInstall(input: SetupInput) {
  const username = input.username?.trim();
  const password = input.password?.trim();
  const email = (input.email || `${username}@anteiku.game`).trim();

  if (!username || !password) {
    throw new Error('Username and password are required');
  }

  // 1. Enforce strict password strength validation
  const validation = validatePasswordStrength(password);
  if (!validation.valid) {
    throw new Error(validation.error || 'Password is too weak. Please meet all complexity requirements.');
  }

  // 2. Initialize keyspace & tables from metadata schema
  await initializeMetadataSchema();

  // 3. Save security policies to 'settings' table
  if (input.securitySettings) {
    await saveSecuritySettings(input.securitySettings);
  } else {
    // Save defaults if not already present
    await saveSecuritySettings({ maxAttempts: 5, windowMinutes: 60, enableLogs: true });
  }

  // 4. Hash password with Argon2
  const hashedPassword = await hashPassword(password);

  // 5. Resolve profile picture
  let pp = input.pp?.trim();
  if (!pp) {
    const avatars = await getAvailableAvatars();
    pp = avatars[Math.floor(Math.random() * avatars.length)] || `/pp/${Date.now()}.webp`;
  }

  // 6. Insert developer staff into ScyllaDB
  const keyspaceClient = await getKeyspaceClient();
  await keyspaceClient.execute(
    'INSERT INTO staff (username, email, pp, password) VALUES (?, ?, ?, ?)',
    [username, email, pp, hashedPassword],
    { prepare: true }
  );

  // Sign token containing ONLY the username in payload
  const token = signUserToken(username);

  return {
    success: true,
    token,
    user: {
      username,
      email,
      pp,
    },
  };
}

/**
 * Drop keyspace and reset database after verifying password
 */
export async function resetDatabase(confirmPassword: string) {
  const password = confirmPassword?.trim();
  if (!password) {
    throw new Error('Password is required for authorization');
  }

  // 1. Validate password against staff in ScyllaDB or fallback config
  let isPasswordValid = false;

  try {
    const keyspaceClient = await getKeyspaceClient();
    const rows = await keyspaceClient.execute('SELECT password FROM staff LIMIT 20');
    for (const row of rows) {
      if (row['password']) {
        const valid = await (await import('../../utils/crypto.js')).verifyPassword(row['password'], password);
        if (valid) {
          isPasswordValid = true;
          break;
        }
      }
    }
  } catch {
    // If ScyllaDB is down or table doesn't exist, we fallback
  }

  // Check fallback config panel password
  const { config } = await import('../../config/env.js');
  if (!isPasswordValid && password === config.panel.password.trim()) {
    isPasswordValid = true;
  }

  if (!isPasswordValid) {
    throw new Error('Invalid credentials. Correct administrator password required.');
  }

  // 2. Drop keyspace from ScyllaDB
  try {
    const { getRootClient, resetClients } = await import('../../db/scylla.js');
    const rootClient = await getRootClient();
    await rootClient.execute(`DROP KEYSPACE IF EXISTS ${config.scylla.keyspace};`);
    await resetClients();
  } catch (err: any) {
    console.warn('Error executing DROP KEYSPACE:', err?.message);
    const { resetClients } = await import('../../db/scylla.js');
    await resetClients();
  }

  return {
    success: true,
    message: 'Database purged successfully. System reverted to setup mode.',
  };
}

