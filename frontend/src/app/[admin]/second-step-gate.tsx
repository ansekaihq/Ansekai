"use client";

import { useState } from "react";

import { Logo } from "@/components/logo";
import { dictionaries, type Language } from "@/lib/i18n";

import { AdminCalls } from "./admin-calls";
import { AdminSecurity } from "./admin-security";
import styles from "./admin.module.css";
import forms from "./forms.module.css";
import panel from "../dashboard/dashboard.module.css";

// An admin without a second step sees nothing of the admin side but this, the server opens no route of it until the step is on
export function SecondStepGate({ adminPath, language }: { adminPath: string; language: Language }) {
  const words = dictionaries[language].admin;
  const [enabled, setEnabled] = useState(false);

  return (
    <div className={panel.page}>
      <header className={panel.header}>
        <Logo href="/dashboard" />
      </header>

      <main className={panel.main}>
        <div className={styles.content}>
          <h1 className={styles.title}>{words.secondRequired}</h1>
          <p className={styles.lead}>{words.secondRequiredText}</p>

          <AdminCalls path={adminPath} gate language={language}>
            <AdminSecurity words={words} onEnabled={() => setEnabled(true)} />
          </AdminCalls>

          {enabled && (
            <div className={forms.acts}>
              <button className={forms.dark} type="button" onClick={() => window.location.reload()}>
                {words.secondContinue}
              </button>
            </div>
          )}
        </div>
      </main>
    </div>
  );
}
