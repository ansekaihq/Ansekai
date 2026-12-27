import type { CSSProperties, ReactNode } from "react";

import own from "./mail-view.module.css";
import { isRightToLeft, type Align, type CodeWords, type Design, type Parameter, type Part } from "./templates";

// The same mail the server writes, drawn with the same numbers (src/game_mail/page.cpp). The editor needs it as something to click and to type into, and the
// list as small pictures. What a player gets is always the one of the server, the editor shows that one too

export const pictureUrl = (gameId: string, image: string) => `/api/game/mail/image?id=${gameId}&image=${image}`;

const logical = (align: Align | undefined) => (align === "right" ? "end" : align === "center" ? "center" : "start") as CSSProperties["textAlign"];

// The space around a part and where it stands in its place
export const placeOf = (part: Part): CSSProperties => ({ textAlign: logical(part.align), padding: `${part.above ?? 0}px 0 ${part.below ?? 0}px` });

// The box a part is, around its words when it has some
export function boxOf(part: Part): CSSProperties {
  const letters = { fontSize: part.size, color: part.ink };

  switch (part.type) {
    case "heading":
      return { ...letters, lineHeight: 1.25, fontWeight: 700 };
    case "text":
      return { ...letters, lineHeight: 1.55 };
    case "button":
      return { ...letters, display: part.wide ? "block" : "inline-block", maxWidth: "100%", padding: "13px 24px", borderRadius: part.corners, background: part.fill, lineHeight: 1.4, fontWeight: 600, textAlign: "center" };
    case "code":
      return {
        ...letters,
        display: part.wide ? "block" : "inline-block",
        maxWidth: "100%",
        padding: "14px 22px",
        borderRadius: part.corners,
        background: part.fill,
        lineHeight: 1.4,
        fontFamily: "Menlo, Consolas, monospace",
        fontWeight: 600,
        letterSpacing: 2,
        textAlign: "center",
      };
    case "image":
      return { display: "inline-block", width: `${part.width ?? 100}%`, borderRadius: part.corners, verticalAlign: "top" };
    case "line":
      return { height: part.height, background: part.fill };
    case "space":
      return { height: part.height };
  }
}

// A part with whatever stands for its words
export function PartView({ part, gameId, children }: { part: Part; gameId: string; children?: ReactNode }) {
  if (part.type === "image") {
    return (
      <div style={{ ...placeOf(part), fontSize: 0 }}>
        {part.image ? (
          // eslint-disable-next-line @next/next/no-img-element -- A picture of the mail behind the sign in, no loader of the site reaches it
          <img className={own.picture} src={pictureUrl(gameId, part.image)} alt="" draggable={false} style={boxOf(part)} />
        ) : (
          <span className={own.noPicture} style={boxOf(part)}>
            <svg viewBox="0 0 24 24" aria-hidden="true">
              <rect x="3" y="4" width="18" height="16" rx="4" />
              <path d="M4 17l5-5 4 4 3-3 4 4" />
            </svg>
          </span>
        )}
      </div>
    );
  }

  if (part.type === "space") {
    return <div style={boxOf(part)} />;
  }

  return (
    <div style={placeOf(part)}>
      <div style={boxOf(part)}>{children}</div>
    </div>
  );
}

// A text with the samples of its parameters in it
export const withSamples = (text: string, parameters: Parameter[]) => text.replace(/\{([a-z][a-z0-9_]*)\}/g, (whole, name: string) => parameters.find((parameter) => parameter.name === name)?.sample ?? whole);

type SmallMailProps = { gameId: string; design: Design; language: string; parameters?: Parameter[]; words?: CodeWords };

// A mail as a small picture, nothing in it is to click
export function SmallMail({ gameId, design, language, parameters = [], words }: SmallMailProps) {
  return (
    <div className={own.small} style={{ background: design.background }} aria-hidden="true">
      <div className={own.mail} dir={isRightToLeft(language) ? "rtl" : "ltr"} style={{ background: design.card }}>
        {design.rows.map((row, index) => (
          <div className={own.row} key={index}>
            {row.map((part, at) => (
              <div className={own.part} key={at}>
                <PartView part={part} gameId={gameId}>
                  {part.role ? words?.[part.role] : withSamples(part.text?.[language] ?? "", parameters)}
                </PartView>
              </div>
            ))}
          </div>
        ))}
      </div>
    </div>
  );
}
