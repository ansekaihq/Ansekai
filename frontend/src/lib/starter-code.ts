// What a new plugin, loop or room template opens with, the name keeps two plugins from offering the same function
export function pluginStarter(name: string) {
  return `-- Your game calls this with ansekai.plugins.call("${name}", { ... })
ansekai.rpc("${name}", function(ctx, params)
  ansekai.log("called by", ctx.player)

  return { ok = true }
end)
`;
}

export const loopStarter = `-- Variables out here stay between ticks, until the loop stops
local ticks = 0

ansekai.start(function(ctx)
  ansekai.log("started at", ctx.rate, "ticks a second")
end)

ansekai.tick(function(ctx, seconds)
  ticks += 1
end)
`;

export const roomStarter = `-- Every room runs its own copy of this, variables out here belong to one room
local scores = {}

ansekai.on("join", function(ctx, player)
  scores[player] = 0
  ansekai.room.broadcast({ joined = player })
end)

ansekai.on("message", function(ctx, player, message)
  if message.kind == "score" then
    scores[player] += 1
    ansekai.room.broadcast({ scores = scores })
  end
end)

ansekai.on("leave", function(ctx, player)
  scores[player] = nil
end)

ansekai.tick(function(ctx, seconds)
end)
`;
