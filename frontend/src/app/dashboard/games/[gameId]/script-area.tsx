"use client";

import { useCallback, useRef, useState } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { compile } from "@/lib/kumi/compile";
import { emptyGraph, type Graph, type KumiKind } from "@/lib/kumi/graph";
import { defaultValues, nodeDef } from "@/lib/kumi/nodes";

import { CodeArea } from "./code-area";
import styles from "./game.module.css";
import { KumiArea } from "./kumi-area";

type ScriptAreaProps = {
  start: string;
  graph: Graph | null; // A graph means Kumi writes the code
  kind: KumiKind;
  error?: string | null;
  onChange: (source: string, graph: Graph | null) => void;
  onSave: () => void;
};

const starters: Record<KumiKind, string> = { plugin: "rpc", loop: "tick", room: "room.join" };

// A new graph starts with the event that a thing of this kind always has
function firstGraph(kind: KumiKind): Graph {
  const def = nodeDef.get(starters[kind])!;

  return { ...emptyGraph(), nodes: [{ id: "start", type: def.type, x: 0, y: 0, values: defaultValues(def) }] };
}

// The code of a plugin, a loop or a room: written by hand, or drawn in Kumi which writes it
export function ScriptArea({ start, graph, kind, error, onChange, onSave }: ScriptAreaProps) {
  const [mode, setMode] = useState<{ graph: Graph | null; code: string }>({ graph, code: start });
  const [asking, setAsking] = useState<"kumi" | "code" | null>(null);
  const latest = useRef({ code: start, graph });

  const changed = useCallback(
    (code: string, next: Graph | null) => {
      latest.current = { code, graph: next };
      onChange(code, next);
    },
    [onChange],
  );

  function toKumi() {
    const next = firstGraph(kind);

    setAsking(null);
    setMode({ graph: next, code: latest.current.code });
    changed(compile(next, kind).source, next);
  }

  // The graph goes, the code it wrote stays and is code from now on
  function toCode() {
    const code = latest.current.graph ? compile(latest.current.graph, kind).source : latest.current.code;

    setAsking(null);
    setMode({ graph: null, code });
    changed(code, null);
  }

  return (
    <>
      <div className={styles.scriptModes} role="tablist" aria-label="Written as">
        <button type="button" role="tab" aria-selected={!mode.graph} onClick={() => mode.graph && setAsking("code")}>
          Code
        </button>
        <button type="button" role="tab" aria-selected={!!mode.graph} onClick={() => !mode.graph && (latest.current.code.trim() ? setAsking("kumi") : toKumi())}>
          Kumi
        </button>
      </div>

      {mode.graph ? (
        <KumiArea start={mode.graph} kind={kind} error={error} onChange={(next, compiled) => changed(compiled.source, next)} onSave={onSave} />
      ) : (
        <CodeArea start={mode.code} kind={kind} onChange={(code) => changed(code, null)} onSave={onSave} />
      )}

      {asking === "kumi" && (
        <ConfirmDialog
          title="Draw this in Kumi?"
          text="Kumi starts from an empty graph and writes the code from now on. The code in the editor is replaced when you save."
          action="Start a graph"
          onClose={() => setAsking(null)}
          onConfirm={toKumi}
        />
      )}

      {asking === "code" && (
        <ConfirmDialog
          title="Turn the graph into code?"
          text="The Luau Kumi wrote stays in the editor and you write it by hand from now on. The graph is gone once you save, Kumi can't read code back."
          action="Turn into code"
          onClose={() => setAsking(null)}
          onConfirm={toCode}
        />
      )}
    </>
  );
}
