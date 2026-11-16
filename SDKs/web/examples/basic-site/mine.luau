-- The rules of Ember Mine. Paste this as a plugin in the panel and publish it.
-- gold is a Server key, so clients can read it and only this code can change it.
local prices = { torch = 10, pickaxe = 25 }

-- A new player starts with something to spend
ansekai.on("player.registered", function(ctx, event)
  ansekai.data.set(event.player, "gold", 20)
end)

-- A pickaxe digs faster, the client can't lie about having one
ansekai.rpc("dig", function(ctx)
  local pickaxes = ansekai.data.get(ctx.player, "pickaxe") or 0

  return { gold = ansekai.data.increment(ctx.player, "gold", 1 + pickaxes) }
end)

-- Two writes in one run, if one fails neither stays
ansekai.rpc("buy", function(ctx, params)
  local price = prices[params.item]

  if not price then
    ansekai.fail("unknown_item")
  end

  local gold = ansekai.data.get(ctx.player, "gold") or 0

  if gold < price then
    ansekai.fail("not_enough_gold")
  end

  ansekai.data.set(ctx.player, "gold", gold - price)
  ansekai.data.increment(ctx.player, params.item, 1)
  ansekai.log("sold", params.item)

  return { gold = gold - price }
end)

-- Every hour a new boss shows up on every screen
ansekai.every("boss", 60 * 60, function()
  local bosses = { "Ember Wyrm", "Stone Giant", "Night Hag" }

  ansekai.realtime.set("events/boss", bosses[math.floor(os.time() / 3600) % #bosses + 1])
end)
