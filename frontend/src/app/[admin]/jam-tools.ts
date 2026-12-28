import { useEffect, useRef, type RefObject } from "react";

import { dictionaries, type Dictionary, type Language } from "@/lib/i18n";
import { endText, type AdminJam, type JamLimits, type JamState } from "@/lib/jams";

export type JamWords = Dictionary["admin"]["jamWords"];

// What the server says, or why it says nothing: the code tells which field is wrong, the text is for the admin
export type Answer<Body> = { ok: true; body: Body } | { ok: false; code: string; text: string };
export type Ask = <Body>(path: string, send?: object) => Promise<Answer<Body>>;

export const localeOf = (language: Language) => (language === "tr" ? "tr-TR" : "en-US");

// Every call of the jams goes through here, so each problem has its words in one place
export function jamServer(adminPath: string, words: JamWords, language: Language): Ask {
  return async <Body>(path: string, send?: object): Promise<Answer<Body>> => {
    try {
      const response = await fetch(`/api/admin/jams${path}`, {
        method: send ? "POST" : "GET",
        headers: { "X-Ansekai-Admin": adminPath, ...(send ? { "Content-Type": send instanceof Blob ? send.type : "application/json" } : {}) },
        body: send instanceof Blob ? send : send && JSON.stringify(send),
        cache: "no-store",
      });
      const body = (await response.json().catch(() => null)) as (Body & { error?: string; retryAfter?: number }) | null;

      if (response.ok && body) {
        return { ok: true, body };
      }

      const code = body?.error ?? "";

      if (response.status === 429) {
        const seconds = Math.max(1, Math.ceil(body?.retryAfter ?? 60));
        const format = new Intl.RelativeTimeFormat(localeOf(language));

        return { ok: false, code, text: words.wait.replace("{time}", seconds < 90 ? format.format(seconds, "second") : format.format(Math.ceil(seconds / 60), "minute")) };
      }

      return { ok: false, code, text: words.errors[code] ?? words.failed };
    } catch {
      return { ok: false, code: "", text: words.offline };
    }
  };
}

export function stateOf(jam: AdminJam): JamState {
  return jam.over ? "over" : !jam.open ? "closed" : jam.members >= jam.seats ? "full" : "open";
}

// A moment in the time of this browser
export function whenOf(iso: string, language: Language) {
  return new Date(iso).toLocaleString(localeOf(language), { day: "numeric", month: "short", year: "numeric", hour: "2-digit", minute: "2-digit" });
}

// What a jam gives as a part of a sentence, what it leaves to the plan isn't in it
export function givesOf(limits: JamLimits, words: JamWords, language: Language) {
  const line = (count: number, ticks: number, [one, many, all]: readonly string[]) => {
    const what = count === 0 ? all : count === 1 ? one : many.replace("{count}", String(count));

    return ticks > 0 ? words.gives.at.replace("{what}", what).replace("{ticks}", String(ticks)) : what;
  };
  const parts = [
    ...(limits.loops || limits.loopTicks ? [line(limits.loops, limits.loopTicks, words.gives.loops)] : []),
    ...(limits.rooms || limits.roomTicks ? [line(limits.rooms, limits.roomTicks, words.gives.rooms)] : []),
  ];

  return parts.length > 0 ? words.gives.line.replace("{what}", new Intl.ListFormat(localeOf(language)).format(parts)) : words.gives.game;
}

// The mail the admin sends to the host. It is in English whatever the language of the panel is, jams have people from everywhere
export function hostMail(jam: AdminJam) {
  return [
    "Hi,",
    `Everybody who joined ${jam.name} can have ${givesOf(jam.limits, dictionaries.en.admin.jamWords, "en")} on Ansekai, until ${endText(jam.endsAt)}. It costs nothing.`,
    `Could you mail this link to everybody who joined the jam?${jam.itch ? " The edit page of the jam on itch.io has a tool that mails all of them." : ""}`,
    jam.link,
    jam.itch ? "Who opens it makes an account, signs in with itch.io and has a place." : "Who opens it makes an account and has a place.",
    `Please don't post the link in public. The code of the jam is in it, so anybody who sees it could take one of the ${jam.seats} places.`,
    "Thank you!",
  ].join("\n\n");
}

// A question or a request takes the focus away from the button that started it, the end of it gives the focus back.
// A button that is gone by then leaves it to the other place
export function useFocusBack(waiting: boolean, otherwise?: RefObject<HTMLElement | null>) {
  const from = useRef<HTMLElement | null>(null);

  useEffect(() => {
    if (waiting || !from.current) {
      return;
    }

    (from.current.isConnected ? from.current : otherwise?.current)?.focus({ preventScroll: true });
    from.current = null;
  }, [waiting, otherwise]);

  return (button: HTMLElement) => {
    from.current = button;
  };
}
