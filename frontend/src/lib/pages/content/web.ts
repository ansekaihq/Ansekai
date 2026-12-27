import type { PageContent } from "@/lib/pages/types";

const page: PageContent = {
  answer:
    "Install `@ansekai/web` from npm, make a client with the key of your game, and call accounts, saves and rooms from your page. The server behind it is Ansekai, an open source game backend that you use at ansekai.dev or run yourself.",
  sections: [
    {
      heading: "What it can't do",
      blocks: [
        {
          list: [
            "Server code in TypeScript. Rooms and plugins are Luau, or a graph drawn in the panel that becomes Luau. [Colyseus](/compare/colyseus) is the better fit if you want your own Node.js server.",
            "Calls from server code to other web services. The sandbox has no network.",
            "Peer-to-peer over WebRTC. Every message goes through the server.",
            "Leaderboards, friends and chat as ready modules. You would write them with a plugin and the realtime database.",
          ],
        },
      ],
    },
    {
      heading: "Sign in a player and save something",
      blocks: [
        {
          steps: [
            "Make a game in the panel and pick the region closest to your players. The game stays in that region for good.",
            "Open Authentication and add Guest. Add Email and password too if players should keep an account.",
            "Copy the game key from the SDK page.",
            "Install the package and run the code below.",
          ],
        },
        { label: "Shell", code: `npm install @ansekai/web` },
        { label: "TypeScript", code: `import { createClient } from "@ansekai/web";

const ansekai = createClient({ url: "https://ansekai.dev", gameKey: "..." });

// Who played in this browser before is still signed in, only a new player becomes a guest
if (!(await ansekai.auth.me())) {
  await ansekai.auth.guest();
}

await ansekai.data.set("level", 3);

const level = await ansekai.data.get("level"); // { key, value, version } or null` },
        { text: "The value shows up under Player Data in the panel. The package has no dependencies and brings its own types. A page without a bundler can load it as a module from a CDN like jsDelivr." },
        { text: "The session is kept in `localStorage`, so a guest is the same player on the next visit in the same browser. To keep the progress on other devices, the guest adds an email and a password. Its id and its saves stay." },
        { label: "TypeScript", code: `await ansekai.auth.upgrade("player@example.com", "a good password");` },
      ],
    },
    {
      heading: "Put players in a room",
      blocks: [
        { text: "A room is a match, a lobby or a world. Its code is Luau that runs on the server. Make a room template called duel under Rooms in the panel, paste this code and publish it. It counts points and ends when somebody has ten." },
        { label: "Luau", code: `local scores = {}

ansekai.on("join", function(ctx, player)
  scores[player] = 0
  ansekai.room.broadcast({ joined = player })
end)

ansekai.on("message", function(ctx, player, message)
  if message.kind == "score" then
    scores[player] += 1
    ansekai.room.send(player, { score = scores[player] })
  end

  if scores[player] >= 10 then
    ansekai.room.close({ winner = player })
  end
end)

ansekai.tick(function(ctx, seconds)
end)` },
        { text: "Then join it from the page:" },
        { label: "TypeScript", code: `const info = await ansekai.rooms.match("duel");
const room = await ansekai.rooms.join(info.id);

room.on("message", (message) => console.log(message));
room.on("closed", ({ reason, result }) => console.log(reason, result));

await room.send({ kind: "score" });` },
        { text: "The SDK times the regions of your game and waits in the fastest one. A new template puts two players together, or opens the room after ten seconds with whoever waits, so you can test it in one tab." },
      ],
    },
    {
      heading: "Keep the rules on the server",
      blocks: [
        { text: "Everything in a browser can be changed by the player. The room above believes the message that says score, and that is only fine for a test. In a real game the room works out who scored." },
        { text: "Saves have the same problem. In the settings of Player Data you can make a key a Server key: the player reads it, and only your server code writes it. A shop is then a plugin, a Luau function that your page calls:" },
        { label: "Luau", code: `ansekai.rpc("buy", function(ctx, params)
  local gold = ansekai.data.get(ctx.player, "gold") or 0

  if gold < 10 then
    ansekai.fail("not_enough_gold")
  end

  ansekai.data.set(ctx.player, "gold", gold - 10)

  return { gold = gold - 10 }
end)` },
        { label: "TypeScript", code: `const { gold } = await ansekai.plugins.call<{ gold: number }>("buy", { item: "torch" });` },
      ],
    },
    {
      heading: "Which connection the browser uses",
      blocks: [
        {
          table: {
            head: ["Connection", "In a browser", "Good for"],
            rows: [
              ["HTTP", "Always", "Sign in, saves, single calls"],
              ["WebSocket", "Always", "Rooms and realtime data, everything arrives in order"],
              ["WebTransport", "Chrome 97, Firefox 114, Safari 26.4 and newer", "Fast rooms, a lost packet doesn't hold up the next one"],
              ["TCP and UDP", "Never, a page can't open them", "Games outside the browser"],
            ],
          },
        },
        { text: "You pick the connection of a room in its template. With WebTransport the SDK takes the WebSocket by itself where UDP is blocked. [Which connection fits which game](/guides/websocket-webrtc-webtransport) is a page of its own." },
      ],
    },
    {
      heading: "What it costs",
      blocks: [
        { text: "The Solo plan is $0 with one game, 1 GB of saves and five rooms open at once at up to 8 ticks a second. Studio is $49 and Live $299 a month (December 2026). No plan has a price per player. New accounts on ansekai.dev wait for approval at the moment. [On your own server](/guides/self-host-a-game-backend) you can switch the plan limits off. What every plan has is under [Pricing](/#pricing)." },
      ],
    },
  ],
  questions: [
    { question: "Does it work with Three.js, Phaser or PixiJS?", answer: "Yes. The SDK draws nothing and doesn't care what does. Our two larger web examples, a shooter and an open world, use Three.js." },
    { question: "Is the game key a secret?", answer: "No. It is in the page and only names the game. The rules of each module, like Server keys, protect the data." },
    { question: "Do I need a server of my own?", answer: "Not with the hosted version: your page can sit on any static host. You only need a server if you want to run Ansekai yourself." },
    { question: "Can players of my web game meet players of my Unity or Godot game?", answer: "Yes, if all of them use the same game in the panel. They join the same rooms, and whoever signs in with the same account finds the same saves." },
    { question: "Does the package run in Node?", answer: "Yes, in Node 22 and newer. There it can use TCP and UDP too, which is handy for bots and tests." },
  ],
  related: ["/guides/websocket-webrtc-webtransport", "/compare/colyseus", "/compare/firebase-and-supabase", "/guides/lag-compensation", "/guides/self-host-a-game-backend"],
  sources: [
    { name: "Ansekai docs: getting started", url: "https://docs.ansekai.dev/getting-started" },
    { name: "Ansekai docs: Web SDK", url: "https://docs.ansekai.dev/web-sdk" },
    { name: "Ansekai docs: rooms", url: "https://docs.ansekai.dev/rooms" },
    { name: "Ansekai docs: connections", url: "https://docs.ansekai.dev/connections" },
    { name: "Ansekai docs: plans and billing", url: "https://docs.ansekai.dev/plans-and-billing" },
    { name: "Example games in the browser", url: "https://github.com/ansekaihq/Ansekai-Web/tree/main/examples" },
    { name: "Browser support of WebTransport, data of caniuse", url: "https://raw.githubusercontent.com/Fyrd/caniuse/main/features-json/webtransport.json" },
    { name: "Colyseus", url: "https://colyseus.io/" },
  ],
};

export default page;
