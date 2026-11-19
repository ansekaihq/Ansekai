-- Made by Kumi from a graph, change the graph instead: this code is written again on every save
local players = nil
local gems = nil

ansekai.start(function(ctx)
  local value3, value5, index6, value7, value8
  players = {}
  value3 = players
  gems = {}
  value5 = gems
  for index = 1, 6 do
    index6 = index
    value7 = math.random(-17, 17)
    value8 = math.random(-17, 17)
    rawset(gems, index6, vector.create(value7, 0.6, value8))
    ansekai.room.state.set((tostring("gems/") .. tostring(index6)), (gems)[index6])
  end
end)

ansekai.on("join", function(ctx, player)
  local result17, value18, value19, value20
  result17 = ansekai.room.time()
  value18 = math.random(-8, 8)
  value19 = math.random(-8, 8)
  value20 = math.random(0, 359)
  rawset(players, player, { x = value18, y = 0, z = value19, yaw = 0, hue = value20, score = 0, name = "Cube", moved = result17 })
end)

ansekai.on("leave", function(ctx, player)
  rawset(players, player, nil)
  ansekai.room.state.delete((tostring("players/") .. tostring(player)))
end)

ansekai.on("message", function(ctx, player, message)
  local result33
  result33 = ansekai.room.time()
  if ((((players)[player] ~= nil) and ((message)["kind"] == "hello")) and (string.len(tostring((message)["name"])) <= 16)) then
    rawset((players)[player], "name", tostring((message)["name"]))
  end
  if (((players)[player] ~= nil) and ((message)["kind"] == "move")) then
    if (math.sqrt((((((message)["at"])["x"] - ((players)[player])["x"]) * (((message)["at"])["x"] - ((players)[player])["x"])) + ((((message)["at"])["z"] - ((players)[player])["z"]) * (((message)["at"])["z"] - ((players)[player])["z"])))) <= ((8 * math.max((result33 - ((players)[player])["moved"]), 0.05)) + 0.75)) then
      rawset((players)[player], "x", math.clamp(((message)["at"])["x"], -19, 19))
      rawset((players)[player], "y", math.clamp(((message)["at"])["y"], 0, 3))
      rawset((players)[player], "z", math.clamp(((message)["at"])["z"], -19, 19))
    end
    rawset((players)[player], "yaw", (message)["yaw"])
    rawset((players)[player], "moved", result33)
  end
end)

ansekai.tick(function(ctx, seconds)
  local key92, value92, key94, value94, value113, value114, result128
  for key, value in pairs(players) do
    key92, value92 = key, value
    for key, value in pairs(gems) do
      key94, value94 = key, value
      if (((math.abs(((value92)["x"] - (value94)["x"])) < 1.1) and (math.abs(((value92)["z"] - (value94)["z"])) < 1.1)) and ((value92)["y"] < 1.6)) then
        rawset(value92, "score", ((value92)["score"] + 1))
        value113 = math.random(-17, 17)
        value114 = math.random(-17, 17)
        rawset(gems, key94, vector.create(value113, 0.6, value114))
        ansekai.room.state.set((tostring("gems/") .. tostring(key94)), (gems)[key94])
        ansekai.room.broadcast({ kind = "pick", by = key92, gem = key94, at = { x = (value94)["x"], y = (value94)["y"], z = (value94)["z"] } })
        result128 = ansekai.data.increment(key92, "gems", 1)
      end
    end
    ansekai.room.state.set((tostring("players/") .. tostring(key92)), { at = vector.create((value92)["x"], (value92)["y"], (value92)["z"]), yaw = (value92)["yaw"], hue = (value92)["hue"], score = (value92)["score"], name = (value92)["name"] })
  end
end)
