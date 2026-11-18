-- Made by Kumi from a graph, change the graph instead: this code is written again on every save

ansekai.rpc("profile", function(ctx, params)
  local result2, result4, result6
  result2 = ansekai.data.get(ctx.player, "kills")
  result4 = ansekai.data.get(ctx.player, "deaths")
  result6 = ansekai.data.get(ctx.player, "wins")
  do return { kills = (result2 or 0), deaths = (result4 or 0), wins = (result6 or 0) } end
end)
