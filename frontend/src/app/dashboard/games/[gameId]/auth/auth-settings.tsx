"use client";

import type { ModuleConfig, ModuleToken } from "@/lib/auth";

import { ModuleSettings } from "../module-settings";
import { TokenSettings } from "./token-settings";

type AuthSettingsProps = {
  gameId: string;
  webSdk: boolean;
  config: ModuleConfig & { token: ModuleToken };
};

// The settings of every module, and the tab that only Auth has
export function AuthSettings({ gameId, config, webSdk }: AuthSettingsProps) {
  return (
    <ModuleSettings
      gameId={gameId}
      webSdk={webSdk}
      module="auth"
      config={config}
      extra={{ label: "Tokens", panel: (onSaved) => <TokenSettings gameId={gameId} token={config.token} onSaved={onSaved} /> }}
    />
  );
}
