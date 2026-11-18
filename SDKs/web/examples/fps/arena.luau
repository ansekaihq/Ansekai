-- Made by Kumi from a graph, change the graph instead: this code is written again on every save
local world = nil
local players = nil
local spawns = nil
local fragLimit = 15
local from = nil
local direction = nil
local reach = 0
local damage = 0
local ends = nil

ansekai.start(function(ctx)
  local world3, value4, value6, value8, value10, value12, value14, body18, body22, body26, body30, body34, body38, body42, body46, body50, body54, body58, body62, body66
  world3 = ansekai.physics.world({ gravity = vector.create(0, 0, 0) })
  world = world3
  value4 = world
  players = {}
  value6 = players
  spawns = {}
  value8 = spawns
  from = vector.create(0, 0, 0)
  value10 = from
  direction = vector.create(0, 0, 0)
  value12 = direction
  ends = {}
  value14 = ends
  body18 = world:addBox({ size = vector.create(64, 4, 1), position = vector.create(0, 2, -32), motion = "static" })
  body22 = world:addBox({ size = vector.create(64, 4, 1), position = vector.create(0, 2, 32), motion = "static" })
  body26 = world:addBox({ size = vector.create(1, 4, 64), position = vector.create(-32, 2, 0), motion = "static" })
  body30 = world:addBox({ size = vector.create(1, 4, 64), position = vector.create(32, 2, 0), motion = "static" })
  body34 = world:addBox({ size = vector.create(6, 3, 6), position = vector.create(0, 1.5, 0), motion = "static" })
  body38 = world:addBox({ size = vector.create(4, 2, 8), position = vector.create(-14, 1, -14), motion = "static" })
  body42 = world:addBox({ size = vector.create(4, 2, 8), position = vector.create(14, 1, 14), motion = "static" })
  body46 = world:addBox({ size = vector.create(8, 2, 4), position = vector.create(-14, 1, 14), motion = "static" })
  body50 = world:addBox({ size = vector.create(8, 2, 4), position = vector.create(14, 1, -14), motion = "static" })
  body54 = world:addBox({ size = vector.create(10, 2, 2), position = vector.create(0, 1, -20), motion = "static" })
  body58 = world:addBox({ size = vector.create(10, 2, 2), position = vector.create(0, 1, 20), motion = "static" })
  body62 = world:addBox({ size = vector.create(2, 3, 10), position = vector.create(-22, 1.5, 0), motion = "static" })
  body66 = world:addBox({ size = vector.create(2, 3, 10), position = vector.create(22, 1.5, 0), motion = "static" })
  table.insert(spawns, vector.create(-26, 0, -26))
  table.insert(spawns, vector.create(26, 0, 26))
  table.insert(spawns, vector.create(-26, 0, 26))
  table.insert(spawns, vector.create(26, 0, -26))
  table.insert(spawns, vector.create(0, 0, -27))
  table.insert(spawns, vector.create(0, 0, 27))
  table.insert(spawns, vector.create(-27, 0, 0))
  table.insert(spawns, vector.create(27, 0, 0))
end)

ansekai.on("join", function(ctx, player)
  local value92, result95
  value92 = math.random(1, 8)
  result95 = ansekai.room.time()
  rawset(players, player, { x = ((spawns)[value92])["x"], y = 0, z = ((spawns)[value92])["z"], yaw = 0, pitch = 0, hp = 100, kills = 0, deaths = 0, alive = true, respawn = 0, moved = result95, shot = 0, name = "Player" })
end)

ansekai.on("leave", function(ctx, player)
  rawset(players, player, nil)
  ansekai.history.forget(player)
  ansekai.room.state.delete((tostring("players/") .. tostring(player)))
end)

ansekai.on("message", function(ctx, player, message)
  local result112, value212, value223, hit245, result250, value251, value258, value270, value275, result290, result307, result309, value316, result352, key356, value356
  result112 = ansekai.room.time()
  if ((((players)[player] ~= nil) and ((message)["kind"] == "hello")) and (string.len(tostring((message)["name"])) <= 16)) then
    rawset((players)[player], "name", tostring((message)["name"]))
  end
  if ((((players)[player] ~= nil) and ((message)["kind"] == "move")) and ((players)[player])["alive"]) then
    if (math.sqrt((((((message)["at"])["x"] - ((players)[player])["x"]) * (((message)["at"])["x"] - ((players)[player])["x"])) + ((((message)["at"])["z"] - ((players)[player])["z"]) * (((message)["at"])["z"] - ((players)[player])["z"])))) <= ((8 * math.max((result112 - ((players)[player])["moved"]), 0.05)) + 0.75)) then
      rawset((players)[player], "x", math.clamp(((message)["at"])["x"], -31, 31))
      rawset((players)[player], "y", math.clamp(((message)["at"])["y"], 0, 2.5))
      rawset((players)[player], "z", math.clamp(((message)["at"])["z"], -31, 31))
    end
    rawset((players)[player], "yaw", (message)["yaw"])
    rawset((players)[player], "pitch", (message)["pitch"])
    rawset((players)[player], "moved", result112)
  end
  if (((((players)[player] ~= nil) and ((message)["kind"] == "shoot")) and ((players)[player])["alive"]) and (result112 >= ((players)[player])["shot"])) then
    rawset((players)[player], "shot", (result112 + 0.12))
    if (math.sqrt((((((message)["direction"])["x"] * ((message)["direction"])["x"]) + (((message)["direction"])["y"] * ((message)["direction"])["y"])) + (((message)["direction"])["z"] * ((message)["direction"])["z"]))) > 0.001) then
      from = vector.create(((players)[player])["x"], (((players)[player])["y"] + 1.6), ((players)[player])["z"])
      value212 = from
      direction = vector.create((((message)["direction"])["x"] / math.sqrt((((((message)["direction"])["x"] * ((message)["direction"])["x"]) + (((message)["direction"])["y"] * ((message)["direction"])["y"])) + (((message)["direction"])["z"] * ((message)["direction"])["z"])))), (((message)["direction"])["y"] / math.sqrt((((((message)["direction"])["x"] * ((message)["direction"])["x"]) + (((message)["direction"])["y"] * ((message)["direction"])["y"])) + (((message)["direction"])["z"] * ((message)["direction"])["z"])))), (((message)["direction"])["z"] / math.sqrt((((((message)["direction"])["x"] * ((message)["direction"])["x"]) + (((message)["direction"])["y"] * ((message)["direction"])["y"])) + (((message)["direction"])["z"] * ((message)["direction"])["z"])))))
      value223 = direction
      hit245 = world:raycast(from, vector.create((from.x + (direction.x * 120)), (from.y + (direction.y * 120)), (from.z + (direction.z * 120))))
      result250 = ansekai.history.raycast((message)["at"], from, direction, 120, { player = player })
      reach = 120
      value251 = reach
      if (hit245 ~= nil) then
        reach = ((hit245)["fraction"] * 120)
        value258 = reach
      end
      if ((result250 ~= nil) and ((result250)["distance"] < reach)) then
        damage = 34
        value270 = damage
        if ((result250)["part"] == "head") then
          damage = 100
          value275 = damage
        end
        if (((players)[(result250)["id"]] ~= nil) and ((players)[(result250)["id"]])["alive"]) then
          rawset((players)[(result250)["id"]], "hp", (((players)[(result250)["id"]])["hp"] - damage))
          result290 = ansekai.room.send(player, { kind = "hit", target = (result250)["id"], head = ((result250)["part"] == "head") })
          if (((players)[(result250)["id"]])["hp"] <= 0) then
            rawset((players)[(result250)["id"]], "alive", false)
            rawset((players)[(result250)["id"]], "hp", 0)
            rawset((players)[(result250)["id"]], "deaths", (((players)[(result250)["id"]])["deaths"] + 1))
            rawset((players)[(result250)["id"]], "respawn", (result112 + 2.5))
            rawset((players)[player], "kills", (((players)[player])["kills"] + 1))
            ansekai.history.forget((result250)["id"])
            result307 = ansekai.data.increment(player, "kills", 1)
            result309 = ansekai.data.increment((result250)["id"], "deaths", 1)
            ansekai.room.broadcast({ kind = "kill", by = player, victim = (result250)["id"], head = ((result250)["part"] == "head") })
          end
        end
        reach = (result250)["distance"]
        value316 = reach
      end
      ansekai.room.broadcast({ kind = "shot", by = player, from = { x = from.x, y = from.y, z = from.z }, to = { x = (from.x + (direction.x * reach)), y = (from.y + (direction.y * reach)), z = (from.z + (direction.z * reach)) } })
      if (((players)[player])["kills"] >= fragLimit) then
        result352 = ansekai.data.increment(player, "wins", 1)
        ansekai.room.broadcast({ kind = "round", winner = player })
        for key, value in pairs(players) do
          key356, value356 = key, value
          rawset(value356, "kills", 0)
          rawset(value356, "deaths", 0)
          rawset(value356, "hp", 100)
          rawset(value356, "alive", false)
          rawset(value356, "respawn", (result112 + 4))
          ansekai.history.forget(key356)
        end
      end
    end
  end
end)

ansekai.tick(function(ctx, seconds)
  local result366, key368, value368, value376, value392
  result366 = ansekai.room.time()
  for key, value in pairs(players) do
    key368, value368 = key, value
    if ((not (value368)["alive"]) and (result366 >= (value368)["respawn"])) then
      value376 = math.random(1, 8)
      rawset(value368, "x", ((spawns)[value376])["x"])
      rawset(value368, "y", 0)
      rawset(value368, "z", ((spawns)[value376])["z"])
      rawset(value368, "hp", 100)
      rawset(value368, "alive", true)
      rawset(value368, "moved", result366)
    end
    if (value368)["alive"] then
      ends = {}
      value392 = ends
      table.insert(ends, vector.create((value368)["x"], ((value368)["y"] + 0.35), (value368)["z"]))
      table.insert(ends, vector.create((value368)["x"], ((value368)["y"] + 1.1), (value368)["z"]))
      ansekai.history.record(key368, { head = { sphere = vector.create((value368)["x"], ((value368)["y"] + 1.6), (value368)["z"]), radius = 0.25 }, body = { capsule = ends, radius = 0.35 } })
    end
    ansekai.room.state.set((tostring("players/") .. tostring(key368)), { at = vector.create((value368)["x"], (value368)["y"], (value368)["z"]), yaw = (value368)["yaw"], pitch = (value368)["pitch"], hp = (value368)["hp"], kills = (value368)["kills"], deaths = (value368)["deaths"], alive = (value368)["alive"], name = (value368)["name"] })
  end
end)
