'use client';

import React, { useRef, useEffect } from 'react';
import Editor, { OnMount } from '@monaco-editor/react';

interface RustCodeEditorProps {
  code: string;
  onChange: (value: string) => void;
  onSave?: () => void;
  onFormat?: () => void;
  filename: string;
  apiUrl: string;
}

export default function RustCodeEditor({
  code,
  onChange,
  onSave,
  onFormat,
  filename,
  apiUrl,
}: RustCodeEditorProps) {
  const editorRef = useRef<any>(null);
  const monacoRef = useRef<any>(null);

  const handleEditorMount: OnMount = (editor, monaco) => {
    editorRef.current = editor;
    monacoRef.current = monaco;

    // Define Custom High-Contrast Anteiku Dark Theme
    monaco.editor.defineTheme('anteiku-rust-dark', {
      base: 'vs-dark',
      inherit: true,
      rules: [
        { token: 'keyword', foreground: 'f97316', fontStyle: 'bold' }, // Rust orange
        { token: 'keyword.fn', foreground: 'fb923c', fontStyle: 'bold' },
        { token: 'type', foreground: '38bdf8', fontStyle: 'bold' }, // Cyan
        { token: 'type.identifier', foreground: '38bdf8' },
        { token: 'identifier', foreground: 'f1f5f9' },
        { token: 'string', foreground: '4ade80' }, // Green
        { token: 'string.quote', foreground: '22c55e' },
        { token: 'number', foreground: 'fbbf24' }, // Amber
        { token: 'comment', foreground: '64748b', fontStyle: 'italic' },
        { token: 'macro', foreground: 'e879f9', fontStyle: 'bold' }, // Purple/Pink
        { token: 'delimiter', foreground: '94a3b8' },
        { token: 'operator', foreground: 'cbd5e1' },
      ],
      colors: {
        'editor.background': '#090d16',
        'editor.foreground': '#f1f5f9',
        'editorCursor.foreground': '#ea580c',
        'editor.lineHighlightBackground': '#0e1424',
        'editorLineNumber.foreground': '#334155',
        'editorLineNumber.activeForeground': '#ea580c',
        'editor.selectionBackground': '#1e293b',
        'editor.inactiveSelectionBackground': '#131b2e',
        'editorIndentGuide.background1': '#131b2e',
        'editorIndentGuide.activeBackground1': '#ea580c44',
      },
    });

    monaco.editor.setTheme('anteiku-rust-dark');

    // Register Rust Autocompletions & Snippets
    monaco.languages.registerCompletionItemProvider('rust', {
      provideCompletionItems: (model: any, position: any) => {
        const word = model.getWordUntilPosition(position);
        const range = {
          startLineNumber: position.lineNumber,
          endLineNumber: position.lineNumber,
          startColumn: word.startColumn,
          endColumn: word.endColumn,
        };

        const suggestions = [
          // Rust Keywords
          {
            label: 'fn',
            kind: monaco.languages.CompletionItemKind.Snippet,
            insertText: 'pub fn ${1:name}(${2}) -> ${3:Result<(), Box<dyn std::error::Error>>>} {\n    ${0}\n}',
            insertTextRules: monaco.languages.CompletionItemInsertTextRule.InsertAsSnippet,
            documentation: 'Declare a public Rust function',
            range,
          },
          {
            label: 'struct',
            kind: monaco.languages.CompletionItemKind.Snippet,
            insertText: '#[derive(Debug, Clone)]\npub struct ${1:Name} {\n    pub ${2:field}: ${3:String},\n}',
            insertTextRules: monaco.languages.CompletionItemInsertTextRule.InsertAsSnippet,
            documentation: 'Declare a public Rust struct with derive attributes',
            range,
          },
          {
            label: 'impl',
            kind: monaco.languages.CompletionItemKind.Snippet,
            insertText: 'impl ${1:Type} {\n    pub fn new() -> Self {\n        Self { ${0} }\n    }\n}',
            insertTextRules: monaco.languages.CompletionItemInsertTextRule.InsertAsSnippet,
            documentation: 'Implement methods for a Rust struct',
            range,
          },
          {
            label: 'match',
            kind: monaco.languages.CompletionItemKind.Snippet,
            insertText: 'match ${1:expr} {\n    Ok(${2:val}) => ${3},\n    Err(err) => eprintln!("Error: {}", err),\n}',
            insertTextRules: monaco.languages.CompletionItemInsertTextRule.InsertAsSnippet,
            documentation: 'Pattern match on a Result or Option',
            range,
          },
          {
            label: 'if let',
            kind: monaco.languages.CompletionItemKind.Snippet,
            insertText: 'if let Some(${1:val}) = ${2:option} {\n    ${0}\n}',
            insertTextRules: monaco.languages.CompletionItemInsertTextRule.InsertAsSnippet,
            documentation: 'Conditional if let pattern matching',
            range,
          },
          {
            label: 'println!',
            kind: monaco.languages.CompletionItemKind.Snippet,
            insertText: 'println!("${1:message}: {:?}", ${2:var});',
            insertTextRules: monaco.languages.CompletionItemInsertTextRule.InsertAsSnippet,
            documentation: 'Print formatted text to stdout with debug specifier',
            range,
          },
          {
            label: 'eprintln!',
            kind: monaco.languages.CompletionItemKind.Snippet,
            insertText: 'eprintln!("[ERROR] ${1:message}: {:?}", ${2:err});',
            insertTextRules: monaco.languages.CompletionItemInsertTextRule.InsertAsSnippet,
            documentation: 'Print formatted error message to stderr',
            range,
          },
          {
            label: 'hashmap',
            kind: monaco.languages.CompletionItemKind.Snippet,
            insertText: 'use std::collections::HashMap;\nlet mut ${1:map} = HashMap::new();',
            insertTextRules: monaco.languages.CompletionItemInsertTextRule.InsertAsSnippet,
            documentation: 'Instantiate a new Rust HashMap',
            range,
          },
          {
            label: 'vec_init',
            kind: monaco.languages.CompletionItemKind.Snippet,
            insertText: 'let mut ${1:items}: Vec<${2:String}> = Vec::new();',
            insertTextRules: monaco.languages.CompletionItemInsertTextRule.InsertAsSnippet,
            documentation: 'Initialize a new empty vector',
            range,
          },
          // Anteiku Plugin Engine Snippets
          {
            label: 'anteiku_module',
            kind: monaco.languages.CompletionItemKind.Snippet,
            insertText: '// Anteiku Plugin Engine - Rust Runtime\n\npub struct ${1:Engine} {\n    pub name: &\'static str,\n}\n\nimpl ${1:Engine} {\n    pub fn init() -> Self {\n        println!("[Anteiku] Initializing Rust runtime extension...");\n        Self { name: "${1:Engine}" }\n    }\n}\n\npub fn main() {\n    let _ = ${1:Engine}::init();\n}\n',
            insertTextRules: monaco.languages.CompletionItemInsertTextRule.InsertAsSnippet,
            documentation: 'Anteiku standard Rust plugin entrypoint template',
            range,
          },
          {
            label: 'anteiku_hook',
            kind: monaco.languages.CompletionItemKind.Snippet,
            insertText: 'pub fn on_packet_event(client_id: u64, payload: &[u8]) -> Result<bool, Box<dyn std::error::Error>> {\n    // Intercept and validate network event\n    println!("[Anteiku Hook] Event from client {}: bytes={}", client_id, payload.len());\n    Ok(true)\n}\n',
            insertTextRules: monaco.languages.CompletionItemInsertTextRule.InsertAsSnippet,
            documentation: 'Anteiku network / packet interception event hook in Rust',
            range,
          },
          // Common Rust types
          { label: 'String', kind: monaco.languages.CompletionItemKind.Class, insertText: 'String', range },
          { label: 'Vec', kind: monaco.languages.CompletionItemKind.Class, insertText: 'Vec<${1:T}>', insertTextRules: monaco.languages.CompletionItemInsertTextRule.InsertAsSnippet, range },
          { label: 'Result', kind: monaco.languages.CompletionItemKind.Class, insertText: 'Result<${1:T}, ${2:E}>', insertTextRules: monaco.languages.CompletionItemInsertTextRule.InsertAsSnippet, range },
          { label: 'Option', kind: monaco.languages.CompletionItemKind.Class, insertText: 'Option<${1:T}>', insertTextRules: monaco.languages.CompletionItemInsertTextRule.InsertAsSnippet, range },
          { label: 'Box', kind: monaco.languages.CompletionItemKind.Class, insertText: 'Box<${1:T}>', insertTextRules: monaco.languages.CompletionItemInsertTextRule.InsertAsSnippet, range },
          { label: 'Arc', kind: monaco.languages.CompletionItemKind.Class, insertText: 'std::sync::Arc<${1:T}>', insertTextRules: monaco.languages.CompletionItemInsertTextRule.InsertAsSnippet, range },
          { label: 'Mutex', kind: monaco.languages.CompletionItemKind.Class, insertText: 'std::sync::Mutex<${1:T}>', insertTextRules: monaco.languages.CompletionItemInsertTextRule.InsertAsSnippet, range },
          { label: 'u32', kind: monaco.languages.CompletionItemKind.Keyword, insertText: 'u32', range },
          { label: 'u64', kind: monaco.languages.CompletionItemKind.Keyword, insertText: 'u64', range },
          { label: 'usize', kind: monaco.languages.CompletionItemKind.Keyword, insertText: 'usize', range },
          { label: 'bool', kind: monaco.languages.CompletionItemKind.Keyword, insertText: 'bool', range },
        ];

        return { suggestions };
      },
    });

    // Register Document Formatting Provider with backend rustfmt
    monaco.languages.registerDocumentFormattingEditProvider('rust', {
      provideDocumentFormattingEdits: async (model: any) => {
        try {
          const rawCode = model.getValue();
          const res = await fetch(`${apiUrl}/api/plugins/format-rust`, {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ code: rawCode }),
          });
          const data = await res.json();
          if (data.success && data.formatted) {
            return [
              {
                range: model.getFullModelRange(),
                text: data.formatted,
              },
            ];
          }
        } catch (err) {
          console.warn('rustfmt provider error:', err);
        }
        return [];
      },
    });

    // Keyboard shortcut: Ctrl+S / Cmd+S for save
    editor.addCommand(monaco.KeyMod.CtrlCmd | monaco.KeyCode.KeyS, () => {
      if (onSave) onSave();
    });
  };

  return (
    <div style={{ width: '100%', height: '100%', minHeight: '540px', position: 'relative' }}>
      <Editor
        height="100%"
        width="100%"
        language="rust"
        theme="anteiku-rust-dark"
        value={code}
        onChange={(val) => onChange(val || '')}
        onMount={handleEditorMount}
        options={{
          fontSize: 14.5,
          fontFamily: "'JetBrains Mono', 'Fira Code', 'Cascadia Code', monospace",
          lineHeight: 24,
          letterSpacing: 0.3,
          minimap: { enabled: true, scale: 1 },
          scrollBeyondLastLine: false,
          automaticLayout: true,
          bracketPairColorization: { enabled: true },
          guides: { indentation: true, bracketPairs: true },
          tabSize: 4,
          insertSpaces: true,
          wordWrap: 'on',
          suggestOnTriggerCharacters: true,
          quickSuggestions: { other: true, comments: false, strings: true },
          cursorBlinking: 'smooth',
          cursorSmoothCaretAnimation: 'on',
          smoothScrolling: true,
          formatOnPaste: false,
          formatOnType: false,
          padding: { top: 20, bottom: 20 },
        }}
        loading={
          <div
            style={{
              height: '100%',
              display: 'flex',
              alignItems: 'center',
              justifyContent: 'center',
              color: '#64748b',
              fontSize: '14px',
              background: '#090d16',
            }}
          >
            Initializing Rust Monaco Studio...
          </div>
        }
      />
    </div>
  );
}
