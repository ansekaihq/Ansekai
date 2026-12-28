import { useCallback, useState } from "react";

import { hasWords, newPart, type Content, type Design, type ParameterKind, type Part, type PartType, type Texts } from "../templates";

// A part with a number that stays with it wherever it goes
export type Entity = Part & { key: number };
export type Draft = Omit<Content, "rows"> & { name: string; rows: Entity[][] };

// Between two rows, or beside the parts of one
export type Spot = { at: number } | { row: number; column: number };

export const mostBeside = 3;
export const mostParts = 30;

const mostSteps = 100;
const pause = 1500; // Milliseconds: typing goes back in pieces and not letter by letter

let lastKey = 0;

export const entity = (part: Part): Entity => ({ ...part, key: ++lastKey });
export const keyed = (rows: Part[][]) => rows.map((row) => row.map(entity));
export const partsOf = (draft: Draft) => draft.rows.flat();
export const partWith = (draft: Draft, key: number | null) => partsOf(draft).find((part) => part.key === key);

const plain = (rows: Entity[][]): Part[][] => rows.map((row) => row.map(({ key, ...part }) => (void key, part)));

const onlyIn = (texts: Texts, languages: string[]) =>
  Object.fromEntries(
    Object.entries(texts)
      .filter(([language, text]) => languages.includes(language) && text.trim() !== "")
      .map(([language, text]) => [language, text.trimEnd()]),
  );

// A mail with a code: no part of it has words of its own
export const designOf = (draft: Draft): Design => ({ background: draft.background, card: draft.card, font: draft.font, rows: plain(draft.rows).map((row) => row.map(({ text, ...part }) => (void text, part))) });

// What the server gets: only the languages the mail has, a text somebody wrote in one that was taken out stays in the draft for an undo
export function contentOf(draft: Draft): Content {
  const { name, rows, ...content } = draft;

  void name;

  return { ...content, subject: onlyIn(draft.subject, draft.languages), rows: plain(rows).map((row) => row.map((part) => (part.text ? { ...part, text: onlyIn(part.text, draft.languages) } : part))) };
}

// Is a text missing in a language. One with nothing but parameters, like {code}, is the same in all of them
export function lacks(part: Part, language: string, first: string) {
  const text = part.text?.[first] ?? "";

  return hasWords(part.type) && !part.role && !part.text?.[language]?.trim() && (language === first || text.trim() === "" || /\p{L}/u.test(text.replace(/\{[a-z][a-z0-9_]*\}/g, "")));
}

export const unwritten = (draft: Draft, language: string) => !draft.subject[language]?.trim() || partsOf(draft).some((part) => lacks(part, language, draft.language));

export const changePart = (draft: Draft, key: number, change: Partial<Part>): Draft => ({ ...draft, rows: draft.rows.map((row) => row.map((part) => (part.key === key ? { ...part, ...change } : part))) });

export const removePart = (draft: Draft, key: number): Draft => ({ ...draft, rows: draft.rows.map((row) => row.filter((part) => part.key !== key)).filter((row) => row.length > 0) });

// Put a part somewhere, also one that is in the mail already: its new place is marked first, so taking it out moves nothing
export function putPart(draft: Draft, part: Entity, spot: Spot): Draft {
  const mark = entity({ type: "space" });
  const rows = draft.rows.map((row) => [...row]);

  if ("at" in spot) {
    rows.splice(spot.at, 0, [mark]);
  } else {
    rows[spot.row].splice(spot.column, 0, mark);
  }

  return { ...draft, rows: rows.map((row) => row.filter((one) => one.key !== part.key).map((one) => (one === mark ? part : one))).filter((row) => row.length > 0) };
}

export function addPart(draft: Draft, type: PartType, after: number | null): { draft: Draft; key: number } {
  const part = entity(newPart(type));
  const row = draft.rows.findIndex((one) => one.some((other) => other.key === after));

  return { draft: putPart(draft, part, { at: row === -1 ? draft.rows.length : row + 1 }), key: part.key };
}

export function copyPart(draft: Draft, key: number): { draft: Draft; key: number } | null {
  const part = partWith(draft, key);

  if (!part || part.role || partsOf(draft).length >= mostParts) {
    return null;
  }

  const copy = entity({ ...part, ...(part.text ? { text: { ...part.text } } : {}) });

  return { draft: putPart(draft, copy, { at: draft.rows.findIndex((row) => row.includes(part)) + 1 }), key: copy.key };
}

// One row up or down with the keys
export function movePart(draft: Draft, key: number, by: 1 | -1): Draft {
  const part = partWith(draft, key);
  const row = draft.rows.findIndex((one) => one.some((other) => other.key === key));
  const alone = draft.rows[row]?.length === 1;
  const at = by === 1 ? row + (alone ? 2 : 1) : row - (alone ? 1 : 0);

  return part && at >= 0 && at <= draft.rows.length ? putPart(draft, part, { at }) : draft;
}

const inAll = (draft: Draft, change: (text: string) => string): Draft => {
  const texts = (given: Texts) => Object.fromEntries(Object.entries(given).map(([language, text]) => [language, change(text)]));

  return {
    ...draft,
    subject: texts(draft.subject),
    rows: draft.rows.map((row) => row.map((part) => ({ ...part, ...(part.text ? { text: texts(part.text) } : {}), ...(part.url ? { url: change(part.url) } : {}) }))),
  };
};

// A parameter gets another name, and every text that has it goes along
export const renameParameter = (draft: Draft, from: string, to: string): Draft => ({
  ...inAll(draft, (text) => text.replaceAll(`{${from}}`, `{${to}}`)),
  parameters: draft.parameters.map((parameter) => (parameter.name === from ? { ...parameter, name: to } : parameter)),
});

const freshNames: Partial<Record<ParameterKind, string[]>> = { text: ["code", "ticket", "coupon"], picture: ["picture", "avatar", "banner"] };

// A new parameter that is all a picture or a QR code is made of
export function withParameter(draft: Draft, key: number, kind: ParameterKind): Draft {
  const taken = draft.parameters.map((one) => one.name);
  const name = freshNames[kind]?.find((one) => !taken.includes(one)) ?? `value_${taken.length + 1}`;

  if (taken.length >= 20 || taken.includes(name)) {
    return draft;
  }

  const sample = kind === "picture" ? "https://cdn.yourgame.com/picture.png" : "ABCD-1234";

  return changePart({ ...draft, parameters: [...draft.parameters, { name, kind, sample, most: kind === "picture" ? 500 : 100 }] }, key, { url: `{${name}}` });
}

type History = { now: Draft; past: Draft[]; future: Draft[]; group: string; at: number };

// The draft with its steps. Changes of one group that follow each other, like the letters of a text or a slider that is dragged, are one step
export function useDraft(start: Draft) {
  const [history, setHistory] = useState<History>({ now: start, past: [], future: [], group: "", at: 0 });

  const change = useCallback((update: (draft: Draft) => Draft, group = "") => {
    const at = Date.now();

    setHistory((current) => {
      const now = update(current.now);

      if (now === current.now) {
        return current;
      }

      const same = group !== "" && group === current.group && at - current.at < pause;

      return { now, past: same ? current.past : [...current.past, current.now].slice(-mostSteps), future: [], group, at };
    });
  }, []);

  const undo = useCallback(() => setHistory((current) => (current.past.length === 0 ? current : { now: current.past.at(-1)!, past: current.past.slice(0, -1), future: [current.now, ...current.future], group: "", at: 0 })), []);
  const redo = useCallback(() => setHistory((current) => (current.future.length === 0 ? current : { now: current.future[0], past: [...current.past, current.now], future: current.future.slice(1), group: "", at: 0 })), []);

  return { draft: history.now, change, undo, redo, canUndo: history.past.length > 0, canRedo: history.future.length > 0 };
}
