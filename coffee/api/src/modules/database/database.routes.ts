import { FastifyInstance, FastifyRequest, FastifyReply } from 'fastify';
import {
  getDatabaseSchema,
  createTable,
  dropTable,
  alterTable,
  executeRawCql,
  insertIntoTable,
  CreateTablePayload,
  AlterTablePayload,
  InsertRowPayload,
} from './database.service.js';

interface TableNameParam {
  name: string;
}

interface DropQuery {
  force?: string;
}

interface RawQueryBody {
  cql: string;
}

export async function databaseRoutes(server: FastifyInstance) {
  /**
   * GET /api/database/schema - Get full ScyllaDB schema and table list
   */
  server.get('/api/database/schema', async (request: FastifyRequest, reply: FastifyReply) => {
    try {
      const schema = await getDatabaseSchema();
      return { success: true, schema };
    } catch (err: any) {
      server.log.error(err);
      reply.status(500);
      return { success: false, error: err.message || 'Failed to fetch database schema.' };
    }
  });

  /**
   * POST /api/database/tables - Create a new table and register in 'tables' table
   */
  server.post<{ Body: CreateTablePayload }>(
    '/api/database/tables',
    async (request: FastifyRequest<{ Body: CreateTablePayload }>, reply: FastifyReply) => {
      try {
        const body = request.body;
        if (!body || !body.name) {
          reply.status(400);
          return { success: false, error: 'Table name is required.' };
        }
        if (!body.columns || body.columns.length === 0) {
          reply.status(400);
          return { success: false, error: 'At least one column is required.' };
        }

        const result = await createTable(body);
        return { success: true, ...result };
      } catch (err: any) {
        server.log.error(err);
        reply.status(400);
        return { success: false, error: err.message || 'Failed to create table.' };
      }
    }
  );

  /**
   * DELETE /api/database/tables/:name - Drop table and remove from 'tables'
   */
  server.delete<{ Params: TableNameParam; Querystring: DropQuery }>(
    '/api/database/tables/:name',
    async (request, reply) => {
      try {
        const { name } = request.params;
        const force = request.query?.force === 'true';
        await dropTable(name, force);
        return { success: true, message: `Table "${name}" successfully dropped.` };
      } catch (err: any) {
        server.log.error(err);
        reply.status(400);
        return { success: false, error: err.message || 'Failed to drop table.' };
      }
    }
  );

  /**
   * POST /api/database/tables/:name/alter - Run supported ScyllaDB ALTER TABLE commands
   */
  server.post<{ Params: TableNameParam; Body: AlterTablePayload }>(
    '/api/database/tables/:name/alter',
    async (request, reply) => {
      try {
        const { name } = request.params;
        const body = request.body;
        if (!body || !body.action) {
          reply.status(400);
          return { success: false, error: 'Alter action is required.' };
        }

        const result = await alterTable(name, body);
        return { success: true, ...result };
      } catch (err: any) {
        server.log.error(err);
        reply.status(400);
        return { success: false, error: err.message || 'Failed to alter table.' };
      }
    }
  );

  /**
   * POST /api/database/tables/:name/insert - Insert a row into a table
   */
  server.post<{ Params: TableNameParam; Body: InsertRowPayload }>(
    '/api/database/tables/:name/insert',
    async (request, reply) => {
      try {
        const { name } = request.params;
        const body = request.body;
        if (!body || !body.data || typeof body.data !== 'object') {
          reply.status(400);
          return { success: false, error: 'Row data object is required.' };
        }

        const result = await insertIntoTable(name, body);
        return { success: true, ...result };
      } catch (err: any) {
        server.log.error(err);
        reply.status(400);
        return { success: false, error: err.message || 'Failed to insert row.' };
      }
    }
  );

  /**
   * POST /api/database/query - Execute raw CQL in console
   */
  server.post<{ Body: RawQueryBody }>(
    '/api/database/query',
    async (request, reply) => {
      try {
        const { cql } = request.body || {};
        if (!cql || !cql.trim()) {
          reply.status(400);
          return { success: false, error: 'CQL query is required.' };
        }

        const result = await executeRawCql(cql);
        return { success: true, ...result };
      } catch (err: any) {
        server.log.error(err);
        reply.status(400);
        return { success: false, error: err.message || 'Failed to execute CQL query.' };
      }
    }
  );
}
