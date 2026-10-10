import { FastifyInstance, FastifyRequest, FastifyReply } from 'fastify';
import { authenticateStaff, getDbLogs, getUserByUsername, LoginCredentials } from './auth.service.js';
import { verifyUserToken } from '../../utils/jwt.js';
import { checkDatabaseState } from '../../db/metadata.js';

export function extractAuthToken(request: FastifyRequest): string | null {
  const authHeader = request.headers['authorization'];
  if (authHeader && typeof authHeader === 'string') {
    if (authHeader.startsWith('Bearer ')) {
      return authHeader.substring(7).trim();
    }
    return authHeader.trim();
  }

  const customToken = request.headers['x-access-token'] || request.headers['token'];
  if (typeof customToken === 'string' && customToken.trim()) {
    return customToken.trim();
  }

  return null;
}

export async function authRoutes(server: FastifyInstance) {
  const handleLogin = async (request: FastifyRequest<{ Body: LoginCredentials }>, reply: FastifyReply) => {
    // If schema is missing required tables, reject login and prompt install
    const dbState = await checkDatabaseState();
    if (dbState.needsInstall) {
      reply.status(428);
      return {
        success: false,
        needsInstall: true,
        error: 'Database schema incomplete or missing tables from metadata.sql. Install wizard required.',
      };
    }

    const creds = request.body || {};
    const clientIp =
      (request.headers['x-forwarded-for'] as string)?.split(',')[0]?.trim() ||
      request.ip ||
      request.socket.remoteAddress ||
      '127.0.0.1';
    const userAgent = (request.headers['user-agent'] as string) || 'Anteiku Web Console';
    const result = await authenticateStaff(creds, clientIp, userAgent);

    if (!result.success) {
      reply.status(result.isRateLimited ? 429 : 401);
      return result;
    }

    return result;
  };

  /**
   * Session verification endpoint.
   * Reads the JWT token (which contains only the username),
   * decodes it, and retrieves fresh user data from the database every time.
   */
  const handleMe = async (request: FastifyRequest, reply: FastifyReply) => {
    // If schema is missing required tables, prompt install
    const dbState = await checkDatabaseState();
    if (dbState.needsInstall) {
      reply.status(428);
      return {
        success: false,
        needsInstall: true,
        error: 'Database schema synchronization required. Install wizard needed.',
      };
    }

    const token = extractAuthToken(request);
    if (!token) {
      reply.status(401);
      return {
        success: false,
        error: 'Authentication required. No session token provided.',
      };
    }

    // Verify token: payload contains ONLY username
    const decoded = verifyUserToken(token);
    if (!decoded || !decoded.username) {
      reply.status(401);
      return {
        success: false,
        error: 'Session expired or invalid token. Please log in again.',
      };
    }

    // Fetch fresh user data from database every time ("her seferinde db'den al verileri")
    const user = await getUserByUsername(decoded.username);
    if (!user) {
      reply.status(401);
      return {
        success: false,
        error: 'User not found in database or account has been removed.',
      };
    }

    return {
      success: true,
      user,
    };
  };

  // Login routes
  server.post('/api/auth/login', handleLogin);
  server.post('/api/login', handleLogin);
  server.post('/login', handleLogin);

  // JWT Session / Me routes
  server.get('/api/auth/me', handleMe);
  server.get('/api/me', handleMe);
  server.get('/api/auth/session', handleMe);

  // Real DB logs from ScyllaDB's 'logs' table for dashboard telemetry
  const handleGetFailedLogins = async () => {
    const logs = await getDbLogs();
    return {
      success: true,
      source: 'scylladb_table_logs',
      count: logs.length,
      logs,
    };
  };

  server.get('/api/auth/failed-logins', handleGetFailedLogins);
  server.get('/api/dashboard/failed-logins', handleGetFailedLogins);
}
