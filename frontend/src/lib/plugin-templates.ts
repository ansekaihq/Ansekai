// What a new plugin starts from, each one shows a part of the API
export const pluginTemplates: { id: string; label: string; text: string; source: string }[] = [
  {
    id: "empty",
    label: "Empty",
    text: "One function that a game client can call.",
    source: `-- A function that your game calls with anteiku.plugins.call("hello")
anteiku.rpc("hello", function(ctx, params)
  anteiku.log("hello from", ctx.player)

  return { message = "Hello" }
end)
`,
  },
  {
    id: "shop",
    label: "Shop",
    text: "Takes gold and gives an item. If anything fails, nothing changes.",
    source: `-- Add gold as a Server key in Player Data, then only this code can change it
local prices = { sword = 100, torch = 10 }

anteiku.rpc("buy", function(ctx, params)
  local price = prices[params.item]

  if not price then
    anteiku.fail("unknown_item")
  end

  local gold = anteiku.data.get(ctx.player, "gold") or 0

  if gold < price then
    anteiku.fail("not_enough_gold")
  end

  anteiku.data.set(ctx.player, "gold", gold - price)
  anteiku.data.increment(ctx.player, params.item, 1)

  return { gold = gold - price }
end)
`,
  },
  {
    id: "daily",
    label: "Daily reward",
    text: "Gold for new players and a reward once a day.",
    source: `local day = 24 * 60 * 60

-- Runs by itself after a player signs up
anteiku.on("player.registered", function(ctx, event)
  anteiku.data.set(event.player, "gold", 100)
end)

anteiku.rpc("claimDaily", function(ctx)
  local now = os.time()
  local last = anteiku.data.get(ctx.player, "lastDaily") or 0

  if now - last < day then
    anteiku.fail("already_claimed")
  end

  anteiku.data.set(ctx.player, "lastDaily", now)

  return { gold = anteiku.data.increment(ctx.player, "gold", 50) }
end)
`,
  },
  {
    id: "event",
    label: "Timed event",
    text: "A job that changes the Realtime Database, every client hears it.",
    source: `-- Runs every hour, listening clients hear the change at once
anteiku.every("bossRotation", 60 * 60, function()
  local bosses = { "Ember Wyrm", "Stone Giant", "Night Hag" }
  local hour = math.floor(os.time() / (60 * 60))

  anteiku.realtime.set("events/boss", bosses[hour % #bosses + 1])
end)
`,
  },
];
