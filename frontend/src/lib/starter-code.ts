// What a new plugin, loop or room template opens with, the name keeps two plugins from offering the same function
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

export const roomStarter = `-- Every room runs its own copy of this, variables out here belong to one room
local scores = {}

anteiku.on("join", function(ctx, player)
  scores[player] = 0
  anteiku.room.broadcast({ joined = player })
end)

anteiku.on("message", function(ctx, player, message)
  if message.kind == "score" then
    scores[player] += 1
    anteiku.room.broadcast({ scores = scores })
  end
end)

anteiku.on("leave", function(ctx, player)
  scores[player] = nil
end)

anteiku.tick(function(ctx, seconds)
end)
`;
