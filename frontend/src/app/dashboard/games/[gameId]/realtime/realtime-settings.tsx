"use client";

import type { ModuleConfig, RealtimeSettings as Settings } from "@/lib/auth";
import { realtimeAccess } from "@/lib/modules";

import { AccessRules } from "../access-rules";
import { ModuleSettings } from "../module-settings";

type RealtimeSettingsProps = {
  gameId: string;
  webSdk: boolean;
  config: ModuleConfig & { settings: Settings };
};

// The settings of every module, and the tab that only the Realtime Database has
export function RealtimeSettings({ gameId, config, webSdk }: RealtimeSettingsProps) {
  return (
    <ModuleSettings
      gameId={gameId}
      webSdk={webSdk}
      module="realtime"
      config={config}
      extra={{
        label: "Paths",
        panel: (onSaved) => (
          <AccessRules
            gameId={gameId}
            endpoint="/api/game/realtime/rules"
            field="paths"
            options={realtimeAccess}
            fallback={config.settings.defaultAccess ?? "public"}
            rules={config.settings.paths ?? {}}
            newRule="players"
            placeholder="events/summer"
            hint="Who reaches a path from a game client. A rule covers everything under its path, the closest rule wins. Only the panel writes unless a path is shared."
            title="Rules for single paths"
            save="Save paths"
            onSaved={onSaved}
          />
        ),
      }}
    />
  );
}
