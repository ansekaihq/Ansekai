"use client";

import type { DataSettings as Settings, ModuleConfig } from "@/lib/auth";

import { ModuleSettings } from "../module-settings";
import { DataRules } from "./data-rules";

type DataSettingsProps = {
  gameId: string;
  config: ModuleConfig & { settings: Settings };
};

// The settings of every module, and the tab that only Player Data has
export function DataSettings({ gameId, config }: DataSettingsProps) {
  return (
    <ModuleSettings
      gameId={gameId}
      module="data"
      config={config}
      extra={{ label: "Keys", panel: (onSaved) => <DataRules gameId={gameId} settings={config.settings} onSaved={onSaved} /> }}
    />
  );
}
