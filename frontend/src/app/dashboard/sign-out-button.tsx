"use client";

import { useState } from "react";

import { irisNavigate } from "@/components/motion/iris-navigate";

import styles from "./dashboard.module.css";

export function SignOutButton({ label }: { label: string }) {
  const [pending, setPending] = useState(false);

  async function signOut() {
    setPending(true);

    try {
      await fetch("/api/auth/logout", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
      });
    } finally {
      irisNavigate("/");
    }
  }

  return (
    <button className={styles.signOut} type="button" disabled={pending} onClick={signOut}>
      {label}
    </button>
  );
}
