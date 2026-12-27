// The parts a mail is put together from. The server checks every field again and makes the HTML, the panel never does
export type PartType = "heading" | "text" | "button" | "code" | "image" | "line" | "space";
export type Part = { type: PartType; text?: string; url?: string; image?: string };
export type ParameterKind = "text" | "player" | "link";
export type Parameter = { name: string; kind: ParameterKind; sample: string; most: number };
export type Content = { subject: string; accent: string; background: string; language: "en" | "tr"; parameters: Parameter[]; parts: Part[] };
export type Template = { id: string; name: string; version: number; content: Content };
export type Listed = { id: string; name: string; version: number; updatedAt: string; optedOut: number; subject: string; accent: string; parameters: string }; // The names of the parameters with commas
export type Look = { accent: string; logo: string | null };
export type TemplatesPage = { templates: Listed[]; look: Look; reach: { verified: number; players: number } };

// The frame of a preview runs nothing, loads nothing and its links go nowhere. The server made the HTML already, this is the second lock
const guard = `<meta http-equiv="Content-Security-Policy" content="default-src 'none'; img-src data:; style-src 'unsafe-inline'"><base target="_blank">`;

export const framed = (html: string) => html.replace("<head>", `<head>${guard}`);

export const partNames: Record<PartType, string> = { heading: "Heading", text: "Text", button: "Button", code: "Code box", image: "Picture", line: "Line", space: "Space" };

export const kindNames: Record<ParameterKind, string> = { text: "Text from your code", player: "Typed by a player", link: "End of a link" };

export const templateErrors: Record<string, string> = {
  invalid_name: "Name it with small letters, digits and dashes, like gift-code. Your code uses this name.",
  name_taken: "Another template has this name.",
  invalid_subject: "The subject is empty or longer than 150 letters.",
  invalid_color: "Pick a color.",
  invalid_parameter: "A parameter needs its own name of small letters, digits and _, and a sample that fits.",
  too_many_parameters: "A mail has at most 20 parameters.",
  no_parts: "Add a part, an empty mail helps nobody.",
  too_many_parts: "A mail has at most 30 parts.",
  invalid_part: "One of the parts isn't complete.",
  invalid_text: "One of the texts is empty or too long.",
  invalid_url: "A button leads to an https address. Only parameters of the kind End of a link can stand in it, behind the domain.",
  invalid_image: "Pick a picture for the picture part.",
  image_not_found: "A picture is gone. Pick it again.",
  image_too_large: "This picture is too large.",
  images_too_large: "The pictures of one mail are too large together.",
  too_many_images: "A mail has at most 3 pictures, and a game keeps 100. Pictures no template uses go after a while.",
  mail_too_large: "This mail is too long. Mail apps hide the end of a long one, make it shorter.",
  too_many_templates: "A game has at most 50 templates.",
  template_not_found: "This template is gone.",
  too_many_requests: "Too many changes at once. Wait a minute.",
  region_updating: "The server of this game is being updated. Try again in a few minutes.",
};

const look = { accent: "#5b4bff", background: "#f6f3ee", language: "en" as const };
const player: Parameter = { name: "player", kind: "player", sample: "Mia", most: 40 };

// Something to start from, nobody likes an empty page
export const starters: { id: string; label: string; name: string; content: Content }[] = [
  {
    id: "gift",
    label: "Gift code",
    name: "gift-code",
    content: {
      ...look,
      subject: "A gift for {player}",
      parameters: [player, { name: "code", kind: "text", sample: "ABCD-1234", most: 40 }],
      parts: [
        { type: "heading", text: "Hi {player}, this is for you" },
        { type: "text", text: "Thank you for playing. Type this code into the game to get your gift:" },
        { type: "code", text: "{code}" },
      ],
    },
  },
  {
    id: "ban",
    label: "Account notice",
    name: "account-notice",
    content: {
      ...look,
      subject: "About your account",
      parameters: [player, { name: "reason", kind: "text", sample: "Using a speed hack", most: 200 }, { name: "until", kind: "text", sample: "3 January", most: 40 }],
      parts: [
        { type: "heading", text: "Your account is suspended" },
        { type: "text", text: "Hi {player},\nyou can't play until {until}.\n\nReason: {reason}" },
        { type: "line" },
        { type: "text", text: "If you think this is a mistake, answer this mail." },
      ],
    },
  },
  {
    id: "empty",
    label: "Empty",
    name: "",
    content: { ...look, subject: "", parameters: [player], parts: [{ type: "heading", text: "Hi {player}" }] },
  },
];
