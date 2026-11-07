"use client";

import { useRouter } from "next/navigation";
import { useState } from "react";

import styles from "./dashboard.module.css";

export function SignOutButton() {
  const router = useRouter();
  const [pending, setPending] = useState(false);

  async function signOut() {
    setPending(true);

    try {
      await fetch("/api/auth/logout", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
      });
    } finally {
      router.replace("/");
      router.refresh();
    }
  }

  return (
    <button className={styles.signOut} type="button" disabled={pending} onClick={signOut}>
      SAVE &amp; QUIT
    </button>
  );
}
