import fs from 'fs/promises';
import cassandra from 'cassandra-driver';
import { getRootClient, getKeyspaceClient } from '../../db/scylla.js';
import { config } from '../../config/env.js';
import { readMetadataSql, parseMetadataSql } from '../../db/metadata.js';

export interface ColumnDefinition {
  name: string;
  type: string;
  isPartitionKey?: boolean;
  isClusteringKey?: boolean;
}

export interface TableColumn {
  name: string;
  type: string;
  kind: string; // 'partition_key' | 'clustering' | 'regular' | 'static'
  isPartitionKey: boolean;
  isClusteringKey: boolean;
  isPrimaryKey: boolean;
  position: number;
  clusteringOrder?: string;
}

export interface TableSummary {
  name: string;
  comment: string;
  isRegisteredInTablesTable: boolean;
  isCoreTable: boolean;
  columns: TableColumn[];
}

export interface DatabaseSchemaInfo {
  keyspace: string;
  replicationStrategy: string;
  dataCenter: string;
  contactPoint: string;
  port: number;
  tables: TableSummary[];
  registeredTables: string[];
}

export interface CreateTablePayload {
  name: string;
  columns: ColumnDefinition[];
  comment?: string;
}

export type AlterActionType =
  | 'ADD_COLUMN'
  | 'DROP_COLUMN'
  | 'RENAME_COLUMN'
  | 'SET_COMMENT'
  | 'RAW_ALTER';

export interface AlterTablePayload {
  action: AlterActionType;
  column?: {
    name: string;
    type: string;
  };
  columnName?: string;
  fromName?: string;
  toName?: string;
  comment?: string;
  rawCql?: string;
}

const DEFAULT_METADATA_TABLES = new Set([
  'staff',
  'settings',
  'logs',
  'plugins',
  'files',
  'scripts',
  'tables',
]);

/**
 * Get all system/metadata table names dynamically from metadata.sql
 */
export async function getMetadataSystemTables(): Promise<Set<string>> {
  try {
    const sql = await readMetadataSql();
    const parsed = parseMetadataSql(sql);
    if (parsed.tables && parsed.tables.length > 0) {
      const set = new Set<string>();
      for (const t of parsed.tables) {
        set.add(t.name.toLowerCase());
      }
      return set;
    }
  } catch (err) {
    console.warn('Could not parse metadata.sql system tables:', err);
  }
  return DEFAULT_METADATA_TABLES;
}

const VALID_IDENTIFIER_REGEX = /^[a-zA-Z][a-zA-Z0-9_]{0,47}$/;

const ALLOWED_CQL_TYPES = new Set([
  'ascii',
  'bigint',
  'blob',
  'boolean',
  'counter',
  'date',
  'decimal',
  'double',
  'float',
  'inet',
  'int',
  'smallint',
  'text',
  'time',
  'timestamp',
  'timeuuid',
  'tinyint',
  'uuid',
  'varchar',
  'varint',
]);

/**
 * Validate CQL identifier to avoid injection
 */
function validateIdentifier(name: string, label = 'Identifier'): void {
  if (!name || !VALID_IDENTIFIER_REGEX.test(name.trim())) {
    throw new Error(
      `${label} "${name}" is invalid. Must start with a letter and contain only alphanumeric characters and underscores (max 48 chars).`
    );
  }
}

/**
 * Validate CQL column type
 */
function validateType(typeStr: string): void {
  const normalized = typeStr.trim().toLowerCase();
  // Support collection types like set<text>, list<uuid>, map<text, int>
  if (
    normalized.startsWith('set<') ||
    normalized.startsWith('list<') ||
    normalized.startsWith('map<')
  ) {
    return;
  }
  if (!ALLOWED_CQL_TYPES.has(normalized)) {
    throw new Error(
      `Unsupported ScyllaDB type "${typeStr}". Supported types include: ${Array.from(
        ALLOWED_CQL_TYPES
      ).join(', ')}.`
    );
  }
}

/**
 * Fetch database schema excluding metadata system tables.
 * Returns only user-created tables that belong to the schema editor.
 */
export async function getDatabaseSchema(): Promise<DatabaseSchemaInfo> {
  const rootClient = await getRootClient();
  const keyspaceClient = await getKeyspaceClient();
  const keyspaceName = config.scylla.keyspace;
  const systemTables = await getMetadataSystemTables();

  // 1. Get cluster local datacenter
  let dataCenter = 'datacenter1';
  try {
    const dcResult = await rootClient.execute('SELECT data_center FROM system.local');
    const first = dcResult.first();
    if (first && first['data_center']) {
      dataCenter = first['data_center'];
    }
  } catch {}

  // 2. Get Keyspace replication strategy
  let replicationStrategy = 'NetworkTopologyStrategy';
  try {
    const ksRes = await rootClient.execute(
      'SELECT replication FROM system_schema.keyspaces WHERE keyspace_name = ?',
      [keyspaceName]
    );
    const ksFirst = ksRes.first();
    if (ksFirst && ksFirst['replication']) {
      const rep = ksFirst['replication'];
      replicationStrategy = rep['class'] || replicationStrategy;
    }
  } catch {}

  // 3. Query all tables in the keyspace
  const tablesRes = await rootClient.execute(
    'SELECT table_name, comment FROM system_schema.tables WHERE keyspace_name = ?',
    [keyspaceName]
  );

  // 4. Query all columns in the keyspace
  const colsRes = await rootClient.execute(
    'SELECT table_name, column_name, kind, type, position, clustering_order FROM system_schema.columns WHERE keyspace_name = ?',
    [keyspaceName]
  );

  // 5. Query user-managed tables stored in the 'tables' table
  const registeredSet = new Set<string>();
  const registeredTables: string[] = [];
  try {
    const tbRes = await keyspaceClient.execute('SELECT name FROM tables');
    for (const r of tbRes.rows) {
      if (r['name']) {
        const n = String(r['name']).toLowerCase();
        registeredSet.add(n);
        registeredTables.push(n);
      }
    }
  } catch (err) {
    console.warn('Could not read from anteiku.tables table:', err);
  }

  // 6. Group columns by table_name
  const columnsByTable = new Map<string, TableColumn[]>();
  for (const r of colsRes.rows) {
    const tName = String(r['table_name']).toLowerCase();
    const cName = String(r['column_name']);
    const kind = String(r['kind'] || 'regular');
    const type = String(r['type']).toUpperCase();
    const position = typeof r['position'] === 'number' ? r['position'] : -1;
    const clusteringOrder = r['clustering_order'] ? String(r['clustering_order']) : undefined;

    const isPartitionKey = kind === 'partition_key';
    const isClusteringKey = kind === 'clustering';
    const isPrimaryKey = isPartitionKey || isClusteringKey;

    const col: TableColumn = {
      name: cName,
      type,
      kind,
      isPartitionKey,
      isClusteringKey,
      isPrimaryKey,
      position,
      clusteringOrder,
    };

    if (!columnsByTable.has(tName)) {
      columnsByTable.set(tName, []);
    }
    columnsByTable.get(tName)!.push(col);
  }

  // Rank function for consistent schema ordering
  const rank = (c: TableColumn) => {
    if (c.isPartitionKey) return c.position >= 0 ? c.position : 0;
    if (c.isClusteringKey) return 100 + (c.position >= 0 ? c.position : 0);
    return 1000;
  };

  // Filter OUT all system tables defined in metadata.sql!
  // Only include user-created tables
  const userTables: TableSummary[] = [];

  for (const r of tablesRes.rows) {
    const rawName = String(r['table_name']);
    const name = rawName.toLowerCase();

    // STRICT FILTER: Do not return system tables from metadata.sql!
    if (systemTables.has(name)) {
      continue;
    }

    const comment = r['comment'] ? String(r['comment']) : '';
    const cols = columnsByTable.get(name) || [];
    cols.sort((a, b) => rank(a) - rank(b));

    userTables.push({
      name: rawName,
      comment,
      isRegisteredInTablesTable: registeredSet.has(name),
      isCoreTable: false,
      columns: cols,
    });
  }

  userTables.sort((a, b) => a.name.localeCompare(b.name));

  return {
    keyspace: keyspaceName,
    replicationStrategy,
    dataCenter,
    contactPoint: config.scylla.host,
    port: config.scylla.port,
    tables: userTables,
    registeredTables,
  };
}

/**
 * Create a new ScyllaDB table and register it in anteiku.tables
 */
export async function createTable(payload: CreateTablePayload): Promise<{ name: string; cql: string }> {
  const tableName = payload.name.trim().toLowerCase();
  validateIdentifier(tableName, 'Table name');

  const systemTables = await getMetadataSystemTables();
  if (systemTables.has(tableName)) {
    throw new Error(`Cannot create table with reserved system table name "${tableName}".`);
  }

  if (payload.columns.length === 0) {
    throw new Error('Table must contain at least one column.');
  }

  const columnNames = new Set<string>();
  const partitionKeys: string[] = [];
  const clusteringKeys: string[] = [];
  const columnDefs: string[] = [];

  for (const col of payload.columns) {
    const cName = col.name.trim().toLowerCase();
    validateIdentifier(cName, 'Column name');
    if (columnNames.has(cName)) {
      throw new Error(`Duplicate column name "${cName}".`);
    }
    columnNames.add(cName);

    validateType(col.type);
    columnDefs.push(`    ${cName} ${col.type.toUpperCase()}`);

    if (col.isPartitionKey) {
      partitionKeys.push(cName);
    } else if (col.isClusteringKey) {
      clusteringKeys.push(cName);
    }
  }

  // Fallback: If no partition key was explicitly selected, make the first column the partition key
  if (partitionKeys.length === 0) {
    partitionKeys.push(payload.columns[0].name.trim().toLowerCase());
  }

  const partitionPart =
    partitionKeys.length > 1 ? `(${partitionKeys.join(', ')})` : partitionKeys[0];
  const pkList = [partitionPart, ...clusteringKeys].join(', ');
  const pkDef = `    PRIMARY KEY (${pkList})`;

  const commentClause = payload.comment
    ? ` WITH comment = '${payload.comment.replace(/'/g, "''")}'`
    : '';

  const cql = `CREATE TABLE ${tableName} (\n${columnDefs.join(',\n')},\n${pkDef}\n)${commentClause};`;

  const keyspaceClient = await getKeyspaceClient();

  // 1. Execute DDL in ScyllaDB
  await keyspaceClient.execute(cql);

  // 2. Register table name into the 'tables' table as specified by user requirement
  try {
    await keyspaceClient.execute(
      'INSERT INTO tables (name) VALUES (?)',
      [tableName]
    );
  } catch (err) {
    console.warn(`Failed to insert into tables table for "${tableName}":`, err);
  }

  return { name: tableName, cql };
}

/**
 * Drop a user-created table from ScyllaDB and remove from anteiku.tables.
 * System metadata tables are strictly protected and cannot be dropped.
 */
export async function dropTable(tableName: string, force = false): Promise<void> {
  const cleanName = tableName.trim().toLowerCase();
  validateIdentifier(cleanName, 'Table name');

  const systemTables = await getMetadataSystemTables();
  if (systemTables.has(cleanName)) {
    throw new Error(
      `System table "${cleanName}" is declared in metadata and cannot be dropped.`
    );
  }

  const keyspaceClient = await getKeyspaceClient();

  // 1. Drop table from ScyllaDB
  await keyspaceClient.execute(`DROP TABLE IF EXISTS ${cleanName};`);

  // 2. Remove from 'tables' table
  try {
    await keyspaceClient.execute(
      'DELETE FROM tables WHERE name = ?',
      [cleanName]
    );
  } catch (err) {
    console.warn(`Failed to delete "${cleanName}" from tables table:`, err);
  }
}

/**
 * Alter table according to valid ScyllaDB CQL ALTER specifications.
 * System metadata tables cannot be altered.
 */
export async function alterTable(
  tableName: string,
  payload: AlterTablePayload
): Promise<{ message: string; cql: string }> {
  const cleanName = tableName.trim().toLowerCase();
  validateIdentifier(cleanName, 'Table name');

  const systemTables = await getMetadataSystemTables();
  if (systemTables.has(cleanName)) {
    throw new Error(
      `System table "${cleanName}" is declared in metadata and cannot be modified.`
    );
  }

  const keyspaceClient = await getKeyspaceClient();
  const rootClient = await getRootClient();

  // Fetch existing table columns to validate alterations
  const colsRes = await rootClient.execute(
    'SELECT column_name, kind FROM system_schema.columns WHERE keyspace_name = ? AND table_name = ?',
    [config.scylla.keyspace, cleanName]
  );

  const existingColumns = new Map<string, string>();
  for (const r of colsRes.rows) {
    existingColumns.set(String(r['column_name']).toLowerCase(), String(r['kind']));
  }

  let cql = '';
  let message = '';

  switch (payload.action) {
    case 'ADD_COLUMN': {
      if (!payload.column?.name || !payload.column?.type) {
        throw new Error('Column name and type are required to add a column.');
      }
      const colName = payload.column.name.trim().toLowerCase();
      validateIdentifier(colName, 'Column name');
      if (existingColumns.has(colName)) {
        throw new Error(`Column "${colName}" already exists on table "${cleanName}".`);
      }
      validateType(payload.column.type);
      cql = `ALTER TABLE ${cleanName} ADD ${colName} ${payload.column.type.toUpperCase()};`;
      message = `Column "${colName}" (${payload.column.type.toUpperCase()}) added to table "${cleanName}".`;
      break;
    }

    case 'DROP_COLUMN': {
      if (!payload.columnName) {
        throw new Error('columnName is required to drop a column.');
      }
      const colName = payload.columnName.trim().toLowerCase();
      validateIdentifier(colName, 'Column name');
      const kind = existingColumns.get(colName);
      if (!kind) {
        throw new Error(`Column "${colName}" not found on table "${cleanName}".`);
      }
      if (kind === 'partition_key' || kind === 'clustering') {
        throw new Error(
          `ScyllaDB Rule: Cannot drop column "${colName}" because it is part of the PRIMARY KEY (${kind}). Only regular columns can be dropped.`
        );
      }
      cql = `ALTER TABLE ${cleanName} DROP ${colName};`;
      message = `Column "${colName}" dropped from table "${cleanName}".`;
      break;
    }

    case 'RENAME_COLUMN': {
      if (!payload.fromName || !payload.toName) {
        throw new Error('fromName and toName are required to rename a column.');
      }
      const fromName = payload.fromName.trim().toLowerCase();
      const toName = payload.toName.trim().toLowerCase();
      validateIdentifier(fromName, 'Source column name');
      validateIdentifier(toName, 'Target column name');
      cql = `ALTER TABLE ${cleanName} RENAME ${fromName} TO ${toName};`;
      message = `Column "${fromName}" renamed to "${toName}" on table "${cleanName}".`;
      break;
    }

    case 'SET_COMMENT': {
      const commentStr = (payload.comment ?? '').replace(/'/g, "''");
      cql = `ALTER TABLE ${cleanName} WITH comment = '${commentStr}';`;
      message = `Table comment updated on "${cleanName}".`;
      break;
    }

    case 'RAW_ALTER': {
      if (!payload.rawCql || !payload.rawCql.trim()) {
        throw new Error('rawCql is required for RAW_ALTER.');
      }
      const trimmed = payload.rawCql.trim().replace(/;+$/, '');
      if (!trimmed.toLowerCase().startsWith(`alter table ${cleanName}`)) {
        throw new Error(`RAW_ALTER statement must start with "ALTER TABLE ${cleanName}".`);
      }
      cql = `${trimmed};`;
      message = `Custom ALTER statement executed successfully on table "${cleanName}".`;
      break;
    }

    default:
      throw new Error(`Unknown alter action: ${(payload as any).action}`);
  }

  await keyspaceClient.execute(cql);
  return { message, cql };
}

/**
 * Execute raw CQL query for developer studio scratchpad
 */
export async function executeRawCql(cql: string): Promise<{
  rows?: any[];
  columns?: string[];
  rowLength?: number;
  message?: string;
}> {
  const trimmed = cql.trim();
  if (!trimmed) {
    throw new Error('CQL query cannot be empty.');
  }

  const keyspaceClient = await getKeyspaceClient();
  const res = await keyspaceClient.execute(trimmed);

  const rows = res.rows ? res.rows.slice(0, 50) : [];
  const columns = res.columns ? res.columns.map((c) => c.name) : [];

  return {
    rows,
    columns,
    rowLength: res.rowLength ?? rows.length,
    message: `Query executed successfully (${res.rowLength ?? 0} rows).`,
  };
}

export interface InsertRowPayload {
  data: Record<string, any>;
}

/**
 * Insert a row into a table with CQL data type validation and preparation
 */
export async function insertIntoTable(
  tableName: string,
  payload: InsertRowPayload
): Promise<{ message: string; cql: string; insertedData: Record<string, any> }> {
  const cleanName = tableName.trim().toLowerCase();
  validateIdentifier(cleanName, 'Table name');

  const systemTables = await getMetadataSystemTables();
  if (systemTables.has(cleanName)) {
    throw new Error(`System table "${cleanName}" cannot be modified directly via schema editor.`);
  }

  const keyspaceClient = await getKeyspaceClient();
  const rootClient = await getRootClient();

  const colsRes = await rootClient.execute(
    'SELECT column_name, type, kind FROM system_schema.columns WHERE keyspace_name = ? AND table_name = ?',
    [config.scylla.keyspace, cleanName]
  );

  if (colsRes.rows.length === 0) {
    throw new Error(`Table "${cleanName}" does not exist in keyspace ${config.scylla.keyspace}.`);
  }

  const validColumns = new Map<string, { type: string; kind: string }>();
  for (const r of colsRes.rows) {
    validColumns.set(String(r['column_name']).toLowerCase(), {
      type: String(r['type']).toLowerCase(),
      kind: String(r['kind']).toLowerCase(),
    });
  }

  const inputData = payload.data || {};
  const entries = Object.entries(inputData).filter(([k, v]) => {
    return validColumns.has(k.toLowerCase()) && v !== undefined && v !== null && v !== '';
  });

  if (entries.length === 0) {
    throw new Error('At least one column value must be provided for INSERT.');
  }

  const colNames: string[] = [];
  const colPlaceholders: string[] = [];
  const values: any[] = [];
  const previewVals: string[] = [];
  const insertedData: Record<string, any> = {};

  for (const [colName, rawVal] of entries) {
    const lowerCol = colName.toLowerCase();
    const colMeta = validColumns.get(lowerCol)!;
    const colType = colMeta.type;

    let parsedVal: any = rawVal;
    let previewValStr = '';

    try {
      if (colType === 'int' || colType === 'smallint' || colType === 'tinyint') {
        const num = parseInt(String(rawVal).trim(), 10);
        if (isNaN(num)) throw new Error(`Invalid integer value "${rawVal}"`);
        parsedVal = num;
        previewValStr = String(num);
      } else if (colType === 'bigint' || colType === 'counter') {
        parsedVal = cassandra.types.Long.fromString(String(rawVal).trim());
        previewValStr = String(rawVal).trim();
      } else if (colType === 'float' || colType === 'double') {
        const num = parseFloat(String(rawVal).trim());
        if (isNaN(num)) throw new Error(`Invalid numeric value "${rawVal}"`);
        parsedVal = num;
        previewValStr = String(num);
      } else if (colType === 'decimal') {
        parsedVal = cassandra.types.BigDecimal.fromString(String(rawVal).trim());
        previewValStr = String(rawVal).trim();
      } else if (colType === 'boolean') {
        const str = String(rawVal).trim().toLowerCase();
        parsedVal = str === 'true' || str === '1';
        previewValStr = parsedVal ? 'true' : 'false';
      } else if (colType === 'uuid') {
        const str = String(rawVal).trim();
        parsedVal = cassandra.types.Uuid.fromString(str);
        previewValStr = str;
      } else if (colType === 'timeuuid') {
        const str = String(rawVal).trim();
        parsedVal = cassandra.types.TimeUuid.fromString(str);
        previewValStr = str;
      } else if (colType === 'timestamp') {
        const d = new Date(String(rawVal).trim());
        if (isNaN(d.getTime())) throw new Error(`Invalid timestamp format "${rawVal}"`);
        parsedVal = d;
        previewValStr = `'${d.toISOString()}'`;
      } else if (colType === 'date') {
        const str = String(rawVal).trim();
        parsedVal = cassandra.types.LocalDate.fromString(str);
        previewValStr = `'${str}'`;
      } else if (colType === 'inet') {
        const str = String(rawVal).trim();
        parsedVal = cassandra.types.InetAddress.fromString(str);
        previewValStr = `'${str}'`;
      } else if (colType === 'blob') {
        const str = String(rawVal);
        if (str.startsWith('0x')) {
          parsedVal = Buffer.from(str.slice(2), 'hex');
        } else {
          parsedVal = Buffer.from(str, 'utf-8');
        }
        previewValStr = `textAsBlob('${str}')`;
      } else {
        // text, varchar, ascii
        parsedVal = String(rawVal);
        previewValStr = `'${String(rawVal).replace(/'/g, "''")}'`;
      }
    } catch (parseErr: any) {
      throw new Error(`Column "${lowerCol}" (${colType}): ${parseErr.message || 'Invalid format'}`);
    }

    colNames.push(lowerCol);
    colPlaceholders.push('?');
    values.push(parsedVal);
    previewVals.push(previewValStr);
    insertedData[lowerCol] =
      parsedVal instanceof cassandra.types.Uuid || parsedVal instanceof cassandra.types.TimeUuid
        ? parsedVal.toString()
        : parsedVal instanceof Date
        ? parsedVal.toISOString()
        : rawVal;
  }

  const paramCql = `INSERT INTO ${cleanName} (${colNames.join(', ')}) VALUES (${colPlaceholders.join(', ')})`;
  const previewCql = `INSERT INTO anteiku.${cleanName} (${colNames.join(', ')}) VALUES (${previewVals.join(', ')});`;

  await keyspaceClient.execute(paramCql, values, { prepare: true });

  return {
    message: `Row successfully inserted into table "${cleanName}".`,
    cql: previewCql,
    insertedData,
  };
}
