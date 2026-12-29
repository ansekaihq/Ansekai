"use client";

import Link from "next/link";
import { useState, type FormEvent } from "react";

import type { dictionaries } from "@/lib/i18n";
import { legalPaths, type Legal } from "@/lib/legal";

import { useAdmin } from "./admin-calls";
import styles from "./forms.module.css";
import { Said } from "./forms";

type Words = (typeof dictionaries)["en"]["admin"];

// Who sells through this site: the terms, the privacy policy and the refund policy name it, Paddle checks it before it sells
export function AdminLegal({ words, initial }: { words: Words; initial: Legal }) {
  const admin = useAdmin();
  const [legal, setLegal] = useState<Legal>(initial);
  const [status, setStatus] = useState<"" | "saving" | "saved" | "failed">("");

  async function save(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setStatus("saving");

    const answer = await admin.post("/api/admin/legal", legal);

    setStatus(answer.cancelled ? "" : answer.ok ? "saved" : "failed");
  }

  const field = (key: keyof Legal, label: string, hint: string, max: number, type = "text") => (
    <label className={styles.field}>
      <span>{label}</span>
      <input type={type} value={legal[key] ?? ""} maxLength={max} onChange={(event) => setLegal({ ...legal, [key]: event.target.value })} />
      <small>{hint}</small>
    </label>
  );

  return (
    <form className={styles.card} onSubmit={save}>
      <h2>{words.legal}</h2>
      <p className={styles.soft}>{words.legalText}</p>

      <div className={styles.two}>
        {field("name", words.legalName, words.legalNameHint, 200)}
        {field("country", words.legalCountry, words.legalCountryHint, 80)}
        <label className={styles.field}>
          <span>{words.legalAddress}</span>
          <textarea value={legal.address ?? ""} maxLength={500} rows={2} onChange={(event) => setLegal({ ...legal, address: event.target.value })} />
          <small>{words.legalAddressHint}</small>
        </label>
        {field("email", words.legalEmail, words.legalEmailHint, 254, "email")}
      </div>

      <p className={styles.soft}>
        {(Object.keys(legalPaths) as (keyof typeof legalPaths)[]).map((document, index) => (
          <span key={document}>
            {index > 0 && " · "}
            <Link href={legalPaths[document]} target="_blank">
              {legalPaths[document]}
            </Link>
          </span>
        ))}
      </p>

      <div className={styles.acts}>
        <button className={styles.dark} type="submit" disabled={status === "saving"}>
          {status === "saving" ? words.saving : words.save}
        </button>
        <Said text={status === "saved" ? words.saved : status === "failed" ? words.failed : ""} problem={status === "failed"} />
      </div>
    </form>
  );
}
