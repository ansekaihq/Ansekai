// The watcher of the servers: it runs on Cloudflare, so it tells you when a server or its whole machine is down,
// which the server itself never can. Every minute it asks /api/health of every server, a server that fails three asks
// in a row is a problem, told on Telegram, Discord and by email when it starts, every half hour while it holds and once when it is over

const kTries = 3;
const kTryEvery = 20_000; // Between two asks of a server that failed, a restart of systemd fits in it
const kAskTimeout = 10_000;
const kRemindEvery = 30 * 60_000;

export default {
  async scheduled(_event, env, context) {
    context.waitUntil(watch(env));
  },

  // Nothing to see from outside, the state stays private
  async fetch() {
    return new Response("Not found", { status: 404 });
  },
};

export async function watch(env, sleep = (ms) => new Promise((done) => setTimeout(done, ms))) {
  const servers = (env.SERVERS ?? "")
    .split(",")
    .map((server) => server.trim().replace(/\/+$/, ""))
    .filter(Boolean);
  const before = (await env.STATE.get("state", "json")) ?? {};
  const after = {};
  const now = Date.now();

  const results = await Promise.all(servers.map((server) => check(server, sleep)));

  for (const [index, server] of servers.entries()) {
    const result = results[index];
    const known = before[server];

    if (result.ok) {
      if (known) {
        await send(env, "Resolved", `${server} answers again`, `It was down for ${minutes(now - known.since)}.`);
      }

      continue;
    }

    if (!known) {
      after[server] = { since: now, toldAt: now };
      await send(env, "Problem", `${server} is down`, result.why);
    } else if (now - known.toldAt >= kRemindEvery) {
      after[server] = { since: known.since, toldAt: now };
      await send(env, "Still a problem", `${server} is down`, `${result.why}\nDown for ${minutes(now - known.since)}.`);
    } else {
      after[server] = known;
    }
  }

  // Free KV takes a thousand writes a day, a minute that changed nothing writes nothing
  if (JSON.stringify(after) !== JSON.stringify(before)) {
    await env.STATE.put("state", JSON.stringify(after));
  }
}

// Three asks a little apart, a server that answers one of them lives
async function check(server, sleep) {
  let why = "";

  for (let attempt = 0; attempt < kTries; attempt++) {
    if (attempt > 0) {
      await sleep(kTryEvery);
    }

    try {
      const response = await fetch(`${server}/api/health`, { signal: AbortSignal.timeout(kAskTimeout), headers: { "User-Agent": "ansekai-watch" } });

      if (response.ok) {
        return { ok: true };
      }

      const body = await response.json().catch(() => ({}));
      why = Array.isArray(body.failing) ? `It answers ${response.status}, failing: ${body.failing.join(", ")}.` : `It answers ${response.status}.`;
    } catch (error) {
      why = error?.name === "TimeoutError" ? `No answer in ${kAskTimeout / 1000} s.` : `It can't be reached: ${error?.message ?? error}.`;
    }
  }

  return { ok: false, why };
}

function minutes(ms) {
  const total = Math.max(1, Math.round(ms / 60_000));

  return total < 60 ? `${total} min` : `${Math.floor(total / 60)} h ${total % 60} min`;
}

// To every channel that is set, one that fails doesn't stop the others
async function send(env, state, title, detail) {
  const text = `${state}: ${title}\n${detail}\n(ansekai-watch)`;
  const sends = [];

  if (env.TELEGRAM_TOKEN && env.TELEGRAM_CHAT) {
    sends.push(post(`https://api.telegram.org/bot${env.TELEGRAM_TOKEN}/sendMessage`, { chat_id: env.TELEGRAM_CHAT, text }));
  }

  if (env.DISCORD_WEBHOOK) {
    sends.push(post(env.DISCORD_WEBHOOK, { content: text }));
  }

  if (env.EMAIL && env.EMAIL_FROM && env.EMAIL_TO) {
    sends.push(mail(env, `${state}: ${title}`, text));
  }

  const results = await Promise.allSettled(sends);

  for (const result of results) {
    if (result.status === "rejected") {
      console.error("an alert couldn't be sent:", result.reason?.message ?? result.reason);
    }
  }
}

async function post(url, body) {
  const response = await fetch(url, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) });

  if (!response.ok) {
    throw new Error(`${new URL(url).host} answered ${response.status}`);
  }
}

async function mail(env, subject, text) {
  const { EmailMessage } = await import("cloudflare:email");
  const raw = [
    `From: Ansekai watch <${env.EMAIL_FROM}>`,
    `To: ${env.EMAIL_TO}`,
    `Subject: ${subject}`,
    `Message-ID: <${crypto.randomUUID()}@${env.EMAIL_FROM.split("@")[1]}>`,
    `Date: ${new Date().toUTCString()}`,
    "MIME-Version: 1.0",
    "Content-Type: text/plain; charset=utf-8",
    "",
    text,
  ].join("\r\n");

  await env.EMAIL.send(new EmailMessage(env.EMAIL_FROM, env.EMAIL_TO, raw));
}
