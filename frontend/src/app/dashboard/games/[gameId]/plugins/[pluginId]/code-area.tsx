"use client";

import { indentWithTab, defaultKeymap, history, historyKeymap } from "@codemirror/commands";
import { bracketMatching, defaultHighlightStyle, indentOnInput, StreamLanguage, syntaxHighlighting } from "@codemirror/language";
import { lua } from "@codemirror/legacy-modes/mode/lua";
import { EditorState } from "@codemirror/state";
import { drawSelection, EditorView, highlightActiveLine, keymap, lineNumbers } from "@codemirror/view";
import { useEffect, useRef } from "react";

import styles from "../../game.module.css";

type CodeAreaProps = {
  start: string; // Only the first text, the editor owns the text after that
  onChange: (text: string) => void;
  onSave: () => void;
};

const theme = EditorView.theme({
  "&": { height: "26rem", background: "transparent", fontSize: "0.9rem" },
  "&.cm-focused": { outline: "none" },
  ".cm-scroller": { fontFamily: 'ui-monospace, "SF Mono", "Cascadia Code", monospace', lineHeight: "1.55" },
  ".cm-gutters": { background: "transparent", border: "0", color: "var(--ink-soft)" },
  ".cm-activeLine": { background: "rgba(23, 21, 31, 0.035)" },
  ".cm-content": { caretColor: "var(--brand)" },
});

export function CodeArea({ start, onChange, onSave }: CodeAreaProps) {
  const host = useRef<HTMLDivElement>(null);
  const handlers = useRef({ onChange, onSave });

  useEffect(() => {
    handlers.current = { onChange, onSave };
  }, [onChange, onSave]);

  useEffect(() => {
    if (!host.current) {
      return;
    }

    const view = new EditorView({
      parent: host.current,
      state: EditorState.create({
        doc: start,
        extensions: [
          lineNumbers(),
          history(),
          drawSelection(),
          indentOnInput(),
          bracketMatching(),
          highlightActiveLine(),
          StreamLanguage.define(lua),
          syntaxHighlighting(defaultHighlightStyle),
          EditorState.tabSize.of(2),
          keymap.of([
            {
              key: "Mod-s",
              run: () => {
                handlers.current.onSave();
                return true;
              },
            },
            ...defaultKeymap,
            ...historyKeymap,
            indentWithTab,
          ]),
          EditorView.updateListener.of((update) => {
            if (update.docChanged) {
              handlers.current.onChange(update.state.doc.toString());
            }
          }),
          theme,
        ],
      }),
    });

    return () => view.destroy();
  }, [start]);

  return <div ref={host} className={styles.editorFrame} aria-label="Code" />;
}
