import { FastifyInstance, FastifyRequest, FastifyReply } from 'fastify';
import {
  getInstallStatus,
  performInstall,
  resetDatabase,
  testConnectionOnDemand,
  createSchemaOnly,
  saveSecuritySettings,
  getSecuritySettings,
  SecuritySettings,
  SetupInput,
} from './install.service.js';

function isLocalhostRequest(request: FastifyRequest): boolean {
  const ip = request.ip || request.socket.remoteAddress || '';
  const isLoopbackIp =
    ip === '127.0.0.1' ||
    ip === '::1' ||
    ip === '::ffff:127.0.0.1' ||
    ip.endsWith(':127.0.0.1') ||
    ip === 'localhost';

  const forwarded = (request.headers['x-forwarded-for'] as string)?.split(',')[0]?.trim();
  if (forwarded) {
    const isForwardedLoopback =
      forwarded === '127.0.0.1' ||
      forwarded === '::1' ||
      forwarded === '::ffff:127.0.0.1' ||
      forwarded.endsWith(':127.0.0.1');
    if (!isForwardedLoopback) return false;
  }

  return isLoopbackIp;
}

export async function installRoutes(server: FastifyInstance) {
  // Check if installation is needed and retrieve setup info
  server.get('/api/install/status', async (request: FastifyRequest, reply: FastifyReply) => {
    try {
      const status = await getInstallStatus();
      const isLocal = isLocalhostRequest(request);
      return {
        ...status,
        isLocal,
      };
    } catch (err: any) {
      reply.status(500);
      return {
        connected: false,
        needsInstall: true,
        isLocal: isLocalhostRequest(request),
        error: err?.message || 'Error checking install status',
      };
    }
  });

  // Test ScyllaDB connection on demand
  server.get('/api/install/test-db', async (request: FastifyRequest, reply: FastifyReply) => {
    if (!isLocalhostRequest(request)) {
      reply.status(403);
      return {
        ok: false,
        error: 'Access Denied: Setup operations are restricted to localhost. Please access from the local host device.',
      };
    }

    try {
      const result = await testConnectionOnDemand();
      return result;
    } catch (err: any) {
      reply.status(500);
      return {
        ok: false,
        error: err?.message || 'Database connectivity test failed',
      };
    }
  });

  // Initialize keyspace and tables from metadata.sql
  server.post('/api/install/init-schema', async (request: FastifyRequest, reply: FastifyReply) => {
    if (!isLocalhostRequest(request)) {
      reply.status(403);
      return {
        success: false,
        error: 'Access Denied: Setup operations are restricted to localhost. Please access from the local host device.',
      };
    }

    try {
      const result = await createSchemaOnly();
      return result;
    } catch (err: any) {
      reply.status(400);
      return {
        success: false,
        error: err?.message || 'Schema and table initialization failed',
      };
    }
  });

  // Get current security settings (rate limits & failed login logging)
  server.get('/api/install/security-settings', async (request: FastifyRequest, reply: FastifyReply) => {
    try {
      const settings = await getSecuritySettings();
      return { success: true, settings };
    } catch (err: any) {
      reply.status(500);
      return { success: false, error: err?.message || 'Failed to load security settings' };
    }
  });

  // Save security settings to ScyllaDB 'settings' table
  server.post('/api/install/security-settings', async (request: FastifyRequest<{ Body: SecuritySettings }>, reply: FastifyReply) => {
    if (!isLocalhostRequest(request)) {
      reply.status(403);
      return {
        success: false,
        error: 'Access Denied: Setup operations are restricted to localhost.',
      };
    }

    try {
      const body = request.body || ({} as SecuritySettings);
      const result = await saveSecuritySettings(body);
      return result;
    } catch (err: any) {
      reply.status(400);
      return { success: false, error: err?.message || 'Failed to save security settings' };
    }
  });

  // Execute database setup & create initial developer user
  server.post('/api/install/setup', async (request: FastifyRequest<{ Body: SetupInput }>, reply: FastifyReply) => {
    if (!isLocalhostRequest(request)) {
      reply.status(403);
      return {
        success: false,
        error: 'Access Denied: Setup operations are restricted to localhost. Please access from the local host device.',
      };
    }

    try {
      const body = request.body || ({} as SetupInput);
      const result = await performInstall(body);
      return result;
    } catch (err: any) {
      reply.status(400);
      return {
        success: false,
        error: err?.message || 'Failed to complete installation',
      };
    }
  });

  // Reset entire database with password confirmation
  const handleReset = async (request: FastifyRequest<{ Body: { password?: string } }>, reply: FastifyReply) => {
    if (!isLocalhostRequest(request)) {
      reply.status(403);
      return {
        success: false,
        error: 'Access Denied: Database reset operations are restricted to localhost.',
      };
    }

    try {
      const { password } = request.body || {};
      const result = await resetDatabase(password || '');
      return result;
    } catch (err: any) {
      reply.status(400);
      return {
        success: false,
        error: err?.message || 'Database purge operation failed',
      };
    }
  };

  server.post('/api/install/reset', handleReset);
  server.post('/api/settings/reset', handleReset);
}

