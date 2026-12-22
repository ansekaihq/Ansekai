"use client";

import { useState } from "react";

import { dictionaries, type Language } from "@/lib/i18n";

import { AdminSecurity } from "./admin-security";
import styles from "./admin.module.css";
import panel from "../dashboard/dashboard.module.css";

// An admin without a second step sees nothing of the admin side but this, the server opens no route of it until the step is on
export function SecondStepGate({ adminPath, language }: { adminPath: string; language: Language }) {
  const words = dictionaries[language].admin;
  const [enabled, setEnabled] = useState(false);

  return (
    <main className={panel.main}>
      <div className={styles.shell}>
      <section className={styles.card}>
        <h1>{words.secondRequired}</h1>
        <p className={styles.hint}>{words.secondRequiredText}</p>
      </section>

      <AdminSecurity words={words} adminPath={adminPath} onEnabled={() => setEnabled(true)} />

      {enabled && (
        <button className="button" type="button" onClick={() => window.location.reload()}>
          {words.secondContinue}
        </button>
      )}
      </div>
    </main>
  );
}
