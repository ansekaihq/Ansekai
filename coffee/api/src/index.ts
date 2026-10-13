import Fastify from 'fastify';
import cors from '@fastify/cors';
import fastifyStatic from '@fastify/static';
import fastifyMultipart from '@fastify/multipart';
import { config } from './config/env.js';
import { authRoutes } from './modules/auth/auth.routes.js';
import { installRoutes } from './modules/install/install.routes.js';
import { userRoutes } from './modules/user/user.routes.js';
import { pluginRoutes } from './modules/plugin/plugin.routes.js';
import { databaseRoutes } from './modules/database/database.routes.js';
import { getUploadsPpDir } from './modules/user/user.service.js';
import { checkDatabaseState } from './db/metadata.js';

const server = Fastify({
  logger: true,
});

// Enable CORS
server.register(cors, {
  origin: '*',
});

// Anti-crawler and anti-indexing protection: prevent search engines from ever indexing API
server.addHook('onSend', async (request, reply) => {
  reply.header('X-Robots-Tag', 'noindex, nofollow, noarchive, nosnippet, noimageindex, notranslate');
  reply.header('X-Frame-Options', 'DENY');
});

// Serve strict robots.txt from API
server.get('/robots.txt', async (request, reply) => {
  reply.type('text/plain');
  return 'User-agent: *\nDisallow: /\n';
});

// Register file upload support
server.register(fastifyMultipart, {
  limits: {
    fileSize: 10 * 1024 * 1024, // 10MB
  },
});

// Serve profile pictures directly from API (uploads/pp)
const uploadsDir = getUploadsPpDir();
server.register(fastifyStatic, {
  root: uploadsDir,
  prefix: '/pp/',
  decorateReply: true,
});

server.register(fastifyStatic, {
  root: uploadsDir,
  prefix: '/uploads/pp/',
  decorateReply: false,
});

// Health check endpoint
server.get('/health', async () => {
  return { status: 'ok', timestamp: new Date().toISOString() };
});

// Register modular routes
server.register(authRoutes);
server.register(installRoutes);
server.register(userRoutes);
server.register(pluginRoutes);
server.register(databaseRoutes);

const start = async () => {
  try {
    await server.listen({ port: config.port, host: config.host });
    console.log(`Anteiku API server running at http://localhost:${config.port}`);

    // Perform non-blocking database state check on startup
    checkDatabaseState()
      .then((state) => {
        if (!state.connected) {
          console.warn(`[ScyllaDB] Not connected yet (${state.error || 'Connection refused'}). Install wizard will be available at /install when Scylla is ready.`);
        } else if (state.needsInstall) {
          console.log('[ScyllaDB] Connected. No staff users found or schema not yet initialized. Install wizard is required.');
        } else {
          console.log(`[ScyllaDB] Connected. Staff table found with ${state.staffCount} user(s).`);
        }
      })
      .catch((err) => {
        console.warn('[ScyllaDB Check Warning]:', err?.message);
      });
  } catch (err) {
    server.log.error(err);
    process.exit(1);
  }
};

start();
