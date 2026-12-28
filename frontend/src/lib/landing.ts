import type { Language } from "@/lib/i18n";
import { siteDescription } from "@/lib/site-data";

// Everything the landing page says, the admin can change any of it and hide any section
// Pictures, chart data and the fill of the dials stay in the code, only words and lists live here

type Item<Fields extends string> = Record<Fields, string>;

export type LandingContent = {
  // What search engines and shared links show, visible lets search engines list the site
  seo: { visible: boolean; title: string; description: string };
  nav: { visible: boolean; games: string; worlds: string; features: string; rooms: string; panel: string; engine: string; developers: string; docs: string; pricing: string; faq: string; start: string; open: string };
  hero: { visible: boolean; title: string; text: string };
  stats: { visible: boolean; online: string; matches: string; games: string; uptime: string }; // The numbers come from the server, these are their words
  highlights: { visible: boolean; label: string }; // A row of the engines under the hero, the engines themselves come from engines
  quickstart: { visible: boolean; title: string; steps: Item<"title" | "text" | "code">[] }; // Under the engines: how a game gets going
  marquee: { visible: boolean; label: string; games: Item<"name" | "genre">[] };
  world: { visible: boolean; steps: Item<"title" | "text">[] };
  // Worlds: a level as its players see it and as the shapes a room checks every move against. sees and checks name the two layers, wall and back what is said of a move
  worlds: { visible: boolean; title: string; text: string; steps: Item<"title" | "text">[]; sees: string; checks: string; wall: string; back: string };
  games: { visible: boolean; title: string; cards: Item<"title" | "text">[] };
  features: {
    visible: boolean;
    title: string;
    matchmaking: Item<"title" | "text">;
    regions: Item<"title" | "text" | "closest" | "server" | "servers" | "measuring" | "connection" | "jitter" | "webtransport" | "ready" | "missing">;
    saves: Item<"title" | "text">;
    liveOps: Item<"title" | "text"> & { tiers: string[] };
    economy: Item<"title" | "text">;
  };
  rooms: {
    visible: boolean;
    title: string;
    text: string;
    rewind: Item<"title" | "text" | "saw" | "now">;
    ticks: Item<"title" | "text">;
    delta: Item<"title" | "text" | "json" | "binary">;
  };
  physics: {
    visible: boolean;
    title: string;
    text: string;
    three: Item<"title" | "text" | "engine">;
    two: Item<"title" | "text" | "engine">;
    facts: Item<"title" | "text">[];
    live: string;
  };
  // Kumi: server code drawn as nodes, the picture shows a real graph and the Luau Kumi writes from it
  kumi: { visible: boolean; title: string; text: string; points: Item<"title" | "text">[]; mistake: string };
  connections: {
    visible: boolean;
    title: string;
    text: string;
    modes: Item<"name" | "text" | "browsers" | "lost">[];
    browsers: string;
    lost: string;
    waits: string;
    drops: string;
    security: string;
    ciphers: string[];
  };
  panel: { visible: boolean; title: string; text: string; online: string; matches: string; ping: string };
  network: {
    visible: boolean;
    title: string;
    text: string;
    pingTitle: string;
    daysTitle: string;
    operational: string;
    uptime: string;
    incidents: string;
    longest: string;
    daysAgo: string;
    today: string;
    degraded: string;
    underMaintenance: string;
    noData: string;
    quiet: string;
    regionDown: string;
    stopped: string;
    minutes: string;
    hours: string;
  };
  engine: { visible: boolean; title: string; text: string; gauges: Item<"value" | "label">[]; footnote: string };
  files: { visible: boolean; title: string; text: string; heading: string; files: string; saved: string; slots: Item<"name" | "value" | "label">[]; footnote: string };
  testing: { visible: boolean; title: string; text: string; numbers: Item<"value" | "label">[]; footnote: string };
  developers: { visible: boolean; title: string; text: string; docs: string };
  // status is ready, progress or soon and picks the colour of the tag, an empty href shows no link
  engines: { visible: boolean; title: string; text: string; items: Item<"name" | "status" | "state" | "text" | "install" | "link" | "href">[] };
  demos: { visible: boolean; title: string; text: string; items: Item<"name" | "tags" | "text" | "uses" | "download" | "href" | "store">[] };
  // The jams come from the admin page Game Jams, the section only shows while one of them is meant for the landing
  jams: { visible: boolean; title: string; text: string; until: string; game: string; rooms: string; roomTicks: string; loops: string; loopTicks: string; more: string };
  stories: { visible: boolean; title: string; items: Item<"quote" | "name" | "role" | "studio">[] };
  // Prices and trials come from Paddle when payments are on, the words of the plans stay those of the admin
  pricing: {
    visible: boolean;
    title: string;
    popular: string;
    monthly: string;
    yearly: string;
    perMonth: string;
    perYear: string;
    trial: string; // {time} is how long, {price} the price after it, {every} per month or per year
    day: string;
    days: string;
    week: string;
    weeks: string;
    month: string;
    months: string;
    plans: (Item<"name" | "price" | "note" | "action"> & { perks: string[] })[];
  };
  faq: { visible: boolean; title: string; items: Item<"question" | "answer">[] };
  closing: { visible: boolean; title: string; button: string };
  footer: { visible: boolean; note: string; credit: string };
};

export type SectionId = keyof LandingContent;

// What the admin keeps, one changed copy for each language
export type StoredContent = Partial<Record<Language, Partial<LandingContent>>>;

const english: LandingContent = {
  seo: {
    visible: true,
    title: "Ansekai • Multiplayer game backend for Godot, Unity & Web",
    description: siteDescription,
  },
  nav: { visible: true, games: "Games", worlds: "Worlds", features: "Features", rooms: "Rooms", panel: "Panel", engine: "Engine", developers: "Developers", docs: "Docs", pricing: "Pricing", faq: "FAQ", start: "Get started", open: "Open panel" },
  hero: { visible: true, title: "One backend for every kind of world", text: "Accounts, saves, realtime data, rooms with physics and files for your multiplayer game, without writing a server." },
  stats: {
    visible: false, // Live numbers of a new server would look empty, the admin turns them on when there is traffic to show
    online: "Players online right now",
    matches: "Matches in the last 24 hours",
    games: "Games live on Ansekai",
    uptime: "Uptime over 90 days",
  },
  highlights: {
    visible: true,
    label: "Works with",
  },
  quickstart: {
    visible: true,
    title: "From nothing to a room in three steps",
    steps: [
      { title: "Make a game", text: "Sign up free and make a game in the panel, it gives you its key.", code: "ansekai.dev" },
      { title: "Add the SDK", text: "From npm for the web, from the AssetLib tab of Godot.", code: "npm install @ansekai/web" },
      { title: "Meet in a room", text: "Ask for a match, the closest region opens a room and your players are in.", code: "await ansekai.rooms.match(\"duel\")" },
    ],
  },
  marquee: {
    visible: true,
    label: "Games running on Ansekai",
    games: [], // The admin picks real games of this server
  },
  world: {
    visible: true,
    steps: [
      { title: "Players arrive", text: "Logins, invites and reconnects from every game land in one queue." },
      { title: "The match gets made", text: "Who waits for the same mode goes into one room, in the region with the best ping." },
      { title: "Your world goes live", text: "Every room starts on a nearby server and stays there until the round ends." },
    ],
  },
  worlds: {
    visible: true,
    title: "One level, twice",
    text: "Worlds gives a room the level you built, as bare shapes. It follows every meter driven on this track, so nobody cuts the lap through the pit.",
    steps: [
      { title: "Build it where you build", text: "In Unity, in Godot, or in the editor of the panel." },
      { title: "Export it once", text: "Export Scene sends every still collider: boxes, meshes and terrain." },
      { title: "Every move is checked", text: "A way through a wall, too much speed or a jump is taken back, and your code hears who tried it." },
    ],
    sees: "What players see",
    checks: "What the room checks",
    wall: "Through a wall",
    back: "Taken back",
  },
  games: {
    visible: true,
    title: "Built for the game you're making",
    cards: [
      { title: "Action", text: "Quick rounds, and room codes for friends." },
      { title: "Adventure", text: "Saves and worlds that are still there tomorrow." },
      { title: "RPG", text: "Inventories, gold and progress on every account." },
      { title: "Survival", text: "Shared bases, loot and wipes on your schedule." },
    ],
  },
  features: {
    visible: true,
    title: "Everything players expect, ready on day one",
    matchmaking: { title: "Matchmaking", text: "A line for every mode, and a room in the region with the best ping." },
    regions: {
      title: "Global regions",
      text: "The regions of this network right now, pinged from your browser. Players land on the closest one.",
      closest: "Closest to you",
      server: "server",
      servers: "servers",
      measuring: "measuring",
      connection: "Your connection",
      jitter: "Jitter",
      webtransport: "WebTransport",
      ready: "Ready",
      missing: "Not in this browser",
    },
    saves: { title: "Cloud saves", text: "Progress follows players across devices." },
    liveOps: { title: "Live ops", text: "Run a season from the browser, without shipping a patch.", tiers: ["Daily quests", "Limited skins", "Double XP weekend", "Boss rush", "Season finale"] },
    economy: { title: "Economy", text: "Gold, items and prices that only your code on the server can change." },
  },
  rooms: {
    visible: true,
    title: "Rooms fast enough for shooters",
    text: "Your game code runs in a room on the server, next to its players. A shot is checked against the moment the player saw, and every player gets only what changed.",
    rewind: {
      title: "Lag compensation",
      text: "The room keeps a second of hit boxes and rewinds to the moment the player saw. A cheater can't reach further back than its own ping.",
      saw: "What you saw",
      now: "Where it is now",
    },
    ticks: { title: "128 ticks a second", text: "A fast room gets a thread of its own, the others can't push its ticks late." },
    delta: {
      title: "Only what changed",
      text: "A key travels as text once and as a small number after that, a vector is twelve bytes.",
      json: "JSON",
      binary: "Binary",
    },
  },
  physics: {
    visible: true,
    title: "Physics where the game is decided",
    text: "Jolt for 3D and Box2D for 2D are built into the server. Rooms, loops and plugins step their own worlds in Luau, so a ball, a car or a crate is where the server says, not where a client claims.",
    three: {
      title: "3D with Jolt Physics",
      text: "Boxes, spheres, cylinders and capsules, raycasts, sensors and contacts, up to 4096 bodies in a world. Coins and gems pour into an open chest, each one bounces and turns until it settles.",
      engine: "Jolt Physics 5.3",
    },
    two: {
      title: "2D with Box2D",
      text: "For platformers and top down games: cars that push what is in their way, characters that never tip over, and bullets that never pass through a thin wall.",
      engine: "Box2D 3.1",
    },
    facts: [
      { title: "The same everywhere", text: "Built in cross platform deterministic mode, the same steps give the same world on every server." },
      { title: "A thread of its own", text: "A world steps on the thread of its loop, a busy one never takes cores from other games." },
      { title: "Memory you can see", text: "What Jolt and Box2D hold counts toward the memory of the loop and shows on the usage page." },
      { title: "Any x86-64 server", text: "SSE4.2 and nothing newer, so it runs on the machines of the last decade." },
    ],
    live: "The two scenes above are Jolt and Box2D built for WebAssembly, running in your browser right now.",
  },
  kumi: {
    visible: true,
    title: "Draw server code with Kumi",
    text: "Plugins, loops and rooms can be drawn as nodes and wires. Kumi writes readable Luau from the graph, so the server runs the same code a programmer would, and you can switch to code and back.",
    points: [
      { title: "Every node is real", text: "The nodes are the API of the server: player data, realtime, files, cache, rooms, and Jolt and Box2D physics." },
      { title: "Wires that only fit", text: "A wire goes where its type fits. Let it go on empty space and Kumi lists the nodes that take it." },
      { title: "Runs with the room", text: "The graph runs on the server beside its players, every tick of the room, with physics in the same step and nothing to deploy." },
      { title: "Mistakes on the node", text: "A missing value shows on its node, and an error of the server points at the node that wrote that line." },
    ],
    mistake: "Value needs a value",
  },
  connections: {
    visible: true,
    title: "Pick the road for every module",
    text: "Every module answers on every connection. Its settings say which one it wants and the SDK moves there by itself, a browser falls back where it has to.",
    modes: [
      { name: "HTTP", text: "Simple requests, nothing to keep open.", browsers: "yes", lost: "waits" },
      { name: "WebSocket", text: "A live connection in every browser.", browsers: "yes", lost: "waits" },
      { name: "WebTransport", text: "UDP in the browser. The state goes as datagrams, a late packet never holds a newer one back.", browsers: "yes", lost: "drops" },
      { name: "TCP", text: "A live connection for engines that keeps the order.", browsers: "no", lost: "waits" },
      { name: "UDP", text: "The lowest delay, reliable, sequenced or unreliable per module.", browsers: "no", lost: "drops" },
    ],
    browsers: "In browsers",
    lost: "A lost packet",
    waits: "holds the rest back",
    drops: "only loses itself",
    security: "Sealed on every road",
    ciphers: ["TLS 1.3", "ChaCha20-Poly1305", "AES-256-GCM", "AES-GCM-SIV", "ARIA-256-GCM", "ML-KEM-768 key exchange"],
  },
  panel: { visible: true, title: "All your games, on one screen", text: "One account for the whole studio. See who is online and step in when something breaks.", online: "Players online", matches: "Matches running", ping: "Median ping" },
  network: {
    visible: true,
    title: "Launch night is the easy part",
    text: "Rooms open as players arrive and close when they leave, so a quiet Tuesday costs less than a launch.",
    pingTitle: "Median ping by region",
    daysTitle: "Last 90 days",
    operational: "All systems operational",
    uptime: "Uptime",
    incidents: "Incidents",
    longest: "Longest",
    daysAgo: "90 days ago",
    today: "Today",
    degraded: "Some regions are down",
    underMaintenance: "Maintenance in progress",
    noData: "Not checked",
    quiet: "No incidents",
    regionDown: "{region} wasn't answering",
    stopped: "The server wasn't running",
    minutes: "{n} min",
    hours: "{n} h",
  },
  engine: {
    visible: true,
    title: "Under the hood, an engine we wrote ourselves",
    text: "Tsunagi is our C++ network engine on Linux io_uring.",
    gauges: [
      { value: "1.84M", label: "HTTP requests a second" },
      { value: "4M", label: "UDP packets received a second" },
      { value: "4.6 µs", label: "Average UDP latency" },
    ],
    footnote: "Measured on one 16 core machine over loopback. Real networks add their own latency.",
  },
  files: {
    visible: true,
    title: "Every save lands before the game moves on",
    text: "Kura is the file store we built on Tsunagi. A write is on the disk before your game hears yes, so a crash never eats a save.",
    heading: "Load game",
    files: "files",
    saved: "Saved",
    slots: [
      { name: "Slot 1 · small files", value: "23K a second", label: "4 KB writes, each one synced" },
      { name: "Slot 2 · large files", value: "390 MB/s", label: "8 MB writes, as fast as the drive goes" },
      { name: "Slot 3 · after a power cut", value: "100% back", label: "Every answered write, nothing lost" },
    ],
    footnote: "Measured on one consumer NVMe drive that writes about 400 MB/s on its own, from 8 loops. The last slot is 20 power cuts on a test file system that throws away whatever wasn't synced, with 18,524 answered writes.",
  },
  testing: {
    visible: true,
    title: "Tested by people trying to break it",
    text: "Before a release the server goes through sanitizers and fuzzers. They look for the bugs players would find first: memory errors, races between threads and input nobody planned for.",
    numbers: [
      { value: "150M+", label: "Broken inputs sent to the parsers of HTTP, WebSocket and the binary format of rooms" },
      { value: "124K", label: "Hostile requests and room messages in 15 minutes, with the server under AddressSanitizer" },
    ],
    footnote: "AddressSanitizer, UndefinedBehaviorSanitizer and ThreadSanitizer run over the end-to-end tests. libFuzzer runs on the parsers, and a fuzzer of our own runs against a live server.",
  },
  developers: {
    visible: true,
    title: "A few lines from queue to match",
    text: "Join a queue, wait for a room and connect. Everything between those steps runs on our side.",
    docs: "Read the docs",
  },
  engines: {
    visible: true,
    title: "Your engine, our servers",
    text: "One API under every engine, the plugins bring it into the way each engine works.",
    items: [
      { name: "Web", status: "ready", state: "Ready", text: "Browser games and Node, in TypeScript with no dependencies. HTTP, WebSocket and WebTransport.", install: "npm install @ansekai/web", link: "npm", href: "https://www.npmjs.com/package/@ansekai/web" },
      { name: "Godot", status: "ready", state: "Ready", text: "A GDExtension for Godot 4.5 and newer, every call awaits and rooms talk in signals. Windows, macOS, Linux, Android and iOS.", install: "AssetLib: Ansekai", link: "GitHub", href: "https://github.com/ansekaihq/Ansekai-Godot" },
      { name: "Unity", status: "ready", state: "Ready", text: "A package for Unity 2021.3 and newer, in C# with await on every call. Windows, macOS, Linux, Android, iOS and WebGL.", install: "Package Manager: Add package from git URL", link: "GitHub", href: "https://github.com/ansekaihq/Ansekai-Unity" },
      { name: "Unreal", status: "soon", state: "Coming soon", text: "A plugin with C++ and Blueprints is next.", install: "", link: "", href: "" },
    ],
  },
  demos: {
    visible: true,
    title: "Made with Ansekai, play it today",
    text: "Games we build on Ansekai ourselves, every room, word and season of them runs on the same servers you get.",
    items: [
      {
        name: "Inkpop",
        tags: "Android · Godot · 2 to 8 players",
        text: "One player draws, the others guess. Pick a server, open a room for friends with a code or a password, and climb the board of the season.",
        uses: "",
        download: "Download the APK",
        href: "https://ansekai.dev/api/storage/file?id=7ae5991f-3b35-4c9c-8fa7-56c471a3c40d&key=57e440895f8f4c958b7008e8d63161e2",
        store: "Google Play · Coming soon",
      },
    ],
  },
  // Only words of real people go here; the row stays empty until a studio says something
  jams: {
    visible: true,
    title: "Game jams with free extra limits",
    text: "Join one of these jams and you get one more game, with higher limits than the free plan for as long as the jam runs.",
    until: "Free until {date}",
    game: "One more game",
    rooms: "{count} rooms at once",
    roomTicks: "{count} ticks a second in rooms",
    loops: "{count} loops at once",
    loopTicks: "{count} ticks a second in loops",
    more: "See the jam",
  },
  stories: {
    visible: false,
    title: "What developers say",
    items: [{ quote: "", name: "", role: "", studio: "" }],
  },
  pricing: {
    visible: true,
    title: "Start small, level up with your players",
    popular: "Most popular",
    monthly: "Monthly",
    yearly: "Yearly",
    perMonth: "per month",
    perYear: "per year",
    trial: "for {time}, then {price} {every}",
    day: "day",
    days: "days",
    week: "week",
    weeks: "weeks",
    month: "month",
    months: "months",
    plans: [
      { name: "Solo", price: "$0", note: "For your first game", action: "Start for free", perks: ["1 game", "1 GB cloud saves", "1 MB cache in memory", "1 loop at 5 ticks a second", "5 rooms at 8 ticks a second", "Rooms in 1 region", "1 million plugin runs a month", "$2 of use included a month", "Files up to 50 MB", "Mails from 1 address of your own", "Every module, any connection"] },
      { name: "Studio", price: "$49", note: "per month", action: "Choose Studio", perks: ["5 games", "50 GB cloud saves", "32 MB cache in memory", "5 loops at 20 ticks a second", "100 rooms at 32 ticks a second", "Rooms in 3 regions", "10 million plugin runs a month", "$20 of use included a month", "Files up to 1 GB", "Mails from 5 addresses a game", "Every module, any connection"] },
      { name: "Live", price: "$299", note: "per month", action: "Go Live", perks: ["Unlimited games", "500 GB cloud saves", "256 MB cache in memory", "20 loops at 60 ticks a second", "1000 rooms at 128 ticks a second", "Rooms in 10 regions", "100 million plugin runs a month", "$75 of use included a month", "Files up to 5 GB", "Mails from 100 addresses a game", "Every module, any connection"] },
    ],
  },
  faq: {
    visible: true,
    title: "Questions before you start",
    items: [
      { question: "Which engines can I use?", answer: "Godot, Unity and web games have an SDK of their own. Any other engine can use the C and C++ library, there is no Unreal plugin." },
      { question: "Can I run my own game server code?", answer: "Yes. Rooms, loops and plugins run your Luau on our servers, with physics, the data of the game and lag compensation. A room opens when a match is ready and closes when the round ends." },
      { question: "Can a browser game use UDP?", answer: "Yes, over WebTransport. A browser joins a room over HTTP/3 and gets its state as datagrams. Where UDP is blocked the SDK takes the WebSocket by itself." },
      { question: "Do I need one account per game?", answer: "No. One account holds as many games as its plan allows, each with its own players, data and keys." },
      { question: "Is there a limit of players?", answer: "No plan counts players. A plan has a number of open rooms and some use included, above that you pay for what your game uses, up to a limit you set." },
      { question: "Is my data locked in?", answer: "No. Your code on the server can read every save, and Ansekai is open source: the whole backend also runs on a server of your own." },
      { question: "How do regions work?", answer: "Pick the regions for each game. Players land on the closest one that has room." },
    ],
  },
  closing: { visible: true, title: "Your players will never see any of this", button: "Start building" },
  footer: { visible: true, note: "", credit: "Art: Warped City by Luis Zuno (public domain), Pirate and Sushi Restaurant kits by Quaternius (CC0), Future City 27 by knekko (CC0)." },
};

const turkish: LandingContent = {
  seo: {
    visible: true,
    title: "Ansekai • Godot, Unity ve web için çok oyunculu oyun backend'i",
    description:
      "Çok oyunculu oyunlar için eşleştirme, gecikme telafili odalar, oyuncu hesapları, bulut kayıtları ve gerçek zamanlı veri. Bizde barındır ya da açık kaynak olarak kendi sunucunda çalıştır. Web, Unity, Godot ve native SDK'ları var.",
  },
  nav: { visible: true, games: "Oyunlar", worlds: "Worlds", features: "Özellikler", rooms: "Odalar", panel: "Panel", engine: "Motor", developers: "Geliştiriciler", docs: "Dokümanlar", pricing: "Fiyatlar", faq: "SSS", start: "Başla", open: "Panele git" },
  hero: { visible: true, title: "Her türden dünya için tek bir backend", text: "Çok oyunculu oyunun için hesaplar, kayıtlar, gerçek zamanlı veri, fizikli odalar ve dosyalar; sunucu yazmadan." },
  stats: {
    visible: false,
    online: "Şu an çevrim içi oyuncu",
    matches: "Son 24 saatte oynanan maç",
    games: "Ansekai'de yayında oyun",
    uptime: "Son 90 günde çalışma süresi",
  },
  highlights: {
    visible: true,
    label: "Şunlarla çalışır",
  },
  quickstart: {
    visible: true,
    title: "Hiçbir şeyden bir odaya üç adımda",
    steps: [
      { title: "Bir oyun aç", text: "Ücretsiz kaydol ve panelde bir oyun aç, sana anahtarını verir.", code: "ansekai.dev" },
      { title: "SDK'yı ekle", text: "Web için npm'den, Godot için AssetLib sekmesinden.", code: "npm install @ansekai/web" },
      { title: "Odada buluş", text: "Bir maç iste, en yakın bölge bir oda açar ve oyuncuların içeride.", code: "await ansekai.rooms.match(\"duel\")" },
    ],
  },
  marquee: {
    visible: true,
    label: "Ansekai üzerinde çalışan oyunlar",
    games: [], // The admin picks real games of this server
  },
  world: {
    visible: true,
    steps: [
      { title: "Oyuncular gelir", text: "Her oyundan girişler, davetler ve yeniden bağlanmalar tek bir kuyrukta toplanır." },
      { title: "Maç kurulur", text: "Aynı oyun modunu bekleyenler, en iyi ping'li bölgede tek bir odaya girer." },
      { title: "Dünyan yayına girer", text: "Her oda yakındaki bir sunucuda başlar ve tur bitene kadar orada kalır." },
    ],
  },
  worlds: {
    visible: true,
    title: "Tek bölüm, iki katman",
    text: "Worlds, kurduğun bölümü odaya yalın şekiller olarak verir. Oda bu pistte gidilen her metreyi izler, kimse turu pit alanından geçip kısaltamaz.",
    steps: [
      { title: "Alıştığın yerde kur", text: "Unity'de, Godot'ta ya da panelin editöründe." },
      { title: "Bir kez dışa aktar", text: "Export Scene duran bütün collider'ları gönderir: kutular, mesh'ler ve arazi." },
      { title: "Her hareket kontrol edilir", text: "Duvardan geçmek, fazla hız ya da ışınlanma geri alınır, kodun da kimin denediğini duyar." },
    ],
    sees: "Oyuncuların gördüğü",
    checks: "Odanın kontrol ettiği",
    wall: "Duvarın içinden",
    back: "Geri alındı",
  },
  games: {
    visible: true,
    title: "Yaptığın oyun için kuruldu",
    cards: [
      { title: "Aksiyon", text: "Hızlı turlar ve arkadaşlar için oda kodları." },
      { title: "Macera", text: "Yarın da yerinde duran kayıtlar ve dünyalar." },
      { title: "RPG", text: "Envanterler, altın ve her hesapta ilerleme." },
      { title: "Hayatta kalma", text: "Ortak üsler, ganimetler ve senin takvimine göre sıfırlamalar." },
    ],
  },
  features: {
    visible: true,
    title: "Oyuncuların beklediği her şey, ilk günden hazır",
    matchmaking: { title: "Eşleştirme", text: "Her oyun modu için bir sıra, en iyi ping'li bölgede bir oda." },
    regions: {
      title: "Dünya çapında bölgeler",
      text: "Bu ağın şu anki bölgeleri, senin tarayıcından ölçülen pinglerle. Oyuncular en yakınına düşer.",
      closest: "Sana en yakın",
      server: "sunucu",
      servers: "sunucu",
      measuring: "ölçülüyor",
      connection: "Bağlantın",
      jitter: "Jitter",
      webtransport: "WebTransport",
      ready: "Hazır",
      missing: "Bu tarayıcıda yok",
    },
    saves: { title: "Bulut kayıtları", text: "İlerleme oyuncuyu her cihazda takip eder." },
    liveOps: { title: "Canlı etkinlikler", text: "Bir sezonu yama çıkarmadan tarayıcıdan yönet.", tiers: ["Günlük görevler", "Sınırlı kostümler", "Çift XP haftası", "Boss haftası", "Sezon finali"] },
    economy: { title: "Ekonomi", text: "Altını, eşyaları ve fiyatları yalnızca sunucudaki kodun değiştirebilir." },
  },
  rooms: {
    visible: true,
    title: "Nişancı oyunlarına yetecek kadar hızlı odalar",
    text: "Oyun kodun sunucuda, oyuncularının yanında bir odada çalışır. Bir atış oyuncunun gördüğü ana göre kontrol edilir ve her oyuncuya sadece değişenler gider.",
    rewind: {
      title: "Gecikme telafisi",
      text: "Oda son bir saniyenin vuruş kutularını tutar ve oyuncunun gördüğü ana geri sarar. Hile yapan biri kendi pinginden daha geriye gidemez.",
      saw: "Gördüğün",
      now: "Şu an olduğu yer",
    },
    ticks: { title: "Saniyede 128 tick", text: "Hızlı bir oda kendi iş parçacığını alır, diğerleri onun tick'lerini geciktiremez." },
    delta: {
      title: "Sadece değişen",
      text: "Bir anahtar bir kez metin olarak, sonra küçük bir sayı olarak gider, bir vektör on iki bayttır.",
      json: "JSON",
      binary: "İkili",
    },
  },
  physics: {
    visible: true,
    title: "Fizik, oyunun karar verildiği yerde",
    text: "3D için Jolt, 2D için Box2D sunucunun içinde. Odalar, döngüler ve eklentiler kendi dünyalarını Luau ile adım adım ilerletir; bir top, bir araba ya da bir kasa istemcinin dediği yerde değil, sunucunun dediği yerde olur.",
    three: {
      title: "Jolt Physics ile 3D",
      text: "Kutular, küreler, silindirler ve kapsüller, raycast'ler, sensörler ve temaslar; bir dünyada 4096 cisme kadar. Açık bir sandığa altınlar ve mücevherler dökülür, her biri sekip döner ve sonunda yerine oturur.",
      engine: "Jolt Physics 5.3",
    },
    two: {
      title: "Box2D ile 2D",
      text: "Platform ve yukarıdan bakışlı oyunlar için: yolundakini iten arabalar, hiç devrilmeyen karakterler ve ince bir duvardan asla geçmeyen mermiler.",
      engine: "Box2D 3.1",
    },
    facts: [
      { title: "Her yerde aynı", text: "Platformlar arası deterministik modda derlenir, aynı adımlar her sunucuda aynı dünyayı verir." },
      { title: "Kendi iş parçacığında", text: "Bir dünya kendi döngüsünün iş parçacığında ilerler, yoğun bir dünya başka oyunların çekirdeklerini almaz." },
      { title: "Görünen bellek", text: "Jolt ve Box2D'nin tuttuğu bellek döngünün belleğine sayılır ve kullanım sayfasında görünür." },
      { title: "Her x86-64 sunucu", text: "SSE4.2'den yenisi yok, son on yılın makinelerinde çalışır." },
    ],
    live: "Yukarıdaki iki sahne, WebAssembly için derlenmiş Jolt ve Box2D; şu an senin tarayıcında çalışıyor.",
  },
  kumi: {
    visible: true,
    title: "Sunucu kodunu Kumi ile çiz",
    text: "Eklentiler, döngüler ve odalar düğümler ve kablolarla çizilebilir. Kumi graftan okunur bir Luau yazar; sunucu bir programcının yazacağı kodun aynısını çalıştırır, sen de istediğin an koda geçip geri dönebilirsin.",
    points: [
      { title: "Her düğüm gerçek", text: "Düğümler sunucunun API'si: oyuncu verisi, realtime, dosyalar, önbellek, odalar ve Jolt ile Box2D fiziği." },
      { title: "Sadece uyan kablolar", text: "Bir kablo yalnızca tipinin uyduğu yere gider. Boşluğa bırakırsan Kumi onu alabilecek düğümleri listeler." },
      { title: "Odayla birlikte çalışır", text: "Graf sunucuda, oyuncularının yanında, odanın her tick'inde çalışır. Fizik aynı adımdadır, yüklenecek bir şey yoktur." },
      { title: "Hata düğümün üstünde", text: "Eksik bir değer kendi düğümünde görünür, sunucunun bir hatası da o satırı yazan düğümü gösterir." },
    ],
    mistake: "Value bir değer bekliyor",
  },
  connections: {
    visible: true,
    title: "Her modül için yolu sen seç",
    text: "Her modül her bağlantıdan cevap verir. Ayarları hangisini istediğini söyler, SDK oraya kendisi geçer, tarayıcı gerektiğinde geri düşer.",
    modes: [
      { name: "HTTP", text: "Basit istekler, açık tutacak bir şey yok.", browsers: "yes", lost: "waits" },
      { name: "WebSocket", text: "Her tarayıcıda çalışan canlı bağlantı.", browsers: "yes", lost: "waits" },
      { name: "WebTransport", text: "Tarayıcıda UDP. Durum datagram olarak gider, geç gelen bir paket yenisini bekletmez.", browsers: "yes", lost: "drops" },
      { name: "TCP", text: "Motorlar için sırayı koruyan canlı bağlantı.", browsers: "no", lost: "waits" },
      { name: "UDP", text: "En düşük gecikme, modül başına güvenilir, sıralı ya da güvenilmez.", browsers: "no", lost: "drops" },
    ],
    browsers: "Tarayıcıda",
    lost: "Kaybolan paket",
    waits: "arkasındakileri bekletir",
    drops: "sadece kendini kaybeder",
    security: "Her yol şifreli",
    ciphers: ["TLS 1.3", "ChaCha20-Poly1305", "AES-256-GCM", "AES-GCM-SIV", "ARIA-256-GCM", "ML-KEM-768 anahtar değişimi"],
  },
  panel: { visible: true, title: "Bütün oyunların tek ekranda", text: "Tüm stüdyo için tek hesap. Kimin çevrim içi olduğunu gör, bir şey bozulunca hemen müdahale et.", online: "Çevrim içi oyuncu", matches: "Süren maç", ping: "Ortanca ping" },
  network: {
    visible: true,
    title: "Çıkış gecesi işin kolay kısmı",
    text: "Odalar oyuncular geldikçe açılır, gidince kapanır. Sakin bir salı, bir çıkış gecesinden daha ucuza gelir.",
    pingTitle: "Bölgelere göre ortanca ping",
    daysTitle: "Son 90 gün",
    operational: "Tüm sistemler çalışıyor",
    uptime: "Çalışma",
    incidents: "Olay",
    longest: "En uzun",
    daysAgo: "90 gün önce",
    today: "Bugün",
    degraded: "Bazı bölgeler çalışmıyor",
    underMaintenance: "Bakım sürüyor",
    noData: "Kontrol edilmedi",
    quiet: "Olay yok",
    regionDown: "{region} yanıt vermiyordu",
    stopped: "Sunucu çalışmıyordu",
    minutes: "{n} dk",
    hours: "{n} sa",
  },
  engine: {
    visible: true,
    title: "Kaputun altında kendi yazdığımız bir motor",
    text: "Tsunagi, Linux io_uring üzerinde çalışan C++ ağ motorumuz.",
    gauges: [
      { value: "1,84M", label: "Saniyede HTTP isteği" },
      { value: "4M", label: "Saniyede alınan UDP paketi" },
      { value: "4,6 µs", label: "Ortalama UDP gecikmesi" },
    ],
    footnote: "16 çekirdekli tek bir makinede loopback üzerinden ölçüldü. Gerçek ağlar kendi gecikmesini ekler.",
  },
  files: {
    visible: true,
    title: "Oyun devam etmeden her kayıt yerine iner",
    text: "Kura, Tsunagi üzerine kurduğumuz dosya deposu. Oyunun onay almadan önce yazma diske ulaşır, bir çökme hiçbir kaydı yutmaz.",
    heading: "Oyun yükle",
    files: "dosya",
    saved: "Kaydedildi",
    slots: [
      { name: "Yuva 1 · küçük dosyalar", value: "Saniyede 23K", label: "4 KB yazma, her biri diske senkron" },
      { name: "Yuva 2 · büyük dosyalar", value: "390 MB/s", label: "8 MB yazma, diskin gidebildiği kadar hızlı" },
      { name: "Yuva 3 · elektrik kesintisinden sonra", value: "%100 geri", label: "Onaylanan her yazma, hiçbir kayıp yok" },
    ],
    footnote: "Kendi başına yaklaşık 400 MB/s yazan tüketici sınıfı tek bir NVMe diskte, 8 döngüyle ölçüldü. Son yuva, senkronlanmayan her şeyi atan bir test dosya sisteminde 20 elektrik kesintisi ve onaylanan 18.524 yazmadır.",
  },
  testing: {
    visible: true,
    title: "Kırmaya çalışarak test edildi",
    text: "Her sürümden önce sunucu sanitizer'lardan ve fuzzer'lardan geçer. Bunlar oyuncuların ilk bulacağı hataları arar: bellek hataları, thread'ler arası yarışlar ve kimsenin beklemediği girdiler.",
    numbers: [
      { value: "150M+", label: "HTTP, WebSocket ve odaların ikili formatının ayrıştırıcılarına gönderilen bozuk girdi" },
      { value: "124K", label: "Sunucu AddressSanitizer altındayken 15 dakikada gelen saldırgan istek ve oda mesajı" },
    ],
    footnote: "AddressSanitizer, UndefinedBehaviorSanitizer ve ThreadSanitizer uçtan uca testlerin üzerinde çalışır. Ayrıştırıcılarda libFuzzer, çalışan bir sunucuya karşı da kendi yazdığımız fuzzer çalışır.",
  },
  developers: {
    visible: true,
    title: "Kuyruktan maça birkaç satır",
    text: "Kuyruğa gir, odayı bekle ve bağlan. Bu adımların arasındaki her şey bizim tarafımızda çalışır.",
    docs: "Dokümanları oku",
  },
  engines: {
    visible: true,
    title: "Motor senin, sunucular bizim",
    text: "Her motorun altında tek bir API. Eklentiler onu her motorun kendi çalışma biçimine getirir.",
    items: [
      { name: "Web", status: "ready", state: "Hazır", text: "Tarayıcı oyunları ve Node için, bağımlılığı olmayan TypeScript. HTTP, WebSocket ve WebTransport.", install: "npm install @ansekai/web", link: "npm", href: "https://www.npmjs.com/package/@ansekai/web" },
      { name: "Godot", status: "ready", state: "Hazır", text: "Godot 4.5 ve sonrası için bir GDExtension. Her çağrı await ile beklenir, odalar sinyallerle konuşur. Windows, macOS, Linux, Android ve iOS.", install: "AssetLib: Ansekai", link: "GitHub", href: "https://github.com/ansekaihq/Ansekai-Godot" },
      { name: "Unity", status: "ready", state: "Hazır", text: "Unity 2021.3 ve sonrası için bir paket, her çağrıda await ile C#. Windows, macOS, Linux, Android, iOS ve WebGL.", install: "Package Manager: Add package from git URL", link: "GitHub", href: "https://github.com/ansekaihq/Ansekai-Unity" },
      { name: "Unreal", status: "soon", state: "Yakında", text: "C++ ve Blueprint destekli eklenti sırada.", install: "", link: "", href: "" },
    ],
  },
  demos: {
    visible: true,
    title: "Ansekai ile yapıldı, hemen oyna",
    text: "Ansekai üzerinde kendi yaptığımız oyunlar. Her odası, kelimesi ve sezonu sana açılan sunucularda çalışıyor.",
    items: [
      {
        name: "Inkpop",
        tags: "Android · Godot · 2-8 oyuncu",
        text: "Bir oyuncu çizer, diğerleri tahmin eder. Sunucunu seç, arkadaşların için kodlu ya da şifreli bir oda aç ve sezonun tablosunda yüksel.",
        uses: "",
        download: "APK'yı indir",
        href: "https://ansekai.dev/api/storage/file?id=7ae5991f-3b35-4c9c-8fa7-56c471a3c40d&key=57e440895f8f4c958b7008e8d63161e2",
        store: "Google Play · Yakında",
      },
    ],
  },
  jams: {
    visible: true,
    title: "Ücretsiz ek limitli game jam'ler",
    text: "Bu jam'lerden birine katıl, jam sürdüğü sürece ücretsiz plandan yüksek limitlerle bir oyun daha aç.",
    until: "{date} tarihine kadar ücretsiz",
    game: "Bir oyun daha",
    rooms: "Aynı anda {count} oda",
    roomTicks: "Odalarda saniyede {count} tick",
    loops: "Aynı anda {count} loop",
    loopTicks: "Loop'larda saniyede {count} tick",
    more: "Jam'i gör",
  },
  stories: {
    visible: false,
    title: "Geliştiriciler ne diyor",
    items: [{ quote: "", name: "", role: "", studio: "" }],
  },
  pricing: {
    visible: true,
    title: "Küçük başla, oyuncularınla seviye atla",
    popular: "En popüler",
    monthly: "Aylık",
    yearly: "Yıllık",
    perMonth: "aylık",
    perYear: "yıllık",
    trial: "{time} boyunca, sonra {every} {price}",
    day: "gün",
    days: "gün",
    week: "hafta",
    weeks: "hafta",
    month: "ay",
    months: "ay",
    plans: [
      { name: "Solo", price: "$0", note: "İlk oyunun için", action: "Ücretsiz başla", perks: ["1 oyun", "1 GB bulut kaydı", "Bellekte 1 MB önbellek", "Saniyede 5 tick ile 1 döngü", "Saniyede 8 tick ile 5 oda", "1 bölgede oda", "Ayda 1 milyon plugin çalıştırma", "Ayda 2 $ kullanım dahil", "50 MB'a kadar dosya", "Sana ait 1 adresten mail", "Tüm modüller, her bağlantı"] },
      { name: "Studio", price: "$49", note: "aylık", action: "Studio'yu seç", perks: ["5 oyun", "50 GB bulut kaydı", "Bellekte 32 MB önbellek", "Saniyede 20 tick ile 5 döngü", "Saniyede 32 tick ile 100 oda", "3 bölgede oda", "Ayda 10 milyon plugin çalıştırma", "Ayda 20 $ kullanım dahil", "1 GB'a kadar dosya", "Oyun başına 5 adresten mail", "Tüm modüller, her bağlantı"] },
      { name: "Live", price: "$299", note: "aylık", action: "Live'a geç", perks: ["Sınırsız oyun", "500 GB bulut kaydı", "Bellekte 256 MB önbellek", "Saniyede 60 tick ile 20 döngü", "Saniyede 128 tick ile 1000 oda", "10 bölgede oda", "Ayda 100 milyon plugin çalıştırma", "Ayda 75 $ kullanım dahil", "5 GB'a kadar dosya", "Oyun başına 100 adresten mail", "Tüm modüller, her bağlantı"] },
    ],
  },
  faq: {
    visible: true,
    title: "Başlamadan önce sorular",
    items: [
      { question: "Hangi oyun motorlarını kullanabilirim?", answer: "Godot, Unity ve web oyunlarının kendi SDK'sı var. Diğer motorlar C ve C++ kütüphanesini kullanabilir, Unreal eklentisi yok." },
      { question: "Kendi oyun sunucusu kodumu çalıştırabilir miyim?", answer: "Evet. Odalar, döngüler ve plugin'ler Luau kodunu bizim sunucularımızda fizik, oyunun verileri ve gecikme telafisiyle çalıştırır. Maç hazır olunca bir oda açılır, tur bitince kapanır." },
      { question: "Tarayıcı oyunu UDP kullanabilir mi?", answer: "Evet, WebTransport ile. Tarayıcı odaya HTTP/3 ile girer ve durumu datagram olarak alır. UDP engelliyse SDK kendiliğinden WebSocket'e geçer." },
      { question: "Her oyun için ayrı hesap gerekir mi?", answer: "Hayır. Tek hesap, planının izin verdiği kadar oyunu tutar; her oyunun oyuncuları, verileri ve anahtarları ayrıdır." },
      { question: "Oyuncu sınırı var mı?", answer: "Hiçbir plan oyuncu saymaz. Planda belirli sayıda açık oda ve bir miktar kullanım vardır; üstünde, senin koyduğun sınıra kadar, oyununun kullandığı kadar ödersin." },
      { question: "Verilerim burada mı kilitli kalır?", answer: "Hayır. Sunucudaki kodun bütün kayıtları okuyabilir. Ansekai açık kaynak, bütün backend'i kendi sunucunda da çalıştırabilirsin." },
      { question: "Bölgeler nasıl çalışır?", answer: "Her oyun için bölgeleri seç. Oyuncular yeri olan en yakın bölgeye düşer." },
    ],
  },
  closing: { visible: true, title: "Oyuncuların bunların hiçbirini görmeyecek", button: "Yapmaya başla" },
  footer: { visible: true, note: "", credit: "Görseller: Luis Zuno'nun Warped City paketi (kamu malı), Quaternius'un Pirate ve Sushi Restaurant kitleri (CC0), knekko'nun Future City 27 paketi (CC0)." },
};

export const defaultContent: Record<Language, LandingContent> = { en: english, tr: turkish };

// The order of the sections on the page, the admin edits them in this order too
export const sectionOrder: SectionId[] = ["seo", "nav", "hero", "stats", "highlights", "quickstart", "jams", "marquee", "world", "worlds", "games", "features", "rooms", "physics", "kumi", "connections", "panel", "network", "engine", "files", "testing", "developers", "engines", "demos", "stories", "pricing", "faq", "closing", "footer"];

function isObject(value: unknown): value is Record<string, unknown> {
  return typeof value === "object" && value !== null && !Array.isArray(value);
}

// The stored copy wins where it has a value of the same shape, so a field added later still shows its default
function merge<Value>(base: Value, stored: unknown): Value {
  if (isObject(base) && isObject(stored)) {
    const result: Record<string, unknown> = { ...base };

    for (const key of Object.keys(base)) {
      result[key] = merge((base as Record<string, unknown>)[key], stored[key]);
    }

    return result as Value;
  }

  if (Array.isArray(base)) {
    return (Array.isArray(stored) ? stored : base) as Value;
  }

  return (typeof stored === typeof base ? stored : base) as Value;
}

// Only what differs from the default, so a default that changes later still reaches a site that never touched it
export function changedFrom(base: unknown, value: unknown): unknown {
  if (isObject(base) && isObject(value)) {
    const changed: Record<string, unknown> = {};

    for (const key of Object.keys(value)) {
      const part = changedFrom(base[key], value[key]);

      if (part !== undefined) {
        changed[key] = part;
      }
    }

    return Object.keys(changed).length > 0 ? changed : undefined;
  }

  return JSON.stringify(base) === JSON.stringify(value) ? undefined : value;
}

export function landingContent(language: Language, stored: unknown): LandingContent {
  return merge(defaultContent[language], isObject(stored) ? stored[language] : undefined);
}
