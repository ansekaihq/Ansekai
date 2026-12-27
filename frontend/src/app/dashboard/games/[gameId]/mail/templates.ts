// The parts a mail is put together from. The server checks every field again and makes the HTML, the panel never does
export type PartType = "heading" | "text" | "button" | "code" | "image" | "line" | "space";
export type Align = "left" | "center" | "right";
export type Texts = Record<string, string>; // By language
export type CodeRole = "what" | "code" | "life" | "not_you" | "game"; // The words of a mail with a code, they are of the server

export type Part = {
  type: PartType;
  text?: Texts;
  role?: CodeRole;
  url?: string;
  image?: string;
  align?: Align;
  ink?: string;
  fill?: string;
  size?: number;
  corners?: number;
  above?: number;
  below?: number;
  height?: number;
  width?: number;
  wide?: boolean;
};

export type ParameterKind = "text" | "player" | "link";
export type Parameter = { name: string; kind: ParameterKind; sample: string; most: number };
export type Design = { background: string; card: string; rows: Part[][] };
export type Content = Design & { subject: Texts; languages: string[]; language: string; missing: "default" | "stop"; warn: boolean; parameters: Parameter[] };
export type Template = { id: string; name: string; version: number; content: Content };
export type Listed = { id: string; name: string; version: number; updatedAt: string; optedOut: number; parameters: string[]; languages: string[]; card: Content | null };

export type CodeKind = "reset" | "verify" | "change";
export type CodeWords = Record<CodeRole | "subject", string>;
export type CodeMail = { kind: CodeKind; content: Design; words: Record<"en" | "tr", CodeWords> };
// What the server writes below a mail, with the name of the game in it
export type Foot = { why: string; kind: string; address: string };
// While the servers of a network get an update one of them may still answer like 1.21.0, without the codes and the languages
export const isOfToday = (page: Partial<TemplatesPage>): page is TemplatesPage => Array.isArray(page.codes) && !!page.feet;

export type TemplatesPage = { templates: Listed[]; codes: CodeMail[]; feet: Record<string, Foot>; reach: { verified: number; players: number } };

export const codeNames: Record<CodeKind, string> = { reset: "Password reset", verify: "Email check", change: "New email" };
export const isCodeKind = (id: string): id is CodeKind => Object.hasOwn(codeNames, id);

// The frame of a preview runs nothing, loads nothing and its links go nowhere. The server made the HTML already, this is the second lock
const guard = `<meta http-equiv="Content-Security-Policy" content="default-src 'none'; img-src data:; style-src 'unsafe-inline'"><base target="_blank">`;

export const framed = (html: string) => html.replace("<head>", `<head>${guard}`);

export const partNames: Record<PartType, string> = { heading: "Heading", text: "Text", button: "Button", code: "Code box", image: "Picture", line: "Line", space: "Space" };
export const hasWords = (type: PartType) => type === "heading" || type === "text" || type === "button" || type === "code";
export const mostLetters: Partial<Record<PartType, number>> = { heading: 150, text: 5000, button: 60, code: 100, image: 150 };

// How a part looks when it is new, the same numbers the server takes for a field that is missing
const fresh: Record<PartType, Omit<Part, "type">> = {
  heading: { align: "left", ink: "#17151f", size: 26, above: 0, below: 12 },
  text: { align: "left", ink: "#3d3a46", size: 16, above: 0, below: 16 },
  button: { align: "left", ink: "#ffffff", fill: "#5b4bff", size: 16, corners: 24, above: 8, below: 20, wide: false, url: "" },
  code: { align: "left", ink: "#17151f", fill: "#f6f3ee", size: 24, corners: 14, above: 8, below: 16, wide: false },
  image: { align: "left", corners: 14, width: 100, above: 0, below: 18 },
  line: { fill: "#e4dfd6", height: 1, above: 8, below: 22 },
  space: { height: 24 },
};

export const newPart = (type: PartType, more: Partial<Part> = {}): Part => ({ type, ...fresh[type], ...(type === "line" || type === "space" ? {} : { text: {} }), ...more });

export const kindNames: Record<ParameterKind, string> = { text: "Text from your code", player: "Typed by a player", link: "End of a link" };

// Offered when somebody adds a language. The server takes any other one too
export const languageCodes = ["en", "tr", "de", "es", "fr", "it", "pt-BR", "pt", "nl", "pl", "ru", "uk", "cs", "sv", "da", "nb", "fi", "hu", "ro", "el", "ar", "he", "fa", "hi", "id", "vi", "th", "ja", "ko", "zh-CN", "zh-TW"];

// The name of a language in itself, a player who reads it would find it
export function languageName(code: string) {
  try {
    const name = new Intl.DisplayNames([code], { type: "language" }).of(code) ?? code;

    return name.charAt(0).toLocaleUpperCase(code) + name.slice(1);
  } catch {
    return code;
  }
}

export const isRightToLeft = (language: string) => ["ar", "he", "fa", "ur"].includes(language.split("-")[0]);

export const templateErrors: Record<string, string> = {
  invalid_name: "Name it with small letters, digits and dashes, like gift-code. Your code uses this name.",
  name_taken: "Another template has this name.",
  invalid_subject: "The subject is empty in the first language, or longer than 150 letters.",
  invalid_color: "Pick a color.",
  invalid_parameter: "A parameter needs its own name of small letters, digits and _, and a sample that fits.",
  too_many_parameters: "A mail has at most 20 parameters.",
  no_parts: "Add a part, an empty mail helps nobody.",
  too_many_parts: "A mail has at most 30 parts.",
  invalid_part: "One of the parts isn't complete.",
  invalid_text: "One of the texts is empty in the first language, or too long.",
  invalid_url: "A button leads to an https address. Only parameters of the kind End of a link can stand in it, behind the domain.",
  invalid_image: "Pick a picture for the picture part.",
  image_not_found: "A picture is gone. Pick it again.",
  image_too_large: "This picture is too large.",
  images_too_large: "The pictures of one mail are too large together.",
  invalid_language: "A language is missing or named in a way this server doesn't know, like tr or pt-BR.",
  too_many_languages: "A mail has at most 20 languages.",
  hard_to_read: "One of the words is hard to read on its color. Players have to see all of them.",
  image_too_tall: "A picture would be higher than 1000 points in the mail. Make it narrower there, or pick a wider one.",
  words_too_far: "Pictures and spaces push the words too far apart. Players have to see all of them at once.",
  words_missing: "A mail with a code needs all of its words, each of them once.",
  too_many_images: "A mail has at most 3 pictures in 10 places, and a game keeps 100. Pictures no template uses go after a while.",
  mail_too_large: "This mail is too long. Mail apps hide the end of a long one, make it shorter.",
  too_many_templates: "A game has at most 50 templates.",
  template_not_found: "This template is gone.",
  too_many_requests: "Too many changes at once. Wait a minute.",
  region_updating: "The server of this game is being updated. Try again in a few minutes.",
};

const player: Parameter = { name: "player", kind: "player", sample: "Mia", most: 40 };
const base = { background: "#f6f3ee", card: "#ffffff", languages: ["en"], language: "en", missing: "default" as const, warn: true };
const say = (type: PartType, en: string, more: Partial<Part> = {}) => [newPart(type, { text: { en }, ...more })];

// Something to start from, nobody likes an empty page
export const starters: { id: string; label: string; name: string; content: Content }[] = [
  {
    id: "gift",
    label: "Gift code",
    name: "gift-code",
    content: {
      ...base,
      subject: { en: "A gift for {player}" },
      parameters: [player, { name: "code", kind: "text", sample: "ABCD-1234", most: 40 }],
      rows: [say("heading", "Hi {player}, this is for you"), say("text", "Thank you for playing. Type this code into the game to get your gift:"), say("code", "{code}")],
    },
  },
  {
    id: "ban",
    label: "Account notice",
    name: "account-notice",
    content: {
      ...base,
      background: "#e9e4f7",
      subject: { en: "About your account" },
      parameters: [player, { name: "reason", kind: "text", sample: "Using a speed hack", most: 200 }, { name: "until", kind: "text", sample: "3 January", most: 40 }],
      rows: [
        say("heading", "Your account is suspended"),
        say("text", "Hi {player},\nyou can't play until {until}.\n\nReason: {reason}"),
        [newPart("line")],
        say("text", "If you think this is a mistake, answer this mail."),
      ],
    },
  },
  {
    id: "empty",
    label: "Empty",
    name: "",
    content: { ...base, subject: { en: "" }, parameters: [player], rows: [say("heading", "Hi {player}")] },
  },
];
