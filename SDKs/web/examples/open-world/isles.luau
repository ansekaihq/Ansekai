-- The world of Driftwood Isles. Paste this as a room template called "isles" in the panel and publish it.
-- Every room is one copy of the isles: it knows where everyone stands, owns the shells and crystals on the ground,
-- checks every pick and keeps what a player found in Player Data, so a client can't make up treasure.

local kWorldEdge = 120          -- Nobody walks further than this from the middle
local kMaxStep = 4              -- Meters a move may jump, more is a cheat or a lost packet
local kReach = 3.5              -- How close a player must be to pick something up
local kRespawn = { shell = 20, crystal = 60 } -- Seconds until a picked item grows back
local kChatLength = 120

local players = {}  -- Player id: name, color, x, z, angle
local items = {}    -- Item id: kind, x, z, and back while it is gone
local clock = 0
local moved = false

-- The same seed puts the items in the same places in every copy of the isles
local seed = (anteiku.room.data and anteiku.room.data.seed) or 7

local function random(low, high)
  seed = (seed * 16807) % 2147483647

  return low + (high - low) * seed / 2147483647
end

-- Shells lie on the beaches, crystals sit up on the hills
for index = 1, 36 do
  local angle = random(0, math.pi * 2)
  local crystal = index % 4 == 0
  local distance = crystal and random(8, 34) or random(44, 56)

  items["i" .. index] = {
    kind = crystal and "crystal" or "shell",
    x = math.floor(math.cos(angle) * distance * 10) / 10,
    z = math.floor(math.sin(angle) * distance * 10) / 10,
  }
end

local function item_list()
  local list = {}

  for id, item in items do
    if not item.back then
      table.insert(list, { id = id, kind = item.kind, x = item.x, z = item.z })
    end
  end

  return list
end

local function player_list()
  local list = {}

  for id, player in players do
    table.insert(list, { id = id, name = player.name, color = player.color, x = player.x, z = player.z, a = player.angle })
  end

  return list
end

local function clean_name(text)
  if type(text) ~= "string" then
    return "Drifter"
  end

  text = string.sub(string.gsub(text, "[%c<>]", ""), 1, 20)

  return #text > 0 and text or "Drifter"
end

-- The client says who it is after the socket opens, the room answers with the whole world and the bag of the player
anteiku.on("message", function(ctx, player, message)
  if type(message) ~= "table" then
    return
  end

  if message.t == "hi" then
    local spot = anteiku.data.get(player, "spot")
    local color = type(message.color) == "string" and string.match(message.color, "^#%x%x%x%x%x%x$") or "#f2a65a"

    players[player] = {
      name = clean_name(message.name),
      color = color,
      -- A new player lands somewhere along the south beach, two never stand in one spot
      x = spot and spot.x or math.random(-80, 80) / 10,
      z = spot and spot.z or 44 + math.random(0, 40) / 10,
      angle = 0,
    }

    anteiku.room.send(player, {
      t = "welcome",
      you = player,
      x = players[player].x,
      z = players[player].z,
      items = item_list(),
      players = player_list(),
      bag = { shell = anteiku.data.get(player, "shell") or 0, crystal = anteiku.data.get(player, "crystal") or 0 },
    })

    anteiku.room.broadcast({ t = "joined", id = player, name = players[player].name, color = color, x = players[player].x, z = players[player].z })

    return
  end

  local me = players[player]

  if not me then
    return
  end

  if message.t == "move" and type(message.x) == "number" and type(message.z) == "number" then
    local step = math.sqrt((message.x - me.x) ^ 2 + (message.z - me.z) ^ 2)

    -- A jump too far is ignored, the client snaps back with the next state
    if step <= kMaxStep then
      me.x = math.clamp(message.x, -kWorldEdge, kWorldEdge)
      me.z = math.clamp(message.z, -kWorldEdge, kWorldEdge)
      me.angle = type(message.a) == "number" and message.a or me.angle
      moved = true
    end
  elseif message.t == "pick" and type(message.id) == "string" then
    local item = items[message.id]

    if not item or item.back then
      return
    end

    if math.sqrt((item.x - me.x) ^ 2 + (item.z - me.z) ^ 2) > kReach then
      anteiku.room.send(player, { t = "far", id = message.id })
      return
    end

    item.back = clock + kRespawn[item.kind]

    local count = anteiku.data.increment(player, item.kind, 1)

    anteiku.room.broadcast({ t = "picked", id = message.id, by = player, kind = item.kind, count = count })
  elseif message.t == "chat" and type(message.text) == "string" then
    local text = string.sub(string.gsub(message.text, "%c", " "), 1, kChatLength)

    if #text > 0 then
      anteiku.room.broadcast({ t = "chat", from = player, name = me.name, text = text })
    end
  end
end)

-- A player who leaves comes back where it stood
anteiku.on("leave", function(ctx, player)
  local me = players[player]

  if me then
    anteiku.data.set(player, "spot", { x = me.x, z = me.z })
    players[player] = nil
    anteiku.room.broadcast({ t = "left", id = player })
  end
end)

anteiku.tick(function(ctx, seconds)
  clock += seconds

  for id, item in items do
    if item.back and item.back <= clock then
      item.back = nil
      anteiku.room.broadcast({ t = "item", id = id, kind = item.kind, x = item.x, z = item.z })
    end
  end

  -- Positions go out only when someone moved, a quiet world sends nothing
  if moved then
    moved = false

    local state = {}

    for id, player in players do
      state[id] = { player.x, player.z, player.angle }
    end

    anteiku.room.broadcast({ t = "state", p = state })
  end
end)
