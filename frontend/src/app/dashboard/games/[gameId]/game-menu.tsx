"use client";

import { SideMenu } from "@/components/ui/side-menu";
import { gameModules, moduleGroups } from "@/lib/modules";

export function GameMenu({ gameId }: { gameId: string }) {
  const root = `/dashboard/games/${gameId}`;

  return (
    <SideMenu
      label="Game"
      back={{ href: "/dashboard", label: "All games" }}
      groups={[
        {
          items: [
            { href: root, icon: "home", label: "Home", exact: true },
            { href: `${root}/sdk`, icon: "sdk", label: "SDK" },
          ],
        },
        ...moduleGroups.map((group) => ({
          label: group.label,
          items: gameModules.filter((module) => module.group === group.id).map((module) => ({ href: `${root}${module.path}`, icon: module.id, label: module.label })),
        })),
        {
          label: "Game",
          items: [
            { href: `${root}/stats`, icon: "stats", label: "Stats" },
            { href: `${root}/settings`, icon: "setup", label: "Settings" },
          ],
        },
      ]}
    />
  );
}
