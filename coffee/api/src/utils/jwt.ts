import jwt from 'jsonwebtoken';
import { config } from '../config/env.js';

export interface UserTokenPayload {
  username: string;
}

/**
 * Sign a JWT containing ONLY the username in payload.
 * Strictly adheres to requirement: "sadece username sakla".
 */
export function signUserToken(username: string): string {
  const payload: UserTokenPayload = {
    username: username.trim(),
  };

  return jwt.sign(payload, config.jwtSecret, {
    expiresIn: config.jwtExpiresIn as jwt.SignOptions['expiresIn'],
  });
}

/**
 * Verify and decode a JWT token.
 * Returns decoded payload containing the username, or null if invalid/expired.
 */
export function verifyUserToken(token: string): UserTokenPayload | null {
  try {
    const decoded = jwt.verify(token, config.jwtSecret) as any;
    if (decoded && typeof decoded.username === 'string' && decoded.username.trim()) {
      return {
        username: decoded.username.trim(),
      };
    }
    return null;
  } catch {
    return null;
  }
}
