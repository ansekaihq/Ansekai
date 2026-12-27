"use client";

import { useCallback, useEffect, useLayoutEffect, useRef, useState, type ClipboardEvent, type KeyboardEvent } from "react";
import { createPortal } from "react-dom";

import { kindNames, type Parameter } from "../templates";
import own from "./editor.module.css";

type MailTextProps = {
  label: string;
  value: string;
  parameters: Parameter[];
  placeholder: string;
  most: number;
  lines?: boolean; // Enter starts a new line in it
  onChange: (text: string) => void;
  onFull: (most: number) => void; // Something didn't fit
  register: (insert: ((parameter: string) => void) | null) => void; // Gives the way to put a parameter into this text, and nothing when it goes
};

type Menu = { left: number; top: number; index: number };

const isName = /^[a-z][a-z0-9_]*$/;

function token(name: string) {
  const node = document.createElement("span");

  node.contentEditable = "false";
  node.dataset.parameter = name;
  node.className = own.token;
  node.textContent = name;

  return node;
}

// Made of nodes and never of HTML: whatever somebody typed is a text
function nodesOf(text: string, names: string[]) {
  return text
    .split(/(\{[a-z][a-z0-9_]*\})/)
    .filter((piece) => piece !== "")
    .map((piece) => (piece.startsWith("{") && names.includes(piece.slice(1, -1)) ? token(piece.slice(1, -1)) : document.createTextNode(piece)));
}

function read(node: Node): string {
  return [...node.childNodes]
    .map((child, index) => {
      if (child instanceof Text) {
        return child.data;
      }

      if (child instanceof HTMLElement && child.dataset.parameter) {
        return `{${child.dataset.parameter}}`;
      }

      return child.nodeName === "BR" ? "\n" : (child.nodeName === "DIV" && index > 0 ? "\n" : "") + read(child);
    })
    .join("");
}

// The range of the cursor when it is in this text
function rangeIn(node: HTMLElement) {
  const selection = getSelection();
  const range = selection?.rangeCount ? selection.getRangeAt(0) : null;

  return range && node.contains(range.startContainer) && node.contains(range.endContainer) ? range : null;
}

// Put the cursor behind so many letters of the text, a parameter counts as it is written
function setCursor(node: HTMLElement, letters: number) {
  const range = document.createRange();
  let left = letters;

  range.selectNodeContents(node);
  range.collapse(false);

  for (const child of node.childNodes) {
    const length = child instanceof Text ? child.data.length : read(child).length || ((child as HTMLElement).dataset?.parameter?.length ?? -2) + 2;

    if (left <= length) {
      if (child instanceof Text) {
        range.setStart(child, left);
      } else if (left === 0) {
        range.setStartBefore(child);
      } else {
        range.setStartAfter(child);
      }

      range.collapse(true);
      break;
    }

    left -= length;
  }

  getSelection()?.removeAllRanges();
  getSelection()?.addRange(range);
}

// Where two texts stop being the same at their ends: after an undo the cursor belongs there
function changedUntil(before: string, after: string) {
  let same = 0;

  while (same < Math.min(before.length, after.length) && before[before.length - 1 - same] === after[after.length - 1 - same]) {
    same++;
  }

  return after.length - same;
}

// The text of a part, typed right in the mail. A parameter in it is one piece, "{" offers them
export function MailText({ label, value, parameters, placeholder, most, lines = false, onChange, onFull, register }: MailTextProps) {
  const box = useRef<HTMLDivElement>(null);
  const [menu, setMenu] = useState<Menu | null>(null);
  const names = parameters.map((parameter) => parameter.name).join(",");
  const offered = parameters.filter((parameter) => isName.test(parameter.name));

  // What is asked from outside or later finds the text as it is now, not as it was when the question was handed out
  const now = useRef({ value, names, most, lines, onChange, onFull });

  useLayoutEffect(() => {
    now.current = { value, names, most, lines, onChange, onFull };
  });

  const write = useCallback((text: string) => {
    const node = box.current;

    if (node) {
      const before = read(node);

      node.replaceChildren(...nodesOf(text, now.current.names.split(",")));

      if (document.activeElement === node) {
        setCursor(node, changedUntil(before, text));
      }
    }
  }, []);

  // The browser owns what is in the box while somebody types. It is written anew only when it says something else, like after an undo
  useLayoutEffect(() => {
    const node = box.current;

    if (node && (read(node) !== value || [...node.querySelectorAll<HTMLElement>("[data-parameter]")].some((one) => !names.split(",").includes(one.dataset.parameter!)))) {
      write(value);
    }
  }, [value, names, write]);

  const tell = useCallback(() => {
    const node = box.current;

    if (!node) {
      return;
    }

    const text = read(node);

    if (text.length > now.current.most) {
      write(now.current.value);
      now.current.onFull(now.current.most);
    } else {
      now.current.onChange(text);
    }
  }, [write]);

  // Put a text at the cursor, or at the end when it is somewhere else. What doesn't fit changes nothing
  const put = useCallback(
    (text: string, brace = false) => {
      const node = box.current;

      if (!node) {
        return;
      }

      if (!rangeIn(node)) {
        node.focus();
        setCursor(node, read(node).length);
      }

      const range = rangeIn(node);

      if (!range) {
        return;
      }

      // The brace that opened the list goes
      if (brace && range.startContainer instanceof Text && range.startOffset > 0) {
        range.setStart(range.startContainer, range.startOffset - 1);
      }

      if (read(node).length - read(range.cloneContents()).length + text.length > now.current.most) {
        now.current.onFull(now.current.most);
        return;
      }

      range.deleteContents();

      const pieces = nodesOf(text, now.current.names.split(","));
      const last = pieces.at(-1);

      if (last) {
        const all = document.createDocumentFragment();

        all.append(...pieces);
        range.insertNode(all);
        range.setStartAfter(last);
        range.collapse(true);
        getSelection()?.removeAllRanges();
        getSelection()?.addRange(range);
      }

      setMenu(null);
      tell();
    },
    [tell],
  );

  useEffect(() => {
    register((name) => put(`{${name}}`));

    return () => register(null);
    // eslint-disable-next-line react-hooks/exhaustive-deps -- Once for each text, put() always finds the text of now
  }, [put]);

  // The clipboard gets the parameters in braces, so they come back as what they are, also from a translator
  function copy(event: ClipboardEvent, cut: boolean) {
    const node = box.current;
    const range = node && rangeIn(node);

    if (!range || range.collapsed) {
      return;
    }

    event.preventDefault();
    event.clipboardData.setData("text/plain", read(range.cloneContents()));

    if (cut) {
      range.deleteContents();
      tell();
    }
  }

  function paste(event: ClipboardEvent) {
    const text = event.clipboardData.getData("text/plain").replace(/\r\n?/g, "\n");

    event.preventDefault();
    put(lines ? text : text.replace(/\s*\n\s*/g, " "));
  }

  function typed() {
    const range = box.current && rangeIn(box.current);

    tell();

    if (range?.startContainer instanceof Text && range.startContainer.data[range.startOffset - 1] === "{" && offered.length > 0) {
      const at = range.getBoundingClientRect();

      setMenu({ left: Math.min(at.left, window.innerWidth - 260), top: Math.min(at.bottom + 8, window.innerHeight - offered.length * 40 - 24), index: 0 });
    } else {
      setMenu(null);
    }
  }

  function pressed(event: KeyboardEvent) {
    // Enter that ends a word of Japanese or Chinese is no Enter
    if (event.nativeEvent.isComposing) {
      return;
    }

    if (menu) {
      const by = event.key === "ArrowDown" ? 1 : event.key === "ArrowUp" ? -1 : 0;

      if (by !== 0) {
        event.preventDefault();
        setMenu({ ...menu, index: (menu.index + by + offered.length) % offered.length });
      } else if (event.key === "Enter" || event.key === "Tab") {
        event.preventDefault();
        put(`{${offered[menu.index].name}}`, true);
      } else if (event.key === "Escape") {
        event.stopPropagation();
        setMenu(null);
      }

      return;
    }

    if (event.key === "Enter" && !lines) {
      event.preventDefault();
    }
  }

  return (
    <>
      <div
        ref={box}
        className={own.words}
        role="textbox"
        aria-label={label}
        aria-multiline={lines}
        contentEditable="plaintext-only"
        suppressContentEditableWarning
        spellCheck={false}
        data-placeholder={placeholder}
        data-empty={value === ""}
        onInput={typed}
        onKeyDown={pressed}
        onCopy={(event) => copy(event, false)}
        onCut={(event) => copy(event, true)}
        onPaste={paste}
        onDrop={(event) => event.preventDefault()}
        onBlur={() => setMenu(null)}
      />

      {menu &&
        createPortal(
          <div className={own.menu} role="listbox" aria-label="Parameters" style={{ left: menu.left, top: menu.top }}>
            {offered.map((parameter, index) => (
              <button
                key={parameter.name}
                type="button"
                role="option"
                aria-selected={index === menu.index}
                onMouseDown={(event) => {
                  event.preventDefault(); // The cursor stays where it is
                  put(`{${parameter.name}}`, true);
                }}
              >
                {parameter.name}
                <small>{kindNames[parameter.kind]}</small>
              </button>
            ))}
          </div>,
          document.body,
        )}
    </>
  );
}
