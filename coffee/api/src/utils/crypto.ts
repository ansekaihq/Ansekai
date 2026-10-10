import { hash, verify } from '@node-rs/argon2';

/**
 * Hash a plain-text password using Argon2id
 */
export async function hashPassword(plain: string): Promise<string> {
  return await hash(plain);
}

/**
 * Verify a plain-text password against an Argon2 hash
 */
export async function verifyPassword(hashed: string, plain: string): Promise<boolean> {
  try {
    return await verify(hashed, plain);
  } catch (error) {
    console.error('Error verifying Argon2 password:', error);
    return false;
  }
}
