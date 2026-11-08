"use client";

import type { DataSettings as Settings, ModuleConfig } from "@/lib/auth";
import { dataAccess } from "@/lib/modules";

import { AccessRules } from "../access-rules";
import { ModuleSettings } from "../module-settings";

type DataSettingsProps = {
  gameId: string;
  webSdk: boolean;
  config: ModuleConfig & { settings: Settings };
};

// The settings of every module, and the tab that only Player Data has
export function DataSettings({ gameId, config, webSdk }: DataSettingsProps) {
  return (
    <ModuleSettings
      gameId={gameId}
      webSdk={webSdk}
      module="data"
      config={config}
      extra={{
        label: "Keys",
        panel: (onSaved) => (
          <AccessRules
            gameId={gameId}
            endpoint="/api/game/data/rules"
            field="keys"
            options={dataAccess}
            fallback={config.settings.defaultAccess ?? "private"}
            rules={config.settings.keys ?? {}}
            newRule="server"
            placeholder="gold"
            hint="Who reaches a key from a game client. Keys are free, a key without a rule follows the default. The panel and server side code reach everything."
            title="Rules for single keys"
            save="Save keys"
            onSaved={onSaved}
          />
        ),
      }}
    />
  );
}
