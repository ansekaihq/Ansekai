import dotenv from 'dotenv';
import path from 'path';

// Load .env from two directories above api/ (../../.env)
const envPath = path.resolve(process.cwd(), '../../.env');
dotenv.config({ path: envPath, override: true });

// Fallback in case process was started from a different subfolder
if (typeof __dirname !== 'undefined') {
  dotenv.config({ path: path.resolve(__dirname, '../../../../.env'), override: true });
}
dotenv.config();

export const config = {
  port: Number(process.env.PORT) || 4000,
  host: process.env.HOST || '0.0.0.0',
  jwtSecret: process.env.JWT_SECRET || 'anteiku_jwt_super_secret_session_key_2026',
  jwtExpiresIn: process.env.JWT_EXPIRES_IN || '7d',
  scylla: {
    host: process.env.scylla_host || '127.0.0.1',
    port: process.env.scylla_port ? Number(process.env.scylla_port) : 9042,
    username: process.env.scylla_username || '',
    password: process.env.scylla_password || '',
    keyspace: 'anteiku',
  },
  panel: {
    username: process.env.username || process.env.USERNAME || 'admin',
    password: process.env.password || process.env.PASSWORD || '237346',
  },
};
