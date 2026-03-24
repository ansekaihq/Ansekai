// What a new plugin or loop opens with, the name keeps two plugins from offering the same function
export function pluginStarter(name: string) {
  return `-- Your game calls this with anteiku.plugins.call("${name}", { ... })
anteiku.rpc("${name}", function(ctx, params)
  anteiku.log("called by", ctx.player)

  return { ok = true }
end)
`;
}

export const loopStarter = `-- Variables out here stay between ticks, until the loop stops
local ticks = 0

anteiku.start(function(ctx)
  anteiku.log("started at", ctx.rate, "ticks a second")
end)

anteiku.tick(function(ctx, seconds)
  ticks += 1
end)
`;
