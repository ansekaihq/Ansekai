"use client";

import { useRouter } from "next/navigation";
import { useRef, useState } from "react";

import { initials } from "@/lib/initials";

import styles from "./account.module.css";

const kSide = 256; // The picture is drawn this big a side, the server keeps no more
const problems: Record<string, string> = {
  invalid_name: "A name has 1 to 80 letters.",
  invalid_avatar: "Pick a PNG, JPEG or WebP picture.",
  avatar_too_large: "That picture is too big, pick a smaller one.",
};

// The middle square of a picture at kSide pixels, WebP where the browser makes it and PNG where it doesn't
async function square(file: File): Promise<Blob> {
  const bitmap = await createImageBitmap(file);
  const side = Math.min(bitmap.width, bitmap.height);
  const canvas = document.createElement("canvas");

  canvas.width = kSide;
  canvas.height = kSide;
  canvas.getContext("2d")?.drawImage(bitmap, (bitmap.width - side) / 2, (bitmap.height - side) / 2, side, side, 0, 0, kSide, kSide);
  bitmap.close();

  return new Promise((resolve, reject) => canvas.toBlob((blob) => (blob ? resolve(blob) : reject(new Error("no picture"))), "image/webp", 0.88));
}

// The name others see and the picture beside it
export function ProfileCard({ email, displayName, avatar }: { email: string; displayName: string; avatar: string | null }) {
  const router = useRouter();
  const picker = useRef<HTMLInputElement>(null);
  const [name, setName] = useState(displayName);
  const [saved, setSaved] = useState(displayName);
  const [picture, setPicture] = useState(avatar);
  const [pending, setPending] = useState<"name" | "picture" | null>(null);
  const [message, setMessage] = useState<{ text: string; problem: boolean } | null>(null);

  async function send(kind: "name" | "picture", path: string, init: RequestInit, done: (user: { displayName: string; avatar: string | null }) => void) {
    setPending(kind);
    setMessage(null);

    try {
      const response = await fetch(path, { method: "POST", ...init });
      const body = (await response.json().catch(() => ({}))) as { user?: { displayName: string; avatar: string | null }; error?: string };

      if (response.ok && body.user) {
        done(body.user);
        setMessage({ text: "Saved.", problem: false });
        router.refresh();
      } else {
        setMessage({ text: problems[body.error ?? ""] ?? "Couldn't save that. Try again.", problem: true });
      }
    } catch {
      setMessage({ text: "Can't reach the server. Check your connection.", problem: true });
    }

    setPending(null);
  }

  async function pick(file: File | undefined) {
    if (!file) {
      return;
    }

    let blob: Blob;

    try {
      blob = await square(file);
    } catch {
      setMessage({ text: problems.invalid_avatar, problem: true });
      return;
    }

    await send("picture", "/api/account/avatar", { headers: { "Content-Type": blob.type }, body: blob }, (user) => setPicture(user.avatar));
  }

  return (
    <section className={styles.card} aria-label="Profile">
      <h2>Profile</h2>

      <div className={styles.profile}>
        <div className={styles.avatar} aria-hidden={!picture}>
          {/* eslint-disable-next-line @next/next/no-img-element -- A picture of the account behind its cookie, nothing to optimize */}
          {picture ? <img src={picture} alt="Your picture" width={96} height={96} /> : <span>{initials(saved, email)}</span>}
        </div>

        <div className={styles.pictureActions}>
          <input ref={picker} type="file" accept="image/png,image/jpeg,image/webp" hidden onChange={(event) => void pick(event.target.files?.[0])} />
          <button type="button" className={styles.primary} disabled={pending !== null} onClick={() => picker.current?.click()}>
            {pending === "picture" ? "Uploading" : picture ? "Change picture" : "Add a picture"}
          </button>
          {picture && (
            <button type="button" className={styles.quiet} disabled={pending !== null} onClick={() => void send("picture", "/api/account/avatar/remove", {}, (user) => setPicture(user.avatar))}>
              Remove
            </button>
          )}
          <small>PNG, JPEG or WebP, cut to a square.</small>
        </div>
      </div>

      <form
        className={styles.inline}
        onSubmit={(event) => {
          event.preventDefault();
          void send("name", "/api/account/name", { headers: { "Content-Type": "application/json" }, body: JSON.stringify({ displayName: name }) }, (user) => {
            setName(user.displayName);
            setSaved(user.displayName);
          });
        }}
      >
        <label htmlFor="display-name">Display name</label>
        <div className={styles.field}>
          <input id="display-name" value={name} maxLength={80} autoComplete="name" onChange={(event) => setName(event.target.value)} />
          <button type="submit" className={styles.primary} disabled={pending !== null || name.trim() === saved || name.trim() === ""}>
            {pending === "name" ? "Saving" : "Save"}
          </button>
        </div>
      </form>

      {message && (
        <p className={message.problem ? styles.problem : styles.note} role={message.problem ? "alert" : "status"}>
          {message.text}
        </p>
      )}
    </section>
  );
}
