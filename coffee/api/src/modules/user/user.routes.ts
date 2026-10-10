import { FastifyInstance, FastifyRequest, FastifyReply } from 'fastify';
import { extractAuthToken } from '../auth/auth.routes.js';
import { verifyUserToken } from '../../utils/jwt.js';
import { getUserByUsername } from '../auth/auth.service.js';
import {
  updateUserAvatar,
  updateUserAvatarPreset,
  listAvailableAvatars,
  changeUserPassword,
} from './user.service.js';

interface ChangePasswordBody {
  oldPassword?: string;
  newPassword?: string;
}

interface AvatarJsonBody {
  preset?: string;
  avatarBase64?: string;
  extension?: string;
}

export async function userRoutes(server: FastifyInstance) {
  // Helper to authenticate request from JWT token
  const getAuthenticatedUser = async (request: FastifyRequest, reply: FastifyReply) => {
    const token = extractAuthToken(request);
    if (!token) {
      reply.status(401);
      return null;
    }

    const decoded = verifyUserToken(token);
    if (!decoded || !decoded.username) {
      reply.status(401);
      return null;
    }

    const user = await getUserByUsername(decoded.username);
    if (!user) {
      reply.status(401);
      return null;
    }

    return user;
  };

  /**
   * Upload custom profile picture or select a preset avatar.
   * Supports both multipart/form-data and base64 JSON payload.
   */
  server.post('/api/user/avatar', async (request: FastifyRequest, reply: FastifyReply) => {
    const user = await getAuthenticatedUser(request, reply);
    if (!user) {
      return { success: false, error: 'Authentication required. Please log in.' };
    }

    // Check if multipart form data was sent
    if (request.isMultipart()) {
      try {
        const part = await request.file();
        if (!part) {
          reply.status(400);
          return { success: false, error: 'No file received in upload request.' };
        }

        const buffer = await part.toBuffer();
        const ext = part.filename ? part.filename.split('.').pop() || 'webp' : 'webp';
        const res = await updateUserAvatar(user.username, buffer, ext);
        const freshUser = await getUserByUsername(user.username);

        return {
          success: true,
          pp: res.pp,
          user: freshUser,
        };
      } catch (err: any) {
        reply.status(400);
        return { success: false, error: err?.message || 'Failed to upload avatar.' };
      }
    }

    // Otherwise JSON body
    const body = (request.body || {}) as AvatarJsonBody;

    // Preset selection
    if (body.preset) {
      try {
        const res = await updateUserAvatarPreset(user.username, body.preset);
        const freshUser = await getUserByUsername(user.username);
        return {
          success: true,
          pp: res.pp,
          user: freshUser,
        };
      } catch (err: any) {
        reply.status(400);
        return { success: false, error: err?.message || 'Failed to select avatar.' };
      }
    }

    // Base64 image payload
    if (body.avatarBase64) {
      try {
        let base64Data = body.avatarBase64;
        let ext = body.extension || 'webp';

        const match = base64Data.match(/^data:image\/([a-zA-Z0-9\+\.]+);base64,(.+)$/);
        if (match) {
          ext = match[1] === 'jpeg' ? 'jpg' : match[1];
          base64Data = match[2];
        }

        const buffer = Buffer.from(base64Data, 'base64');
        const res = await updateUserAvatar(user.username, buffer, ext);
        const freshUser = await getUserByUsername(user.username);

        return {
          success: true,
          pp: res.pp,
          user: freshUser,
        };
      } catch (err: any) {
        reply.status(400);
        return { success: false, error: err?.message || 'Failed to process avatar.' };
      }
    }

    reply.status(400);
    return { success: false, error: 'No avatar payload or image file provided.' };
  });

  /**
   * Change user password (old password verification required).
   * Username cannot be changed.
   */
  server.post(
    '/api/user/change-password',
    async (request: FastifyRequest<{ Body: ChangePasswordBody }>, reply: FastifyReply) => {
      const user = await getAuthenticatedUser(request, reply);
      if (!user) {
        return { success: false, error: 'Authentication required. Please log in.' };
      }

      const { oldPassword, newPassword } = request.body || {};
      if (!oldPassword || !newPassword) {
        reply.status(400);
        return { success: false, error: 'Both current password and new password are required.' };
      }

      try {
        const result = await changeUserPassword(user.username, oldPassword, newPassword);
        return result;
      } catch (err: any) {
        reply.status(400);
        return { success: false, error: err?.message || 'Failed to change password.' };
      }
    }
  );

  /**
   * List available avatar presets
   */
  server.get('/api/user/avatars', async () => {
    const avatars = await listAvailableAvatars();
    return {
      success: true,
      avatars,
    };
  });

  /**
   * Get user profile details
   */
  server.get('/api/user/profile', async (request: FastifyRequest, reply: FastifyReply) => {
    const user = await getAuthenticatedUser(request, reply);
    if (!user) {
      return { success: false, error: 'Authentication required. Please log in.' };
    }
    return {
      success: true,
      user,
    };
  });
}
