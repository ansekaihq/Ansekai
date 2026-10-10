import fs from 'fs/promises';
import path from 'path';
import { getRootClient, getKeyspaceClient, testScyllaConnection } from './scylla.js';
import { config } from '../config/env.js';
import { parseCqlSchema } from './cqlSchema.js';

export type { ParsedColumn, ParsedTable, ParsedSchema } from './cqlSchema.js';

/**
 * Parse metadata.sql into structured keyspace and table definitions
 */
export function parseMetadataSql(sql: string) {
  return parseCqlSchema(sql, config.scylla.keyspace);
}

/**
 * Locate metadata.sql across standard workspace paths
 */
export async function getMetadataSqlPath(): Promise<string> {
  const possiblePaths = [
    path.resolve(process.cwd(), '../db/metadata.sql'),
    path.resolve(process.cwd(), 'db/metadata.sql'),
    path.resolve(process.cwd(), '../../db/metadata.sql'),
  ];

  for (const p of possiblePaths) {
    try {
      await fs.access(p);
      return p;
    } catch {
      // Continue to next path
    }
  }

  return possiblePaths[0];
}

/**
 * Read the content of metadata.sql
 */
export async function readMetadataSql(): Promise<string> {
  try {
    const filePath = await getMetadataSqlPath();
    return await fs.readFile(filePath, 'utf-8');
  } catch (err) {
    console.warn('Could not read metadata.sql:', err);
    return '';
  }
}

export interface DatabaseState {
  connected: boolean;
  keyspaceExists: boolean;
  tableExists: boolean;
  staffCount: number;
  needsInstall: boolean;
  error?: string;
}

/**
 * Check whether ScyllaDB has the keyspace, staff table, and existing staff users
 */
export async function checkDatabaseState(): Promise<DatabaseState> {
  const connTest = await testScyllaConnection();
  if (!connTest.ok) {
    return {
      connected: false,
      keyspaceExists: false,
      tableExists: false,
      staffCount: 0,
      needsInstall: true,
      error: connTest.error,
    };
  }

  try {
    const rootClient = await getRootClient();
    
    // 1. Check if keyspace exists
    const ksResult = await rootClient.execute(
      "SELECT keyspace_name FROM system_schema.keyspaces WHERE keyspace_name = ?",
      [config.scylla.keyspace]
    );
    const keyspaceExists = ksResult.rowLength > 0;

    if (!keyspaceExists) {
      return {
        connected: true,
        keyspaceExists: false,
        tableExists: false,
        staffCount: 0,
        needsInstall: true,
      };
    }

    // 2. Check if table 'staff' exists
    const tableResult = await rootClient.execute(
      "SELECT table_name FROM system_schema.tables WHERE keyspace_name = ? AND table_name = ?",
      [config.scylla.keyspace, 'staff']
    );
    const tableExists = tableResult.rowLength > 0;

    if (!tableExists) {
      return {
        connected: true,
        keyspaceExists: true,
        tableExists: false,
        staffCount: 0,
        needsInstall: true,
      };
    }

    // 3. Check staff count
    const keyspaceClient = await getKeyspaceClient();
    const countResult = await keyspaceClient.execute("SELECT count(*) FROM staff");
    const countRow = countResult.first();
    const staffCount = countRow ? Number(countRow['count']) : 0;

    return {
      connected: true,
      keyspaceExists: true,
      tableExists: true,
      staffCount,
      needsInstall: staffCount === 0,
    };
  } catch (err: any) {
    console.error('Error during database state check:', err);
    return {
      connected: true,
      keyspaceExists: false,
      tableExists: false,
      staffCount: 0,
      needsInstall: true,
      error: err?.message,
    };
  }
}


/**
 * Create keyspace and tables according to metadata.sql specifications
 */
export async function initializeMetadataSchema(): Promise<void> {
  const rootClient = await getRootClient();
  const sqlContent = await readMetadataSql();
  const parsed = parseMetadataSql(sqlContent);
  const keyspaceName = parsed.keyspace || config.scylla.keyspace;

  // Determine local datacenter dynamically
  let dcName = 'datacenter1';
  try {
    const dcResult = await rootClient.execute("SELECT data_center FROM system.local");
    const first = dcResult.first();
    if (first && first['data_center']) {
      dcName = first['data_center'];
    }
  } catch {
    // fallback dcName
  }

  // Create keyspace if not exists
  try {
    await rootClient.execute(
      `CREATE KEYSPACE IF NOT EXISTS ${keyspaceName} WITH replication = {'class': 'NetworkTopologyStrategy', '${dcName}': 1};`
    );
  } catch {
    // Fallback to SimpleStrategy if single node dev cluster doesn't support topology strategy
    await rootClient.execute(
      `CREATE KEYSPACE IF NOT EXISTS ${keyspaceName} WITH replication = {'class': 'SimpleStrategy', 'replication_factor': 1};`
    );
  }

  // Create all tables defined in metadata.sql
  const keyspaceClient = await getKeyspaceClient();
  for (const table of parsed.tables) {
    const colDefs = table.columns.map((c) => `${c.name} ${c.type}`);
    const partition = table.columns.filter((c) => c.isPartitionKey).map((c) => c.name);
    const clustering = table.columns.filter((c) => c.isClusteringKey).map((c) => c.name);
    if (partition.length === 0) {
      throw new Error(`Table "${table.name}" in metadata.sql has no PRIMARY KEY`);
    }
    const partitionDef = partition.length > 1 ? `(${partition.join(', ')})` : partition[0];
    const pkDef = `, PRIMARY KEY (${[partitionDef, ...clustering].join(', ')})`;

    await keyspaceClient.execute(`
      CREATE TABLE IF NOT EXISTS ${table.name} (
        ${colDefs.join(',\n        ')}${pkDef}
      );
    `);
  }
}

