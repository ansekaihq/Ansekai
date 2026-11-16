"use client";

import { useCallback, useEffect, useRef, useState } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { compile } from "@/lib/kumi/compile";
import { emptyGraph, type Graph, type KumiKind } from "@/lib/kumi/graph";
import { importCode } from "@/lib/kumi/import";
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
  const [asking, setAsking] = useState<"empty" | "code" | null>(null);
  const [refused, setRefused] = useState(""); // Why Kumi couldn't draw the code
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

  // The code is drawn as it is, a new piece of code starts from its event and code Kumi can't draw asks before it is replaced
  function toKumi() {
    const code = latest.current.code;

    if (!code.trim()) {
      swap({ graph: firstGraph(kind), code });
      return;
    }

    const imported = importCode(code, kind);

    if ("graph" in imported) {
      swap({ graph: imported.graph, code });
      return;
    }

    setRefused(imported.error);
    setAsking("empty");
  }

  function startEmpty() {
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
        <button type="button" role="tab" aria-selected={!!mode.graph} onClick={() => !mode.graph && toKumi()}>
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

      {asking === "empty" && (
        <ConfirmDialog
          title="Kumi can't draw this code"
          subject={refused}
          text="Change that line and try again, or start from an empty graph: Kumi writes the code from then on and the code in the editor is replaced when you save."
          action="Start an empty graph"
          onClose={() => setAsking(null)}
          onConfirm={startEmpty}
        />
      )}

      {asking === "code" && (
        <ConfirmDialog
          title="Turn the graph into code?"
          text="The Luau Kumi wrote stays in the editor and you write it by hand from now on. Kumi can draw it again later, as long as the code uses what Kumi has nodes for."
          action="Turn into code"
          onClose={() => setAsking(null)}
          onConfirm={toCode}
        />
      )}
    </>
  );
}
