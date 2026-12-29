"use client";

import { useEffect, useState, type InputHTMLAttributes } from "react";

import type { Language } from "@/lib/i18n";

// The parts the unlock screen and the question before a critical change have in common

export const digitsOf = (text: string) => text.replace(/\D/g, "").slice(0, 6);
export const lettersOf = (text: string) => text.replace(/[^0-9A-Za-z]/g, "").toUpperCase().slice(0, 10);

const inGroups = (text: string, size: number) => text.match(new RegExp(`.{1,${size}}`, "g"))?.join(" ") ?? "";

type CodeInputProps = Omit<InputHTMLAttributes<HTMLInputElement>, "value" | "onChange"> & { value: string; onValue: (code: string) => void };

// The six digits of the app, shown in two halves like the app shows them
export function AppCodeInput({ value, onValue, ...rest }: CodeInputProps) {
  return <input type="text" inputMode="numeric" autoComplete="one-time-code" required maxLength={7} placeholder="000 000" {...rest} value={inGroups(value, 3)} onChange={(event) => onValue(digitsOf(event.target.value))} />;
}

// The letters and digits of a mail
export function MailCodeInput({ value, onValue, ...rest }: CodeInputProps) {
  return (
    <input type="text" autoComplete="one-time-code" autoCapitalize="characters" spellCheck={false} required maxLength={14} placeholder="K7QM 4TXP" {...rest} value={inGroups(value, 4)} onChange={(event) => onValue(lettersOf(event.target.value))} />
  );
}

const waitForMail = 60; // Seconds until another mail can be asked for

// The seconds until another mail makes sense, from the moment the last one went
export function useMailWait(sentAt: number | null) {
  const [left, setLeft] = useState(0);

  useEffect(() => {
    if (sentAt === null) {
      return;
    }

    const tick = () => setLeft(Math.max(0, Math.ceil(waitForMail - (Date.now() - sentAt) / 1000)));

    tick();
    const timer = window.setInterval(tick, 500);

    return () => window.clearInterval(timer);
  }, [sentAt]);

  return left;
}

// "in 5 minutes", from the seconds the server says
export function waitText(seconds: number | undefined, language: Language) {
  const left = Math.max(1, Math.ceil(seconds ?? 900));
  const format = new Intl.RelativeTimeFormat(language === "tr" ? "tr-TR" : "en-US");

  return left < 90 ? format.format(left, "second") : left < 5400 ? format.format(Math.ceil(left / 60), "minute") : format.format(Math.ceil(left / 3600), "hour");
}
