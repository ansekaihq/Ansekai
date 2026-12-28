// The fonts of mails, the same the server writes (fonts() in src/game_mail/page.cpp). Mail apps load none, so these are the ones phones and computers have, each
// with the nearest one for the others
export const fonts = {
  system: { label: "System", stack: "-apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, Helvetica, Arial, sans-serif" },
  arial: { label: "Arial", stack: "Arial, Helvetica, sans-serif" },
  verdana: { label: "Verdana", stack: "Verdana, Geneva, 'DejaVu Sans', sans-serif" },
  trebuchet: { label: "Trebuchet", stack: "'Trebuchet MS', 'Lucida Grande', sans-serif" },
  rounded: { label: "Rounded", stack: "ui-rounded, 'SF Pro Rounded', 'Arial Rounded MT Bold', 'Hiragino Maru Gothic ProN', Nunito, sans-serif" },
  georgia: { label: "Georgia", stack: "Georgia, 'Noto Serif', serif" },
  times: { label: "Times", stack: "'Times New Roman', Times, 'Noto Serif', serif" },
  palatino: { label: "Palatino", stack: "'Palatino Linotype', Palatino, 'Book Antiqua', 'Noto Serif', serif" },
  impact: { label: "Impact", stack: "Impact, 'Avenir Next Condensed', 'Arial Narrow', 'Roboto Condensed', sans-serif-condensed, sans-serif" },
  comic: { label: "Comic", stack: "'Comic Sans MS', 'Chalkboard SE', casual, sans-serif" },
  courier: { label: "Courier", stack: "'Courier New', Courier, monospace" },
  mono: { label: "Mono", stack: "Menlo, Consolas, 'Roboto Mono', monospace" },
} as const;

export type Font = keyof typeof fonts;

export const stackOf = (font: Font | undefined) => fonts[font ?? "system"]?.stack ?? fonts.system.stack;
