'use client';

import React, { useState, useEffect, useRef, useMemo, useCallback } from 'react';
import {
  Database,
  Table as TableIcon,
  Plus,
  Trash2,
  GripVertical,
  RefreshCw,
  Search,
  Key,
  KeyRound,
  AlertTriangle,
  X,
  Terminal,
  ZoomIn,
  ZoomOut,
  Sliders,
  Code2,
  Play,
  RotateCcw,
  Move,
  Layers,
  Sparkles,
  Clock,
  Calendar,
  Shuffle,
  Check,
  Copy,
} from 'lucide-react';

interface TableColumn {
  name: string;
  type: string;
  kind: string; // 'partition_key' | 'clustering' | 'regular' | 'static'
  isPartitionKey: boolean;
  isClusteringKey: boolean;
  isPrimaryKey: boolean;
  position: number;
  clusteringOrder?: string;
}

interface TableSummary {
  name: string;
  comment: string;
  isRegisteredInTablesTable: boolean;
  isCoreTable: boolean;
  columns: TableColumn[];
}

interface DatabaseSchemaInfo {
  keyspace: string;
  replicationStrategy: string;
  dataCenter: string;
  contactPoint: string;
  port: number;
  tables: TableSummary[];
  registeredTables: string[];
}

interface DiagramPoint {
  x: number;
  y: number;
}

interface NewColumnInput {
  name: string;
  type: string;
  isPartitionKey: boolean;
  isClusteringKey: boolean;
}

const CQL_TYPES = [
  'TEXT',
  'UUID',
  'INT',
  'BIGINT',
  'BOOLEAN',
  'TIMESTAMP',
  'DATE',
  'BLOB',
  'FLOAT',
  'DOUBLE',
  'DECIMAL',
  'INET',
  'TIMEUUID',
  'SMALLINT',
  'TINYINT',
  'ASCII',
];

/**
 * Generate a standard UUID v4 string
 */
function generateUUID(): string {
  if (typeof crypto !== 'undefined' && typeof crypto.randomUUID === 'function') {
    return crypto.randomUUID();
  }
  return 'xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx'.replace(/[xy]/g, (c) => {
    const r = (Math.random() * 16) | 0;
    const v = c === 'x' ? r : (r & 0x3) | 0x8;
    return v.toString(16);
  });
}

/**
 * Returns default or generated value based on CQL data type
 */
function getDefaultValueForType(type: string, colName = '', forceGenerate = false, fillTextSample = false): string {
  const t = (type || '').toUpperCase();
  if (t === 'UUID' || t === 'TIMEUUID') {
    return generateUUID();
  }
  if (t === 'TIMESTAMP') {
    return new Date().toISOString();
  }
  if (t === 'DATE') {
    return new Date().toISOString().slice(0, 10);
  }
  if (t === 'BOOLEAN') {
    return 'true';
  }
  if (t === 'INT' || t === 'SMALLINT' || t === 'TINYINT') {
    return forceGenerate ? String(Math.floor(Math.random() * 900) + 100) : '';
  }
  if (t === 'BIGINT') {
    return forceGenerate ? String(Date.now()) : '';
  }
  if (t === 'FLOAT' || t === 'DOUBLE' || t === 'DECIMAL') {
    return forceGenerate ? (Math.random() * 90 + 10).toFixed(2) : '';
  }
  if (fillTextSample) {
    const lower = colName.toLowerCase();
    if (lower.includes('email')) {
      return `user_${Math.floor(Math.random() * 1000)}@example.com`;
    }
    if (lower.includes('name') || lower.includes('title')) {
      return `Demo ${colName.charAt(0).toUpperCase() + colName.slice(1)}`;
    }
    return `val_${Math.floor(Math.random() * 1000)}`;
  }
  return '';
}

/**
 * Builds smooth stepped SVG connector path with rounded corners
 */
function buildSvgPath(points: DiagramPoint[], cornerRadius = 8): string {
  if (points.length < 2) return '';

  const dedup: DiagramPoint[] = [points[0]];
  for (let i = 1; i < points.length; i++) {
    const prev = dedup[dedup.length - 1];
    const curr = points[i];
    if (Math.abs(prev.x - curr.x) > 0.5 || Math.abs(prev.y - curr.y) > 0.5) {
      dedup.push(curr);
    }
  }

  const clean: DiagramPoint[] = [dedup[0]];
  for (let i = 1; i < dedup.length - 1; i++) {
    const prev = clean[clean.length - 1];
    const curr = dedup[i];
    const next = dedup[i + 1];

    const isCollinearX = Math.abs(prev.x - curr.x) < 0.5 && Math.abs(curr.x - next.x) < 0.5;
    const isCollinearY = Math.abs(prev.y - curr.y) < 0.5 && Math.abs(curr.y - next.y) < 0.5;

    if (!isCollinearX && !isCollinearY) {
      clean.push(curr);
    }
  }
  if (dedup.length > 1) {
    clean.push(dedup[dedup.length - 1]);
  }

  if (clean.length < 2) return '';
  if (clean.length === 2) {
    return `M ${clean[0].x.toFixed(1)} ${clean[0].y.toFixed(1)} L ${clean[1].x.toFixed(1)} ${clean[1].y.toFixed(1)}`;
  }

  let d = `M ${clean[0].x.toFixed(1)} ${clean[0].y.toFixed(1)}`;

  for (let i = 1; i < clean.length - 1; i++) {
    const pPrev = clean[i - 1];
    const pCurr = clean[i];
    const pNext = clean[i + 1];

    const dxIn = pCurr.x - pPrev.x;
    const dyIn = pCurr.y - pPrev.y;
    const dxOut = pNext.x - pCurr.x;
    const dyOut = pNext.y - pCurr.y;

    const lenIn = Math.hypot(dxIn, dyIn);
    const lenOut = Math.hypot(dxOut, dyOut);

    if (lenIn < 2 || lenOut < 2) {
      d += ` L ${pCurr.x.toFixed(1)} ${pCurr.y.toFixed(1)}`;
      continue;
    }

    const r = Math.min(cornerRadius, lenIn / 2, lenOut / 2);

    const cIn = {
      x: pCurr.x - (dxIn / lenIn) * r,
      y: pCurr.y - (dyIn / lenIn) * r,
    };
    const cOut = {
      x: pCurr.x + (dxOut / lenOut) * r,
      y: pCurr.y + (dyOut / lenOut) * r,
    };

    d += ` L ${cIn.x.toFixed(1)} ${cIn.y.toFixed(1)}`;
    d += ` Q ${pCurr.x.toFixed(1)} ${pCurr.y.toFixed(1)}, ${cOut.x.toFixed(1)} ${cOut.y.toFixed(1)}`;
  }

  const last = clean[clean.length - 1];
  d += ` L ${last.x.toFixed(1)} ${last.y.toFixed(1)}`;
  return d;
}

export default function DatabasePage() {
  const apiUrl = process.env.NEXT_PUBLIC_API_URL || 'http://localhost:4000';

  // Schema state
  const [schema, setSchema] = useState<DatabaseSchemaInfo | null>(null);
  const [loading, setLoading] = useState<boolean>(true);
  const [errorBanner, setErrorBanner] = useState<string | null>(null);
  const [successToast, setSuccessToast] = useState<string | null>(null);
  const [searchQuery, setSearchQuery] = useState<string>('');

  // Canvas pan & zoom
  const [zoomLevel, setZoomLevel] = useState<number>(1);
  const [panOffset, setPanOffset] = useState<{ x: number; y: number }>({ x: 0, y: 0 });
  const [isPanning, setIsPanning] = useState<boolean>(false);
  const panStartRef = useRef<{ x: number; y: number }>({ x: 0, y: 0 });
  const initialPanRef = useRef<{ x: number; y: number }>({ x: 0, y: 0 });

  const canvasRef = useRef<HTMLDivElement>(null);
  const keyspaceCardRef = useRef<HTMLDivElement>(null);

  // Movable Keyspace node position
  const [keyspacePos, setKeyspacePos] = useState<{ x: number; y: number }>({ x: 500, y: 24 });
  const [draggingKeyspace, setDraggingKeyspace] = useState<boolean>(false);

  // Movable table card positions: { [tableName]: { x: number, y: number } }
  const [positions, setPositions] = useState<Record<string, { x: number; y: number }>>({});
  const [draggingTable, setDraggingTable] = useState<string | null>(null);
  const dragOffsetRef = useRef<{ x: number; y: number }>({ x: 0, y: 0 });

  // Modals state
  const [isCreateModalOpen, setIsCreateModalOpen] = useState(false);
  const [alterTableTarget, setAlterTableTarget] = useState<TableSummary | null>(null);
  const [dropTableTarget, setDropTableTarget] = useState<TableSummary | null>(null);
  const [isConsoleOpen, setIsConsoleOpen] = useState(false);

  // Create Table Form State
  const [newTableName, setNewTableName] = useState('');
  const [newTableComment, setNewTableComment] = useState('');
  const [newColumns, setNewColumns] = useState<NewColumnInput[]>([
    { name: 'id', type: 'UUID', isPartitionKey: true, isClusteringKey: false },
    { name: 'created_at', type: 'TIMESTAMP', isPartitionKey: false, isClusteringKey: true },
    { name: 'name', type: 'TEXT', isPartitionKey: false, isClusteringKey: false },
  ]);
  const [submittingCreate, setSubmittingCreate] = useState(false);

  // Insert Row Form State
  const [insertTableTarget, setInsertTableTarget] = useState<TableSummary | null>(null);
  const [insertFormData, setInsertFormData] = useState<Record<string, string>>({});
  const [submittingInsert, setSubmittingInsert] = useState(false);
  const [insertError, setInsertError] = useState<string | null>(null);
  const [cqlCopied, setCqlCopied] = useState(false);

  // Alter Table Form State
  const [alterTab, setAlterTab] = useState<'ADD' | 'DROP' | 'COMMENT' | 'RAW'>('ADD');
  const [alterNewColName, setAlterNewColName] = useState('');
  const [alterNewColType, setAlterNewColType] = useState('TEXT');
  const [alterDropColName, setAlterDropColName] = useState('');
  const [alterCommentVal, setAlterCommentVal] = useState('');
  const [alterRawCql, setAlterRawCql] = useState('');
  const [submittingAlter, setSubmittingAlter] = useState(false);

  // Drop Table Form State
  const [submittingDrop, setSubmittingDrop] = useState(false);
  const [dropConfirmInput, setDropConfirmInput] = useState('');

  // Raw CQL Console State
  const [consoleQuery, setConsoleQuery] = useState('SELECT * FROM anteiku.tables;');
  const [consoleResult, setConsoleResult] = useState<{
    rows?: any[];
    columns?: string[];
    rowLength?: number;
    message?: string;
  } | null>(null);
  const [consoleLoading, setConsoleLoading] = useState(false);
  const [consoleError, setConsoleError] = useState<string | null>(null);

  // Auto-dismiss toast
  useEffect(() => {
    if (successToast) {
      const timer = setTimeout(() => setSuccessToast(null), 4000);
      return () => clearTimeout(timer);
    }
  }, [successToast]);

  // Fetch Database Schema from API (excluding system metadata tables)
  const fetchSchema = useCallback(async () => {
    setLoading(true);
    setErrorBanner(null);
    try {
      const res = await fetch(`${apiUrl}/api/database/schema`);
      const data = await res.json();
      if (!res.ok || !data.success) {
        throw new Error(data.error || 'Failed to fetch database schema.');
      }
      setSchema(data.schema);
    } catch (err: any) {
      console.error(err);
      setErrorBanner(err.message || 'Error connecting to database.');
    } finally {
      setLoading(false);
    }
  }, [apiUrl]);

  useEffect(() => {
    fetchSchema();
  }, [fetchSchema]);

  // Calculate default layout positions for tables
  const calculateDefaultPositions = useCallback(
    (tables: TableSummary[]) => {
      const cardWidth = 290;
      const cardHeight = 220;
      const gapX = 36;
      const gapY = 44;
      const startY = 160;

      let saved: Record<string, { x: number; y: number }> = {};
      try {
        const stored = localStorage.getItem('anteiku_schema_diagram_positions');
        if (stored) {
          saved = JSON.parse(stored);
        }
      } catch {}

      const colsPerRow = Math.max(2, Math.min(4, Math.ceil(Math.sqrt(tables.length || 1))));
      const totalRowWidth = colsPerRow * cardWidth + (colsPerRow - 1) * gapX;
      const canvasWidth = 1400;
      const startX = Math.max(40, (canvasWidth - totalRowWidth) / 2);

      const nextPos: Record<string, { x: number; y: number }> = {};

      tables.forEach((t, i) => {
        if (saved[t.name] && typeof saved[t.name].x === 'number') {
          nextPos[t.name] = saved[t.name];
        } else {
          const row = Math.floor(i / colsPerRow);
          const col = i % colsPerRow;
          nextPos[t.name] = {
            x: startX + col * (cardWidth + gapX),
            y: startY + row * (cardHeight + gapY),
          };
        }
      });

      return nextPos;
    },
    []
  );

  // Initialize positions when schema loads
  useEffect(() => {
    if (schema?.tables && schema.tables.length > 0) {
      setPositions((prev) => {
        const hasExisting = Object.keys(prev).length > 0;
        const next = calculateDefaultPositions(schema.tables);
        if (!hasExisting) return next;
        const merged = { ...prev };
        for (const t of schema.tables) {
          if (!merged[t.name]) {
            merged[t.name] = next[t.name] || { x: 100, y: 180 };
          }
        }
        return merged;
      });
    }
  }, [schema, calculateDefaultPositions]);

  // Center Keyspace node on mount
  useEffect(() => {
    if (canvasRef.current) {
      const w = canvasRef.current.clientWidth;
      if (w > 400) {
        setKeyspacePos({ x: Math.round((w - 400) / 2), y: 24 });
      }
    }
  }, []);

  // Right-click Panning + Card/Keyspace Dragging Handlers
  const handleCanvasPointerDown = (e: React.PointerEvent) => {
    if (e.button === 2) {
      // Right-click initiated: Start canvas panning
      e.preventDefault();
      setIsPanning(true);
      panStartRef.current = { x: e.clientX, y: e.clientY };
      initialPanRef.current = { ...panOffset };
      (canvasRef.current as HTMLElement)?.setPointerCapture(e.pointerId);
    }
  };

  const handleKeyspacePointerDown = (e: React.PointerEvent) => {
    if (e.button !== 0) return;
    e.stopPropagation();
    const canvasMouseX = (e.clientX - panOffset.x) / zoomLevel;
    const canvasMouseY = (e.clientY - panOffset.y) / zoomLevel;
    dragOffsetRef.current = {
      x: canvasMouseX - keyspacePos.x,
      y: canvasMouseY - keyspacePos.y,
    };
    setDraggingKeyspace(true);
    (canvasRef.current as HTMLElement)?.setPointerCapture(e.pointerId);
  };

  const handleCardPointerDown = (e: React.PointerEvent, tableName: string) => {
    // Only drag cards on left click
    if (e.button !== 0) return;
    e.stopPropagation();

    const current = positions[tableName] || { x: 100, y: 180 };
    const canvasMouseX = (e.clientX - panOffset.x) / zoomLevel;
    const canvasMouseY = (e.clientY - panOffset.y) / zoomLevel;

    dragOffsetRef.current = {
      x: canvasMouseX - current.x,
      y: canvasMouseY - current.y,
    };
    setDraggingTable(tableName);
    (canvasRef.current as HTMLElement)?.setPointerCapture(e.pointerId);
  };

  const handleCanvasPointerMove = (e: React.PointerEvent) => {
    if (isPanning) {
      // Right-click drag: pan canvas horizontally and vertically
      const dx = e.clientX - panStartRef.current.x;
      const dy = e.clientY - panStartRef.current.y;
      setPanOffset({
        x: initialPanRef.current.x + dx,
        y: initialPanRef.current.y + dy,
      });
      return;
    }

    if (draggingKeyspace) {
      const canvasMouseX = (e.clientX - panOffset.x) / zoomLevel;
      const canvasMouseY = (e.clientY - panOffset.y) / zoomLevel;
      setKeyspacePos({
        x: canvasMouseX - dragOffsetRef.current.x,
        y: Math.max(10, canvasMouseY - dragOffsetRef.current.y),
      });
      return;
    }

    if (draggingTable) {
      // Left-click drag on card: move card within scaled/panned canvas
      const canvasMouseX = (e.clientX - panOffset.x) / zoomLevel;
      const canvasMouseY = (e.clientY - panOffset.y) / zoomLevel;
      const newX = canvasMouseX - dragOffsetRef.current.x;
      const newY = canvasMouseY - dragOffsetRef.current.y;

      setPositions((prev) => ({
        ...prev,
        [draggingTable]: { x: newX, y: newY },
      }));
    }
  };

  const handleCanvasPointerUp = (e: React.PointerEvent) => {
    if (isPanning) {
      setIsPanning(false);
    }
    if (draggingKeyspace) {
      setDraggingKeyspace(false);
    }
    if (draggingTable) {
      setDraggingTable(null);
      try {
        localStorage.setItem('anteiku_schema_diagram_positions', JSON.stringify(positions));
      } catch {}
    }
  };

  // Reset layout to balanced grid
  const handleAutoArrange = () => {
    const w = canvasRef.current?.clientWidth || 1200;
    const ksX = Math.max(40, Math.round((w - 400) / 2));
    setKeyspacePos({ x: ksX, y: 24 });

    if (!schema?.tables || schema.tables.length === 0) return;
    const cardWidth = 290;
    const cardHeight = 230;
    const gapX = 36;
    const gapY = 44;
    const startY = 160;

    const colsPerRow = Math.max(2, Math.min(4, Math.ceil(Math.sqrt(schema.tables.length))));
    const totalRowWidth = colsPerRow * cardWidth + (colsPerRow - 1) * gapX;
    const startX = Math.max(40, (w - totalRowWidth) / 2);

    const nextPos: Record<string, { x: number; y: number }> = {};
    schema.tables.forEach((t, i) => {
      const row = Math.floor(i / colsPerRow);
      const col = i % colsPerRow;
      nextPos[t.name] = {
        x: startX + col * (cardWidth + gapX),
        y: startY + row * (cardHeight + gapY),
      };
    });

    setPositions(nextPos);
    setPanOffset({ x: 0, y: 0 });
    try {
      localStorage.setItem('anteiku_schema_diagram_positions', JSON.stringify(nextPos));
    } catch {}
    setSuccessToast('Layout auto-arranged into balanced grid.');
  };

  const handleResetView = () => {
    setPanOffset({ x: 0, y: 0 });
    setZoomLevel(1);
  };

  // Connector paths computation between Keyspace and User Tables
  const connectors = useMemo(() => {
    if (!schema?.tables || schema.tables.length === 0) return [];

    const ksWidth = 400;
    const ksHeight = 58;
    const ksCenter = keyspacePos.x + ksWidth / 2;
    const ksY0 = keyspacePos.y + ksHeight;
    const cardWidth = 290;
    const count = schema.tables.length;
    const spread = count <= 1 ? 0 : Math.min(ksWidth * 0.7, (count - 1) * 36);

    return schema.tables.map((table, idx) => {
      const pos = positions[table.name] || { x: 100, y: 180 };
      const x1 = pos.x + cardWidth / 2;
      const y1 = pos.y;

      const x0 =
        count <= 1 ? ksCenter : ksCenter - spread / 2 + (idx / (count - 1)) * spread;
      const y0 = ksY0;

      const busY = Math.min(y1 - 20, y0 + 24 + (idx % 6) * 8);

      let points: DiagramPoint[];
      if (y1 > y0 + 35) {
        if (Math.abs(x1 - x0) <= 4) {
          points = [
            { x: x1, y: y0 },
            { x: x1, y: y1 },
          ];
        } else {
          points = [
            { x: x0, y: y0 },
            { x: x0, y: busY },
            { x: x1, y: busY },
            { x: x1, y: y1 },
          ];
        }
      } else {
        points = [
          { x: x0, y: y0 },
          { x: x0, y: y0 + 20 },
          { x: x1, y: y0 + 20 },
          { x: x1, y: y1 },
        ];
      }

      const d = buildSvgPath(points, 8);
      return { tableName: table.name, d, x0, y0, x1, y1 };
    });
  }, [schema?.tables, positions, keyspacePos]);

  // Filtered tables based on search query
  const filteredTables = useMemo(() => {
    if (!schema?.tables) return [];
    if (!searchQuery.trim()) return schema.tables;
    const q = searchQuery.toLowerCase();
    return schema.tables.filter(
      (t) =>
        t.name.toLowerCase().includes(q) ||
        t.columns.some((c) => c.name.toLowerCase().includes(q) || c.type.toLowerCase().includes(q))
    );
  }, [schema?.tables, searchQuery]);

  // Generated CQL preview for Create Table
  const generatedCreateCql = useMemo(() => {
    const tName = newTableName.trim().toLowerCase() || 'new_table';
    const cols = newColumns.map((c) => {
      const n = c.name.trim().toLowerCase() || 'col';
      return `    ${n} ${c.type}`;
    });
    const pks = newColumns.filter((c) => c.isPartitionKey).map((c) => c.name.trim().toLowerCase() || 'id');
    const cks = newColumns.filter((c) => c.isClusteringKey).map((c) => c.name.trim().toLowerCase() || 'col');

    const effectivePks = pks.length > 0 ? pks : [newColumns[0]?.name.trim().toLowerCase() || 'id'];
    const pkPart = effectivePks.length > 1 ? `(${effectivePks.join(', ')})` : effectivePks[0];
    const pkList = [pkPart, ...cks].join(', ');

    cols.push(`    PRIMARY KEY (${pkList})`);

    const commentPart = newTableComment.trim()
      ? ` WITH comment = '${newTableComment.trim().replace(/'/g, "''")}'`
      : '';

    return `CREATE TABLE anteiku.${tName} (\n${cols.join(',\n')}\n)${commentPart};`;
  }, [newTableName, newColumns, newTableComment]);

  // Handle Create Table Submission
  const handleCreateTable = async (e: React.FormEvent) => {
    e.preventDefault();
    if (!newTableName.trim()) {
      alert('Table name is required.');
      return;
    }
    if (newColumns.length === 0) {
      alert('At least one column is required.');
      return;
    }

    setSubmittingCreate(true);
    try {
      const res = await fetch(`${apiUrl}/api/database/tables`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          name: newTableName.trim().toLowerCase(),
          comment: newTableComment.trim() || undefined,
          columns: newColumns.map((c) => ({
            name: c.name.trim().toLowerCase(),
            type: c.type,
            isPartitionKey: c.isPartitionKey,
            isClusteringKey: c.isClusteringKey,
          })),
        }),
      });

      const data = await res.json();
      if (!res.ok || !data.success) {
        throw new Error(data.error || 'Failed to create table.');
      }

      setSuccessToast(`Table "${data.name}" successfully created and registered in tables table!`);
      setIsCreateModalOpen(false);
      setNewTableName('');
      setNewTableComment('');
      setNewColumns([
        { name: 'id', type: 'UUID', isPartitionKey: true, isClusteringKey: false },
        { name: 'created_at', type: 'TIMESTAMP', isPartitionKey: false, isClusteringKey: true },
        { name: 'name', type: 'TEXT', isPartitionKey: false, isClusteringKey: false },
      ]);
      await fetchSchema();
    } catch (err: any) {
      alert(`Error creating table: ${err.message}`);
    } finally {
      setSubmittingCreate(false);
    }
  };

  // Handle Alter Table Submission
  const handleAlterTable = async (e: React.FormEvent) => {
    e.preventDefault();
    if (!alterTableTarget) return;

    setSubmittingAlter(true);
    try {
      let body: any = {};
      if (alterTab === 'ADD') {
        if (!alterNewColName.trim()) throw new Error('Column name is required.');
        body = {
          action: 'ADD_COLUMN',
          column: {
            name: alterNewColName.trim().toLowerCase(),
            type: alterNewColType,
          },
        };
      } else if (alterTab === 'DROP') {
        if (!alterDropColName) throw new Error('Please select a column to drop.');
        body = {
          action: 'DROP_COLUMN',
          columnName: alterDropColName,
        };
      } else if (alterTab === 'COMMENT') {
        body = {
          action: 'SET_COMMENT',
          comment: alterCommentVal,
        };
      } else if (alterTab === 'RAW') {
        if (!alterRawCql.trim()) throw new Error('RAW CQL statement is required.');
        body = {
          action: 'RAW_ALTER',
          rawCql: alterRawCql.trim(),
        };
      }

      const res = await fetch(`${apiUrl}/api/database/tables/${alterTableTarget.name}/alter`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify(body),
      });

      const data = await res.json();
      if (!res.ok || !data.success) {
        throw new Error(data.error || 'Failed to alter table.');
      }

      setSuccessToast(data.message || 'Table altered successfully!');
      setAlterTableTarget(null);
      setAlterNewColName('');
      setAlterDropColName('');
      setAlterRawCql('');
      await fetchSchema();
    } catch (err: any) {
      alert(`Error altering table: ${err.message}`);
    } finally {
      setSubmittingAlter(false);
    }
  };

  // Handle Drop Table Submission
  const handleDropTable = async (e: React.FormEvent) => {
    e.preventDefault();
    if (!dropTableTarget) return;

    if (dropConfirmInput.trim().toLowerCase() !== dropTableTarget.name.toLowerCase()) {
      alert(`Please type "${dropTableTarget.name}" exactly to confirm dropping.`);
      return;
    }

    setSubmittingDrop(true);
    try {
      const res = await fetch(`${apiUrl}/api/database/tables/${dropTableTarget.name}?force=true`, {
        method: 'DELETE',
      });

      const data = await res.json();
      if (!res.ok || !data.success) {
        throw new Error(data.error || 'Failed to drop table.');
      }

      setSuccessToast(`Table "${dropTableTarget.name}" successfully dropped and removed from tables.`);
      setDropTableTarget(null);
      setDropConfirmInput('');
      await fetchSchema();
    } catch (err: any) {
      alert(`Error dropping table: ${err.message}`);
    } finally {
      setSubmittingDrop(false);
    }
  };

  // Handle Raw CQL Console Execution
  const handleExecuteConsole = async () => {
    if (!consoleQuery.trim()) return;
    setConsoleLoading(true);
    setConsoleError(null);
    setConsoleResult(null);

    try {
      const res = await fetch(`${apiUrl}/api/database/query`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ cql: consoleQuery }),
      });
      const data = await res.json();
      if (!res.ok || !data.success) {
        throw new Error(data.error || 'Query failed.');
      }
      setConsoleResult(data);
      if (/create|alter|drop/i.test(consoleQuery)) {
        fetchSchema();
      }
    } catch (err: any) {
      setConsoleError(err.message || 'Failed to execute CQL query.');
    } finally {
      setConsoleLoading(false);
    }
  };

  // Handle Open Insert Modal (Populate defaults)
  const handleOpenInsertModal = (table: TableSummary) => {
    const initialData: Record<string, string> = {};
    table.columns.forEach((col) => {
      initialData[col.name] = getDefaultValueForType(col.type, col.name);
    });
    setInsertTableTarget(table);
    setInsertFormData(initialData);
    setInsertError(null);
  };

  // Generate single field value
  const handleGenerateField = (colName: string, colType: string) => {
    const val = getDefaultValueForType(colType, colName, true, true);
    setInsertFormData((prev) => ({
      ...prev,
      [colName]: val,
    }));
  };

  // Generate all fields with defaults/samples
  const handleGenerateAllFields = () => {
    if (!insertTableTarget) return;
    const nextData: Record<string, string> = {};
    insertTableTarget.columns.forEach((col) => {
      nextData[col.name] = getDefaultValueForType(col.type, col.name, true, true);
    });
    setInsertFormData(nextData);
  };

  // Live CQL preview for INSERT INTO
  const generatedInsertCql = useMemo(() => {
    if (!insertTableTarget) return '';
    const cols = insertTableTarget.columns;
    const filledCols = cols.filter(
      (c) => insertFormData[c.name] !== undefined && insertFormData[c.name].trim() !== ''
    );
    if (filledCols.length === 0) {
      return `-- Sütunları doldurarak canlı CQL INSERT INTO sorgusunu görebilirsiniz`;
    }
    const colNames = filledCols.map((c) => c.name).join(', ');
    const valStrings = filledCols
      .map((c) => {
        const raw = insertFormData[c.name].trim();
        const t = c.type.toUpperCase();
        if (
          t === 'UUID' ||
          t === 'TIMEUUID' ||
          t === 'INT' ||
          t === 'BIGINT' ||
          t === 'SMALLINT' ||
          t === 'TINYINT' ||
          t === 'FLOAT' ||
          t === 'DOUBLE' ||
          t === 'DECIMAL' ||
          t === 'BOOLEAN'
        ) {
          return raw;
        }
        return `'${raw.replace(/'/g, "''")}'`;
      })
      .join(', ');

    return `INSERT INTO anteiku.${insertTableTarget.name} (${colNames})\nVALUES (${valStrings});`;
  }, [insertTableTarget, insertFormData]);

  // Handle Insert Submission
  const handleInsertSubmit = async (e: React.FormEvent) => {
    e.preventDefault();
    if (!insertTableTarget) return;

    setSubmittingInsert(true);
    setInsertError(null);
    try {
      const res = await fetch(`${apiUrl}/api/database/tables/${insertTableTarget.name}/insert`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          data: insertFormData,
        }),
      });

      const data = await res.json();
      if (!res.ok || !data.success) {
        throw new Error(data.error || 'Satır eklenemedi.');
      }

      setSuccessToast(`"${insertTableTarget.name}" tablosuna yeni satır başarıyla eklendi! (INSERT INTO başarılı)`);
      setInsertTableTarget(null);
      setInsertFormData({});
    } catch (err: any) {
      console.error(err);
      setInsertError(err.message || 'Satır ekleme sırasında hata oluştu.');
    } finally {
      setSubmittingInsert(false);
    }
  };

  return (
    <div
      style={{
        display: 'flex',
        flexDirection: 'column',
        gap: '16px',
        width: '100%',
        minHeight: 'calc(100vh - 120px)',
      }}
    >
      {/* Toast Notification */}
      {successToast && (
        <div
          style={{
            position: 'fixed',
            bottom: '24px',
            right: '24px',
            zIndex: 1000,
            background: '#0f172a',
            color: '#ffffff',
            padding: '14px 20px',
            borderRadius: '16px',
            boxShadow: '0 12px 30px rgba(0, 0, 0, 0.25)',
            display: 'flex',
            alignItems: 'center',
            gap: '10px',
            fontSize: '13.5px',
            fontWeight: 600,
            border: '1px solid rgba(255,255,255,0.15)',
          }}
        >
          <div
            style={{
              width: '8px',
              height: '8px',
              borderRadius: '50%',
              background: '#22c55e',
            }}
          />
          <span>{successToast}</span>
        </div>
      )}

      {/* Top Studio Control Bar */}
      <div
        className="card"
        style={{
          display: 'flex',
          alignItems: 'center',
          justifyContent: 'space-between',
          padding: '14px 24px',
          borderRadius: '24px',
          gap: '16px',
          flexWrap: 'wrap',
        }}
      >
        {/* Left: Studio Branding & Status */}
        <div style={{ display: 'flex', alignItems: 'center', gap: '14px' }}>
          <div
            style={{
              width: '38px',
              height: '38px',
              borderRadius: '12px',
              background: '#0f172a',
              display: 'flex',
              alignItems: 'center',
              justifyContent: 'center',
              color: '#ffffff',
            }}
          >
            <Database size={20} />
          </div>
          <div>
            <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
              <h1 style={{ fontSize: '18px', fontWeight: 800, color: '#0f172a', margin: 0 }}>
                Schema Studio
              </h1>
              <span
                style={{
                  fontSize: '11px',
                  fontWeight: 700,
                  padding: '3px 8px',
                  borderRadius: '100px',
                  background: '#10b98120',
                  color: '#059669',
                  display: 'flex',
                  alignItems: 'center',
                  gap: '5px',
                }}
              >
                <span
                  style={{
                    width: '6px',
                    height: '6px',
                    borderRadius: '50%',
                    background: '#10b981',
                  }}
                />
                Live Cluster
              </span>
            </div>
            <p style={{ fontSize: '12px', color: '#64748b', marginTop: '2px' }}>
              Custom Tables Manager • Hold <strong>Right-Click</strong> to Pan Canvas
            </p>
          </div>
        </div>

        {/* Center: Search Filter */}
        <div style={{ flex: 1, maxWidth: '320px', position: 'relative' }}>
          <Search
            size={16}
            style={{
              position: 'absolute',
              left: '14px',
              top: '50%',
              transform: 'translateY(-50%)',
              color: '#94a3b8',
            }}
          />
          <input
            type="text"
            placeholder="Filter custom tables..."
            value={searchQuery}
            onChange={(e) => setSearchQuery(e.target.value)}
            style={{
              width: '100%',
              padding: '9px 14px 9px 38px',
              fontSize: '13px',
              borderRadius: '100px',
              border: '1.5px solid rgba(0, 0, 0, 0.08)',
              background: 'rgba(255, 255, 255, 0.9)',
              outline: 'none',
              transition: 'border-color 0.2s',
            }}
          />
        </div>

        {/* Right: Actions */}
        <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
          {/* Pan & Zoom Controls */}
          <div
            style={{
              display: 'flex',
              alignItems: 'center',
              background: 'rgba(0,0,0,0.04)',
              borderRadius: '100px',
              padding: '3px',
            }}
          >
            <button
              onClick={() => setZoomLevel((z) => Math.max(0.6, Number((z - 0.1).toFixed(1))))}
              title="Zoom Out"
              style={{
                background: 'transparent',
                border: 'none',
                padding: '6px 8px',
                cursor: 'pointer',
                borderRadius: '50%',
                display: 'flex',
                color: '#475569',
              }}
            >
              <ZoomOut size={15} />
            </button>
            <span style={{ fontSize: '11px', fontWeight: 700, padding: '0 6px', color: '#475569' }}>
              {Math.round(zoomLevel * 100)}%
            </span>
            <button
              onClick={() => setZoomLevel((z) => Math.min(1.4, Number((z + 0.1).toFixed(1))))}
              title="Zoom In"
              style={{
                background: 'transparent',
                border: 'none',
                padding: '6px 8px',
                cursor: 'pointer',
                borderRadius: '50%',
                display: 'flex',
                color: '#475569',
              }}
            >
              <ZoomIn size={15} />
            </button>
            <button
              onClick={handleResetView}
              title="Reset Pan & Zoom (Center View)"
              style={{
                background: 'transparent',
                border: 'none',
                padding: '6px 8px',
                cursor: 'pointer',
                fontSize: '11px',
                fontWeight: 600,
                color: '#475569',
              }}
            >
              Reset
            </button>
          </div>

          {/* Auto Arrange Layout */}
          <button
            onClick={handleAutoArrange}
            title="Auto-arrange table cards"
            style={{
              display: 'flex',
              alignItems: 'center',
              gap: '6px',
              padding: '8px 14px',
              borderRadius: '100px',
              background: '#ffffff',
              border: '1px solid rgba(0,0,0,0.1)',
              fontSize: '13px',
              fontWeight: 600,
              color: '#334155',
              cursor: 'pointer',
            }}
          >
            <RotateCcw size={14} />
            <span>Auto-Arrange</span>
          </button>

          {/* Raw CQL Console */}
          <button
            onClick={() => setIsConsoleOpen(true)}
            style={{
              display: 'flex',
              alignItems: 'center',
              gap: '6px',
              padding: '8px 14px',
              borderRadius: '100px',
              background: '#ffffff',
              border: '1px solid rgba(0,0,0,0.1)',
              fontSize: '13px',
              fontWeight: 600,
              color: '#334155',
              cursor: 'pointer',
            }}
          >
            <Terminal size={14} />
            <span>Console</span>
          </button>

          {/* Refresh */}
          <button
            onClick={fetchSchema}
            disabled={loading}
            title="Refresh from ScyllaDB"
            style={{
              display: 'flex',
              alignItems: 'center',
              justifyContent: 'center',
              width: '36px',
              height: '36px',
              borderRadius: '50%',
              background: '#ffffff',
              border: '1px solid rgba(0,0,0,0.1)',
              color: '#334155',
              cursor: 'pointer',
            }}
          >
            <RefreshCw size={15} className={loading ? 'spin-anim' : ''} />
          </button>

          {/* + Create Table Button */}
          <button
            onClick={() => setIsCreateModalOpen(true)}
            style={{
              display: 'flex',
              alignItems: 'center',
              gap: '7px',
              padding: '8px 18px',
              borderRadius: '100px',
              background: '#0f172a',
              color: '#ffffff',
              border: 'none',
              fontSize: '13px',
              fontWeight: 700,
              cursor: 'pointer',
              boxShadow: '0 4px 14px rgba(15, 23, 42, 0.25)',
              transition: 'transform 0.15s ease',
            }}
            onMouseEnter={(e) => (e.currentTarget.style.transform = 'translateY(-1px)')}
            onMouseLeave={(e) => (e.currentTarget.style.transform = 'translateY(0)')}
          >
            <Plus size={16} />
            <span>Create Table</span>
          </button>
        </div>
      </div>

      {/* Error Banner */}
      {errorBanner && (
        <div
          style={{
            padding: '14px 20px',
            borderRadius: '18px',
            background: '#fef2f2',
            border: '1px solid #fecaca',
            color: '#dc2626',
            fontSize: '13px',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'space-between',
          }}
        >
          <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
            <AlertTriangle size={16} />
            <span>{errorBanner}</span>
          </div>
          <button
            onClick={() => setErrorBanner(null)}
            style={{ background: 'transparent', border: 'none', cursor: 'pointer', color: '#dc2626' }}
          >
            <X size={16} />
          </button>
        </div>
      )}

      {/* Interactive Movable Canvas Workspace (Supports Right-Click Panning) */}
      <div
        ref={canvasRef}
        onContextMenu={(e) => e.preventDefault()} // Disables browser context menu on right click
        onPointerDown={handleCanvasPointerDown}
        onPointerMove={handleCanvasPointerMove}
        onPointerUp={handleCanvasPointerUp}
        style={{
          flex: 1,
          minHeight: '740px',
          background: 'rgba(255, 255, 255, 0.45)',
          backdropFilter: 'blur(20px)',
          borderRadius: '32px',
          border: '1.5px solid rgba(255, 255, 255, 0.8)',
          boxShadow: '0 20px 40px rgba(0, 0, 0, 0.04)',
          position: 'relative',
          overflow: 'hidden',
          backgroundImage:
            'radial-gradient(rgba(15, 23, 42, 0.07) 1px, transparent 1px)',
          backgroundSize: '24px 24px',
          userSelect: 'none',
          touchAction: 'none',
          cursor: isPanning ? 'grabbing' : 'default',
        }}
      >
        {/* Right-click Pan Hint Badge */}
        <div
          style={{
            position: 'absolute',
            bottom: '16px',
            left: '20px',
            zIndex: 30,
            background: 'rgba(255, 255, 255, 0.85)',
            backdropFilter: 'blur(10px)',
            border: '1px solid rgba(0,0,0,0.08)',
            padding: '6px 12px',
            borderRadius: '100px',
            fontSize: '11px',
            fontWeight: 600,
            color: '#64748b',
            display: 'flex',
            alignItems: 'center',
            gap: '6px',
            pointerEvents: 'none',
          }}
        >
          <Move size={12} color="#0f172a" />
          <span>Hold <strong>Right-Click</strong> to Pan Canvas</span>
          {(panOffset.x !== 0 || panOffset.y !== 0) && (
            <span style={{ color: '#0f172a', fontWeight: 700, marginLeft: '4px' }}>
              ({Math.round(panOffset.x)}px, {Math.round(panOffset.y)}px)
            </span>
          )}
        </div>

        {/* Scaled & Panned Canvas Layer */}
        <div
          style={{
            position: 'absolute',
            inset: 0,
            transform: `translate(${panOffset.x}px, ${panOffset.y}px) scale(${zoomLevel})`,
            transformOrigin: 'top center',
            transition: isPanning || draggingTable ? 'none' : 'transform 0.1s ease-out',
            width: '100%',
            height: '100%',
          }}
        >
          {/* Dynamic SVG Connectors (Stepped dots & lines with start and end anchors) */}
          <svg
            aria-hidden="true"
            style={{
              position: 'absolute',
              inset: 0,
              width: '100%',
              height: '100%',
              overflow: 'visible',
              pointerEvents: 'none',
              zIndex: 2,
            }}
          >
            {connectors.map((c) => (
              <g key={c.tableName}>
                <path
                  d={c.d}
                  strokeDasharray="4 5"
                  stroke="#94a3b8"
                  strokeWidth={2}
                  strokeLinecap="round"
                  fill="none"
                />
                {/* Start anchor dot on the Keyspace card bottom */}
                <circle cx={c.x0} cy={c.y0} r={3.5} fill="#0f172a" />
                {/* End anchor dot on the Table card top */}
                <circle cx={c.x1} cy={c.y1} r={4} fill="#ffffff" stroke="#94a3b8" strokeWidth={2} />
              </g>
            ))}
          </svg>

          {/* ROOT NODE: Keyspace Card (Movable / Draggable Node) */}
          <div
            ref={keyspaceCardRef}
            onPointerDown={handleKeyspacePointerDown}
            style={{
              position: 'absolute',
              left: `${keyspacePos.x}px`,
              top: `${keyspacePos.y}px`,
              width: '400px',
              height: '58px',
              zIndex: draggingKeyspace ? 50 : 15,
              display: 'flex',
              alignItems: 'center',
              gap: '12px',
              padding: '10px 18px',
              background: '#ffffff',
              border: draggingKeyspace ? '2px solid #0f172a' : '1.5px solid #e2e8f0',
              borderRadius: '20px',
              boxShadow: draggingKeyspace
                ? '0 20px 40px rgba(15, 23, 42, 0.2)'
                : '0 8px 24px rgba(0, 0, 0, 0.06)',
              cursor: draggingKeyspace ? 'grabbing' : 'grab',
              transition: draggingKeyspace ? 'none' : 'box-shadow 0.2s, border-color 0.2s',
            }}
          >
            <div
              title="Drag to move Keyspace node"
              style={{ color: '#94a3b8', display: 'flex', alignItems: 'center' }}
            >
              <GripVertical size={16} />
            </div>
            <div
              style={{
                width: '34px',
                height: '34px',
                borderRadius: '10px',
                background: '#0f172a',
                display: 'flex',
                alignItems: 'center',
                justifyContent: 'center',
                color: '#ffffff',
                flexShrink: 0,
              }}
            >
              <Database size={17} />
            </div>
            <div style={{ flex: 1, minWidth: 0 }}>
              <div
                style={{
                  fontSize: '9.5px',
                  fontWeight: 800,
                  letterSpacing: '0.8px',
                  textTransform: 'uppercase',
                  color: '#94a3b8',
                }}
              >
                KEYSPACE
              </div>
              <div
                style={{
                  fontSize: '15px',
                  fontWeight: 800,
                  fontFamily: "'JetBrains Mono', monospace",
                  color: '#0f172a',
                  whiteSpace: 'nowrap',
                  overflow: 'hidden',
                  textOverflow: 'ellipsis',
                }}
              >
                {schema?.keyspace || 'anteiku'}
              </div>
            </div>
            <div style={{ height: '22px', width: '1px', background: '#e2e8f0' }} />
            <div style={{ fontSize: '10.5px', color: '#64748b', flexShrink: 0 }}>
              <div>
                Strategy:{' '}
                <strong style={{ color: '#0f172a' }}>
                  {schema?.replicationStrategy?.split('.').pop() || 'NetworkTopologyStrategy'}
                </strong>
              </div>
              <div>
                Cluster Node:{' '}
                <span style={{ fontFamily: 'monospace', color: '#0f172a' }}>
                  {schema?.contactPoint || '13.140.157.112'}:{schema?.port || 9042}
                </span>
              </div>
            </div>
          </div>

          {/* EMPTY STATE: When no user tables have been created yet */}
          {(!schema?.tables || schema.tables.length === 0) && (
            <div
              style={{
                position: 'absolute',
                top: '200px',
                left: '50%',
                transform: 'translateX(-50%)',
                width: '420px',
                padding: '36px 28px',
                background: '#ffffff',
                border: '1.5px dashed #cbd5e1',
                borderRadius: '24px',
                boxShadow: '0 12px 30px rgba(0,0,0,0.03)',
                textAlign: 'center',
                display: 'flex',
                flexDirection: 'column',
                alignItems: 'center',
                gap: '12px',
                zIndex: 5,
              }}
            >
              <div
                style={{
                  width: '48px',
                  height: '48px',
                  borderRadius: '14px',
                  background: '#f1f5f9',
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'center',
                  color: '#64748b',
                }}
              >
                <Layers size={24} />
              </div>
              <h3 style={{ fontSize: '16px', fontWeight: 800, color: '#0f172a', margin: 0 }}>
                No Custom Tables Yet
              </h3>
              <p style={{ fontSize: '12.5px', color: '#64748b', margin: 0, lineHeight: '1.5' }}>
                System metadata tables are hidden and protected. Create your first ScyllaDB runtime table to visualize and manage schema models.
              </p>
              <button
                onClick={() => setIsCreateModalOpen(true)}
                style={{
                  marginTop: '8px',
                  display: 'flex',
                  alignItems: 'center',
                  gap: '6px',
                  padding: '9px 20px',
                  borderRadius: '100px',
                  background: '#0f172a',
                  color: '#ffffff',
                  border: 'none',
                  fontSize: '13px',
                  fontWeight: 700,
                  cursor: 'pointer',
                  boxShadow: '0 4px 14px rgba(15, 23, 42, 0.2)',
                }}
              >
                <Plus size={15} /> Create First Table
              </button>
            </div>
          )}

          {/* MOVABLE TABLE CARDS */}
          {filteredTables.map((table) => {
            const pos = positions[table.name] || { x: 100, y: 180 };
            const isDragging = draggingTable === table.name;

            return (
              <div
                key={table.name}
                onContextMenu={(e) => {
                  e.preventDefault();
                  e.stopPropagation();
                  handleOpenInsertModal(table);
                }}
                onPointerDown={(e) => {
                  if (e.button === 2) {
                    e.stopPropagation(); // prevent right-click canvas panning when clicking directly on a card
                  }
                }}
                style={{
                  position: 'absolute',
                  left: `${pos.x}px`,
                  top: `${pos.y}px`,
                  width: '290px',
                  zIndex: isDragging ? 50 : 5,
                  background: '#ffffff',
                  border: isDragging
                    ? '2px solid #0f172a'
                    : '1.5px solid #6366f1',
                  borderRadius: '20px',
                  boxShadow: isDragging
                    ? '0 24px 48px rgba(15, 23, 42, 0.2)'
                    : '0 10px 25px rgba(0, 0, 0, 0.05)',
                  cursor: isDragging ? 'grabbing' : 'default',
                  transition: isDragging ? 'none' : 'box-shadow 0.2s, border-color 0.2s',
                  display: 'flex',
                  flexDirection: 'column',
                  overflow: 'hidden',
                }}
              >
                {/* Table Card Header with Drag Handle */}
                <div
                  onPointerDown={(e) => handleCardPointerDown(e, table.name)}
                  style={{
                    padding: '12px 14px',
                    background: 'linear-gradient(135deg, rgba(99, 102, 241, 0.08), rgba(255, 255, 255, 0.9))',
                    borderBottom: '1px solid #f1f5f9',
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'space-between',
                    cursor: 'grab',
                  }}
                >
                  <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
                    <div
                      title="Left-click & drag to move card"
                      style={{ color: '#94a3b8', display: 'flex', alignItems: 'center' }}
                    >
                      <GripVertical size={16} />
                    </div>
                    <div
                      style={{
                        width: '24px',
                        height: '24px',
                        borderRadius: '7px',
                        background: '#4f46e5',
                        display: 'flex',
                        alignItems: 'center',
                        justifyContent: 'center',
                        color: '#ffffff',
                      }}
                    >
                      <TableIcon size={13} />
                    </div>
                    <div>
                      <div
                        style={{
                          fontSize: '13.5px',
                          fontWeight: 700,
                          fontFamily: "'JetBrains Mono', monospace",
                          color: '#0f172a',
                        }}
                      >
                        {table.name}
                      </div>
                      <div style={{ display: 'flex', alignItems: 'center', gap: '4px' }}>
                        <span
                          style={{
                            fontSize: '9.5px',
                            fontWeight: 700,
                            color: '#4f46e5',
                            background: '#e0e7ff',
                            padding: '1px 6px',
                            borderRadius: '4px',
                          }}
                        >
                          tables Synced
                        </span>
                      </div>
                    </div>
                  </div>

                  {/* Actions (INSERT, ALTER & Drop) */}
                  <div
                    onPointerDown={(e) => e.stopPropagation()}
                    style={{ display: 'flex', alignItems: 'center', gap: '4px', cursor: 'default' }}
                  >
                    <button
                      type="button"
                      onPointerDown={(e) => e.stopPropagation()}
                      onClick={(e) => {
                        e.stopPropagation();
                        handleOpenInsertModal(table);
                      }}
                      title="Sağ tık ile veya buraya basarak INSERT INTO yapın"
                      style={{
                        background: 'rgba(16, 185, 129, 0.1)',
                        border: '1px solid rgba(16, 185, 129, 0.3)',
                        cursor: 'pointer',
                        padding: '3px 7px',
                        borderRadius: '6px',
                        color: '#059669',
                        display: 'flex',
                        alignItems: 'center',
                        gap: '3px',
                        fontSize: '11px',
                        fontWeight: 700,
                        transition: 'background 0.15s',
                      }}
                      onMouseEnter={(e) => (e.currentTarget.style.background = 'rgba(16, 185, 129, 0.2)')}
                      onMouseLeave={(e) => (e.currentTarget.style.background = 'rgba(16, 185, 129, 0.1)')}
                    >
                      <Plus size={12} />
                      <span>INSERT</span>
                    </button>

                    <button
                      type="button"
                      onPointerDown={(e) => e.stopPropagation()}
                      onClick={(e) => {
                        e.stopPropagation();
                        setAlterTableTarget(table);
                        setAlterTab('ADD');
                        setAlterCommentVal(table.comment);
                      }}
                      title="ALTER Table Schema (Add/Drop Column, Options)"
                      style={{
                        background: 'transparent',
                        border: 'none',
                        cursor: 'pointer',
                        padding: '4px 6px',
                        borderRadius: '6px',
                        color: '#475569',
                        display: 'flex',
                        alignItems: 'center',
                        gap: '3px',
                        fontSize: '11px',
                        fontWeight: 700,
                        transition: 'background 0.15s',
                      }}
                      onMouseEnter={(e) => (e.currentTarget.style.background = 'rgba(0,0,0,0.06)')}
                      onMouseLeave={(e) => (e.currentTarget.style.background = 'transparent')}
                    >
                      <Sliders size={13} />
                      <span>ALTER</span>
                    </button>

                    <button
                      type="button"
                      onPointerDown={(e) => e.stopPropagation()}
                      onClick={(e) => {
                        e.stopPropagation();
                        setDropTableTarget(table);
                        setDropConfirmInput('');
                      }}
                      title="Drop Table"
                      style={{
                        background: 'transparent',
                        border: 'none',
                        cursor: 'pointer',
                        padding: '4px',
                        borderRadius: '6px',
                        color: '#94a3b8',
                        display: 'flex',
                        transition: 'color 0.15s',
                      }}
                      onMouseEnter={(e) => (e.currentTarget.style.color = '#ef4444')}
                      onMouseLeave={(e) => (e.currentTarget.style.color = '#94a3b8')}
                    >
                      <Trash2 size={13} />
                    </button>
                  </div>
                </div>

                {/* Columns List */}
                <div
                  style={{
                    padding: '8px 12px',
                    display: 'flex',
                    flexDirection: 'column',
                    gap: '4px',
                    maxHeight: '260px',
                    overflowY: 'auto',
                  }}
                >
                  {table.columns.map((col) => (
                    <div
                      key={col.name}
                      style={{
                        display: 'flex',
                        alignItems: 'center',
                        justifyContent: 'space-between',
                        padding: '4px 6px',
                        borderRadius: '6px',
                        fontSize: '12px',
                        background: col.isPartitionKey
                          ? 'rgba(251, 191, 36, 0.08)'
                          : col.isClusteringKey
                          ? 'rgba(168, 85, 247, 0.08)'
                          : 'transparent',
                      }}
                    >
                      <div style={{ display: 'flex', alignItems: 'center', gap: '6px' }}>
                        {col.isPartitionKey ? (
                          <span
                            title="Partition Key (Token Ring)"
                            style={{
                              fontSize: '9px',
                              fontWeight: 800,
                              background: '#fef3c7',
                              color: '#b45309',
                              padding: '1px 4px',
                              borderRadius: '4px',
                              display: 'flex',
                              alignItems: 'center',
                              gap: '2px',
                            }}
                          >
                            <Key size={10} /> PK
                          </span>
                        ) : col.isClusteringKey ? (
                          <span
                            title="Clustering Key (On-disk sort)"
                            style={{
                              fontSize: '9px',
                              fontWeight: 800,
                              background: '#f3e8ff',
                              color: '#7e22ce',
                              padding: '1px 4px',
                              borderRadius: '4px',
                              display: 'flex',
                              alignItems: 'center',
                              gap: '2px',
                            }}
                          >
                            <KeyRound size={10} /> CK
                          </span>
                        ) : (
                          <span
                            style={{
                              width: '5px',
                              height: '5px',
                              borderRadius: '50%',
                              background: '#cbd5e1',
                              display: 'inline-block',
                            }}
                          />
                        )}
                        <span
                          style={{
                            fontFamily: "'JetBrains Mono', monospace",
                            fontWeight: col.isPrimaryKey ? 700 : 500,
                            color: col.isPrimaryKey ? '#0f172a' : '#334155',
                          }}
                        >
                          {col.name}
                        </span>
                      </div>

                      <div style={{ display: 'flex', alignItems: 'center', gap: '4px' }}>
                        <span
                          style={{
                            fontSize: '10px',
                            fontWeight: 700,
                            color: '#64748b',
                            background: '#f1f5f9',
                            padding: '1px 6px',
                            borderRadius: '4px',
                          }}
                        >
                          {col.type}
                        </span>
                      </div>
                    </div>
                  ))}
                </div>

                {/* Card Footer */}
                <div
                  style={{
                    padding: '8px 12px',
                    borderTop: '1px solid #f1f5f9',
                    background: '#fcfcfd',
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'space-between',
                    fontSize: '10.5px',
                    color: '#94a3b8',
                  }}
                >
                  <button
                    type="button"
                    onPointerDown={(e) => e.stopPropagation()}
                    onClick={(e) => {
                      e.stopPropagation();
                      handleOpenInsertModal(table);
                    }}
                    title="Bu tabloya INSERT INTO yapmak için tıklayın veya sağ tıklayın"
                    style={{
                      background: 'transparent',
                      border: 'none',
                      cursor: 'pointer',
                      display: 'flex',
                      alignItems: 'center',
                      gap: '4px',
                      color: '#059669',
                      fontWeight: 700,
                      padding: 0,
                    }}
                  >
                    <Plus size={11} />
                    <span>Sağ Tık: INSERT INTO</span>
                  </button>
                  <span>
                    {table.columns.length} cols •{' '}
                    {table.columns.filter((c) => c.isPartitionKey).length} PK
                  </span>
                </div>
              </div>
            );
          })}
        </div>
      </div>

      {/* INSERT INTO MODAL */}
      {insertTableTarget && (
        <div
          style={{
            position: 'fixed',
            inset: 0,
            zIndex: 1000,
            background: 'rgba(15, 23, 42, 0.65)',
            backdropFilter: 'blur(8px)',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
            padding: '20px',
          }}
        >
          <div
            style={{
              width: '100%',
              maxWidth: '720px',
              background: '#ffffff',
              borderRadius: '28px',
              boxShadow: '0 25px 60px rgba(0, 0, 0, 0.25)',
              border: '1.5px solid rgba(255, 255, 255, 0.9)',
              overflow: 'hidden',
              display: 'flex',
              flexDirection: 'column',
              maxHeight: '92vh',
            }}
          >
            {/* Modal Header */}
            <div
              style={{
                padding: '20px 28px',
                borderBottom: '1px solid #f1f5f9',
                display: 'flex',
                alignItems: 'center',
                justifyContent: 'space-between',
                background: 'linear-gradient(135deg, rgba(16, 185, 129, 0.08), #ffffff)',
              }}
            >
              <div style={{ display: 'flex', alignItems: 'center', gap: '12px' }}>
                <div
                  style={{
                    width: '38px',
                    height: '38px',
                    borderRadius: '12px',
                    background: '#059669',
                    color: '#ffffff',
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'center',
                    boxShadow: '0 6px 14px rgba(5, 150, 105, 0.25)',
                  }}
                >
                  <Plus size={20} />
                </div>
                <div>
                  <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
                    <h3 style={{ fontSize: '18px', fontWeight: 800, margin: 0, color: '#0f172a' }}>
                      INSERT INTO
                    </h3>
                    <span
                      style={{
                        fontFamily: "'JetBrains Mono', monospace",
                        fontSize: '14px',
                        fontWeight: 700,
                        color: '#059669',
                        background: '#d1fae5',
                        padding: '2px 8px',
                        borderRadius: '6px',
                      }}
                    >
                      anteiku.{insertTableTarget.name}
                    </span>
                  </div>
                  <p style={{ fontSize: '12px', color: '#64748b', margin: '2px 0 0 0' }}>
                    ScyllaDB tablosuna yeni kayıt ekleyin. UUID ve zaman damgalarını otomatik oluşturabilirsiniz.
                  </p>
                </div>
              </div>

              <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
                <button
                  type="button"
                  onClick={handleGenerateAllFields}
                  title="Tüm alanları varsayılan / otomatik değerlerle doldur"
                  style={{
                    display: 'flex',
                    alignItems: 'center',
                    gap: '5px',
                    padding: '6px 12px',
                    borderRadius: '8px',
                    background: '#f0fdf4',
                    border: '1px solid #bbf7d0',
                    color: '#166534',
                    fontSize: '11.5px',
                    fontWeight: 700,
                    cursor: 'pointer',
                    transition: 'all 0.15s',
                  }}
                  onMouseEnter={(e) => (e.currentTarget.style.background = '#dcfce7')}
                  onMouseLeave={(e) => (e.currentTarget.style.background = '#f0fdf4')}
                >
                  <Sparkles size={13} color="#16a34a" />
                  <span>Otomatik Doldur</span>
                </button>

                <button
                  onClick={() => setInsertTableTarget(null)}
                  style={{
                    background: 'transparent',
                    border: 'none',
                    cursor: 'pointer',
                    padding: '6px',
                    color: '#64748b',
                    borderRadius: '8px',
                  }}
                >
                  <X size={18} />
                </button>
              </div>
            </div>

            {/* Modal Body / Column Inputs */}
            <form
              onSubmit={handleInsertSubmit}
              style={{
                display: 'flex',
                flexDirection: 'column',
                flex: 1,
                overflowY: 'auto',
                padding: '22px 28px',
                gap: '18px',
              }}
            >
              {insertError && (
                <div
                  style={{
                    padding: '12px 16px',
                    borderRadius: '12px',
                    background: '#fef2f2',
                    border: '1px solid #fecaca',
                    color: '#b91c1c',
                    fontSize: '12.5px',
                    display: 'flex',
                    alignItems: 'center',
                    gap: '8px',
                  }}
                >
                  <AlertTriangle size={16} />
                  <span>{insertError}</span>
                </div>
              )}

              <div style={{ display: 'flex', flexDirection: 'column', gap: '12px' }}>
                <div
                  style={{
                    fontSize: '11.5px',
                    fontWeight: 700,
                    textTransform: 'uppercase',
                    letterSpacing: '0.6px',
                    color: '#94a3b8',
                    display: 'flex',
                    justifyContent: 'space-between',
                  }}
                >
                  <span>Sütun Değerleri ({insertTableTarget.columns.length})</span>
                  <span>CQL Türü & Otomatik Üreticiler</span>
                </div>

                <div
                  style={{
                    display: 'flex',
                    flexDirection: 'column',
                    gap: '10px',
                    maxHeight: '320px',
                    overflowY: 'auto',
                    paddingRight: '4px',
                  }}
                >
                  {insertTableTarget.columns.map((col) => {
                    const colTypeUpper = col.type.toUpperCase();
                    const isUuid = colTypeUpper === 'UUID' || colTypeUpper === 'TIMEUUID';
                    const isTimestamp = colTypeUpper === 'TIMESTAMP';
                    const isDate = colTypeUpper === 'DATE';
                    const isBoolean = colTypeUpper === 'BOOLEAN';
                    const isNumber =
                      colTypeUpper === 'INT' ||
                      colTypeUpper === 'BIGINT' ||
                      colTypeUpper === 'SMALLINT' ||
                      colTypeUpper === 'TINYINT' ||
                      colTypeUpper === 'FLOAT' ||
                      colTypeUpper === 'DOUBLE' ||
                      colTypeUpper === 'DECIMAL';

                    return (
                      <div
                        key={col.name}
                        style={{
                          padding: '10px 14px',
                          borderRadius: '14px',
                          background: '#f8fafc',
                          border: '1px solid #e2e8f0',
                          display: 'flex',
                          flexDirection: 'column',
                          gap: '8px',
                        }}
                      >
                        <div
                          style={{
                            display: 'flex',
                            alignItems: 'center',
                            justifyContent: 'space-between',
                          }}
                        >
                          <div style={{ display: 'flex', alignItems: 'center', gap: '6px' }}>
                            {col.isPartitionKey ? (
                              <span
                                style={{
                                  fontSize: '9px',
                                  fontWeight: 800,
                                  background: '#fef3c7',
                                  color: '#b45309',
                                  padding: '1px 5px',
                                  borderRadius: '4px',
                                  display: 'flex',
                                  alignItems: 'center',
                                  gap: '2px',
                                }}
                              >
                                <Key size={10} /> PK
                              </span>
                            ) : col.isClusteringKey ? (
                              <span
                                style={{
                                  fontSize: '9px',
                                  fontWeight: 800,
                                  background: '#f3e8ff',
                                  color: '#7e22ce',
                                  padding: '1px 5px',
                                  borderRadius: '4px',
                                  display: 'flex',
                                  alignItems: 'center',
                                  gap: '2px',
                                }}
                              >
                                <KeyRound size={10} /> CK
                              </span>
                            ) : null}

                            <span
                              style={{
                                fontFamily: "'JetBrains Mono', monospace",
                                fontSize: '13px',
                                fontWeight: 700,
                                color: '#0f172a',
                              }}
                            >
                              {col.name}
                            </span>
                            {col.isPrimaryKey && (
                              <span style={{ fontSize: '10px', color: '#ef4444', fontWeight: 700 }}>*</span>
                            )}
                          </div>

                          <div style={{ display: 'flex', alignItems: 'center', gap: '6px' }}>
                            <span
                              style={{
                                fontSize: '10px',
                                fontWeight: 700,
                                color: '#475569',
                                background: '#e2e8f0',
                                padding: '1px 6px',
                                borderRadius: '4px',
                                fontFamily: 'monospace',
                              }}
                            >
                              {col.type}
                            </span>

                            {/* Auto Generator Buttons per Type */}
                            {isUuid && (
                              <button
                                type="button"
                                onClick={() => handleGenerateField(col.name, col.type)}
                                title="Yeni rastgele UUID v4 üret"
                                style={{
                                  display: 'flex',
                                  alignItems: 'center',
                                  gap: '4px',
                                  padding: '2px 8px',
                                  borderRadius: '6px',
                                  background: '#e0e7ff',
                                  color: '#4338ca',
                                  border: '1px solid #c7d2fe',
                                  fontSize: '10.5px',
                                  fontWeight: 700,
                                  cursor: 'pointer',
                                }}
                              >
                                <Sparkles size={11} /> Auto UUID
                              </button>
                            )}

                            {isTimestamp && (
                              <button
                                type="button"
                                onClick={() => handleGenerateField(col.name, col.type)}
                                title="Şimdiki ISO zaman damgasını ata"
                                style={{
                                  display: 'flex',
                                  alignItems: 'center',
                                  gap: '4px',
                                  padding: '2px 8px',
                                  borderRadius: '6px',
                                  background: '#dbeafe',
                                  color: '#1d4ed8',
                                  border: '1px solid #bfdbfe',
                                  fontSize: '10.5px',
                                  fontWeight: 700,
                                  cursor: 'pointer',
                                }}
                              >
                                <Clock size={11} /> Now (Şimdi)
                              </button>
                            )}

                            {isDate && (
                              <button
                                type="button"
                                onClick={() => handleGenerateField(col.name, col.type)}
                                title="Bugünün tarihini ata"
                                style={{
                                  display: 'flex',
                                  alignItems: 'center',
                                  gap: '4px',
                                  padding: '2px 8px',
                                  borderRadius: '6px',
                                  background: '#ecfdf5',
                                  color: '#047857',
                                  border: '1px solid #a7f3d0',
                                  fontSize: '10.5px',
                                  fontWeight: 700,
                                  cursor: 'pointer',
                                }}
                              >
                                <Calendar size={11} /> Today (Bugün)
                              </button>
                            )}

                            {isNumber && (
                              <button
                                type="button"
                                onClick={() => handleGenerateField(col.name, col.type)}
                                title="Rastgele sayı ata"
                                style={{
                                  display: 'flex',
                                  alignItems: 'center',
                                  gap: '4px',
                                  padding: '2px 8px',
                                  borderRadius: '6px',
                                  background: '#fef3c7',
                                  color: '#b45309',
                                  border: '1px solid #fde68a',
                                  fontSize: '10.5px',
                                  fontWeight: 700,
                                  cursor: 'pointer',
                                }}
                              >
                                <Shuffle size={11} /> Random
                              </button>
                            )}

                            {!isUuid && !isTimestamp && !isDate && !isNumber && !isBoolean && (
                              <button
                                type="button"
                                onClick={() => handleGenerateField(col.name, col.type)}
                                title="Örnek metin oluştur"
                                style={{
                                  display: 'flex',
                                  alignItems: 'center',
                                  gap: '4px',
                                  padding: '2px 8px',
                                  borderRadius: '6px',
                                  background: '#f1f5f9',
                                  color: '#475569',
                                  border: '1px solid #cbd5e1',
                                  fontSize: '10.5px',
                                  fontWeight: 700,
                                  cursor: 'pointer',
                                }}
                              >
                                <Shuffle size={11} /> Örnek
                              </button>
                            )}
                          </div>
                        </div>

                        {/* Input Control */}
                        {isBoolean ? (
                          <select
                            value={insertFormData[col.name] ?? 'true'}
                            onChange={(e) =>
                              setInsertFormData((prev) => ({
                                ...prev,
                                [col.name]: e.target.value,
                              }))
                            }
                            style={{
                              width: '100%',
                              padding: '8px 12px',
                              borderRadius: '8px',
                              border: '1px solid #cbd5e1',
                              fontSize: '13px',
                              fontFamily: "'JetBrains Mono', monospace",
                              outline: 'none',
                              background: '#ffffff',
                            }}
                          >
                            <option value="true">true</option>
                            <option value="false">false</option>
                          </select>
                        ) : (
                          <input
                            type="text"
                            value={insertFormData[col.name] ?? ''}
                            onChange={(e) =>
                              setInsertFormData((prev) => ({
                                ...prev,
                                [col.name]: e.target.value,
                              }))
                            }
                            placeholder={
                              isUuid
                                ? 'e.g. 550e8400-e29b-41d4-a716-446655440000'
                                : isTimestamp
                                ? 'e.g. 2026-10-14T22:30:00.000Z'
                                : `Enter ${col.name} (${col.type})`
                            }
                            style={{
                              width: '100%',
                              padding: '8px 12px',
                              borderRadius: '8px',
                              border: '1px solid #cbd5e1',
                              fontSize: '13px',
                              fontFamily: "'JetBrains Mono', monospace",
                              outline: 'none',
                              background: '#ffffff',
                              color: '#0f172a',
                            }}
                          />
                        )}
                      </div>
                    );
                  })}
                </div>
              </div>

              {/* Live Generated CQL Preview */}
              <div style={{ display: 'flex', flexDirection: 'column', gap: '6px' }}>
                <div
                  style={{
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'space-between',
                  }}
                >
                  <div
                    style={{
                      fontSize: '11px',
                      fontWeight: 700,
                      textTransform: 'uppercase',
                      letterSpacing: '0.6px',
                      color: '#64748b',
                      display: 'flex',
                      alignItems: 'center',
                      gap: '5px',
                    }}
                  >
                    <Code2 size={13} /> Canlı ScyllaDB CQL Önizleme
                  </div>
                  <button
                    type="button"
                    onClick={() => {
                      navigator.clipboard.writeText(generatedInsertCql);
                      setCqlCopied(true);
                      setTimeout(() => setCqlCopied(false), 2000);
                    }}
                    style={{
                      display: 'flex',
                      alignItems: 'center',
                      gap: '4px',
                      background: 'transparent',
                      border: 'none',
                      color: cqlCopied ? '#059669' : '#64748b',
                      fontSize: '11px',
                      fontWeight: 600,
                      cursor: 'pointer',
                    }}
                  >
                    {cqlCopied ? <Check size={12} /> : <Copy size={12} />}
                    {cqlCopied ? 'Kopyalandı!' : 'Kopyala'}
                  </button>
                </div>
                <pre
                  style={{
                    margin: 0,
                    padding: '12px 16px',
                    background: '#0f172a',
                    color: '#38bdf8',
                    borderRadius: '12px',
                    fontSize: '12px',
                    fontFamily: "'JetBrains Mono', monospace",
                    whiteSpace: 'pre-wrap',
                    wordBreak: 'break-all',
                    lineHeight: '1.5',
                  }}
                >
                  {generatedInsertCql}
                </pre>
              </div>

              {/* Modal Actions */}
              <div
                style={{
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'flex-end',
                  gap: '12px',
                  paddingTop: '8px',
                  borderTop: '1px solid #f1f5f9',
                }}
              >
                <button
                  type="button"
                  onClick={() => setInsertTableTarget(null)}
                  style={{
                    padding: '10px 18px',
                    borderRadius: '12px',
                    background: '#f1f5f9',
                    border: 'none',
                    color: '#475569',
                    fontSize: '13px',
                    fontWeight: 700,
                    cursor: 'pointer',
                  }}
                >
                  İptal
                </button>
                <button
                  type="submit"
                  disabled={submittingInsert}
                  style={{
                    padding: '10px 24px',
                    borderRadius: '12px',
                    background: '#059669',
                    border: 'none',
                    color: '#ffffff',
                    fontSize: '13px',
                    fontWeight: 700,
                    cursor: submittingInsert ? 'not-allowed' : 'pointer',
                    display: 'flex',
                    alignItems: 'center',
                    gap: '8px',
                    boxShadow: '0 4px 14px rgba(5, 150, 105, 0.3)',
                  }}
                >
                  {submittingInsert ? (
                    <>
                      <RefreshCw size={14} className="spin-anim" /> Satır Ekleniyor...
                    </>
                  ) : (
                    <>
                      <Plus size={15} /> Satırı Ekle (INSERT INTO)
                    </>
                  )}
                </button>
              </div>
            </form>
          </div>
        </div>
      )}

      {/* CREATE TABLE MODAL */}
      {isCreateModalOpen && (
        <div
          style={{
            position: 'fixed',
            inset: 0,
            zIndex: 1000,
            background: 'rgba(15, 23, 42, 0.65)',
            backdropFilter: 'blur(8px)',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
            padding: '20px',
          }}
        >
          <div
            style={{
              width: '100%',
              maxWidth: '680px',
              background: '#ffffff',
              borderRadius: '28px',
              boxShadow: '0 25px 60px rgba(0, 0, 0, 0.25)',
              border: '1.5px solid rgba(255, 255, 255, 0.9)',
              overflow: 'hidden',
              display: 'flex',
              flexDirection: 'column',
              maxHeight: '90vh',
            }}
          >
            {/* Modal Header */}
            <div
              style={{
                padding: '20px 28px',
                borderBottom: '1px solid #f1f5f9',
                display: 'flex',
                alignItems: 'center',
                justifyContent: 'space-between',
              }}
            >
              <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
                <div
                  style={{
                    width: '32px',
                    height: '32px',
                    borderRadius: '10px',
                    background: '#0f172a',
                    color: '#ffffff',
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'center',
                  }}
                >
                  <Plus size={18} />
                </div>
                <div>
                  <h3 style={{ fontSize: '17px', fontWeight: 800, margin: 0, color: '#0f172a' }}>
                    Create New Table
                  </h3>
                  <p style={{ fontSize: '12px', color: '#64748b', margin: 0 }}>
                    Stored in keyspace <code style={{ color: '#0f172a' }}>anteiku</code> & registered in{' '}
                    <code style={{ color: '#4f46e5' }}>tables</code> table.
                  </p>
                </div>
              </div>
              <button
                onClick={() => setIsCreateModalOpen(false)}
                style={{
                  background: 'transparent',
                  border: 'none',
                  cursor: 'pointer',
                  padding: '6px',
                  borderRadius: '50%',
                  color: '#64748b',
                }}
              >
                <X size={18} />
              </button>
            </div>

            {/* Modal Body */}
            <form
              onSubmit={handleCreateTable}
              style={{
                padding: '24px 28px',
                display: 'flex',
                flexDirection: 'column',
                gap: '18px',
                overflowY: 'auto',
              }}
            >
              {/* Table Name & Comment */}
              <div style={{ display: 'grid', gridTemplateColumns: '1fr 1fr', gap: '14px' }}>
                <div>
                  <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                    Table Name *
                  </label>
                  <input
                    type="text"
                    required
                    placeholder="e.g. player_inventory"
                    value={newTableName}
                    onChange={(e) => setNewTableName(e.target.value.toLowerCase().replace(/[^a-z0-9_]/g, ''))}
                    style={{
                      width: '100%',
                      padding: '10px 14px',
                      borderRadius: '12px',
                      border: '1.5px solid #cbd5e1',
                      fontSize: '13.5px',
                      fontFamily: "'JetBrains Mono', monospace",
                      outline: 'none',
                    }}
                  />
                </div>
                <div>
                  <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                    Comment (Optional)
                  </label>
                  <input
                    type="text"
                    placeholder="e.g. Runtime inventory store"
                    value={newTableComment}
                    onChange={(e) => setNewTableComment(e.target.value)}
                    style={{
                      width: '100%',
                      padding: '10px 14px',
                      borderRadius: '12px',
                      border: '1.5px solid #cbd5e1',
                      fontSize: '13.5px',
                      outline: 'none',
                    }}
                  />
                </div>
              </div>

              {/* Column Builder */}
              <div>
                <div style={{ display: 'flex', alignItems: 'center', justifyContent: 'space-between', marginBottom: '10px' }}>
                  <label style={{ fontSize: '12.5px', fontWeight: 700, color: '#0f172a' }}>
                    Column Definitions
                  </label>
                  <button
                    type="button"
                    onClick={() =>
                      setNewColumns((cols) => [
                        ...cols,
                        { name: '', type: 'TEXT', isPartitionKey: false, isClusteringKey: false },
                      ])
                    }
                    style={{
                      display: 'flex',
                      alignItems: 'center',
                      gap: '4px',
                      padding: '4px 10px',
                      borderRadius: '8px',
                      background: '#f1f5f9',
                      border: 'none',
                      fontSize: '12px',
                      fontWeight: 700,
                      color: '#0f172a',
                      cursor: 'pointer',
                    }}
                  >
                    <Plus size={14} /> Add Column
                  </button>
                </div>

                <div style={{ display: 'flex', flexDirection: 'column', gap: '8px' }}>
                  {newColumns.map((col, idx) => (
                    <div
                      key={idx}
                      style={{
                        display: 'grid',
                        gridTemplateColumns: '2fr 1.5fr auto auto 36px',
                        gap: '10px',
                        alignItems: 'center',
                        background: '#f8fafc',
                        padding: '8px 12px',
                        borderRadius: '12px',
                        border: '1px solid #e2e8f0',
                      }}
                    >
                      <input
                        type="text"
                        required
                        placeholder="Column name"
                        value={col.name}
                        onChange={(e) => {
                          const val = e.target.value.toLowerCase().replace(/[^a-z0-9_]/g, '');
                          setNewColumns((cols) =>
                            cols.map((c, i) => (i === idx ? { ...c, name: val } : c))
                          );
                        }}
                        style={{
                          padding: '7px 10px',
                          borderRadius: '8px',
                          border: '1px solid #cbd5e1',
                          fontSize: '12.5px',
                          fontFamily: "'JetBrains Mono', monospace",
                          outline: 'none',
                        }}
                      />

                      <select
                        value={col.type}
                        onChange={(e) => {
                          const val = e.target.value;
                          setNewColumns((cols) =>
                            cols.map((c, i) => (i === idx ? { ...c, type: val } : c))
                          );
                        }}
                        style={{
                          padding: '7px 10px',
                          borderRadius: '8px',
                          border: '1px solid #cbd5e1',
                          fontSize: '12px',
                          fontWeight: 600,
                          background: '#ffffff',
                          outline: 'none',
                        }}
                      >
                        {CQL_TYPES.map((t) => (
                          <option key={t} value={t}>
                            {t}
                          </option>
                        ))}
                      </select>

                      <label
                        style={{
                          display: 'flex',
                          alignItems: 'center',
                          gap: '4px',
                          fontSize: '11px',
                          fontWeight: 700,
                          color: '#b45309',
                          cursor: 'pointer',
                        }}
                      >
                        <input
                          type="checkbox"
                          checked={col.isPartitionKey}
                          onChange={(e) => {
                            const val = e.target.checked;
                            setNewColumns((cols) =>
                              cols.map((c, i) =>
                                i === idx
                                  ? { ...c, isPartitionKey: val, isClusteringKey: val ? false : c.isClusteringKey }
                                  : c
                              )
                            );
                          }}
                        />
                        PK
                      </label>

                      <label
                        style={{
                          display: 'flex',
                          alignItems: 'center',
                          gap: '4px',
                          fontSize: '11px',
                          fontWeight: 700,
                          color: '#7e22ce',
                          cursor: 'pointer',
                        }}
                      >
                        <input
                          type="checkbox"
                          checked={col.isClusteringKey}
                          onChange={(e) => {
                            const val = e.target.checked;
                            setNewColumns((cols) =>
                              cols.map((c, i) =>
                                i === idx
                                  ? { ...c, isClusteringKey: val, isPartitionKey: val ? false : c.isPartitionKey }
                                  : c
                              )
                            );
                          }}
                        />
                        CK
                      </label>

                      <button
                        type="button"
                        disabled={newColumns.length <= 1}
                        onClick={() => setNewColumns((cols) => cols.filter((_, i) => i !== idx))}
                        style={{
                          background: 'transparent',
                          border: 'none',
                          color: newColumns.length <= 1 ? '#cbd5e1' : '#ef4444',
                          cursor: newColumns.length <= 1 ? 'not-allowed' : 'pointer',
                          padding: '4px',
                        }}
                      >
                        <Trash2 size={15} />
                      </button>
                    </div>
                  ))}
                </div>
              </div>

              {/* Live CQL Statement Preview */}
              <div>
                <label style={{ fontSize: '12px', fontWeight: 700, color: '#64748b', display: 'flex', alignItems: 'center', gap: '6px', marginBottom: '6px' }}>
                  <Code2 size={14} /> Generated ScyllaDB CQL
                </label>
                <pre
                  style={{
                    padding: '14px',
                    borderRadius: '14px',
                    background: '#0f172a',
                    color: '#e2e8f0',
                    fontSize: '12px',
                    fontFamily: "'JetBrains Mono', monospace",
                    overflowX: 'auto',
                    margin: 0,
                    lineHeight: '1.5',
                  }}
                >
                  {generatedCreateCql}
                </pre>
              </div>

              {/* Action Buttons */}
              <div style={{ display: 'flex', justifyContent: 'flex-end', gap: '10px', marginTop: '10px' }}>
                <button
                  type="button"
                  onClick={() => setIsCreateModalOpen(false)}
                  style={{
                    padding: '10px 18px',
                    borderRadius: '12px',
                    background: '#f1f5f9',
                    border: 'none',
                    fontWeight: 600,
                    fontSize: '13px',
                    color: '#475569',
                    cursor: 'pointer',
                  }}
                >
                  Cancel
                </button>
                <button
                  type="submit"
                  disabled={submittingCreate}
                  style={{
                    padding: '10px 22px',
                    borderRadius: '12px',
                    background: '#0f172a',
                    border: 'none',
                    fontWeight: 700,
                    fontSize: '13px',
                    color: '#ffffff',
                    cursor: submittingCreate ? 'not-allowed' : 'pointer',
                    display: 'flex',
                    alignItems: 'center',
                    gap: '6px',
                  }}
                >
                  {submittingCreate ? (
                    <>
                      <RefreshCw size={14} className="spin-anim" /> Creating...
                    </>
                  ) : (
                    'Create & Register Table'
                  )}
                </button>
              </div>
            </form>
          </div>
        </div>
      )}

      {/* ALTER TABLE MODAL (Strictly compliant with ScyllaDB CQL ALTER specifications) */}
      {alterTableTarget && (
        <div
          style={{
            position: 'fixed',
            inset: 0,
            zIndex: 1000,
            background: 'rgba(15, 23, 42, 0.65)',
            backdropFilter: 'blur(8px)',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
            padding: '20px',
          }}
        >
          <div
            style={{
              width: '100%',
              maxWidth: '640px',
              background: '#ffffff',
              borderRadius: '28px',
              boxShadow: '0 25px 60px rgba(0, 0, 0, 0.25)',
              overflow: 'hidden',
              display: 'flex',
              flexDirection: 'column',
              maxHeight: '90vh',
            }}
          >
            {/* Header */}
            <div
              style={{
                padding: '20px 28px',
                borderBottom: '1px solid #f1f5f9',
                display: 'flex',
                alignItems: 'center',
                justifyContent: 'space-between',
              }}
            >
              <div>
                <h3 style={{ fontSize: '17px', fontWeight: 800, margin: 0, color: '#0f172a' }}>
                  ALTER TABLE <code style={{ color: '#4f46e5' }}>{alterTableTarget.name}</code>
                </h3>
                <p style={{ fontSize: '12px', color: '#64748b', margin: 0 }}>
                  ScyllaDB CQL ALTER schema modification
                </p>
              </div>
              <button
                onClick={() => setAlterTableTarget(null)}
                style={{
                  background: 'transparent',
                  border: 'none',
                  cursor: 'pointer',
                  padding: '6px',
                  color: '#64748b',
                }}
              >
                <X size={18} />
              </button>
            </div>

            {/* ScyllaDB Rules Alert */}
            <div
              style={{
                margin: '18px 28px 0',
                padding: '12px 16px',
                borderRadius: '12px',
                background: '#eff6ff',
                border: '1px solid #bfdbfe',
                fontSize: '11.5px',
                color: '#1e40af',
                lineHeight: '1.4',
              }}
            >
              <strong>ScyllaDB CQL ALTER Rules:</strong>
              <ul style={{ paddingLeft: '16px', marginTop: '4px' }}>
                <li>New columns can be added with valid CQL data types.</li>
                <li>Non-primary-key columns can be dropped.</li>
                <li>Primary key columns (partition & clustering keys) are immutable and cannot be dropped.</li>
              </ul>
            </div>

            {/* Tabs */}
            <div
              style={{
                display: 'flex',
                borderBottom: '1px solid #f1f5f9',
                padding: '14px 28px 0',
                gap: '8px',
              }}
            >
              {(['ADD', 'DROP', 'COMMENT', 'RAW'] as const).map((t) => (
                <button
                  key={t}
                  onClick={() => setAlterTab(t)}
                  style={{
                    padding: '8px 16px',
                    border: 'none',
                    borderBottom: alterTab === t ? '2px solid #0f172a' : '2px solid transparent',
                    background: 'transparent',
                    fontSize: '13px',
                    fontWeight: 700,
                    color: alterTab === t ? '#0f172a' : '#64748b',
                    cursor: 'pointer',
                  }}
                >
                  {t === 'ADD' && '+ Add Column'}
                  {t === 'DROP' && '- Drop Column'}
                  {t === 'COMMENT' && 'Table Comment'}
                  {t === 'RAW' && 'Raw ALTER'}
                </button>
              ))}
            </div>

            {/* Tab Body */}
            <form onSubmit={handleAlterTable} style={{ padding: '24px 28px', display: 'flex', flexDirection: 'column', gap: '16px' }}>
              {alterTab === 'ADD' && (
                <>
                  <div style={{ display: 'grid', gridTemplateColumns: '1.5fr 1fr', gap: '12px' }}>
                    <div>
                      <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                        New Column Name *
                      </label>
                      <input
                        type="text"
                        required
                        placeholder="e.g. metadata_json"
                        value={alterNewColName}
                        onChange={(e) => setAlterNewColName(e.target.value.toLowerCase().replace(/[^a-z0-9_]/g, ''))}
                        style={{
                          width: '100%',
                          padding: '10px 14px',
                          borderRadius: '12px',
                          border: '1.5px solid #cbd5e1',
                          fontSize: '13px',
                          fontFamily: "'JetBrains Mono', monospace",
                          outline: 'none',
                        }}
                      />
                    </div>
                    <div>
                      <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                        Data Type *
                      </label>
                      <select
                        value={alterNewColType}
                        onChange={(e) => setAlterNewColType(e.target.value)}
                        style={{
                          width: '100%',
                          padding: '10px 14px',
                          borderRadius: '12px',
                          border: '1.5px solid #cbd5e1',
                          fontSize: '13px',
                          outline: 'none',
                          background: '#ffffff',
                        }}
                      >
                        {CQL_TYPES.map((t) => (
                          <option key={t} value={t}>
                            {t}
                          </option>
                        ))}
                      </select>
                    </div>
                  </div>
                  <pre
                    style={{
                      padding: '12px',
                      borderRadius: '12px',
                      background: '#0f172a',
                      color: '#e2e8f0',
                      fontSize: '12px',
                      fontFamily: "'JetBrains Mono', monospace",
                    }}
                  >
                    ALTER TABLE anteiku.{alterTableTarget.name} ADD{' '}
                    {alterNewColName || 'column_name'} {alterNewColType};
                  </pre>
                </>
              )}

              {alterTab === 'DROP' && (
                <>
                  <div>
                    <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                      Select Column to Drop
                    </label>
                    <select
                      value={alterDropColName}
                      onChange={(e) => setAlterDropColName(e.target.value)}
                      style={{
                        width: '100%',
                        padding: '10px 14px',
                        borderRadius: '12px',
                        border: '1.5px solid #cbd5e1',
                        fontSize: '13px',
                        outline: 'none',
                        background: '#ffffff',
                      }}
                    >
                      <option value="">-- Choose a column to drop --</option>
                      {alterTableTarget.columns
                        .filter((c) => !c.isPrimaryKey)
                        .map((c) => (
                          <option key={c.name} value={c.name}>
                            {c.name} ({c.type})
                          </option>
                        ))}
                    </select>
                    <p style={{ fontSize: '11px', color: '#64748b', marginTop: '6px' }}>
                      Note: Primary key columns cannot be dropped in ScyllaDB.
                    </p>
                  </div>
                  {alterDropColName && (
                    <pre
                      style={{
                        padding: '12px',
                        borderRadius: '12px',
                        background: '#0f172a',
                        color: '#f87171',
                        fontSize: '12px',
                        fontFamily: "'JetBrains Mono', monospace",
                      }}
                    >
                      ALTER TABLE anteiku.{alterTableTarget.name} DROP {alterDropColName};
                    </pre>
                  )}
                </>
              )}

              {alterTab === 'COMMENT' && (
                <>
                  <div>
                    <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                      Table Comment / Description
                    </label>
                    <input
                      type="text"
                      placeholder="e.g. Master player accounts"
                      value={alterCommentVal}
                      onChange={(e) => setAlterCommentVal(e.target.value)}
                      style={{
                        width: '100%',
                        padding: '10px 14px',
                        borderRadius: '12px',
                        border: '1.5px solid #cbd5e1',
                        fontSize: '13px',
                        outline: 'none',
                      }}
                    />
                  </div>
                  <pre
                    style={{
                      padding: '12px',
                      borderRadius: '12px',
                      background: '#0f172a',
                      color: '#e2e8f0',
                      fontSize: '12px',
                      fontFamily: "'JetBrains Mono', monospace",
                    }}
                  >
                    ALTER TABLE anteiku.{alterTableTarget.name} WITH comment = '{alterCommentVal}';
                  </pre>
                </>
              )}

              {alterTab === 'RAW' && (
                <>
                  <div>
                    <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                      Raw ALTER CQL Statement
                    </label>
                    <textarea
                      rows={3}
                      placeholder={`ALTER TABLE ${alterTableTarget.name} ADD extra_col text;`}
                      value={alterRawCql}
                      onChange={(e) => setAlterRawCql(e.target.value)}
                      style={{
                        width: '100%',
                        padding: '10px 14px',
                        borderRadius: '12px',
                        border: '1.5px solid #cbd5e1',
                        fontSize: '13px',
                        fontFamily: "'JetBrains Mono', monospace",
                        outline: 'none',
                      }}
                    />
                  </div>
                </>
              )}

              <div style={{ display: 'flex', justifyContent: 'flex-end', gap: '10px', marginTop: '10px' }}>
                <button
                  type="button"
                  onClick={() => setAlterTableTarget(null)}
                  style={{
                    padding: '10px 18px',
                    borderRadius: '12px',
                    background: '#f1f5f9',
                    border: 'none',
                    fontWeight: 600,
                    fontSize: '13px',
                    color: '#475569',
                    cursor: 'pointer',
                  }}
                >
                  Cancel
                </button>
                <button
                  type="submit"
                  disabled={submittingAlter}
                  style={{
                    padding: '10px 22px',
                    borderRadius: '12px',
                    background: alterTab === 'DROP' ? '#dc2626' : '#0f172a',
                    border: 'none',
                    fontWeight: 700,
                    fontSize: '13px',
                    color: '#ffffff',
                    cursor: submittingAlter ? 'not-allowed' : 'pointer',
                    display: 'flex',
                    alignItems: 'center',
                    gap: '6px',
                  }}
                >
                  {submittingAlter ? (
                    <>
                      <RefreshCw size={14} className="spin-anim" /> Executing...
                    </>
                  ) : (
                    'Execute ALTER'
                  )}
                </button>
              </div>
            </form>
          </div>
        </div>
      )}

      {/* DROP TABLE CONFIRMATION MODAL */}
      {dropTableTarget && (
        <div
          style={{
            position: 'fixed',
            inset: 0,
            zIndex: 1000,
            background: 'rgba(15, 23, 42, 0.65)',
            backdropFilter: 'blur(8px)',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
            padding: '20px',
          }}
        >
          <div
            style={{
              width: '100%',
              maxWidth: '480px',
              background: '#ffffff',
              borderRadius: '24px',
              boxShadow: '0 25px 60px rgba(0, 0, 0, 0.25)',
              overflow: 'hidden',
              padding: '28px',
              display: 'flex',
              flexDirection: 'column',
              gap: '16px',
            }}
          >
            <div style={{ display: 'flex', alignItems: 'center', gap: '12px' }}>
              <div
                style={{
                  width: '42px',
                  height: '42px',
                  borderRadius: '12px',
                  background: '#fef2f2',
                  color: '#ef4444',
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'center',
                }}
              >
                <AlertTriangle size={22} />
              </div>
              <div>
                <h3 style={{ fontSize: '18px', fontWeight: 800, margin: 0, color: '#0f172a' }}>
                  Drop Table?
                </h3>
                <p style={{ fontSize: '12px', color: '#64748b', margin: 0 }}>
                  This will permanently delete table <code style={{ color: '#ef4444' }}>{dropTableTarget.name}</code>.
                </p>
              </div>
            </div>

            <p style={{ fontSize: '13px', color: '#475569', lineHeight: '1.5' }}>
              This will execute <code style={{ background: '#f1f5f9', padding: '2px 6px', borderRadius: '4px' }}>DROP TABLE anteiku.{dropTableTarget.name}</code> in ScyllaDB and remove it from the <code style={{ background: '#f1f5f9', padding: '2px 6px', borderRadius: '4px' }}>tables</code> table. All stored rows will be lost.
            </p>

            <div>
              <label style={{ fontSize: '12px', fontWeight: 700, color: '#334155', display: 'block', marginBottom: '6px' }}>
                Type <strong>{dropTableTarget.name}</strong> to confirm:
              </label>
              <input
                type="text"
                value={dropConfirmInput}
                onChange={(e) => setDropConfirmInput(e.target.value)}
                placeholder={dropTableTarget.name}
                style={{
                  width: '100%',
                  padding: '10px 14px',
                  borderRadius: '12px',
                  border: '1.5px solid #cbd5e1',
                  fontSize: '13.5px',
                  fontFamily: "'JetBrains Mono', monospace",
                  outline: 'none',
                }}
              />
            </div>

            <div style={{ display: 'flex', justifyContent: 'flex-end', gap: '10px', marginTop: '8px' }}>
              <button
                type="button"
                onClick={() => setDropTableTarget(null)}
                style={{
                  padding: '10px 18px',
                  borderRadius: '12px',
                  background: '#f1f5f9',
                  border: 'none',
                  fontWeight: 600,
                  fontSize: '13px',
                  color: '#475569',
                  cursor: 'pointer',
                }}
              >
                Cancel
              </button>
              <button
                type="button"
                disabled={dropConfirmInput.trim().toLowerCase() !== dropTableTarget.name.toLowerCase() || submittingDrop}
                onClick={handleDropTable}
                style={{
                  padding: '10px 22px',
                  borderRadius: '12px',
                  background: '#dc2626',
                  border: 'none',
                  fontWeight: 700,
                  fontSize: '13px',
                  color: '#ffffff',
                  cursor:
                    dropConfirmInput.trim().toLowerCase() !== dropTableTarget.name.toLowerCase() || submittingDrop
                      ? 'not-allowed'
                      : 'pointer',
                  opacity:
                    dropConfirmInput.trim().toLowerCase() !== dropTableTarget.name.toLowerCase() ? 0.6 : 1,
                  display: 'flex',
                  alignItems: 'center',
                  gap: '6px',
                }}
              >
                {submittingDrop ? (
                  <>
                    <RefreshCw size={14} className="spin-anim" /> Dropping...
                  </>
                ) : (
                  'Permanently Drop'
                )}
              </button>
            </div>
          </div>
        </div>
      )}

      {/* RAW CQL CONSOLE MODAL */}
      {isConsoleOpen && (
        <div
          style={{
            position: 'fixed',
            inset: 0,
            zIndex: 1000,
            background: 'rgba(15, 23, 42, 0.65)',
            backdropFilter: 'blur(8px)',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
            padding: '20px',
          }}
        >
          <div
            style={{
              width: '100%',
              maxWidth: '820px',
              background: '#ffffff',
              borderRadius: '28px',
              boxShadow: '0 25px 60px rgba(0, 0, 0, 0.25)',
              overflow: 'hidden',
              display: 'flex',
              flexDirection: 'column',
              maxHeight: '90vh',
            }}
          >
            {/* Header */}
            <div
              style={{
                padding: '20px 28px',
                borderBottom: '1px solid #f1f5f9',
                display: 'flex',
                alignItems: 'center',
                justifyContent: 'space-between',
              }}
            >
              <div style={{ display: 'flex', alignItems: 'center', gap: '10px' }}>
                <div
                  style={{
                    width: '32px',
                    height: '32px',
                    borderRadius: '10px',
                    background: '#0f172a',
                    color: '#ffffff',
                    display: 'flex',
                    alignItems: 'center',
                    justifyContent: 'center',
                  }}
                >
                  <Terminal size={18} />
                </div>
                <div>
                  <h3 style={{ fontSize: '17px', fontWeight: 800, margin: 0, color: '#0f172a' }}>
                    ScyllaDB CQL Console
                  </h3>
                  <p style={{ fontSize: '12px', color: '#64748b', margin: 0 }}>
                    Execute queries or test DDL statements on keyspace <code style={{ color: '#0f172a' }}>anteiku</code>
                  </p>
                </div>
              </div>
              <button
                onClick={() => setIsConsoleOpen(false)}
                style={{
                  background: 'transparent',
                  border: 'none',
                  cursor: 'pointer',
                  padding: '6px',
                  color: '#64748b',
                }}
              >
                <X size={18} />
              </button>
            </div>

            {/* Console Input */}
            <div style={{ padding: '20px 28px', display: 'flex', flexDirection: 'column', gap: '12px' }}>
              <div style={{ display: 'flex', gap: '10px' }}>
                <textarea
                  rows={4}
                  value={consoleQuery}
                  onChange={(e) => setConsoleQuery(e.target.value)}
                  placeholder="SELECT * FROM anteiku.tables;"
                  style={{
                    flex: 1,
                    padding: '12px 14px',
                    borderRadius: '14px',
                    background: '#0f172a',
                    color: '#f8fafc',
                    fontFamily: "'JetBrains Mono', monospace",
                    fontSize: '13px',
                    outline: 'none',
                    border: 'none',
                    lineHeight: '1.5',
                  }}
                />
              </div>

              <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
                <div style={{ display: 'flex', gap: '6px' }}>
                  <button
                    type="button"
                    onClick={() => setConsoleQuery('SELECT * FROM anteiku.tables;')}
                    style={{
                      padding: '4px 8px',
                      borderRadius: '6px',
                      background: '#f1f5f9',
                      border: 'none',
                      fontSize: '11px',
                      fontWeight: 600,
                      cursor: 'pointer',
                    }}
                  >
                    SELECT tables
                  </button>
                  <button
                    type="button"
                    onClick={() => setConsoleQuery('SELECT table_name FROM system_schema.tables WHERE keyspace_name=\'anteiku\';')}
                    style={{
                      padding: '4px 8px',
                      borderRadius: '6px',
                      background: '#f1f5f9',
                      border: 'none',
                      fontSize: '11px',
                      fontWeight: 600,
                      cursor: 'pointer',
                    }}
                  >
                    system_schema.tables
                  </button>
                </div>

                <button
                  type="button"
                  disabled={consoleLoading}
                  onClick={handleExecuteConsole}
                  style={{
                    padding: '9px 20px',
                    borderRadius: '12px',
                    background: '#0f172a',
                    color: '#ffffff',
                    border: 'none',
                    fontWeight: 700,
                    fontSize: '13px',
                    cursor: consoleLoading ? 'not-allowed' : 'pointer',
                    display: 'flex',
                    alignItems: 'center',
                    gap: '6px',
                  }}
                >
                  {consoleLoading ? (
                    <>
                      <RefreshCw size={14} className="spin-anim" /> Executing...
                    </>
                  ) : (
                    <>
                      <Play size={14} fill="#ffffff" /> Run Query
                    </>
                  )}
                </button>
              </div>

              {/* Console Output */}
              {consoleError && (
                <div
                  style={{
                    padding: '12px',
                    borderRadius: '12px',
                    background: '#fef2f2',
                    border: '1px solid #fecaca',
                    color: '#dc2626',
                    fontSize: '12px',
                    fontFamily: "'JetBrains Mono', monospace",
                  }}
                >
                  {consoleError}
                </div>
              )}

              {consoleResult && (
                <div
                  style={{
                    borderRadius: '14px',
                    background: '#f8fafc',
                    border: '1px solid #e2e8f0',
                    overflow: 'hidden',
                    maxHeight: '260px',
                    display: 'flex',
                    flexDirection: 'column',
                  }}
                >
                  <div
                    style={{
                      padding: '8px 14px',
                      background: '#f1f5f9',
                      fontSize: '11.5px',
                      fontWeight: 700,
                      color: '#475569',
                      borderBottom: '1px solid #e2e8f0',
                    }}
                  >
                    {consoleResult.message}
                  </div>
                  <div style={{ overflowX: 'auto', overflowY: 'auto', flex: 1 }}>
                    {consoleResult.rows && consoleResult.rows.length > 0 ? (
                      <table
                        style={{
                          width: '100%',
                          borderCollapse: 'collapse',
                          fontSize: '12px',
                          fontFamily: "'JetBrains Mono', monospace",
                        }}
                      >
                        <thead>
                          <tr style={{ background: '#f8fafc', borderBottom: '1px solid #e2e8f0' }}>
                            {consoleResult.columns?.map((col) => (
                              <th
                                key={col}
                                style={{
                                  padding: '8px 12px',
                                  textAlign: 'left',
                                  fontWeight: 700,
                                  color: '#0f172a',
                                }}
                              >
                                {col}
                              </th>
                            ))}
                          </tr>
                        </thead>
                        <tbody>
                          {consoleResult.rows.map((row, rIdx) => (
                            <tr
                              key={rIdx}
                              style={{
                                borderBottom: '1px solid #f1f5f9',
                                background: rIdx % 2 === 0 ? '#ffffff' : '#fcfcfd',
                              }}
                            >
                              {consoleResult.columns?.map((col) => (
                                <td
                                  key={col}
                                  style={{
                                    padding: '8px 12px',
                                    color: '#334155',
                                    whiteSpace: 'nowrap',
                                  }}
                                >
                                  {typeof row[col] === 'object'
                                    ? JSON.stringify(row[col])
                                    : String(row[col] ?? 'null')}
                                </td>
                              ))}
                            </tr>
                          ))}
                        </tbody>
                      </table>
                    ) : (
                      <div style={{ padding: '24px', textAlign: 'center', color: '#94a3b8', fontSize: '13px' }}>
                        No rows returned.
                      </div>
                    )}
                  </div>
                </div>
              )}
            </div>
          </div>
        </div>
      )}
    </div>
  );
}
