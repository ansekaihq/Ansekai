import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import styles from "../game.module.css";
import { SdkPicker } from "./sdk-picker";

export const metadata: Metadata = {
  title: "SDK · Anteiku",
};

async function Sdk({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;
  const game = await getGame(gameId);

  if (!game) {
    redirect("/dashboard");
  }

  const { mode, keyExchange } = game.modules.auth;
  const quantum = keyExchange !== "tls";
  const overTls = mode === "http" || mode === "websocket";

  const login = `curl -X POST $ANTEIKU_URL/api/players/login \\
  -H "Content-Type: application/json" \\
  -H "X-Anteiku-Key: ${game.apiKey}" \\
  -d '{"email":"player@example.com","password":"a good password"}'`;

  const web = `import { createClient } from "@anteiku/web";

const anteiku = createClient({
  url: "https://your-server",
  gameKey: "${game.apiKey}",
});

${game.authMethods.guest ? `// A guest plays at once, it can add an email later and keep everything
await anteiku.auth.guest();` : `await anteiku.auth.login("player@example.com", "a good password");`}

await anteiku.data.set("hero", { level: 3 });
const hero = await anteiku.data.get("hero");

anteiku.realtime.subscribe("config/version", (change) => {
  console.log("New version", change.value);
});

const answer = await anteiku.plugins.call("buySword");

const avatar = await anteiku.storage.upload(file, { name: "avatar.png", access: "public" });
await anteiku.data.set("avatar", avatar.id);`;

  const link = `curl -X POST https://$ANTEIKU_HOST:4443/api/link/session \\
  -H "Content-Type: application/json" \\
  -H "X-Anteiku-Key: ${game.apiKey}" \\
  -d '${quantum ? '{"publicKey":"<ML-KEM public key as hex>"}' : "{}"}'`;

  return (
    <>
      <h1 className={styles.title}>SDK</h1>
      <p className={styles.subtitle}>Connect your game client to {game.name}.</p>

      <section className={styles.card}>
        <h2>Game key</h2>
        <p className={styles.hint}>Your game client sends this key to say which game it belongs to.</p>
        <code className={styles.key}>{game.apiKey}</code>
      </section>

      <SdkPicker gameId={game.id} sdks={game.sdks} />

      <section className={styles.card}>
        <h2>Web SDK</h2>
        <p className={styles.hint}>
          For browser games and Node, it lives in SDKs/web until it is published. Every client starts on HTTP and moves to the connection of the module by itself. A browser reaches HTTP, WebSocket and WebTransport, for a module on TCP or UDP it takes what the settings of that module name for browsers.
        </p>
        <pre className={styles.snippet}>
          <code>{web}</code>
        </pre>
      </section>

      <section className={styles.card}>
        <h2>{overTls ? "Any other game" : "Open a session"}</h2>
        <p className={styles.hint}>
          {overTls
            ? "Engine SDKs aren't out yet, any game can call the API over HTTP."
            : `Engine SDKs aren't out yet. This call gives a session id and a key, then the client talks to the ${mode.toUpperCase()} port with sealed messages.${quantum ? " Open the ciphertext with your private key and join it to the key with HKDF-SHA256." : ""}`}
        </p>
        <pre className={styles.snippet}>
          <code>{overTls ? login : link}</code>
        </pre>
      </section>
    </>
  );
}

export default function SdkPage({ params }: PageProps<"/dashboard/games/[gameId]/sdk">) {
  return (
    <Suspense fallback={null}>
      <Sdk params={params} />
    </Suspense>
  );
}
