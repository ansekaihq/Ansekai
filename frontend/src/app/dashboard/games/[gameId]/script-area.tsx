"use client";

import { useCallback, useEffect, useRef, useState } from "react";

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
const leaveMs = 180; // The old view fades out before the new one comes in

// A new graph starts with the event that a thing of this kind always has
function firstGraph(kind: KumiKind): Graph {
  const def = nodeDef.get(starters[kind])!;

  return { ...emptyGraph(), nodes: [{ id: "start", type: def.type, x: 0, y: 0, values: defaultValues(def) }] };
}

// The code of a plugin, a loop or a room: written by hand, or drawn in Kumi which writes it
export function ScriptArea({ start, graph, kind, error, onChange, onSave }: ScriptAreaProps) {
  const [mode, setMode] = useState<{ graph: Graph | null; code: string }>({ graph, code: start });
  const [asking, setAsking] = useState<"kumi" | "code" | null>(null);
  const [leaving, setLeaving] = useState(false);
  const latest = useRef({ code: start, graph });
  const timer = useRef<number | undefined>(undefined);

  useEffect(() => () => window.clearTimeout(timer.current), []);

  const changed = useCallback(
    (code: string, next: Graph | null) => {
      latest.current = { code, graph: next };
      onChange(code, next);
    },
    [onChange],
  );

  // The old view fades away, then the new one rises in, someone who asked for less motion gets the swap at once
  function swap(next: { graph: Graph | null; code: string }) {
    const quiet = window.matchMedia("(prefers-reduced-motion: reduce)").matches;

    setAsking(null);
    setLeaving(!quiet);
    window.clearTimeout(timer.current);

    timer.current = window.setTimeout(
      () => {
        setMode(next);
        setLeaving(false);
        changed(next.graph ? compile(next.graph, kind).source : next.code, next.graph);
      },
      quiet ? 0 : leaveMs,
    );
  }

  function toKumi() {
    swap({ graph: firstGraph(kind), code: latest.current.code });
  }

  // The graph goes, the code it wrote stays and is code from now on
  function toCode() {
    swap({ graph: null, code: latest.current.graph ? compile(latest.current.graph, kind).source : latest.current.code });
  }

  return (
    <>
      <div className={styles.scriptModes} role="tablist" aria-label="Written as">
        <span className={styles.scriptPill} data-on={mode.graph ? "kumi" : "code"} aria-hidden="true" />
        <button type="button" role="tab" aria-selected={!mode.graph} onClick={() => mode.graph && setAsking("code")}>
          Code
        </button>
        <button type="button" role="tab" aria-selected={!!mode.graph} onClick={() => !mode.graph && (latest.current.code.trim() ? setAsking("kumi") : toKumi())}>
          Kumi
        </button>
      </div>

      <div key={mode.graph ? "kumi" : "code"} className={`${styles.scriptView} ${leaving ? styles.scriptLeaving : ""}`}>
        {mode.graph ? (
          <KumiArea start={mode.graph} kind={kind} error={error} onChange={(next, compiled) => changed(compiled.source, next)} onSave={onSave} />
        ) : (
          <CodeArea start={mode.code} kind={kind} onChange={(code) => changed(code, null)} onSave={onSave} />
        )}
      </div>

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
