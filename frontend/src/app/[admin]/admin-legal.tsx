"use client";

import Link from "next/link";
import { useState, type FormEvent } from "react";

import type { dictionaries } from "@/lib/i18n";
import { legalPaths, type Legal } from "@/lib/legal";

import styles from "./admin.module.css";

type Words = (typeof dictionaries)["en"]["admin"];

// Who sells through this site: the terms, the privacy policy and the refund policy name it, Paddle checks it before it sells
export function AdminLegal({ words, adminPath, initial }: { words: Words; adminPath: string; initial: Legal }) {
  const [legal, setLegal] = useState<Legal>(initial);
  const [status, setStatus] = useState<"" | "saving" | "saved" | "failed">("");

  async function save(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setStatus("saving");

    try {
      const response = await fetch("/api/admin/legal", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify(legal),
      });

      setStatus(response.ok ? "saved" : "failed");
    } catch {
      setStatus("failed");
    }
  }

  const field = (key: keyof Legal, label: string, hint: string, max: number, type = "text") => (
    <label className={styles.field}>
      <span>{label}</span>
      <input type={type} value={legal[key] ?? ""} maxLength={max} onChange={(event) => setLegal({ ...legal, [key]: event.target.value })} />
      <small className={styles.hint}>{hint}</small>
    </label>
  );

  return (
    <form className={styles.card} onSubmit={save}>
      <h2>{words.legal}</h2>
      <p className={styles.hint}>{words.legalText}</p>

      {field("name", words.legalName, words.legalNameHint, 200)}
      {field("address", words.legalAddress, words.legalAddressHint, 500)}
      {field("country", words.legalCountry, words.legalCountryHint, 80)}
      {field("email", words.legalEmail, words.legalEmailHint, 254, "email")}

      <p className={styles.hint}>
        {(Object.keys(legalPaths) as (keyof typeof legalPaths)[]).map((document, index) => (
          <span key={document}>
            {index > 0 && " · "}
            <Link href={legalPaths[document]} target="_blank">
              {legalPaths[document]}
            </Link>
          </span>
        ))}
      </p>

      <div className={styles.saveRow}>
        <button className="button" type="submit" disabled={status === "saving"}>
          {status === "saving" ? words.saving : words.save}
        </button>
        <span role="status">{status === "saved" ? words.saved : status === "failed" ? words.failed : ""}</span>
      </div>
    </form>
  );
}
