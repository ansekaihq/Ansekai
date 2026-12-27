"use client";

import { useState, type ReactNode } from "react";

import { ColorPicker } from "@/components/ui/color-picker";
import { contrast } from "@/lib/color";

import { hasWords, languageName, partNames, type Align, type CodeRole, type Part } from "../templates";
import { lacks, partsOf, type Draft, type Entity } from "./draft";
import own from "./editor.module.css";
import { Icon, type IconName } from "./icons";

const roleNames: Record<CodeRole, string> = { what: "What to do", code: "The code", life: "How long it counts", not_you: "If it wasn't the player", game: "Name of the game" };
const readable = 3; // Below this a color is hard to read on another, the server refuses the words of a code a little below it

type ChangePart = (change: Partial<Part>, group?: string) => void;

type InspectorProps = {
  draft: Draft;
  part: Entity;
  language: string;
  pending: boolean;
  codes: boolean; // In a mail with a code nothing has words of the developer
  onChange: ChangePart;
  onInsert: (parameter: string) => void;
  onPicture: (file: File) => void;
};

// The components of the part that is picked, like in a game engine: its words, its box, where it stands
export function Inspector({ draft, part, language, pending, codes, onChange, onInsert, onPicture }: InspectorProps) {
  const words = hasWords(part.type);
  const written = !lacks(part, language, draft.language);
  const swatches = [...new Set([...partsOf(draft).flatMap((one) => [one.fill, one.ink]), draft.background, draft.card])].filter((color): color is string => !!color).slice(0, 14);
  const hard = part.ink && contrast(part.ink, part.fill ?? draft.card) < readable ? "Hard to read, make it darker or lighter" : undefined;
  const color = (label: string, name: "ink" | "fill", warning?: string) => (
    <Field label={label}>
      <ColorPicker label={label} value={part[name] ?? "#17151f"} swatches={swatches} warning={warning} onChange={(value) => onChange({ [name]: value }, name)} />
    </Field>
  );
  const number = (label: string, name: "size" | "corners" | "above" | "below" | "height" | "width", least: number, most: number, unit = "") => (
    <Slider label={label} value={part[name] ?? least} least={least} most={most} unit={unit} onChange={(value) => onChange({ [name]: value }, name)} />
  );

  return (
    <>
      <header className={own.head}>
        <span>
          <Icon name={part.type} size={20} />
        </span>
        <div>
          <h2>{part.role ? roleNames[part.role] : partNames[part.type]}</h2>
          <small data-missing={!written}>{words ? (written ? languageName(language) : `Not written in ${languageName(language)} yet`) : "The same in every language"}</small>
        </div>
      </header>

      {part.role && <p className={own.ours}>These words are ours, so players can trust a mail with a code. The look is yours.</p>}

      {words && (
        <Component name="Text" icon="text">
          {number("Size", "size", 11, 44)}
          {color("Color", "ink", hard)}
          {!part.role && draft.parameters.length > 0 && (
            <div className={own.wideField}>
              <span>Put a parameter where you type</span>
              <div className={own.chips}>
                {draft.parameters.map((parameter) => (
                  <button key={parameter.name} type="button" onMouseDown={(event) => event.preventDefault()} onClick={() => onInsert(parameter.name)}>
                    {parameter.name}
                  </button>
                ))}
              </div>
            </div>
          )}
        </Component>
      )}

      {part.type === "button" && (
        <Component name="Link" icon="link">
          <label className={own.wideField}>
            <span>Where it leads</span>
            <input className={own.input} type="url" spellCheck={false} maxLength={500} placeholder="https://yourgame.com/gifts" value={part.url ?? ""} onChange={(event) => onChange({ url: event.target.value }, "url")} />
          </label>
        </Component>
      )}

      {(part.type === "button" || part.type === "code") && (
        <Component name="Box" icon="button">
          {color("Fill", "fill", hard)}
          {number("Corners", "corners", 0, 40)}
          <Field label="Full width">
            <Toggle label="Full width" on={!!part.wide} onChange={(wide) => onChange({ wide })} />
          </Field>
        </Component>
      )}

      {part.type === "image" && (
        <Component name="Picture" icon="image">
          <label className={own.file} data-pending={pending}>
            {pending ? "One moment..." : part.image ? "Pick another picture" : "Pick a picture"}
            <input
              type="file"
              accept="image/*"
              disabled={pending}
              onChange={(event) => {
                const file = event.target.files?.[0];

                event.target.value = "";

                if (file) {
                  onPicture(file);
                }
              }}
            />
          </label>
          {!codes && (
            <label className={own.wideField}>
              <span>What it shows, for who can&apos;t see it</span>
              <input
                className={own.input}
                maxLength={150}
                placeholder={part.text?.[draft.language] ?? ""}
                value={part.text?.[language] ?? ""}
                onChange={(event) => onChange({ text: { ...part.text, [language]: event.target.value } }, `alt-${language}`)}
              />
            </label>
          )}
          {number("Width", "width", 10, 100, "%")}
          {number("Corners", "corners", 0, 40)}
        </Component>
      )}

      {part.type === "line" && (
        <Component name="Line" icon="line">
          {color("Color", "fill")}
          {number("Thickness", "height", 1, 12)}
        </Component>
      )}

      {part.type === "space" ? (
        <Component name="Space" icon="space">
          {number("Height", "height", 4, 120)}
        </Component>
      ) : (
        <Component name="Position" icon="place">
          {part.type !== "line" && (
            <Field label="Align">
              <div className={own.segments} role="radiogroup" aria-label="Align">
                {(["left", "center", "right"] as Align[]).map((align) => (
                  <button key={align} type="button" role="radio" aria-checked={(part.align ?? "left") === align} aria-label={align} onClick={() => onChange({ align })}>
                    <Icon name={align} />
                  </button>
                ))}
              </div>
            </Field>
          )}
          {number("Space above", "above", 0, 80)}
          {number("Space below", "below", 0, 80)}
        </Component>
      )}
    </>
  );
}

export function Component({ name, icon, children }: { name: string; icon: IconName; children: ReactNode }) {
  const [open, setOpen] = useState(true);

  return (
    <section className={own.component}>
      <h3>
        <button type="button" aria-expanded={open} onClick={() => setOpen(!open)}>
          <Icon name={icon} />
          {name}
          <Icon name="down" />
        </button>
      </h3>
      {open && children}
    </section>
  );
}

export function Field({ label, children }: { label: string; children: ReactNode }) {
  return (
    <div className={own.field}>
      <span>{label}</span>
      {children}
    </div>
  );
}

export function Toggle({ label, on, onChange }: { label: string; on: boolean; onChange: (on: boolean) => void }) {
  return (
    <button className={own.toggle} type="button" role="switch" aria-checked={on} aria-label={label} onClick={() => onChange(!on)}>
      <i />
    </button>
  );
}

function Slider({ label, value, least, most, unit, onChange }: { label: string; value: number; least: number; most: number; unit: string; onChange: (value: number) => void }) {
  return (
    <label className={own.field}>
      <span>{label}</span>
      <span className={own.slider}>
        <input type="range" min={least} max={most} value={value} style={{ "--part": `${((value - least) / (most - least)) * 100}%` } as React.CSSProperties} onChange={(event) => onChange(Number(event.target.value))} />
        <output>
          {value}
          {unit}
        </output>
      </span>
    </label>
  );
}
