"use client";

import { useState } from "react";

import { ColorPicker } from "@/components/ui/color-picker";
import { Select } from "@/components/ui/select";

import { fonts } from "../fonts";
import { kindNames, languageCodes, languageName, partNames, type CodeWords, type Parameter, type ParameterKind } from "../templates";
import { lacks, partsOf, renameParameter, unwritten, type Draft } from "./draft";
import own from "./editor.module.css";
import { Icon } from "./icons";
import { Field, FontSelect, Toggle } from "./inspector";

export type DrawerName = "layers" | "parameters" | "settings";
export type Change = (update: (draft: Draft) => Draft, group?: string) => void;

type LayersProps = { draft: Draft; language: string; words?: CodeWords; picked: number | null; onPick: (key: number) => void };

// Everything in the mail from the top down, also what is hard to hit like a small space
export function Layers({ draft, language, words, picked, onPick }: LayersProps) {
  return (
    <ul className={own.layers}>
      {draft.rows.map((row) => (
        <li key={row[0].key}>
          {row.length > 1 && (
            <p>
              <Icon name="place" />
              Side by side
            </p>
          )}
          {row.map((part) => {
            const text = part.role ? words?.[part.role] : (part.text?.[language] || part.text?.[draft.language])?.replace(/[{}]/g, "");
            const missing = draft.languages.some((one) => lacks(part, one, draft.language));

            return (
              <button key={part.key} type="button" data-beside={row.length > 1} aria-current={part.key === picked} onClick={() => onPick(part.key)}>
                <Icon name={part.type} />
                <span>{text || (part.type === "qr" && part.url?.replace(/^https:\/\/|[{}]/g, "")) || partNames[part.type]}</span>
                {missing && <i className={own.dot} title="Not written in every language" />}
              </button>
            );
          })}
        </li>
      ))}
    </ul>
  );
}

export function Parameters({ draft, today, onChange }: { draft: Draft; today: boolean; onChange: Change }) {
  const set = (name: string, change: Partial<Parameter>, group?: string) => onChange((now) => ({ ...now, parameters: now.parameters.map((one) => (one.name === name ? { ...one, ...change } : one)) }), group);

  function add() {
    onChange((now) => {
      const taken = now.parameters.map((one) => one.name);
      const name = ["code", "reason", "level", "amount"].find((one) => !taken.includes(one)) ?? `value_${taken.length + 1}`;

      return taken.includes(name) ? now : { ...now, parameters: [...now.parameters, { name, kind: "text", sample: "", most: 2000 }] };
    });
  }

  return (
    <>
      <p className={own.hint}>Your code or Kumi fills them in when it sends the mail. Type {"{"} in a text to put one there. The sample is only for you.</p>
      <ul className={own.parameters}>
        {draft.parameters.map((parameter) => (
          <li key={parameter.name}>
            <div>
              <ParameterName name={parameter.name} taken={draft.parameters.map((one) => one.name)} onRename={(name) => onChange((now) => renameParameter(now, parameter.name, name))} />
              <button className={own.iconButton} type="button" aria-label={`Remove ${parameter.name}`} onClick={() => onChange((now) => ({ ...now, parameters: now.parameters.filter((one) => one.name !== parameter.name) }))}>
                <Icon name="trash" />
              </button>
            </div>
            <Select
              label={`Where ${parameter.name} comes from`}
              value={parameter.kind}
              options={(Object.keys(kindNames) as ParameterKind[]).filter((kind) => today || kind !== "picture").map((kind) => ({ value: kind, label: kindNames[kind] }))}
              onChange={(kind) => set(parameter.name, { kind: kind as ParameterKind, ...(kind === "picture" ? { most: 500 } : {}) })}
            />
            <label>
              <span>Sample</span>
              <input className={own.input} maxLength={parameter.most} placeholder={parameter.kind === "picture" ? "https://cdn.yourgame.com/mia.png" : ""} value={parameter.sample} onChange={(event) => set(parameter.name, { sample: event.target.value }, `sample-${parameter.name}`)} />
            </label>
            {parameter.kind === "picture" && <p className={own.hint}>Your code can send any picture from the domain of the sample, and none from elsewhere.</p>}
          </li>
        ))}
      </ul>
      <button className={own.quiet} type="button" disabled={draft.parameters.length >= 20} onClick={add}>
        Add a parameter
      </button>
    </>
  );
}

// The name goes into every text that has it, so it counts once the field is left
function ParameterName({ name, taken, onRename }: { name: string; taken: string[]; onRename: (name: string) => void }) {
  const [typed, setTyped] = useState<string | null>(null);

  function done() {
    if (typed !== null && typed !== name && /^[a-z][a-z0-9_]*$/.test(typed) && !taken.includes(typed)) {
      onRename(typed);
    }

    setTyped(null);
  }

  return (
    <input
      className={own.input}
      aria-label="Name of the parameter"
      maxLength={40}
      spellCheck={false}
      value={typed ?? name}
      onChange={(event) => setTyped(event.target.value.toLowerCase().replace(/[^a-z0-9_]/g, "_"))}
      onBlur={done}
      onKeyDown={(event) => event.key === "Enter" && event.currentTarget.blur()}
    />
  );
}

export function LanguagePicker({ draft, label, className, onAdd }: { draft: Draft; label: string; className?: string; onAdd: (language: string) => void }) {
  const left = languageCodes.filter((code) => !draft.languages.includes(code)).map((code) => ({ value: code, label: languageName(code) }));

  return <Select label={label} className={className} value="" placeholder={label} options={left} onChange={onAdd} />;
}

export function Settings({ draft, today, onChange, onAdd }: { draft: Draft; today: boolean; onChange: Change; onAdd: (language: string) => void }) {
  const first = languageName(draft.language);

  return (
    <>
      <label className={own.wideField}>
        <span>Name for your code and Kumi</span>
        <input
          className={own.input}
          maxLength={40}
          spellCheck={false}
          placeholder="gift-code"
          value={draft.name}
          onChange={(event) => {
            const name = event.target.value.toLowerCase().replace(/[^a-z0-9-]/g, "-");

            onChange((now) => ({ ...now, name }), "name");
          }}
        />
      </label>

      <h3>Languages</h3>
      <p className={own.hint}>
        Your code or Kumi picks one with every mail, like <code>language = &quot;tr&quot;</code>. The design is the same in all of them.
      </p>
      <ul className={own.languages}>
        {draft.languages.map((language) => (
          <li key={language}>
            <span>{languageName(language)}</span>
            {unwritten(draft, language) && <i className={own.dot} title="Some texts are missing" />}
            {language === draft.language ? (
              <em>First</em>
            ) : (
              <>
                <button type="button" onClick={() => onChange((now) => ({ ...now, language }))}>
                  Make it the first
                </button>
                <button
                  className={own.iconButton}
                  type="button"
                  aria-label={`Take out ${languageName(language)}`}
                  onClick={() => onChange((now) => ({ ...now, languages: now.languages.filter((one) => one !== language) }))}
                >
                  <Icon name="close" size={16} />
                </button>
              </>
            )}
          </li>
        ))}
      </ul>
      <LanguagePicker draft={draft} label="Add a language" onAdd={onAdd} />
      <p className={own.hint}>A mail whose code names no language goes out in {first}, and a text you didn&apos;t write yet stands there in {first} too.</p>

      <h3>When the language isn&apos;t in here</h3>
      <div role="radiogroup" aria-label="When the language isn't in here" className={own.options}>
        <button type="button" role="radio" aria-checked={draft.missing === "default"} onClick={() => onChange((now) => ({ ...now, missing: "default" }))}>
          <i />
          <span>
            <b>Send it in {first}</b>
            <small>The player gets the mail in your first language.</small>
          </span>
        </button>
        <button type="button" role="radio" aria-checked={draft.missing === "stop"} onClick={() => onChange((now) => ({ ...now, missing: "stop" }))}>
          <i />
          <span>
            <b>Don&apos;t send it</b>
            <small>Your code hears no_language.</small>
          </span>
        </button>
      </div>
      {draft.missing === "stop" && (
        <div className={own.switchRow}>
          <span>Write a warning to the logs</span>
          <Toggle label="Write a warning to the logs" on={draft.warn} onChange={(warn) => onChange((now) => ({ ...now, warn }))} />
        </div>
      )}

      <h3>The whole mail</h3>
      <WholeMail draft={draft} today={today} onChange={onChange} />
    </>
  );
}

export function WholeMail({ draft, today, onChange }: { draft: Draft; today: boolean; onChange: Change }) {
  const swatches = [...new Set([draft.background, draft.card, ...partsOf(draft).flatMap((part) => [part.fill, part.ink])])].filter((color): color is string => !!color).slice(0, 14);

  return (
    <>
      {today && (
        <Field label="Font">
          <FontSelect value={draft.font} fallback={fonts.system.label} onChange={(font) => onChange((now) => ({ ...now, font }))} />
        </Field>
      )}
      <Field label="Background">
        <ColorPicker label="Background" value={draft.background} swatches={swatches} onChange={(background) => onChange((now) => ({ ...now, background }), "background")} />
      </Field>
      <Field label="Card">
        <ColorPicker label="Card" value={draft.card} swatches={swatches} onChange={(card) => onChange((now) => ({ ...now, card }), "card")} />
      </Field>
    </>
  );
}
