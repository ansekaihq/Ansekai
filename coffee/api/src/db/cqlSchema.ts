/**
 * Lightweight CQL DDL parser used to visualise db/metadata.sql.
 * Keep in sync with frontend/src/lib/cqlSchema.ts.
 */

export interface ParsedColumn {
  name: string;
  type: string;
  isPrimaryKey: boolean;
  isPartitionKey: boolean;
  isClusteringKey: boolean;
}

export interface ParsedTable {
  name: string;
  columns: ParsedColumn[];
}

export interface ParsedSchema {
  keyspace: string;
  replicationStrategy: string;
  tables: ParsedTable[];
}

const normalizeIdent = (s: string) => s.trim().replace(/^"|"$/g, '').toLowerCase();

function stripComments(sql: string): string {
  return sql
    .replace(/\r\n?/g, '\n')
    .replace(/\/\*[\s\S]*?\*\//g, '')
    .replace(/--[^\n]*/g, '');
}

/** Returns the content between the parenthesis at `openIdx` and its matching close. */
function readBalanced(src: string, openIdx: number): { body: string; end: number } {
  let depth = 0;
  for (let i = openIdx; i < src.length; i++) {
    const c = src[i];
    if (c === '(') depth++;
    else if (c === ')') {
      depth--;
      if (depth === 0) return { body: src.slice(openIdx + 1, i), end: i };
    }
  }
  return { body: src.slice(openIdx + 1), end: src.length };
}

/** Splits on commas that are not nested inside () or <> (e.g. map<text, int>). */
function splitTopLevel(s: string): string[] {
  const out: string[] = [];
  let depth = 0;
  let cur = '';
  for (const c of s) {
    if (c === '(' || c === '<') depth++;
    else if (c === ')' || c === '>') depth--;
    if (c === ',' && depth === 0) {
      out.push(cur);
      cur = '';
    } else {
      cur += c;
    }
  }
  out.push(cur);
  return out.map((x) => x.trim()).filter(Boolean);
}

/** PRIMARY KEY (a)  |  (a, b)  |  ((a, b), c, d) */
function parsePrimaryKey(def: string): { partition: string[]; clustering: string[] } {
  const parts = splitTopLevel(def);
  if (parts.length === 0) return { partition: [], clustering: [] };
  const first = parts[0];
  const partition = first.startsWith('(')
    ? splitTopLevel(first.slice(1, first.lastIndexOf(')')))
    : [first];
  return {
    partition: partition.map(normalizeIdent),
    clustering: parts.slice(1).map(normalizeIdent),
  };
}

export function parseCqlSchema(sql: string, fallbackKeyspace = 'anteiku'): ParsedSchema {
  const src = stripComments(sql || '');

  const ksMatch = src.match(/CREATE\s+KEYSPACE\s+(?:IF\s+NOT\s+EXISTS\s+)?"?(\w+)"?/i);
  const repMatch = src.match(/'class'\s*:\s*'([^']+)'/i);

  const tables: ParsedTable[] = [];
  const tableRe = /CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(?:"?\w+"?\.)?"?(\w+)"?\s*\(/gi;
  let m: RegExpExecArray | null;

  while ((m = tableRe.exec(src)) !== null) {
    const { body, end } = readBalanced(src, tableRe.lastIndex - 1);
    tableRe.lastIndex = end + 1;

    let partition: string[] = [];
    let clustering: string[] = [];
    const defs: { name: string; type: string }[] = [];

    for (const part of splitTopLevel(body)) {
      const pk = part.match(/^PRIMARY\s+KEY\s*\(([\s\S]*)\)$/i);
      if (pk) {
        ({ partition, clustering } = parsePrimaryKey(pk[1]));
        continue;
      }

      const col = part.match(/^"?(\w+)"?\s+([\s\S]+)$/);
      if (!col) continue;

      const rawType = col[2].replace(/\s+/g, ' ').trim();
      const inlinePk = /\bPRIMARY\s+KEY\b/i.test(rawType);
      const type = rawType
        .replace(/\bPRIMARY\s+KEY\b/i, '')
        .replace(/\bSTATIC\b/i, '')
        .trim()
        .toUpperCase();

      if (inlinePk) {
        partition = [col[1].toLowerCase()];
        clustering = [];
      }
      defs.push({ name: col[1], type });
    }

    // Key columns first, in declared key order; regular columns keep definition order.
    const rank = (c: ParsedColumn) => {
      const k = c.name.toLowerCase();
      if (c.isPartitionKey) return partition.indexOf(k);
      if (c.isClusteringKey) return 100 + clustering.indexOf(k);
      return 1000;
    };

    const columns: ParsedColumn[] = defs
      .map((d) => {
        const k = d.name.toLowerCase();
        const isPartitionKey = partition.includes(k);
        const isClusteringKey = clustering.includes(k);
        return { ...d, isPartitionKey, isClusteringKey, isPrimaryKey: isPartitionKey || isClusteringKey };
      })
      .sort((a, b) => rank(a) - rank(b));

    if (columns.length > 0) tables.push({ name: m[1], columns });
  }

  return {
    keyspace: ksMatch?.[1] ?? fallbackKeyspace,
    replicationStrategy: repMatch?.[1] ?? 'NetworkTopologyStrategy',
    tables,
  };
}
