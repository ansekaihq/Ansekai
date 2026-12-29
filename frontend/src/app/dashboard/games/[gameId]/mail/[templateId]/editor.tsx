"use client";

import Link from "next/link";
import { useRouter } from "next/navigation";
import { useCallback, useEffect, useLayoutEffect, useRef, useState } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { Select } from "@/components/ui/select";
import { contrast, lettersOn } from "@/lib/color";

import { PickTester } from "../../settings/pick-tester";
import type { Tester } from "../../settings/ready";
import { stackOf } from "../fonts";
import { PartView } from "../mail-view";
import view from "../mail-view.module.css";
import { pictureOf } from "../picture";
import {
  codeNames,
  framed,
  hasWords,
  isRightToLeft,
  languageName,
  mostLetters,
  newPart,
  partNames,
  templateErrors,
  type CodeKind,
  type CodeWords,
  type Foot,
  type Part,
  type PartType,
  type Template,
} from "../templates";
import { stageText, testErrors } from "../words";
import { addPart, changePart, contentOf, copyPart, designOf, entity, mostParts, movePart, partsOf, partWith, putPart, removePart, unwritten, useDraft, withParameter, type Draft } from "./draft";
import { LanguagePicker, Layers, Parameters, Settings, WholeMail, type DrawerName } from "./drawers";
import own from "./editor.module.css";
import { Icon } from "./icons";
import { Inspector } from "./inspector";
import { MailText } from "./mail-text";
import { useCarry, type Carried } from "./use-carry";

export type Codes = { kind: CodeKind; words: Record<string, CodeWords> };

type EditorProps = {
  gameId: string;
  start: Draft;
  id: string; // Empty while the template is new
  codes?: Codes; // A mail with a code: its words stay
  feet: Record<string, Foot>;
  today: boolean; // The server of the game knows fonts, QR codes, and addresses and heights of pictures
  account: { id: string; address: string } | null; // The one tests go through
  testers: Tester[]; // Who may get one from an address of ours, empty for an own account
};

type Note = { text: string; bad?: boolean };

const sheetBelow = 1060; // Points of the window: there is no room beside the mail, the components come up from below
const drawerNames: Record<DrawerName, string> = { layers: "Layers", parameters: "Parameters", settings: "Settings" };
const offered = Object.keys(partNames) as PartType[];
const offeredForCodes: PartType[] = ["image", "line", "space"];

const hidesViolet = (color: string) => contrast("#3c2ee0", color) < 4; // The parameters in a text have the color of the letters there
const isTyping = (target: EventTarget | null) => target instanceof HTMLElement && (target.isContentEditable || target.matches("input, textarea, select"));

export function Editor({ gameId, start, id, codes, feet, today, account, testers }: EditorProps) {
  const router = useRouter();
  const { draft, change: edit, undo, redo, canUndo, canRedo } = useDraft(start);
  const [saved, setSaved] = useState({ id, draft: start });
  const [language, setLanguage] = useState(start.language);
  const [picked, setPicked] = useState<number | null>(null);
  const [drawer, setDrawer] = useState<DrawerName | null>(null);
  const [phone, setPhone] = useState(false);
  const [looking, setLooking] = useState(false);
  const [picking, setPicking] = useState(false);
  const [real, setReal] = useState("");
  const [note, setNote] = useState<Note | null>(null);
  const [pending, setPending] = useState(false);
  const [leaving, setLeaving] = useState<string | null>(null); // Where to, once it is sure
  const mail = useRef<HTMLDivElement>(null);
  const stage = useRef<HTMLElement>(null);
  const inspector = useRef<HTMLElement>(null);
  const texts = useRef(new Map<number, (parameter: string) => void>()); // Puts a parameter into the text of a part, by its key
  const root = useRef<HTMLDivElement>(null);
  const guarded = useRef(false); // The history has a step of ours in front, so Back asks before it leaves

  // What went wrong is no longer said once something is changed
  const change = useCallback<typeof edit>(
    (update, group) => {
      edit(update, group);
      setNote((current) => (current?.bad ? null : current));
    },
    [edit],
  );

  const shown = draft.languages.includes(language) ? language : draft.language; // Taken out in the settings or by an undo
  const part = partWith(draft, picked);
  const words = codes?.words[shown];
  const dirty = saved.draft !== draft && JSON.stringify([contentOf(saved.draft), saved.draft.name]) !== JSON.stringify([contentOf(draft), draft.name]);
  const full = partsOf(draft).length >= mostParts;
  const back = `/dashboard/games/${gameId}/mail`;

  function add(type: PartType) {
    if (full) {
      return;
    }

    const added = addPart(draft, type, picked);

    change(() => added.draft);
    setPicked(added.key);
  }

  const { carry, start: take } = useCarry(
    mail,
    draft.rows,
    (carried, spot) => {
      const moved = carried.key === null ? entity(newPart(carried.type)) : partWith(draft, carried.key);

      if (moved) {
        change((now) => putPart(now, moved, spot));
        setPicked(moved.key);
      }
    },
    (carried: Carried) => carried.key === null && add(carried.type),
  );

  const set = useCallback((key: number, update: Partial<Part>, group = "") => change((now) => changePart(now, key, update), group && `${group}-${key}`), [change]);

  const remove = useCallback(
    (key: number) => {
      change((now) => (partWith(now, key)?.role ? now : removePart(now, key)));
      setPicked(null);
    },
    [change],
  );

  function copy(key: number) {
    const copied = copyPart(draft, key);

    if (copied) {
      change(() => copied.draft);
      setPicked(copied.key);
    }
  }

  // The page behind stands still while the editor is open
  useEffect(() => {
    const before = document.documentElement.style.overflow;

    document.documentElement.style.overflow = "hidden";

    return () => {
      document.documentElement.style.overflow = before;
    };
  }, []);

  // Nor can a key reach it: everything beside the way down to the editor is out of reach until it closes
  useEffect(() => {
    const still: Element[] = [];

    for (let node: Element | null = root.current; node && node !== document.body; node = node.parentElement) {
      still.push(...[...(node.parentElement?.children ?? [])].filter((other) => other !== node && !other.hasAttribute("inert") && !["SCRIPT", "STYLE"].includes(other.tagName)));
    }

    still.forEach((other) => other.setAttribute("inert", ""));

    return () => still.forEach((other) => other.removeAttribute("inert"));
  }, []);

  useEffect(() => {
    if (!dirty) {
      return;
    }

    const ask = (event: BeforeUnloadEvent) => event.preventDefault();

    addEventListener("beforeunload", ask);

    return () => removeEventListener("beforeunload", ask);
  }, [dirty]);

  // Back is a step inside of the site and asks nobody. A step of our own lies in front of it while there is something to lose
  useEffect(() => {
    if (dirty && !guarded.current) {
      guarded.current = true;
      window.history.pushState(null, "", window.location.href);
    }

    const stepped = () => {
      if (!guarded.current) {
        return;
      }

      guarded.current = false;

      if (dirty) {
        guarded.current = true;
        window.history.pushState(null, "", window.location.href);
        setLeaving(back);
      } else {
        window.history.back(); // Saved meanwhile, that was only our step
      }
    };

    addEventListener("popstate", stepped);

    return () => removeEventListener("popstate", stepped);
  }, [dirty, back]);

  // What is said goes after a while, what went wrong stays
  useEffect(() => {
    if (!note || note.bad) {
      return;
    }

    const timer = setTimeout(() => setNote(null), 6000);

    return () => clearTimeout(timer);
  }, [note]);

  // The components stand beside the part they are about and go along when the mail is scrolled
  const place = useCallback(() => {
    const panel = inspector.current;
    const around = mail.current?.getBoundingClientRect();
    const box = mail.current?.querySelector<HTMLElement>("[data-picked=true]")?.getBoundingClientRect();

    if (!panel || !around || !box) {
      return;
    }

    if (window.innerWidth < sheetBelow) {
      panel.removeAttribute("style");
      return;
    }

    panel.style.left = `${Math.min(window.innerWidth - panel.offsetWidth - 14, around.right + 58)}px`;
    panel.style.top = `${Math.max(86, Math.min(box.top - 10, window.innerHeight - panel.offsetHeight - 14))}px`;
  }, []);

  useLayoutEffect(place);

  useEffect(() => {
    addEventListener("resize", place);

    return () => removeEventListener("resize", place);
  }, [place]);

  // The mail as the server writes it, with the samples
  useEffect(() => {
    if (!looking) {
      return;
    }

    const stop = new AbortController();
    const timer = setTimeout(async () => {
      try {
        const response = await fetch("/api/game/mail/preview", {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ gameId, language: shown, ...(codes ? { codes: codes.kind, content: designOf(draft) } : { content: contentOf(draft) }) }),
          signal: stop.signal,
        });
        const answer = await response.json();

        if (response.ok) {
          setReal(framed(answer.html));
          setNote((current) => (current?.bad ? null : current));
        } else {
          setNote({ text: templateErrors[answer.error] ?? "The mail didn't load. Try again.", bad: true });
        }
      } catch {
        // The next change asks again
      }
    }, 150);

    return () => {
      clearTimeout(timer);
      stop.abort();
    };
  }, [looking, draft, shown, gameId, codes]);

  async function send(route: string, body: object) {
    const response = await fetch(`/api/game/mail/${route}`, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ gameId, ...body }) });

    return { ok: response.ok, answer: await response.json() };
  }

  async function save(all = false): Promise<string | null> {
    setPending(true);
    setNote(null);

    try {
      const kept = draft;
      const { ok, answer } = codes
        ? await send("codes/save", { kinds: all ? Object.keys(codeNames) : [codes.kind], content: designOf(kept) })
        : await send("template/save", { templateId: saved.id, name: kept.name, content: contentOf(kept) });

      if (!ok) {
        setNote({ text: templateErrors[answer.error] ?? "Saving didn't work. Try again.", bad: true });

        if (answer.error === "invalid_name" || answer.error === "name_taken") {
          setDrawer("settings");
        }

        return null;
      }

      const now = codes ? codes.kind : (answer.template as Template).id;

      setSaved({ id: now, draft: kept });
      setNote({ text: all ? "Saved for all three mails with codes." : codes ? "Saved." : "Saved. Mails that wait keep the version they were written with." });

      if (!codes && saved.id === "") {
        // Only the address changes: a navigation would start the page over, in the middle of a test
        window.history.replaceState(null, "", `${back}/${now}`);
      }

      return now;
    } catch {
      setNote({ text: "Saving didn't work. Try again.", bad: true });
      return null;
    } finally {
      setPending(false);
    }
  }

  async function test(to?: string) {
    const now = dirty || saved.id === "" ? await save() : saved.id;

    if (!now || !account) {
      return;
    }

    setPending(true);
    setNote({ text: to ? `Sending it to ${to}...` : "Sending it to you..." });

    try {
      const { ok, answer } = await send("test", { accountId: account.id, language: shown, ...(codes ? { codes: codes.kind } : { templateId: now }), ...(to ? { to } : {}) });

      if (!ok) {
        setNote({
          text: testErrors[answer.error] ?? "The test didn't start.",
          bad: true,
        });
        return;
      }

      for (let look = 0; look < 180; look++) {
        await new Promise((resolve) => setTimeout(resolve, 700));

        const response = await fetch(`/api/game/mail/test?id=${gameId}&test=${answer.test}`);
        const state = response.ok ? await response.json() : { state: "waiting" };

        if (state.state !== "waiting") {
          setNote(state.state === "sent" ? { text: to ? "It is on its way. Look into the spam folder too." : "Your mail server took it. Look into your inbox." } : { text: stageText(state.stage, state.code), bad: true });
          return;
        }
      }

      setNote({ text: "It is still on its way." });
    } catch {
      setNote({ text: "The test didn't start.", bad: true });
    } finally {
      setPending(false);
    }
  }

  async function putPicture(key: number, file: File) {
    setPending(true);
    setNote(null);

    try {
      const { ok, answer } = await send("image", { data: await pictureOf(file) });

      if (ok) {
        // An undo while it was on its way may have given a picture its URL back
        change((now) => {
          const current = partWith(now, key);

          return current ? changePart(now, key, { image: answer.image, ...(current.type === "image" ? { url: undefined } : {}) }) : now;
        });
      } else {
        setNote({ text: templateErrors[answer.error] ?? "The picture didn't load up. Try again.", bad: true });
      }
    } catch {
      setNote({ text: "This file is no picture a browser can read.", bad: true });
    } finally {
      setPending(false);
    }
  }

  function addLanguage(code: string) {
    change((now) => ({ ...now, languages: [...now.languages, code] }));
    setLanguage(code);
  }

  // The keys an editor has. Typing in a text keeps its own, except for the steps back: the browser knows nothing of a parameter that was put in
  const keys = useRef<(event: KeyboardEvent) => void>(() => undefined);
  const said = (most: number) => setNote({ text: `There is room for ${most} letters in it.`, bad: true });

  // Every way out of the editor goes through here
  const leave = (event: { preventDefault: () => void }, to: string) => {
    if (dirty) {
      event.preventDefault();
      setLeaving(to);
    }
  };

  useEffect(() => {
    keys.current = (event) => {
      const command = event.ctrlKey || event.metaKey;
      const letter = /^[a-z]$/i.test(event.key) ? event.key.toLowerCase() : event.code.replace("Key", "").toLowerCase(); // A Russian keyboard has its Z on another letter
      const target = event.target instanceof Element ? event.target : null;
      const field = !!target?.matches("input:not([type=range], [type=file]), textarea"); // It has steps back of its own
      const elsewhere = looking || !!target?.closest("[data-panel], [role=dialog], [role=listbox], [role=combobox]"); // Keys there mean something else than the part

      if (document.querySelector("dialog[open]")) {
        return;
      }

      if (command && letter === "s") {
        event.preventDefault();

        if (!pending) {
          save();
        }
      } else if (command && (letter === "z" || letter === "y") && !field) {
        event.preventDefault();

        if (letter === "y" || event.shiftKey) {
          redo();
        } else {
          undo();
        }
      } else if (event.key === "Escape") {
        if (picked !== null && inspector.current?.contains(target)) {
          mail.current?.querySelector<HTMLElement>("[data-picked=true]")?.focus(); // Back to the part the components are of
        } else if (isTyping(event.target)) {
          (event.target as HTMLElement).blur();
        } else if (picked !== null) {
          setPicked(null);
        } else {
          setDrawer(null);
        }
      } else if (picked !== null && !elsewhere && event.altKey && (event.key === "ArrowUp" || event.key === "ArrowDown")) {
        event.preventDefault();
        change((now) => movePart(now, picked, event.key === "ArrowUp" ? -1 : 1));
      } else if (picked !== null && !elsewhere && !isTyping(event.target)) {
        if (event.key === "Delete" || event.key === "Backspace") {
          event.preventDefault();
          remove(picked);
        } else if (command && letter === "d") {
          event.preventDefault();
          copy(picked);
        }
      }
    };
  });

  useEffect(() => {
    const pressed = (event: KeyboardEvent) => keys.current(event);

    addEventListener("keydown", pressed);

    return () => removeEventListener("keydown", pressed);
  }, []);

  const foot = feet[shown] ?? feet[shown.split("-")[0]] ?? feet.en;
  const tabs = draft.languages.length <= 4;

  return (
    <div ref={root} className={own.editor} data-lenis-prevent data-drawer={drawer !== null}>
      <header className={own.top}>
        <Link
          className={own.iconButton}
          href={back}
          aria-label="Back to Mail"
          onClick={(event) => leave(event, back)}
        >
          <Icon name="back" />
        </Link>

        {codes ? (
          <h1>{codeNames[codes.kind]}</h1>
        ) : (
          <h1>
            <button type="button" onClick={() => setDrawer("settings")}>
              {draft.name || "Name it"}
            </button>
          </h1>
        )}

        <div className={own.languageBar}>
          {tabs ? (
            <div className={own.segments} role="tablist" aria-label="Language">
              {draft.languages.map((one) => (
                <button key={one} type="button" role="tab" aria-selected={one === shown} onClick={() => setLanguage(one)}>
                  {languageName(one)}
                  {!codes && unwritten(draft, one) && <i className={own.dot} title="Some texts are missing" />}
                </button>
              ))}
            </div>
          ) : (
            <Select label="Language" value={shown} options={draft.languages.map((one) => ({ value: one, label: `${languageName(one)}${unwritten(draft, one) ? " ·" : ""}` }))} onChange={setLanguage} />
          )}
          {!codes && <LanguagePicker draft={draft} label="Add a language" className={own.addLanguage} onAdd={addLanguage} />}
        </div>

        <span className={own.spring} />

        <button className={own.iconButton} type="button" aria-label="Undo" disabled={!canUndo} onClick={undo}>
          <Icon name="undo" />
        </button>
        <button className={own.iconButton} type="button" aria-label="Redo" disabled={!canRedo} onClick={redo}>
          <Icon name="redo" />
        </button>
        <div className={own.segments} role="radiogroup" aria-label="Size of the mail">
          <button type="button" role="radio" aria-checked={!phone} aria-label="Computer" onClick={() => setPhone(false)}>
            <Icon name="computer" />
          </button>
          <button type="button" role="radio" aria-checked={phone} aria-label="Phone" onClick={() => setPhone(true)}>
            <Icon name="phone" />
          </button>
        </div>
        <button className={own.look} type="button" aria-pressed={looking} aria-label="Show it as a player gets it" title="As a player gets it" onClick={() => setLooking(!looking)}>
          <Icon name="eye" />
        </button>
        {account ? (
          <button className={own.quiet} type="button" disabled={pending} onClick={() => (testers.length > 1 ? setPicking(true) : test(testers[0]?.address))}>
            {testers.length > 1 ? "Send a test" : "Send it to me"}
          </button>
        ) : (
          <Link className={own.quiet} href={`/dashboard/games/${gameId}/settings?tab=mail`} onClick={(event) => leave(event, `/dashboard/games/${gameId}/settings?tab=mail`)}>
            Connect an address
          </Link>
        )}
        <button className={own.save} type="button" disabled={pending} onClick={() => save()}>
          {pending ? "One moment..." : "Save"}
        </button>
      </header>

      {!looking && (
        <nav className={own.side} aria-label="Parts and settings">
          <div className={own.dock}>
            <div className={own.offered}>
              {(codes ? offeredForCodes : offered.filter((type) => today || type !== "qr")).map((type) => (
                <button
                  key={type}
                  type="button"
                  aria-label={`Add ${partNames[type]}`}
                  data-tip={partNames[type]}
                  data-carry
                  disabled={full}
                  onPointerDown={(event) => take(event, { type, key: null })}
                  onClick={(event) => event.detail === 0 && add(type)} // From a key or a screen reader, the hand is heard above
                >
                  <Icon name={type} size={20} />
                </button>
              ))}
            </div>
            <hr />
            <div>
              {(codes ? (["layers", "settings"] as const) : (["layers", "parameters", "settings"] as const)).map((name) => (
                <button key={name} type="button" aria-label={drawerNames[name]} data-tip={drawerNames[name]} aria-expanded={drawer === name} onClick={() => setDrawer(drawer === name ? null : name)}>
                  <Icon name={name} size={20} />
                </button>
              ))}
            </div>
          </div>

          {drawer && (
            <section className={own.drawer} data-panel data-lenis-prevent aria-label={drawerNames[drawer]}>
              <header>
                <h2>{drawerNames[drawer]}</h2>
                <button className={own.iconButton} type="button" aria-label="Close" onClick={() => setDrawer(null)}>
                  <Icon name="close" />
                </button>
              </header>
              {drawer === "layers" && <Layers draft={draft} language={shown} words={words} picked={picked} onPick={setPicked} />}
              {drawer === "parameters" && <Parameters draft={draft} today={today} onChange={change} />}
              {drawer === "settings" && !codes && <Settings draft={draft} today={today} onChange={change} onAdd={addLanguage} />}
              {drawer === "settings" && codes && (
                <>
                  <p className={own.hint}>The words are ours, in English and Turkish. A game asks for the language of its player, any other one gets English.</p>
                  <WholeMail draft={draft} today={today} onChange={change} />
                  <button className={own.quiet} type="button" disabled={pending} onClick={() => save(true)}>
                    Use this look for all three
                  </button>
                </>
              )}
            </section>
          )}
        </nav>
      )}

      <main
        ref={stage}
        className={own.stage}
        data-lenis-prevent
        data-drawer={drawer !== null && !looking}
        data-components={!!part && !looking}
        style={{ background: draft.background, color: lettersOn(draft.background) }}
        onScroll={place}
        onPointerDown={(event) => {
          if (event.target instanceof Element && !event.target.closest("[data-mail], [data-subject]")) {
            setPicked(null);
          }
        }}
      >
        {looking ? (
          <iframe className={own.real} data-phone={phone} title="The mail as a player gets it" sandbox="" referrerPolicy="no-referrer" srcDoc={real} />
        ) : (
          <>
            <div className={own.subject} data-subject data-phone={phone} data-plain={hidesViolet(draft.background)}>
              <span>Subject</span>
              {words ? (
                <b>{words.subject}</b>
              ) : (
                <MailText
                  key={shown}
                  label="Subject"
                  value={draft.subject[shown] ?? ""}
                  parameters={draft.parameters}
                  placeholder={(shown !== draft.language && draft.subject[draft.language]) || "Write a subject"}
                  most={150}
                  onChange={(text) => change((now) => ({ ...now, subject: { ...now.subject, [shown]: text } }), `subject-${shown}`)}
                  onFull={said}
                  register={() => undefined}
                />
              )}
            </div>

            <div ref={mail} className={`${view.mail} ${own.sheet}`} data-mail data-phone={phone} dir={isRightToLeft(shown) ? "rtl" : "ltr"} style={{ background: draft.card, color: lettersOn(draft.card), fontFamily: stackOf(draft.font) }}>
              {draft.rows.length === 0 && <p className={own.empty}>Drag something in here</p>}

              {draft.rows.map((row, index) => (
                <div className={`${view.row} ${own.row}`} key={row[0].key} data-row={index}>
                  {row.map((one) => (
                    <div
                      className={`${view.part} ${own.part}`}
                      key={one.key}
                      data-part={one.key}
                      data-picked={one.key === picked}
                      data-carried={carry?.key === one.key}
                      data-plain={hidesViolet(one.fill ?? draft.card)}
                      role="group"
                      aria-label={partNames[one.type]}
                      tabIndex={hasWords(one.type) && !one.role ? -1 : 0}
                      onPointerDown={() => setPicked(one.key)}
                      onFocus={() => setPicked(one.key)}
                    >
                      <PartView part={one} gameId={gameId} parameters={draft.parameters}>
                        {one.role
                          ? words?.[one.role]
                          : hasWords(one.type) && (
                              <MailText
                                key={shown}
                                label={partNames[one.type]}
                                value={one.text?.[shown] ?? ""}
                                parameters={draft.parameters}
                                placeholder={(shown !== draft.language && one.text?.[draft.language]) || "Write here"}
                                most={mostLetters[one.type] ?? 100}
                                lines={one.type === "text"}
                                onChange={(text) =>
                                  change((now) => {
                                    const current = partWith(now, one.key);

                                    return current ? changePart(now, one.key, { text: { ...current.text, [shown]: text } }) : now;
                                  }, `text-${one.key}-${shown}`)
                                }
                                onFull={said}
                                register={(put) => {
                                  if (put) {
                                    texts.current.set(one.key, put);
                                  } else {
                                    texts.current.delete(one.key);
                                  }
                                }}
                              />
                            )}
                      </PartView>
                    </div>
                  ))}

                  {part && row.includes(part) && !carry && (
                    <div className={own.bar} role="toolbar" aria-label={partNames[part.type]}>
                      <button type="button" aria-label="Move, or hold Alt and press up or down" data-carry onPointerDown={(event) => take(event, { type: part.type, key: part.key })}>
                        <Icon name="grip" />
                      </button>
                      {!part.role && (
                        <>
                          <button type="button" aria-label="Duplicate" disabled={full} onClick={() => copy(part.key)}>
                            <Icon name="copy" />
                          </button>
                          <button type="button" aria-label="Delete" onClick={() => remove(part.key)}>
                            <Icon name="trash" />
                          </button>
                        </>
                      )}
                      <button className={own.onlyKeys} type="button" onClick={() => inspector.current?.focus()}>
                        Components
                      </button>
                    </div>
                  )}
                </div>
              ))}

              {carry?.line && <i className={own.line} style={carry.line} />}
            </div>

            {!codes && foot && (
              <p className={own.foot} dir={isRightToLeft(shown) ? "rtl" : "ltr"} style={{ fontFamily: stackOf(draft.font) }}>
                {foot.why}
                <br />
                {account?.address ?? "no-reply@yourgame.com"}
                <br />
                <u>{foot.kind}</u> <u>{foot.address}</u>
              </p>
            )}
          </>
        )}
      </main>

      {part && !looking && (
        <aside ref={inspector} className={own.inspector} data-panel data-lenis-prevent tabIndex={-1} aria-label={`Components of ${partNames[part.type]}`}>
          <Inspector
            key={part.key}
            draft={draft}
            part={part}
            language={shown}
            pending={pending}
            codes={!!codes}
            today={today}
            onChange={(update, group) => set(part.key, update, group)}
            onInsert={(parameter) => texts.current.get(part.key)?.(parameter)}
            onParameter={(kind) => {
              change((now) => withParameter(now, part.key, kind));
              setDrawer("parameters");
            }}
            onPicture={(file) => putPicture(part.key, file)}
          />
        </aside>
      )}

      {carry && (
        <div className={own.ghost} style={{ left: carry.x, top: carry.y }}>
          <Icon name={carry.type} />
          {partNames[carry.type]}
        </div>
      )}

      <p className={own.note} data-bad={note?.bad} data-shown={note !== null} role="status">
        {note?.text}
      </p>

      {picking && <PickTester testers={testers} onPick={test} onClose={() => setPicking(false)} />}
      {leaving !== null && (
        <ConfirmDialog
          title="Leave without saving?"
          subject={codes ? codeNames[codes.kind] : draft.name || "New template"}
          text="What you changed since the last save is gone then."
          action="Leave"
          cancel="Stay"
          onConfirm={() => {
            guarded.current = false;
            router.push(leaving);
          }}
          onClose={() => setLeaving(null)}
        />
      )}
    </div>
  );
}
