"use client";

import type { ModuleConfig, ModuleToken } from "@/lib/auth";

import { ModuleSettings } from "../module-settings";
import { TokenSettings } from "./token-settings";

type AuthSettingsProps = {
  gameId: string;
  config: ModuleConfig & { token: ModuleToken };
};

// The settings of every module, and the tab that only Auth has
export function AuthSettings({ gameId, config }: AuthSettingsProps) {
  return (
    <ModuleSettings
      gameId={gameId}
      module="auth"
      config={config}
      extra={{ label: "Tokens", panel: (onSaved) => <TokenSettings gameId={gameId} token={config.token} onSaved={onSaved} /> }}
    />
  );
}
