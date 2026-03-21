"use client";

import type { ModuleConfig } from "@/lib/auth";

import { ModuleSettings } from "../module-settings";

// A client can't pass functions from the server, so even a module without its own tab comes through here
export function PluginSettings({ gameId, config }: { gameId: string; config: ModuleConfig }) {
  return <ModuleSettings gameId={gameId} module="plugins" config={config} />;
}
