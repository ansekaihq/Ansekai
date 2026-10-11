import { FastifyInstance, FastifyRequest, FastifyReply } from 'fastify';
import {
  listPlugins,
  getPluginById,
  createPlugin,
  updatePlugin,
  togglePluginActive,
  deletePlugin,
  listPluginFiles,
  createFolder,
  createScript,
  getScriptContent,
  updateScriptContent,
  deleteFileOrFolder,
  formatRustCode,
} from './plugin.service.js';

interface PluginParam {
  id: string;
}

interface FileParam {
  id: string;
  fileId: string;
}

interface CreatePluginBody {
  name: string;
  description?: string;
  path?: string;
  endpoint?: string;
  version?: string;
  authority?: string;
  pp?: string;
  active?: number;
}

interface UpdatePluginBody {
  name?: string;
  description?: string;
  endpoint?: string;
  version?: string;
  authority?: string;
  pp?: string;
}

interface CreateFolderBody {
  name: string;
  upfolder?: string | null;
}

interface CreateScriptBody {
  name: string;
  upfolder?: string | null;
  content?: string;
}

interface UpdateScriptBody {
  content: string;
}

export async function pluginRoutes(server: FastifyInstance) {
  /**
   * GET /api/plugins - List all plugins
   */
  server.get('/api/plugins', async (request: FastifyRequest, reply: FastifyReply) => {
    try {
      const plugins = await listPlugins();
      return { success: true, plugins };
    } catch (err: any) {
      server.log.error(err);
      reply.status(500);
      return { success: false, error: err.message || 'Failed to list plugins.' };
    }
  });

  /**
   * GET /api/plugins/:id - Get a single plugin
   */
  server.get<{ Params: PluginParam }>('/api/plugins/:id', async (request, reply) => {
    try {
      const plugin = await getPluginById(request.params.id);
      if (!plugin) {
        reply.status(404);
        return { success: false, error: 'Plugin not found.' };
      }
      return { success: true, plugin };
    } catch (err: any) {
      server.log.error(err);
      reply.status(500);
      return { success: false, error: err.message || 'Failed to get plugin.' };
    }
  });

  /**
   * POST /api/plugins - Create a new plugin
   */
  server.post<{ Body: CreatePluginBody }>('/api/plugins', async (request, reply) => {
    try {
      const { name, description, path, endpoint, version, authority, pp, active } = request.body || {};
      if (!name || !name.trim()) {
        reply.status(400);
        return { success: false, error: 'Plugin name is required.' };
      }

      const plugin = await createPlugin({
        name,
        description,
        path,
        endpoint,
        version,
        authority,
        pp,
        active,
      });

      return { success: true, plugin };
    } catch (err: any) {
      server.log.error(err);
      reply.status(400);
      return { success: false, error: err.message || 'Failed to create plugin.' };
    }
  });

  /**
   * PATCH /api/plugins/:id - Update plugin metadata
   */
  server.patch<{ Params: PluginParam; Body: UpdatePluginBody }>('/api/plugins/:id', async (request, reply) => {
    try {
      const updated = await updatePlugin(request.params.id, request.body || {});
      return { success: true, plugin: updated };
    } catch (err: any) {
      server.log.error(err);
      reply.status(400);
      return { success: false, error: err.message || 'Failed to update plugin.' };
    }
  });

  /**
   * POST /api/plugins/:id/toggle - Toggle active status
   */
  server.post<{ Params: PluginParam }>('/api/plugins/:id/toggle', async (request, reply) => {
    try {
      const updated = await togglePluginActive(request.params.id);
      return { success: true, plugin: updated };
    } catch (err: any) {
      server.log.error(err);
      reply.status(400);
      return { success: false, error: err.message || 'Failed to toggle plugin.' };
    }
  });

  /**
   * DELETE /api/plugins/:id - Delete a plugin and all its files/scripts
   */
  server.delete<{ Params: PluginParam }>('/api/plugins/:id', async (request, reply) => {
    try {
      const ok = await deletePlugin(request.params.id);
      if (!ok) {
        reply.status(404);
        return { success: false, error: 'Plugin not found.' };
      }
      return { success: true, message: 'Plugin deleted successfully.' };
    } catch (err: any) {
      server.log.error(err);
      reply.status(500);
      return { success: false, error: err.message || 'Failed to delete plugin.' };
    }
  });

  /**
   * GET /api/plugins/:id/files - List all files and folders
   */
  server.get<{ Params: PluginParam }>('/api/plugins/:id/files', async (request, reply) => {
    try {
      const files = await listPluginFiles(request.params.id);
      return { success: true, files };
    } catch (err: any) {
      server.log.error(err);
      reply.status(500);
      return { success: false, error: err.message || 'Failed to list plugin files.' };
    }
  });

  /**
   * POST /api/plugins/:id/folders - Create a folder
   */
  server.post<{ Params: PluginParam; Body: CreateFolderBody }>('/api/plugins/:id/folders', async (request, reply) => {
    try {
      const { name, upfolder } = request.body || {};
      if (!name || !name.trim()) {
        reply.status(400);
        return { success: false, error: 'Folder name is required.' };
      }

      const folder = await createFolder(request.params.id, name, upfolder);
      return { success: true, folder };
    } catch (err: any) {
      server.log.error(err);
      reply.status(400);
      return { success: false, error: err.message || 'Failed to create folder.' };
    }
  });

  /**
   * POST /api/plugins/:id/files - Create a Rust script file (.rs)
   * Enforces strict .rs extension rule.
   */
  server.post<{ Params: PluginParam; Body: CreateScriptBody }>('/api/plugins/:id/files', async (request, reply) => {
    try {
      const { name, upfolder, content } = request.body || {};
      if (!name || !name.trim()) {
        reply.status(400);
        return { success: false, error: 'Script name is required.' };
      }

      const scriptFile = await createScript(request.params.id, name, upfolder, content);
      return { success: true, file: scriptFile };
    } catch (err: any) {
      server.log.error(err);
      reply.status(400);
      return { success: false, error: err.message || 'Failed to create script file.' };
    }
  });

  /**
   * GET /api/plugins/:id/files/:fileId/content - Get script content
   */
  server.get<{ Params: FileParam }>('/api/plugins/:id/files/:fileId/content', async (request, reply) => {
    try {
      const data = await getScriptContent(request.params.fileId);
      return { success: true, content: data.content };
    } catch (err: any) {
      server.log.error(err);
      reply.status(500);
      return { success: false, error: err.message || 'Failed to get script content.' };
    }
  });

  /**
   * PUT /api/plugins/:id/files/:fileId/content - Save script content
   */
  server.put<{ Params: FileParam; Body: UpdateScriptBody }>(
    '/api/plugins/:id/files/:fileId/content',
    async (request, reply) => {
      try {
        const { content } = request.body || {};
        await updateScriptContent(request.params.fileId, content !== undefined ? content : '');
        return { success: true, message: 'Script saved successfully.' };
      } catch (err: any) {
        server.log.error(err);
        reply.status(400);
        return { success: false, error: err.message || 'Failed to update script content.' };
      }
    }
  );

  /**
   * DELETE /api/plugins/:id/files/:fileId - Delete a file or folder
   */
  server.delete<{ Params: FileParam }>('/api/plugins/:id/files/:fileId', async (request, reply) => {
    try {
      const ok = await deleteFileOrFolder(request.params.id, request.params.fileId);
      if (!ok) {
        reply.status(404);
        return { success: false, error: 'File or folder not found.' };
      }
      return { success: true, message: 'File or folder deleted successfully.' };
    } catch (err: any) {
      server.log.error(err);
      reply.status(500);
      return { success: false, error: err.message || 'Failed to delete file or folder.' };
    }
  });

  /**
   * POST /api/plugins/format-rust - Format Rust code using system rustfmt
   */
  server.post<{ Body: { code: string } }>('/api/plugins/format-rust', async (request, reply) => {
    try {
      const { code } = request.body || {};
      const result = await formatRustCode(code || '');
      return result;
    } catch (err: any) {
      server.log.error(err);
      reply.status(400);
      return { success: false, error: err.message || 'Failed to format Rust code.' };
    }
  });
}
