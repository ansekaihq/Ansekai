"use client";

import Link from "next/link";
import { useEffect, useState } from "react";

import type { Account } from "../../settings/mail-accounts";
import { askReady, readersOf, type Tester } from "../../settings/ready";
import { SmallMail } from "../mail-view";
import { isCodeKind, isOfToday, starters, type Content, type Template, type TemplatesPage } from "../templates";
import { keyed, type Draft } from "./draft";
import { Editor, type Codes } from "./editor";
import own from "./editor.module.css";
import { Icon } from "./icons";

type Ready = { page: TemplatesPage; account: { id: string; address: string } | null; testers: Tester[]; draft: Draft | null; codes?: Codes };

const draftOf = (name: string, content: Content): Draft => ({ ...content, name, rows: keyed(content.rows) });

// Fetches what the editor needs. A new template starts with one of ours, nobody likes an empty page
export function OpenEditor({ gameId, templateId }: { gameId: string; templateId: string }) {
  const [ready, setReady] = useState<Ready | null>(null);
  const [error, setError] = useState("");
  const back = `/dashboard/games/${gameId}/mail`;

  useEffect(() => {
    let here = true;

    async function load() {
      const stored = templateId !== "new" && !isCodeKind(templateId);
      const [mail, list, one] = await Promise.all([
        fetch(`/api/game/mail?id=${gameId}`),
        fetch(`/api/game/mail/templates?id=${gameId}`),
        stored ? fetch(`/api/game/mail/template?id=${gameId}&template=${encodeURIComponent(templateId)}`) : null,
      ]);

      if (!mail.ok || !list.ok || (one && !one.ok)) {
        throw new Error("not there");
      }

      const accounts = (await mail.json()).accounts as Account[];
      const page = (await list.json()) as Partial<TemplatesPage>;

      if (!isOfToday(page)) {
        throw new Error("an older server");
      }

      const template = one ? ((await one.json()).template as Template) : null;
      const kind = isCodeKind(templateId) ? page.codes.find((code) => code.kind === templateId) : undefined;
      const account = accounts.find((item) => item.main) ?? accounts[0] ?? null;
      const testers = account?.kind === "ready" ? readersOf(await askReady(gameId)) : [];

      if (here) {
        setReady({
          page,
          account: account && { id: account.id, address: account.address },
          testers,
          draft: template
            ? draftOf(template.name, template.content)
            : kind
              ? draftOf("", { ...kind.content, subject: {}, languages: ["en", "tr"], language: "en", missing: "default", warn: true, parameters: [] })
              : null,
          codes: kind && { kind: kind.kind, words: kind.words },
        });
      }
    }

    load().catch(() => here && setError("This mail didn't load. It may be gone, or the server of this game is being updated. Try again in a few minutes."));

    return () => {
      here = false;
    };
  }, [gameId, templateId]);

  if (error) {
    return (
      <div className={own.gate}>
        <p>{error}</p>
        <Link className={own.save} href={back}>
          Back to Mail
        </Link>
      </div>
    );
  }

  if (!ready) {
    return <div className={own.gate} aria-busy="true" />;
  }

  if (!ready.draft) {
    return (
      <div className={own.gate}>
        <Link className={`${own.iconButton} ${own.gateBack}`} href={back} aria-label="Back to Mail">
          <Icon name="back" />
        </Link>
        <h1>Start with</h1>
        <ul className={own.starters}>
          {starters.map((starter) => (
            <li key={starter.id}>
              <button type="button" onClick={() => setReady({ ...ready, draft: draftOf(starter.name, structuredClone(starter.content)) })}>
                <SmallMail gameId={gameId} design={starter.content} language="en" parameters={starter.content.parameters} />
                <b>{starter.label}</b>
              </button>
            </li>
          ))}
        </ul>
      </div>
    );
  }

  return <Editor gameId={gameId} id={templateId === "new" ? "" : templateId} start={ready.draft} codes={ready.codes} feet={ready.page.feet} today={!!ready.page.fonts} account={ready.account} testers={ready.testers} />;
}
