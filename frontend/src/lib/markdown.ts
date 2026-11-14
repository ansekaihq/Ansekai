import { Marked, type Tokens } from "marked";

// Markdown of the docs as the docs site shows it, raw HTML is shown as text and links only go to safe places

function escape(text: string) {
  return text.replace(/[&<>"']/g, (letter) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[letter] ?? letter);
}

function safeHref(href: string) {
  return /^(https?:|mailto:|#|\/|\.{0,2}\/|[\w-]+($|[#?]))/i.test(href) ? href : "#";
}

const markdown = new Marked({
  gfm: true,
  renderer: {
    html({ text }: Tokens.HTML | Tokens.Tag) {
      return escape(text);
    },
    link({ href, title, tokens }: Tokens.Link) {
      const label = this.parser.parseInline(tokens);

      return `<a href="${escape(safeHref(href))}"${title ? ` title="${escape(title)}"` : ""}>${label}</a>`;
    },
  },
});

export function renderMarkdown(text: string) {
  return markdown.parse(text, { async: false }) as string;
}
