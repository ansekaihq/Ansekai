import type { PageContent } from "@/lib/pages/types";

const page: PageContent = {
  answer:
    "Lag compensation checks a shot against the place where the target was on the screen of the shooter, not where it is when the shot arrives. The server keeps a short history of the hit shapes, the client sends the time it saw, and the server looks back to that time.",
  sections: [
    {
      heading: "Why a good shot misses without it",
      blocks: [
        { text: "A player always sees the others a little in the past. Their moves need time to arrive, and the game draws them a bit behind so they move smoothly. The shot then needs time to reach the server." },
        { text: "Take a ping of 80 ms and a game that draws others 100 ms behind the server. The shot arrives 40 ms after the click, so the server has to look back about 140 ms. A target that runs 6 meters a second is 84 cm further by then. Without help, players have to aim at empty space in front of the target." },
      ],
    },
    {
      heading: "The four parts",
      blocks: [
        {
          list: [
            "A clock that the server and the clients share.",
            "A history: the hit shapes of every player for each tick of the last second.",
            "Clients that draw others at a known moment, and send that moment with each shot.",
            "A check on the server that puts the shapes back to that moment and casts the ray.",
          ],
        },
        { text: "In Ansekai the room and the SDK have the clock and the history. You write the recording and the check in Luau, in the code of a room template. The calls below are from the docs." },
      ],
    },
    {
      heading: "Step 1: record the hit shapes",
      blocks: [
        { label: "Luau", code: `ansekai.tick(function(ctx, seconds)
  for id, player in players do
    local p = player.position

    ansekai.history.record(id, {
      head = { sphere = p + vector.create(0, 1.7, 0), radius = 0.25 },
      body = { capsule = { p, p + vector.create(0, 1.4, 0) }, radius = 0.4 },
    })
  end
end)` },
        { text: "players is a table your own code keeps, with the last place the room accepted for each player. If your characters use `AnsekaiSync`, that place is `ansekai.room.sync.position(id)`. When a player dies or leaves, call `ansekai.history.forget(id)`." },
        { text: "A room holds 128 bodies with 8 parts each. A part is a sphere, a capsule or a box." },
      ],
    },
    {
      heading: "Step 2: send the moment the shooter saw",
      blocks: [
        { text: "Draw the other players at the render time of the room, and send the same time with the shot. In the Web SDK:" },
        { label: "TypeScript", code: `import { Vector3 } from "@ansekai/web";

const room = await ansekai.rooms.join(roomId);

function shoot(origin: Vector3, direction: Vector3) {
  room.send({ kind: "shoot", at: room.renderTime(), origin, direction });
}` },
        { text: "In Godot and in Unity the calls are `room.send` and `room.render_time()`. To draw the others at that time, use Timeline in the Web SDK and in Unity, or `AnsekaiTimeline` in Godot. `AnsekaiSync` does it for you. All of them stay 0.1 seconds behind unless you say otherwise." },
      ],
    },
    {
      heading: "Step 3: check the shot in the past",
      blocks: [
        { label: "Luau", code: `ansekai.on("message", function(ctx, player, message)
  if message.kind == "shoot" then
    local origin = vector.create(message.origin.x, message.origin.y, message.origin.z)
    local direction = vector.create(message.direction.x, message.direction.y, message.direction.z)
    local hit = ansekai.history.raycast(message.at, origin, direction, 200, { player = player })

    if hit then
      local damage = hit.part == "head" and 100 or 30
      ansekai.room.broadcast({ hit = hit.id, by = player, damage = damage })
    end
  end
end)` },
        { text: "Between two ticks the shapes are blended, so a shot between two ticks meets the target in between. For melee and explosions, `ansekai.history.overlap` gives every part a sphere touches." },
      ],
    },
    {
      heading: "Before real players shoot",
      blocks: [
        { text: "The code above is the core. A real game needs four more rules, and all of them belong in the room:" },
        {
          list: [
            "Start the ray where the room has the shooter, not where the message says. Otherwise a changed client shoots from anywhere.",
            "Test the walls. The history only knows players. With [a world on the template](/guides/server-authoritative-movement), `ansekai.room.world:raycast(from, to)` gives the first wall and how far along the line it is. A wall closer than the hit stops the shot.",
            "Keep the time of the last shot, and refuse shots that are faster than the gun.",
            "Keep health, ammo and kills in the room, never in the client.",
          ],
        },
        { text: "[Ridgeline Arena](https://github.com/ansekaihq/Ansekai-Web/tree/main/examples/fps), our open example for the browser, does all of this except ammo. Its room code is in the repository." },
      ],
    },
    {
      heading: "How far back is too far",
      blocks: [
        { text: "Lag compensation has a price. The shooter gets the hit it saw, but the target may already stand behind a wall on its own screen. The further back you allow, the more often that happens. So the room limits it:" },
        {
          table: {
            head: ["Option", "What it does", "Default", "Most"],
            rows: [
              ["player", "Names the shooter. The room looks back no further than its measured ping, the delay and 50 ms", "Not set", "-"],
              ["delay", "How far behind the client draws others", "0.1 s", "0.5 s"],
              ["`maxRewind`", "The limit for everyone, whatever the ping is", "0.5 s", "1 s"],
            ],
          },
        },
        { text: "Always pass player. The room measures the ping itself, so a client can't claim a higher one. With a low `maxRewind`, players with a high ping have to aim ahead a little, and the others die less often behind cover." },
        { text: "The tick rate matters too. At 8 ticks a second a new place comes only every 125 ms, longer than the default delay. Give `renderTime` and the delay option a higher value there, like 0.2. Solo goes up to 8 ticks, Studio to 32 and Live to 128." },
      ],
    },
    {
      heading: "When you don't need it, and other tools",
      blocks: [
        { text: "You can leave it out when shots are slow enough to see and dodge, when players only fight monsters, or when the game is turn based." },
        { text: "Ansekai gives you the history and the check, not a full netcode framework. [Photon Fusion](/compare/photon) lists lag compensation and client-side prediction together. [Colyseus](/compare/colyseus) has prediction and rewind in its framework since version 0.18. For Godot, [netfox](https://github.com/foxssake/netfox) has rollback and prediction. If you want prediction and hit checks from one package, start with one of those." },
      ],
    },
  ],
  questions: [
    { question: "Is lag compensation the same as client-side prediction?", answer: "No. Prediction lets your own character react at once, before the server answers. Lag compensation makes your shots count against what you saw of the others. Most fast shooters use both." },
    { question: "Can a player cheat with the time it sends?", answer: "Only a little. With the player option the moment goes back at most by the measured ping, the drawing delay and 50 ms, and never past the limit of the game. A time from further back is moved to that limit." },
    { question: "Does it work in 2D?", answer: "Yes. Record circles and rects, and ask with `ansekai.history.raycast2d` and `overlap2d`. They take the same arguments and leave z out." },
    { question: "Why was I hit behind a wall?", answer: "On the screen of the shooter you were not behind it yet. That is the trade every game with lag compensation makes. A lower limit for the rewind makes it rarer." },
  ],
  related: ["/guides/server-authoritative-movement", "/guides/websocket-webrtc-webtransport", "/engines/web", "/compare/photon"],
  sources: [
    { name: "Ansekai docs: Lag compensation", url: "https://docs.ansekai.dev/lag-compensation" },
    { name: "Ansekai docs: Worlds", url: "https://docs.ansekai.dev/worlds" },
    { name: "Ridgeline Arena, the browser example", url: "https://github.com/ansekaihq/Ansekai-Web/tree/main/examples/fps" },
    { name: "Gabriel Gambetta: Lag Compensation", url: "https://www.gabrielgambetta.com/lag-compensation.html" },
    { name: "Photon Fusion", url: "https://www.photonengine.com/fusion" },
    { name: "Colyseus docs: Netcode", url: "https://docs.colyseus.io/netcode" },
    { name: "netfox, addons for Godot", url: "https://github.com/foxssake/netfox" },
  ],
};

export default page;
