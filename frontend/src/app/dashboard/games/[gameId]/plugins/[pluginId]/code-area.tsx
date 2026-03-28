"use client";

import { indentWithTab, defaultKeymap, history, historyKeymap } from "@codemirror/commands";
import { bracketMatching, HighlightStyle, indentOnInput, StreamLanguage, syntaxHighlighting } from "@codemirror/language";
import { lua } from "@codemirror/legacy-modes/mode/lua";
import { EditorState } from "@codemirror/state";
import { drawSelection, EditorView, highlightActiveLine, keymap, lineNumbers } from "@codemirror/view";
import { tags } from "@lezer/highlight";
import { useEffect, useRef } from "react";

import styles from "../../game.module.css";

type CodeAreaProps = {
  start: string; // Only the first text, the editor owns the text after that
  onChange: (text: string) => void;
  onSave: () => void;
};

const theme = EditorView.theme(
  {
    "&": { height: "100%", background: "transparent", color: "#ece9f5", fontSize: "0.95rem" },
    "&.cm-focused": { outline: "none" },
    ".cm-scroller": { fontFamily: 'ui-monospace, "SF Mono", "Cascadia Code", monospace', lineHeight: "1.6" },
    ".cm-gutters": { background: "transparent", border: "0", color: "#5f5a6e" },
    ".cm-activeLine": { background: "rgba(255, 255, 255, 0.04)" },
    ".cm-activeLineGutter": { background: "transparent", color: "#a9a4b8" },
    ".cm-content": { caretColor: "#9d92ff" },
    ".cm-cursor": { borderLeftColor: "#9d92ff" },
    ".cm-selectionBackground, &.cm-focused .cm-selectionBackground": { background: "rgba(157, 146, 255, 0.28) !important" },
    ".cm-matchingBracket, &.cm-focused .cm-matchingBracket": { background: "rgba(157, 146, 255, 0.25)", color: "inherit" },
  },
  { dark: true },
);

const colors = HighlightStyle.define([
  { tag: tags.comment, color: "#6f6a80", fontStyle: "italic" },
  { tag: tags.keyword, color: "#b4a9ff" },
  { tag: tags.string, color: "#8ed6a8" },
  { tag: tags.number, color: "#ffb37a" },
  { tag: [tags.bool, tags.null, tags.atom], color: "#ffb37a" },
  { tag: [tags.function(tags.variableName), tags.standard(tags.variableName)], color: "#7fc8f8" },
  { tag: tags.operator, color: "#c9c4d8" },
]);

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
          syntaxHighlighting(colors),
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

  return <div ref={host} className={styles.ideCode} aria-label="Code" data-lenis-prevent />;
}
