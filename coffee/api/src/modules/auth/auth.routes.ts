import { FastifyInstance, FastifyRequest, FastifyReply } from 'fastify';
import { authenticateStaff, getDbLogs, LoginCredentials } from './auth.service.js';

export async function authRoutes(server: FastifyInstance) {
  const handleLogin = async (request: FastifyRequest<{ Body: LoginCredentials }>, reply: FastifyReply) => {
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

  // Login routes
  server.post('/api/auth/login', handleLogin);
  server.post('/api/login', handleLogin);
  server.post('/login', handleLogin);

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
