"use client";

import { useState, type ReactNode } from "react";

import { ColorPicker } from "@/components/ui/color-picker";
import { Select } from "@/components/ui/select";
import { contrast } from "@/lib/color";

import { fonts, type Font } from "../fonts";
import { withSamples } from "../mail-view";
import { dotsPath, eyePath, type QrDots, type QrEyes } from "../qr-picture";
import { hasWords, languageName, partNames, type Align, type CodeRole, type ParameterKind, type Part } from "../templates";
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
  today: boolean; // The server of the game knows fonts, QR codes, and addresses and heights of pictures
  onChange: ChangePart;
  onInsert: (parameter: string) => void;
  onParameter: (kind: ParameterKind) => void; // A new one that stands for all of the address
  onPicture: (file: File) => void;
};

// The components of the part that is picked, like in a game engine: its words, its box, where it stands
export function Inspector({ draft, part, language, pending, codes, today, onChange, onInsert, onParameter, onPicture }: InspectorProps) {
  const words = hasWords(part.type);
  const written = !lacks(part, language, draft.language);
  const swatches = [...new Set([...partsOf(draft).flatMap((one) => [one.fill, one.ink, one.accent]), draft.background, draft.card])].filter((color): color is string => !!color).slice(0, 14);
  const hard = part.ink && contrast(part.ink, part.fill ?? draft.card) < readable ? "Hard to read, make it darker or lighter" : undefined;
  const color = (label: string, name: "ink" | "fill" | "accent", warning?: string) => (
    <Field label={label}>
      <ColorPicker label={label} value={part[name] ?? "#17151f"} swatches={swatches} warning={warning} onChange={(value) => onChange({ [name]: value }, name)} />
    </Field>
  );
  const number = (label: string, name: "size" | "corners" | "above" | "below" | "height" | "width", least: number, most: number, unit = "") => (
    <Slider label={label} value={part[name] ?? least} least={least} most={most} unit={unit} onChange={(value) => onChange({ [name]: value }, name)} />
  );

  // Dark on light, a camera finds nothing in the other way around
  const unseen = (value = "#17151f") => (contrast(value, part.fill ?? "#ffffff") < readable || contrast(value, "#000000") > contrast(part.fill ?? "#ffffff", "#000000") ? "Too close to what is behind it for a camera, make it darker" : undefined);
  const file = (label: string) => (
    <label className={own.file} data-pending={pending}>
      {pending ? "One moment..." : label}
      <input
        type="file"
        accept="image/*"
        disabled={pending}
        onChange={(event) => {
          const picked = event.target.files?.[0];

          event.target.value = "";

          if (picked) {
            onPicture(picked);
          }
        }}
      />
    </label>
  );
  // An address with the parameters that fit into it
  const address = (label: string, placeholder: string, kinds: ParameterKind[], whole: ParameterKind, more: string) => (
    <>
      <label className={own.wideField}>
        <span>{label}</span>
        <input className={own.input} spellCheck={false} maxLength={500} placeholder={placeholder} value={part.url ?? ""} onChange={(event) => onChange({ url: event.target.value }, "url")} />
      </label>
      <div className={own.chips}>
        {draft.parameters
          .filter((parameter) => kinds.includes(parameter.kind))
          .map((parameter) => (
            <button key={parameter.name} type="button" onClick={() => onChange({ url: parameter.kind === "link" ? `${part.url ?? ""}{${parameter.name}}` : `{${parameter.name}}` })}>
              {parameter.name}
            </button>
          ))}
        <button type="button" data-new onClick={() => onParameter(whole)}>
          {more}
        </button>
      </div>
    </>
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
          {today && (
            <Field label="Font">
              <FontSelect value={part.font} fallback={part.type === "code" ? fonts.mono.label : "Of the mail"} onChange={(font) => onChange({ font })} />
            </Field>
          )}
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
          {today && !codes && (
            <div className={`${own.segments} ${own.source}`} role="radiogroup" aria-label="Where the picture is">
              <button type="button" role="radio" aria-checked={part.url === undefined} disabled={pending} onClick={() => part.url !== undefined && onChange({ url: undefined })}>
                In the mail
              </button>
              <button type="button" role="radio" aria-checked={part.url !== undefined} disabled={pending} onClick={() => part.url === undefined && onChange({ url: "", image: undefined })}>
                From a URL
              </button>
            </div>
          )}
          {part.url === undefined ? (
            file(part.image ? "Pick another picture" : "Pick a picture")
          ) : (
            <>
              {address("Its URL", "https://cdn.yourgame.com/news.png", ["link", "picture"], "picture", "From your code")}
              <p className={own.hint}>The mail app of the player loads it from there, some ask the player first. One in the mail is there at once.</p>
            </>
          )}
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
          {today && (
            <Field label="Own height">
              <Toggle label="Own height" on={!!part.height} onChange={(on) => onChange({ height: on ? 200 : undefined })} />
            </Field>
          )}
          {!!part.height && (
            <>
              {number("Height", "height", 20, 600)}
              <p className={own.hint}>{part.url === undefined ? "The middle of the picture fills this shape." : "Some mail apps press a picture from an address together instead of cutting it. One that has this shape already looks right in all of them."}</p>
            </>
          )}
          {number("Corners", "corners", 0, 40)}
        </Component>
      )}

      {part.type === "qr" && (
        <>
          <Component name="What it holds" icon="link">
            {address("A link or a code", "https://yourgame.com/join", ["text", "link"], "text", "A code from your code")}
            <p className={own.hint}>
              {withSamples(part.url ?? "", draft.parameters).length > 90 ? "A long text makes small squares. Give it more width, or a shorter link." : "Each player gets a QR code of their own when a parameter stands in it."}
            </p>
          </Component>

          <Component name="Shapes" icon="qr">
            <Shapes label="Squares" value={part.dots ?? "soft"} options={dotShapes} onChange={(dots) => onChange({ dots })} />
            <Shapes label="Corners" value={part.eyes ?? "soft"} options={eyeShapes} onChange={(eyes) => onChange({ eyes })} />
          </Component>

          <Component name="Logo" icon="image">
            {file(part.image ? "Pick another logo" : "Put a logo in the middle")}
            {part.image && (
              <button className={own.quiet} type="button" onClick={() => onChange({ image: undefined })}>
                Take the logo out
              </button>
            )}
          </Component>

          <Component name="Colors" icon="color">
            {color("Squares", "ink", unseen(part.ink))}
            {color("Corners", "accent", unseen(part.accent))}
            {color("Behind", "fill")}
          </Component>

          <Component name="Box" icon="button">
            {number("Width", "width", 20, 100, "%")}
            {number("Rounding", "corners", 0, 40)}
          </Component>
        </>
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

// A few squares are enough to tell the shapes apart
const sample = ["11011", "10110", "01101", "11100", "10011"];
const dotIn = (x: number, y: number) => sample[y]?.[x] === "1";
const dotShapes: { value: QrDots; label: string; box: number; path: string }[] = (["square", "soft", "round", "smooth"] as const).map((value) => ({ value, label: value, box: 5, path: dotsPath(value, 5, dotIn) }));
const eyeShapes: { value: QrEyes; label: string; box: number; path: string }[] = (["square", "soft", "round", "drop"] as const).map((value) => ({ value, label: value, box: 7, path: eyePath(value, 0, 0, false, false) }));

function Shapes<Value extends string>({ label, value, options, onChange }: { label: string; value: Value; options: { value: Value; label: string; box: number; path: string }[]; onChange: (value: Value) => void }) {
  return (
    <div className={own.wideField}>
      <span>{label}</span>
      <div className={own.shapes} role="radiogroup" aria-label={label}>
        {options.map((option) => (
          <button key={option.value} type="button" role="radio" aria-checked={option.value === value} aria-label={option.label} onClick={() => onChange(option.value)}>
            <svg viewBox={`0 0 ${option.box} ${option.box}`} aria-hidden="true">
              <path d={option.path} fill="currentColor" fillRule="evenodd" />
            </svg>
          </button>
        ))}
      </div>
    </div>
  );
}

// Mail apps load no fonts, so a mail has the ones that are there already
export function FontSelect({ value, fallback, onChange }: { value: Font | undefined; fallback: string; onChange: (font: Font | undefined) => void }) {
  const options = [{ value: "", label: fallback }, ...Object.entries(fonts).filter(([, font]) => font.label !== fallback).map(([name, font]) => ({ value: name, label: font.label, font: font.stack }))];

  return <Select label="Font" value={value ?? ""} options={options} onChange={(font) => onChange((font || undefined) as Font | undefined)} />;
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
