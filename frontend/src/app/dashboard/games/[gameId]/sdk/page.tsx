import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import styles from "../game.module.css";
import { SdkPicker } from "./sdk-picker";

export const metadata: Metadata = {
  title: "SDK · Ansekai",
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

  const login = `curl -X POST https://ansekai.dev/api/players/login \\
  -H "Content-Type: application/json" \\
  -H "X-Ansekai-Key: ${game.apiKey}" \\
  -d '{"email":"player@example.com","password":"a good password"}'`;

  const web = `import { createClient } from "@ansekai/web";

const ansekai = createClient({
  url: "https://ansekai.dev",
  gameKey: "${game.apiKey}",
});

${game.authMethods.guest ? `// A guest plays at once, it can add an email later and keep everything
await ansekai.auth.guest();` : `await ansekai.auth.login("player@example.com", "a good password");`}

await ansekai.data.set("hero", { level: 3 });
const hero = await ansekai.data.get("hero");

ansekai.realtime.subscribe("config/version", (change) => {
  console.log("New version", change.value);
});

const answer = await ansekai.plugins.call("buySword");

const avatar = await ansekai.storage.upload(file, { name: "avatar.png", access: "public" });
await ansekai.data.set("avatar", avatar.id);`;

  const native = `#include <ansekai/ansekai.h>
#include <stdio.h>

static void done(void *user, const ansekai_result *result)
{
    if (result->error) {
        printf("failed: %s\\n", result->error);
    }
}

int main(void)
{
    ansekai_options options;
    ansekai_options_init(&options);
    options.url = "https://ansekai.dev";
    options.game_key = "${game.apiKey}";
    options.storage_path = "ansekai.json"; // The session stays here between runs

    ansekai_client *client = ansekai_create(&options);

    ${game.authMethods.guest ? "ansekai_guest(client, done, NULL);" : 'ansekai_login(client, "player@example.com", "a good password", done, NULL);'}
    ansekai_call(client, "data.set", "{\\"key\\":\\"hero\\",\\"value\\":{\\"level\\":3}}", done, NULL);
    ansekai_upload_file(client, "saves/slot1.bin", "{\\"folder\\":\\"saves\\"}", done, NULL);

    while (playing()) {
        ansekai_poll(client); // The callbacks run here, on the thread of the game
    }

    ansekai_destroy(client);
}`;

  const unity = `using ansekai;
using UnityEngine;

public class Game : MonoBehaviour
{
    // An AnsekaiBehaviour on the same object, with the address of your site and the game key ${game.apiKey}
    [SerializeField] AnsekaiBehaviour ansekai_;

    async void Start()
    {
        var client = ansekai_.client;
        var result = await client.auth.${game.authMethods.guest ? "guest_async()" : 'login_async("player@example.com", "a good password")'};

        if (!result.ok)
        {
            Debug.Log(result.error);
            return;
        }

        await client.data.set_async("hero", JsonValue.make_object().set("level", 3));
        var matched = await client.rooms.match_async("duel");
    }
}`;

  const godot = `@onready var ansekai: AnsekaiClient = $Ansekai

func _ready():
	ansekai.url = "https://ansekai.dev"
	ansekai.game_key = "${game.apiKey}"

	var result = await ansekai.${game.authMethods.guest ? "guest()" : 'login("player@example.com", "a good password")'}.done

	if not result.ok:
		print(result.error)
		return

	await ansekai.request("data.set", {"key": "hero", "value": {"level": 3}}).done
	var room = await ansekai.find_match("duel").done`;

  const link = `curl -X POST https://ansekai.dev:4443/api/link/session \\
  -H "Content-Type: application/json" \\
  -H "X-Ansekai-Key: ${game.apiKey}" \\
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
          For browser games and Node, install it with npm install @ansekai/web, or load it from jsDelivr, unpkg or esm.sh. Every client starts on HTTP and moves to the connection of the module by itself. A browser reaches HTTP, WebSocket and WebTransport, for a module on TCP or UDP it takes what the settings of that module name for browsers.
        </p>
        <pre className={styles.snippet}>
          <code>{web}</code>
        </pre>
      </section>

      <section className={styles.card}>
        <h2>Native SDK</h2>
        <p className={styles.hint}>
          For games in C and C++, and any engine that can call C. It lives in github.com/ansekaihq/Ansekai-Native and builds with CMake for Windows, macOS, Linux, Android and iOS. It reaches every connection a module can take: HTTP, WebSocket, WebTransport, TCP and UDP, and its TLS keeps the key safe from a quantum computer too. Every call follows its module, the bytes of files too: a WebSocket of their own or a stream of WebTransport.
        </p>
        <pre className={styles.snippet}>
          <code>{native}</code>
        </pre>
      </section>

      <section className={styles.card}>
        <h2>Unity</h2>
        <p className={styles.hint}>
          {game.sdks.includes("unity") || game.sdks.includes("unity-webgl")
            ? `For Unity 2021.3 and newer, on Windows, macOS, Linux, Android, iOS and WebGL. In the Package Manager choose Add package from git URL and enter github.com/ansekaihq/Ansekai-Unity.git#upm/v1.0.0, then put an AnsekaiBehaviour on an object. Every call has an await twin. ${game.sdks.includes("unity") ? "" : "Unity is off for this game, its calls are refused outside WebGL. "}${game.sdks.includes("unity-webgl") ? "" : "Unity WebGL is off, a WebGL build is refused."}`
            : "Unity and Unity WebGL are off for this game, their calls are refused. Turn them on above when your game ships the package."}
        </p>
        <pre className={styles.snippet}>
          <code>{unity}</code>
        </pre>
      </section>

      <section className={styles.card}>
        <h2>Godot</h2>
        <p className={styles.hint}>
          {game.sdks.includes("godot")
            ? "For Godot 4.5 and newer. Install Ansekai from the AssetLib tab of the editor, or copy addons/ansekai from a release of github.com/ansekaihq/Ansekai-Godot. Add an AnsekaiClient node, every call returns a request to await, rooms and the Realtime Database talk in signals."
            : "Godot is off for this game, its calls are refused. Turn it on above when your game ships the plugin."}
        </p>
        <pre className={styles.snippet}>
          <code>{godot}</code>
        </pre>
      </section>

      <section className={styles.card}>
        <h2>{overTls ? "Any other game" : "Open a session"}</h2>
        <p className={styles.hint}>
          {overTls
            ? "Unreal comes next, the native SDK works inside it through C meanwhile, and any game can call the API over HTTP."
            : `Unreal comes next, the native SDK works inside it through C meanwhile. Without it, this call gives a session id and a key, then the client talks to the ${mode.toUpperCase()} port with sealed messages.${quantum ? " Open the ciphertext with your private key and join it to the key with HKDF-SHA256." : ""}`}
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
