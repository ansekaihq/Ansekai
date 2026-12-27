import type { PageContent } from "@/lib/pages/types";

const page: PageContent = {
  checked: "2026-12-26",
  answer:
    "Yes, you can build a turn based or slow multiplayer game on Firebase or Supabase, and both are good at accounts, saves and leaderboards. They stop being enough when positions change many times a second, or when a server has to run the match and decide what happened.",
  sections: [
    {
      heading: "Where they work well",
      blocks: [
        { text: "Card games, board games, puzzles and strategy games with turns send few changes. A player makes a move, the move is stored, the others hear about it. A database with live updates does that well, and you don't run a server for it." },
        { text: "[Google's own Flutter docs](https://docs.flutter.dev/cookbook/games/firestore-multiplayer) draw the same line. They show a multiplayer card game on Firestore. For games with a high tick rate they say Firestore isn't a good fit, and they send you to a dedicated multiplayer server such as Nakama." },
      ],
    },
    {
      heading: "Where they stop being enough",
      blocks: [
        {
          list: [
            "Nothing runs the match. A cloud function is called, answers and ends. It doesn't stay with ten players for five minutes and move a ball.",
            "The client writes the state. Rules can refuse a write, but they don't play the game. If a client says it stands behind the wall, the database stores that.",
            "The number of messages grows fast. Ten players who send ten updates a second make 100 messages a second. The free plan of Supabase allows [100 a second for the whole project](https://supabase.com/docs/guides/realtime/limits).",
            "Writes have a ceiling. Firebase names [1,000 writes a second](https://firebase.google.com/docs/database/usage/limits) for one Realtime Database. It is no hard limit, but above it Firebase may slow your writes down. By our count, ten matches of ten players with ten updates a second reach it. On the paid plan you can split a game over several databases.",
            "Finding opponents is your job. You build the waiting line yourself and make sure two players don't take the same place.",
          ],
        },
      ],
    },
    {
      heading: "Choose Firebase when",
      blocks: [
        {
          list: [
            "You make a phone game with turns, and you want sign in with Apple, Facebook or a phone number.",
            "You also want push messages, crash reports and analytics from one place.",
            "You need to query and sort, for example the hundred best scores of a week.",
          ],
        },
      ],
    },
    {
      heading: "Choose Supabase when",
      blocks: [
        {
          list: [
            "Your game has a lot of data with relations, such as a market, guilds or a level catalogue. SQL is much better at that than keys and values.",
            "You want an open source app backend with a licence that lets you do nearly anything.",
            "The game shares its users with a website.",
          ],
        },
      ],
    },
    {
      heading: "Choose Ansekai when",
      blocks: [
        {
          list: [
            "The server must run the match. A room keeps its variables between ticks and hears every player.",
            "Many small changes have to reach everyone. A room sends each player only what changed since the last step.",
            "You want matchmaking, physics on the server or lag compensation without building them.",
            "Your game is in Godot or Unity and you want an SDK made for the engine.",
          ],
        },
        { text: "You also give things up. Ansekai has three ways to sign in, no SQL, no sorting by score and no analytics. A leaderboard is a list that your server code keeps. It is also much younger than both of them, with few live games so far." },
      ],
    },
    {
      heading: "Side by side",
      blocks: [
        {
          table: {
            head: ["", "Ansekai", "Firebase", "Supabase"],
            rows: [
              ["What it is", "A backend for games", "A backend for apps, run by Google", "A backend for apps on Postgres"],
              ["Source code", "Open: server AGPL-3.0, SDKs MIT", "A Google service", "Open, Apache-2.0"],
              ["Host it yourself", "Yes, one server or many", "No offer on its pricing page", "Yes, with Docker, without some features of the hosted one"],
              ["Sign in", "Email, Google, guest", "Email, phone, Google, Apple, Facebook, anonymous and more", "Email, phone, social logins, passkeys, anonymous"],
              ["Data", "JSON values by key. No queries over players", "Firestore and Realtime Database, with queries", "Postgres with full SQL"],
              ["Live changes", "Realtime Database and the state of a room", "Both databases", "Realtime channels"],
              ["Server code", "Luau: functions, timers, loops and rooms", "Cloud Functions, not on the free plan", "Edge Functions in TypeScript"],
              ["A match on the server", "Yes, rooms with 1 to 128 ticks a second", "No", "No"],
              ["Matchmaking", "A line for each template and region, no skill rating", "You build it", "You build it"],
              ["Godot", "Own plugin, not for web exports", "Community addon", "Community addon"],
              ["Unity", "Own SDK, WebGL too", "SDK for iOS and Android. Desktop is for development only", "A C# client"],
              ["Free plan", "1 game, 5 rooms at once at 8 ticks, 1 GB", "[100 live connections](https://firebase.google.com/pricing), 1 GB stored and 10 GB a month out in the Realtime Database", "[200 live connections](https://supabase.com/pricing), 2 million messages, 500 MB. Paused after a week without activity"],
              ["Paid", "$49 or $299 a month, plus use above the credit, see [Pricing](/#pricing)", "By use, like $5 a GB stored and $1 a GB out in the Realtime Database", "From $25 a month, plus use"],
            ],
          },
        },
        { text: "Prices and limits were looked at on 26 December 2026." },
      ],
    },
    {
      heading: "Can you mix them?",
      blocks: [
        { text: "You can keep your website or your analytics where they are. Sharing one login is the hard part. Ansekai can't sign in a player with a token of Firebase or Supabase, and its server code has no network access. If your players already live in one of them, stay there for a slow game." },
      ],
    },
  ],
  questions: [
    { question: "Is Firebase good for realtime multiplayer games?", answer: "For turns and lobbies, yes. For shooters, racing or anything where players see each other move, no. Google's Flutter docs say Firestore isn't a good fit for high tick rates." },
    { question: "Can Supabase Realtime handle player movement?", answer: "For a few players at a low rate it can. The free plan allows 200 connections and 100 messages a second for a project, the Pro plan 10,000 connections and 2,500 messages. Nothing checks the moves unless you write that part." },
    { question: "Do Firebase and Supabase work with Godot?", answer: "Through community addons: [GodotFirebase](https://github.com/GodotNuts/GodotFirebase) and [godot-engine.supabase](https://github.com/supabase-community/godot-engine.supabase), both with the MIT licence. Neither comes from the company behind the service. Check the date of the last change before you build on one." },
    { question: "Can I self host them?", answer: "Supabase yes, with Docker Compose and support from the community. Managed backups, point in time recovery and some other features are left out. Firebase is a service that Google runs." },
  ],
  related: ["/compare/nakama", "/compare/playfab", "/guides/open-source-game-backend", "/guides/websocket-webrtc-webtransport", "/guides/godot-cloud-saves"],
  sources: [
    { name: "Flutter docs: Firestore for multiplayer, low and high tick rates", url: "https://docs.flutter.dev/cookbook/games/firestore-multiplayer" },
    { name: "Firebase: pricing and free limits", url: "https://firebase.google.com/pricing" },
    { name: "Firebase: Realtime Database limits, writes and connections", url: "https://firebase.google.com/docs/database/usage/limits" },
    { name: "Firebase: ways to sign in", url: "https://firebase.google.com/docs/auth" },
    { name: "Firebase: Unity SDK, desktop is beta and only for development", url: "https://firebase.google.com/docs/unity/setup" },
    { name: "GodotFirebase, community addon", url: "https://github.com/GodotNuts/GodotFirebase" },
    { name: "Supabase: pricing and free limits", url: "https://supabase.com/pricing" },
    { name: "Supabase: Realtime limits by plan", url: "https://supabase.com/docs/guides/realtime/limits" },
    { name: "Supabase: Edge Functions", url: "https://supabase.com/docs/guides/functions" },
    { name: "Supabase: anonymous and other sign in", url: "https://supabase.com/docs/guides/auth/auth-anonymous" },
    { name: "Supabase: self hosting and what is left out", url: "https://supabase.com/docs/guides/self-hosting" },
    { name: "Supabase: licence and client libraries", url: "https://github.com/supabase/supabase" },
    { name: "godot-engine.supabase, community addon", url: "https://github.com/supabase-community/godot-engine.supabase" },
    { name: "Ansekai: rooms", url: "https://docs.ansekai.dev/rooms" },
    { name: "Ansekai: plans and prices", url: "https://docs.ansekai.dev/plans-and-billing" },
  ],
};

export default page;
