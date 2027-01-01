import type { PageContent } from "@/lib/pages/types";

const page: PageContent = {
  answer:
    "You need a Linux server with root access, a domain and a mail server, and then one command installs the backend. After that the work is yours: updates, backups, open ports, and being there when something stops. This page goes through all of it with Ansekai, and says when another backend is easier to host.",
  sections: [
    {
      heading: "Should you host it yourself?",
      blocks: [
        { text: "Good reasons to do it:" },
        {
          list: [
            "Your players' data has to stay on a machine you control.",
            "You want to read or change the code of the server.",
            "You want a fixed bill for a server and no plan limits.",
            "You want your game to go on whatever happens to the company behind the backend.",
          ],
        },
        { text: "Reasons against it: nobody on your team knows Linux, nobody can look at the server on a weekend, or you need servers near players in several parts of the world from the first day. A hosted service is the better choice then." },
      ],
    },
    {
      heading: "What the server needs",
      blocks: [
        {
          table: {
            head: ["", "For Ansekai"],
            rows: [
              ["System", "Debian 13 or Ubuntu 26.04, Linux 6.0 or newer"],
              ["Processor", "x86-64 or arm64, 4 cores for the build"],
              ["Memory", "8 GB for the build, about 2 GB stay in use after it"],
              ["Access", "SSH as root"],
              ["Domain", "One name whose A record points to the server before you start"],
              ["Mail", "An SMTP server. The panel sends codes by mail to sign in"],
            ],
          },
        },
        { text: "Take a fresh server that does nothing else. [The README of the installer](https://github.com/ansekaihq/Ansekai/blob/main/deploy/README.md) has every option. The installer sets up the backend, the panel, PostgreSQL, a nightly backup of the database, and Caddy with a certificate from Let's Encrypt. It builds from source. There is no Docker image and no version for Windows." },
      ],
    },
    {
      heading: "Install it",
      blocks: [
        {
          steps: [
            "Point your domain, like `play.example.com`, to the address of the server.",
            "On your own computer, where you have bash, ssh and rsync, clone the three repositories into one folder.",
            "Run `push.sh` from that folder. It copies the code over SSH and builds everything on the server, so the first run takes a while.",
            "Fill in the mail server in `/etc/ansekai/ansekai.env` on the server, in the lines that start with `ANSEKAI_SMTP_`, and restart the backend.",
            "Open a tunnel to the server and go to `http://localhost:3000/setup`. Until the setup is done, the site answers only the server itself.",
            "Type the setup code the installer printed at its end, pick Main and make the admin account. Turn on \"No limits for anyone\" if the server is only for you.",
            "Write down the address of the admin side. It is shown at the end.",
          ],
        },
        { label: "Shell", code: `git clone https://github.com/ansekaihq/Ansekai.git
git clone https://github.com/ansekaihq/Tsunagi.git
git clone https://github.com/ansekaihq/Kura.git

Ansekai/deploy/push.sh root@203.0.113.10 --domain play.example.com --email you@example.com --region Europe` },
        { label: "Shell", code: `# On the server, after the mail settings
systemctl restart ansekai-backend

# On your computer, for the setup page
ssh -L 3000:127.0.0.1:3000 root@203.0.113.10` },
      ],
    },
    {
      heading: "Open the ports",
      blocks: [
        { text: "The installer opens them in the firewall of the server. If your provider has a firewall of its own, open the same ones there." },
        {
          table: {
            head: ["Port", "For"],
            rows: [
              ["22 TCP", "SSH, for you"],
              ["80 TCP, 443 TCP and UDP", "The site, the panel and the API"],
              ["4443 TCP and UDP", "Game clients over HTTPS and WebTransport"],
              ["4001 TCP", "Game clients over TCP"],
              ["4002 UDP", "Game clients over UDP"],
            ],
          },
        },
      ],
    },
    {
      heading: "Point your game at it",
      blocks: [
        { text: "Make a game in your panel, copy its key from the SDK page and use your own domain as the url. This is the only thing that changes in a game. In Godot:" },
        { label: "GDScript", code: `ansekai.url = "https://play.example.com"
ansekai.game_key = "key from the SDK page of the panel"` },
      ],
    },
    {
      heading: "What you look after from now on",
      blocks: [
        {
          list: [
            "Backups. The database is saved every night and the last 14 days stay, but on the same machine. `deploy/restore.sh` on your computer sets up locked copies: with two servers each one keeps them for the other, with the files of players, and only your key opens them. With one server your computer fetches them, without the files of players: copy `/var/lib/ansekai/storage` to another place yourself. Open a copy every week or two.",
            "Updates. Pull the three repositories and run `push.sh` with the address of the server again. The backend restarts at the end, and rooms that are open end with it, so pick a quiet hour.",
            "Watching it. `/api/health` answers 200 when all is well and 503 when the database or the disk has a problem. Let a service outside your server ask it. The admins can get alerts by email, Telegram and Discord.",
            "The system. Security updates of Debian or Ubuntu are your job as well.",
            "Outages. A game lives on one server. When that server is down, the game is down until it is back.",
          ],
        },
      ],
    },
    {
      heading: "Other backends you can host",
      blocks: [
        {
          list: [
            "[Nakama](/compare/nakama) runs in Docker or as a single binary, next to CockroachDB or another database that speaks the protocol of Postgres. It is easier to install than Ansekai. Several nodes as one cluster are part of its paid Enterprise version.",
            "[Colyseus](/compare/colyseus) is a Node.js app, so it runs wherever Node.js runs. For more than one process it needs Redis.",
            "[Talo](https://docs.trytalo.com/docs/selfhosting/overview) comes with Docker Compose files. It has accounts, leaderboards, saves, friends and chat, and says itself that fast shooters are not ideal for it.",
            "[Supabase](/compare/firebase-and-supabase) runs in Docker as well. It is a general backend with Postgres, not one for matches.",
          ],
        },
      ],
    },
  ],
  questions: [
    { question: "Is self hosting Ansekai free?", answer: "Yes. The server is open source under the AGPL-3.0 and there is no licence fee. You pay for your server, your domain and your mail. With \"No limits for anyone\" turned on, no account has plan limits or a bill. Technical limits, like the size of a value, stay." },
    { question: "Do I have to publish the code of my game?", answer: "No. The SDKs are under MIT, so a game that ships them can stay closed. If you change the server and let others use it over a network, the AGPL asks you to offer them the source of your changed server." },
    { question: "Can I start with one server and add more later?", answer: "Yes. More servers join with a code from the Network page of the admin side. Each new game picks a region and lives on one server there for good. Its rooms can also run in other regions." },
    { question: "Does it run on Windows or on shared web hosting?", answer: "No. It needs a whole Linux server with root access. A virtual server from any provider is enough if it has the memory for the build." },
  ],
  related: ["/guides/open-source-game-backend", "/compare/nakama", "/compare/playfab", "/guides/godot-player-accounts"],
  sources: [
    { name: "Running Ansekai on a server", url: "https://github.com/ansekaihq/Ansekai/blob/main/deploy/README.md" },
    { name: "Licence of the Ansekai server", url: "https://github.com/ansekaihq/Ansekai/blob/main/LICENSE" },
    { name: "Nakama on GitHub", url: "https://github.com/heroiclabs/nakama" },
    { name: "Nakama docs: Architecture, clusters", url: "https://heroiclabs.com/docs/nakama/getting-started/architecture/" },
    { name: "Colyseus docs: Scalability", url: "https://docs.colyseus.io/scalability" },
    { name: "Talo docs: Self-hosting", url: "https://docs.trytalo.com/docs/selfhosting/overview" },
    { name: "Talo: Multiplayer", url: "https://trytalo.com/multiplayer" },
    { name: "Supabase docs: Self-hosting", url: "https://supabase.com/docs/guides/self-hosting" },
  ],
};

export default page;
