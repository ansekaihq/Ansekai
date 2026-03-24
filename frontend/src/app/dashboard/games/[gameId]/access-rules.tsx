"use client";

import { useState } from "react";

import styles from "./game.module.css";

type AccessOption<Access> = { id: Access; label: string; text: string };

type AccessRulesProps<Access extends string> = {
  gameId: string;
  endpoint: string;
  field: "keys" | "paths"; // The name of the rules in the request
  options: AccessOption<Access>[];
  fallback: Access;
  rules: Record<string, Access>;
  newRule: Access;
  placeholder: string;
  hint: string;
  title: string;
  save: string;
  onSaved: () => void;
};

const maxRules = 200;

// Who reaches what, one default and rules for single names
export function AccessRules<Access extends string>({ gameId, endpoint, field, options, fallback: first, rules: saved, newRule, placeholder, hint, title, save: saveLabel, onSaved }: AccessRulesProps<Access>) {
  const [fallback, setFallback] = useState<Access>(first);
  const [rules, setRules] = useState(Object.entries(saved).map(([name, access]) => ({ name, access: access as Access })));
  const [pending, setPending] = useState(false);
  const [status, setStatus] = useState<"saved" | "invalid" | "failed" | null>(null);

  function change(index: number, part: Partial<{ name: string; access: Access }>) {
    setRules(rules.map((rule, position) => (position === index ? { ...rule, ...part } : rule)));
    setStatus(null);
  }

  async function save() {
    setPending(true);
    setStatus(null);

    try {
      const response = await fetch(endpoint, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, defaultAccess: fallback, [field]: Object.fromEntries(rules.map((rule) => [rule.name.trim(), rule.access])) }),
      });

      if (response.ok) {
        setStatus("saved");
        onSaved();
      } else {
        setStatus(response.status === 400 ? "invalid" : "failed");
      }
    } catch {
      setStatus("failed");
    }

    setPending(false);
  }

  return (
    <>
      <p className={styles.hint}>{hint}</p>

      <h4 className={styles.subgroup}>Default</h4>

      <div className={styles.deliveries} role="radiogroup" aria-label="Default access">
        {options.map((item) => (
          <button
            key={item.id}
            type="button"
            role="radio"
            aria-checked={item.id === fallback}
            onClick={() => {
              setFallback(item.id);
              setStatus(null);
            }}
          >
            <b>{item.label}</b>
            <small>{item.text}</small>
          </button>
        ))}
      </div>

      <h4 className={styles.subgroup}>{title}</h4>

      {rules.length > 0 && (
        <ul className={styles.rules}>
          {rules.map((rule, index) => (
            <li key={index} className={styles.keyRule}>
              <input aria-label="Name" placeholder={placeholder} maxLength={256} spellCheck={false} value={rule.name} onChange={(event) => change(index, { name: event.target.value })} />

              <select aria-label="Access" value={rule.access} onChange={(event) => change(index, { access: event.target.value as Access })}>
                {options.map((item) => (
                  <option key={item.id} value={item.id}>
                    {item.label}
                  </option>
                ))}
              </select>

              <button
                className={styles.ruleRemove}
                type="button"
                aria-label="Remove rule"
                onClick={() => {
                  setRules(rules.filter((_, position) => position !== index));
                  setStatus(null);
                }}
              >
                ×
              </button>
            </li>
          ))}
        </ul>
      )}

      {rules.length < maxRules && (
        <button className={styles.addRule} type="button" onClick={() => setRules([...rules, { name: "", access: newRule }])}>
          + Add rule
        </button>
      )}

      <div className={styles.tokenSave}>
        <button className="button" type="button" disabled={pending} onClick={save}>
          {pending ? "Saving..." : saveLabel}
        </button>

        <span role="status">
          {status === "saved" && <span className={styles.ok}>Saved.</span>}
          {status === "invalid" && <span className={styles.error}>Names use letters, digits and _ - . : only.</span>}
          {status === "failed" && <span className={styles.error}>Couldn&apos;t save that. Try again.</span>}
        </span>
      </div>
    </>
  );
}
