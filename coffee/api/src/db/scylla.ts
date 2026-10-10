import cassandra from 'cassandra-driver';
import { config } from '../config/env.js';

let defaultClient: cassandra.Client | null = null;
let keyspaceClient: cassandra.Client | null = null;

/**
 * Build options for cassandra client
 */
function buildClientOptions(keyspace?: string): cassandra.ClientOptions {
  const options: cassandra.ClientOptions = {
    contactPoints: [config.scylla.host],
    protocolOptions: {
      port: config.scylla.port,
    },
    localDataCenter: 'datacenter1', // Default datacenter fallback
    socketOptions: {
      connectTimeout: 5000,
      readTimeout: 10000,
    },
  };

  if (config.scylla.username && config.scylla.password) {
    options.authProvider = new cassandra.auth.PlainTextAuthProvider(
      config.scylla.username,
      config.scylla.password
    );
  }

  if (keyspace) {
    options.keyspace = keyspace;
  }

  return options;
}

/**
 * Get or create a ScyllaDB Client without specific keyspace (e.g. for cluster inspection / keyspace creation)
 */
export async function getRootClient(): Promise<cassandra.Client> {
  if (!defaultClient) {
    defaultClient = new cassandra.Client(buildClientOptions());
  }
  return defaultClient;
}

/**
 * Get or create a ScyllaDB Client scoped to 'anteiku' keyspace
 */
export async function getKeyspaceClient(): Promise<cassandra.Client> {
  if (!keyspaceClient) {
    keyspaceClient = new cassandra.Client(buildClientOptions(config.scylla.keyspace));
  }
  return keyspaceClient;
}

/**
 * Test connectivity to ScyllaDB
 */
export async function testScyllaConnection(): Promise<{ ok: boolean; error?: string }> {
  try {
    const client = await getRootClient();
    await client.connect();
    return { ok: true };
  } catch (err: any) {
    return {
      ok: false,
      error: err?.message || 'Failed to connect to ScyllaDB',
    };
  }
}

/**
 * Reset cached ScyllaDB clients
 */
export async function resetClients(): Promise<void> {
  if (keyspaceClient) {
    try { await keyspaceClient.shutdown(); } catch {}
    keyspaceClient = null;
  }
  if (defaultClient) {
    try { await defaultClient.shutdown(); } catch {}
    defaultClient = null;
  }
}

