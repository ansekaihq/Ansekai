import type { PageContent } from "@/lib/pages/types";

const page: PageContent = {
  answer:
    "If your game has a server, start with WebSocket, and add WebTransport when the game is fast and lost packets hurt. Take WebRTC when players must connect to each other without a game server between them, or when you need voice and video.",
  sections: [
    {
      heading: "The three side by side",
      blocks: [
        {
          table: {
            head: ["", "WebSocket", "WebRTC data channel", "WebTransport"],
            rows: [
              ["Connects", "A browser and a server", "Two browsers, or a browser and a server that speaks WebRTC", "A browser and a server"],
              ["A lost packet", "Holds back everything sent after it", "You choose: in order or not, and how often it is sent again", "A datagram is gone, a stream sends it again"],
              ["What you run", "A web server", "A signaling server and STUN, and TURN for some networks", "A server that speaks HTTP/3"],
              ["Between players", "Only through the server", "Yes, directly", "Only through the server"],
              ["Browsers", "All current ones", "All current ones", "Chrome 97, Edge 98, Firefox 114, Safari 26.4 and newer"],
              ["Share of browser use", "97.5 %", "97.4 %", "92.1 %"],
            ],
          },
        },
        { text: "The shares are from [caniuse](https://caniuse.com/webtransport), looked at on 26 December 2026. Older articles still say that Safari has no WebTransport. It has it since version 26.4." },
      ],
    },
    {
      heading: "What a lost packet does to a game",
      blocks: [
        { text: "A WebSocket is one line of messages in order. When a packet gets lost, the browser waits until it was sent again, and everything behind it waits too. For chat, cards or a shop nobody notices. In a shooter the other players stop for a moment and then jump." },
        { text: "A game that sends positions many times a second doesn't need the lost one. The next position is newer and better. Datagrams of WebTransport, or a data channel without order and repeats, work that way: what is lost stays lost, and the new state is not held back." },
        { text: "On a good line the three feel much the same. The difference shows on mobile networks and weak Wi-Fi." },
      ],
    },
    {
      heading: "Which one for which game",
      blocks: [
        {
          list: [
            "Turn based, card, board and idle games: WebSocket. Order matters more than a few milliseconds.",
            "Party and .io games: WebSocket first. It is the simplest to run, and many such games are fine with it.",
            "Shooters, racing and physics with a server: WebTransport, with a WebSocket for networks that block UDP.",
            "Two to a few players without a game server: WebRTC. One player hosts, so that player can also cheat.",
            "Voice chat: WebRTC. It is made for it, whatever your game data uses.",
          ],
        },
        { text: "WebRTC with a server in the middle also works, and it gave browsers something like UDP long before WebTransport. [The Chrome team says](https://developer.chrome.com/docs/capabilities/web-apis/webtransport) a server for HTTP/3 needs less setup than a WebRTC server, which brings ICE, DTLS and SCTP with it. They also say that a WebRTC setup that already works gains little from a switch." },
      ],
    },
    {
      heading: "What Godot and Unity can use in a browser",
      blocks: [
        { text: "A Godot game exported to the web has HTTP, WebSocket as a client, and WebRTC. ENet doesn't work there, because browsers have no plain UDP. WebTransport is not in the engine, [the proposal for it](https://github.com/godotengine/godot-proposals/issues/3899) is open. The Ansekai plugin for Godot has no web export either. So for a Godot game in the browser, use the WebSocket or WebRTC peers of Godot." },
        { text: "A Unity WebGL build with the Ansekai SDK uses a WebSocket, or WebTransport where the browser has it. The C# code stays the same." },
      ],
    },
    {
      heading: "Use WebTransport with a WebSocket behind it",
      blocks: [
        { text: "Not every network lets UDP through, so a game with WebTransport needs a second way in. In Ansekai this is a setting of the room template, and the Web SDK does the rest." },
        {
          steps: [
            "In the panel, open the room template and set its connection to WebTransport.",
            "Serve your game over HTTPS. Browsers offer WebTransport only on secure pages.",
            "If you [host the server yourself](/guides/self-host-a-game-backend), open port 4443 for UDP as well as TCP.",
            "Install the SDK and join a room.",
          ],
        },
        { label: "Shell", code: `npm install @ansekai/web` },
        { label: "TypeScript", code: `import { createClient } from "@ansekai/web";

const ansekai = createClient({ url: "https://ansekai.dev", gameKey: "..." });

if (!(await ansekai.auth.me())) {
  await ansekai.auth.guest();
}` },
        { label: "TypeScript", code: `const info = await ansekai.rooms.match("duel");
const room = await ansekai.rooms.join(info.id);

room.on("message", (message) => draw(message));
room.on("closed", ({ reason, result }) => showResult(reason, result));

await room.send({ kind: "move", x: 3, y: 4 });` },
        { text: "Messages sent with `room.send` go over a stream and always arrive. The state of the room and `room.input` go as datagrams. When a datagram with state is lost, the next one carries everything the player still misses. If nothing answers over UDP, the SDK takes the WebSocket after about four seconds. `room.protocol` tells which one it got." },
      ],
    },
    {
      heading: "When Ansekai is the wrong choice here",
      blocks: [
        {
          list: [
            "You want players to connect to each other. Ansekai has no peer to peer mode and no WebRTC, every room runs on a server.",
            "You need voice or video.",
            "You want to write the server in TypeScript. [Colyseus](/compare/colyseus) runs on Node.js, uses WebSocket by default and has a WebTransport option it marks as experimental.",
          ],
        },
      ],
    },
  ],
  questions: [
    { question: "Is WebTransport faster than WebSocket?", answer: "Its connection opens with fewer steps, and a lost packet doesn't hold back the next ones. The distance to the server stays the same, so on a good line you may not notice a difference." },
    { question: "Can WebTransport connect two players directly?", answer: "No. It only connects a browser and a server. For a direct connection between browsers you need WebRTC." },
    { question: "Can a browser game use plain UDP?", answer: "No. Browsers have no UDP sockets for web pages. WebTransport and WebRTC run over UDP, but with encryption and with control over how fast they send." },
    { question: "Do I need a TURN server for WebRTC?", answer: "For some players, yes. STUN finds the public address of a player, but some routers still refuse a direct connection. TURN then passes the data on, and somebody has to run and pay for it." },
  ],
  related: ["/engines/web", "/guides/lag-compensation", "/compare/colyseus", "/guides/godot-multiplayer-without-port-forwarding"],
  sources: [
    { name: "Chrome for Developers: How to use WebTransport", url: "https://developer.chrome.com/docs/capabilities/web-apis/webtransport" },
    { name: "MDN: WebTransport", url: "https://developer.mozilla.org/en-US/docs/Web/API/WebTransport" },
    { name: "MDN: WebSocket", url: "https://developer.mozilla.org/en-US/docs/Web/API/WebSocket" },
    { name: "MDN: RTCDataChannel", url: "https://developer.mozilla.org/en-US/docs/Web/API/RTCDataChannel" },
    { name: "MDN: WebRTC protocols, ICE, STUN and TURN", url: "https://developer.mozilla.org/en-US/docs/Web/API/WebRTC_API/Protocols" },
    { name: "MDN: Signaling server", url: "https://developer.mozilla.org/en-US/docs/Web/API/WebRTC_API/Signaling_and_video_calling" },
    { name: "caniuse: WebTransport", url: "https://caniuse.com/webtransport" },
    { name: "caniuse: WebSocket", url: "https://caniuse.com/websockets" },
    { name: "caniuse: WebRTC peer connections", url: "https://caniuse.com/rtcpeerconnection" },
    { name: "Godot docs: Exporting for the Web", url: "https://docs.godotengine.org/en/stable/tutorials/export/exporting_for_web.html" },
    { name: "Godot proposal 3899: WebTransport", url: "https://github.com/godotengine/godot-proposals/issues/3899" },
    { name: "Colyseus docs: WebTransport", url: "https://docs.colyseus.io/server/transport/webtransport" },
    { name: "Ansekai docs: Rooms", url: "https://docs.ansekai.dev/rooms" },
  ],
};

export default page;
