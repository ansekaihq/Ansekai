export type CodeLabel = "GDScript" | "C#" | "TypeScript" | "Luau" | "Shell" | "Git URL";

// A piece of a section. Texts, entries of lists, cells and answers are Markdown of one line, code is shown as it is
export type Block =
  | { text: string }
  | { list: string[] }
  | { steps: string[] }
  | { table: { head: string[]; rows: string[][] } }
  | { label: CodeLabel; code: string };

export type PageContent = {
  answer: string; // Two or three sentences that already answer the question of the page
  sections: { heading: string; blocks: Block[] }[];
  questions: { question: string; answer: string }[]; // Shown on the page and given to search engines word for word
  related: string[]; // Paths of the list
  sources: { name: string; url: string }[];
  checked?: string; // The day the facts and prices of others were read, a comparison has to have it
};
