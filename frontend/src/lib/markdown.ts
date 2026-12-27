import { Marked, type Tokens } from "marked";

// Markdown of the docs as the docs site shows it, raw HTML is shown as text and links only go to safe places

function escape(text: string) {
  return text.replace(/[&<>"']/g, (letter) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[letter] ?? letter);
}

// An image comes from the web or from a path of the site, a scheme like javascript: never
function safeSrc(src: string) {
  return /^(https?:|[^:/?#]*([/?#]|$))/i.test(src) ? src : "#";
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
    // The default writes the alt text as it came, a quote in it closed the attribute and the rest became attributes like onerror
    image({ href, title, text }: Tokens.Image) {
      return `<img src="${escape(safeSrc(href))}" alt="${escape(text)}"${title ? ` title="${escape(title)}"` : ""}>`;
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

// One line of it: links, code and emphasis without a paragraph around them, for a cell of a table or an entry of a list
export function renderInline(text: string) {
  return markdown.parseInline(text, { async: false }) as string;
}
