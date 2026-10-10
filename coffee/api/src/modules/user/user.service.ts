import fs from 'fs/promises';
import fsSync from 'fs';
import path from 'path';
import { getKeyspaceClient } from '../../db/scylla.js';
import { hashPassword, verifyPassword } from '../../utils/crypto.js';
import { validatePasswordStrength } from '../install/install.service.js';
import { config } from '../../config/env.js';

export function getUploadsPpDir(): string {
  const possibleDirs = [
    path.resolve(process.cwd(), 'uploads/pp'),
    path.resolve(process.cwd(), 'api/uploads/pp'),
    path.resolve(process.cwd(), '../api/uploads/pp'),
  ];
  for (const d of possibleDirs) {
    if (fsSync.existsSync(d)) {
      return d;
    }
  }
  const defaultDir = path.resolve(process.cwd(), 'uploads/pp');
  fsSync.mkdirSync(defaultDir, { recursive: true });
  return defaultDir;
}

/**
 * Save newly uploaded avatar image to api/uploads/pp and update staff.pp in ScyllaDB
 */
export async function updateUserAvatar(username: string, fileBuffer: Buffer, extension: string) {
  const cleanExt = extension.replace(/^\./, '').toLowerCase() || 'webp';
  const allowed = ['webp', 'png', 'jpg', 'jpeg', 'gif'];
  if (!allowed.includes(cleanExt)) {
    throw new Error('Unsupported image format. Allowed: webp, png, jpg, jpeg, gif');
  }

  const filename = `custom_${Date.now()}_${Math.random().toString(36).slice(2, 8)}.${cleanExt}`;
  const targetDir = getUploadsPpDir();
  await fs.mkdir(targetDir, { recursive: true });
  const targetPath = path.join(targetDir, filename);

  await fs.writeFile(targetPath, fileBuffer);
  const avatarPath = `/pp/${filename}`;

  // Update ScyllaDB staff table
  try {
    const keyspaceClient = await getKeyspaceClient();
    await keyspaceClient.execute(
      'UPDATE staff SET pp = ? WHERE username = ?',
      [avatarPath, username],
      { prepare: true }
    );
  } catch (err: any) {
    console.warn('[ScyllaDB User Avatar Update Warning]:', err?.message);
  }

  return {
    success: true,
    pp: avatarPath,
  };
}

/**
 * Select a preset avatar from gallery and update staff.pp in ScyllaDB
 */
export async function updateUserAvatarPreset(username: string, avatarPath: string) {
  const cleanPath = avatarPath.trim();
  if (!cleanPath.startsWith('/pp/')) {
    throw new Error('Invalid avatar path.');
  }

  try {
    const keyspaceClient = await getKeyspaceClient();
    await keyspaceClient.execute(
      'UPDATE staff SET pp = ? WHERE username = ?',
      [cleanPath, username],
      { prepare: true }
    );
  } catch (err: any) {
    console.warn('[ScyllaDB Preset Avatar Update Warning]:', err?.message);
  }

  return {
    success: true,
    pp: cleanPath,
  };
}

/**
 * List all preset avatars available in api/uploads/pp
 */
export async function listAvailableAvatars(): Promise<string[]> {
  const dir = getUploadsPpDir();
  try {
    const files = await fs.readdir(dir);
    return files
      .filter((file) => !file.startsWith('.') && /\.(webp|png|jpg|jpeg|gif)$/i.test(file))
      .map((file) => `/pp/${file}`);
  } catch {
    return ['/pp/1791626085933.webp', '/pp/1791626097908.webp', '/pp/1791626107577.webp'];
  }
}

/**
 * Change user password with current password verification and Argon2 hashing.
 * Username cannot be changed.
 */
export async function changeUserPassword(username: string, oldPass: string, newPass: string) {
  const cleanUser = username?.trim();
  const oldPassword = oldPass?.trim();
  const newPassword = newPass?.trim();

  if (!cleanUser) {
    throw new Error('Username is missing.');
  }
  if (!oldPassword) {
    throw new Error('Current password is required.');
  }
  if (!newPassword) {
    throw new Error('New password cannot be empty.');
  }
  if (oldPassword === newPassword) {
    throw new Error('New password cannot be the same as your current password.');
  }

  const validation = validatePasswordStrength(newPassword);
  if (!validation.valid) {
    throw new Error(validation.error || 'New password does not meet security requirements.');
  }

  // 1. Fetch current user password from ScyllaDB staff table
  let verified = false;
  try {
    const keyspaceClient = await getKeyspaceClient();
    const result = await keyspaceClient.execute(
      'SELECT password FROM staff WHERE username = ?',
      [cleanUser],
      { prepare: true }
    );
    const row = result.first();
    if (row && row['password']) {
      verified = await verifyPassword(row['password'], oldPassword);
    }
  } catch (dbErr: any) {
    console.warn('[ScyllaDB Change Password Query Error]:', dbErr?.message);
  }

  // Fallback check if user is using config credentials
  if (!verified && cleanUser === config.panel.username.trim() && oldPassword === config.panel.password.trim()) {
    verified = true;
  }

  if (!verified) {
    throw new Error('Current password is incorrect. Please check your credentials.');
  }

  // 2. Hash new password with Argon2
  const newHashed = await hashPassword(newPassword);

  // 3. Update password in ScyllaDB staff table
  try {
    const keyspaceClient = await getKeyspaceClient();
    await keyspaceClient.execute(
      'UPDATE staff SET password = ? WHERE username = ?',
      [newHashed, cleanUser],
      { prepare: true }
    );
  } catch (dbErr: any) {
    console.warn('[ScyllaDB Update Password Error]:', dbErr?.message);
  }

  return {
    success: true,
    message: 'Password updated successfully.',
  };
}
