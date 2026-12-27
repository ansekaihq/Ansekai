"use client";

import { useEffect, useRef, useState } from "react";

import { heroTall, type Scene } from "@/lib/hero";

import styles from "./hero-scene.module.css";

/**
 * What lies behind the headline: one of the scenes of lib/hero.ts, a picture first and then its video. Which one is on says the section around it, the
 * script of the page sets that before anything is drawn.
 */
export function HeroScene({ scenes }: { scenes: Scene[] }) {
  const box = useRef<HTMLDivElement>(null);
  const video = useRef<HTMLVideoElement>(null);
  const [scene, setScene] = useState<Scene | null>(null); // Of the video, none for who gets the picture alone
  const [ready, setReady] = useState<string | null>(null); // The scene whose video runs

  // Who asked for less motion or saves data keeps the picture, and nothing of a video is loaded
  useEffect(() => {
    const section = box.current?.closest("section");
    const calm = window.matchMedia("(prefers-reduced-motion: reduce)");
    const saves = (navigator as Navigator & { connection?: { saveData?: boolean } }).connection?.saveData === true;
    // The script of the page doesn't run for somebody who comes here from another page of the site, the first scene is on then
    const on = scenes.find((one) => one.id === section?.dataset.hero) ?? scenes[0];
    const decide = () => {
      setReady(null);
      setScene(calm.matches || saves ? null : on);
    };

    decide();
    calm.addEventListener("change", decide);

    return () => calm.removeEventListener("change", decide);
  }, [scenes]);

  // Some browsers look for a video under everything that lies over it and offer its menu, so the first screen has no menu of a right click at all
  useEffect(() => {
    const section = box.current?.closest("section");
    const none = (event: Event) => event.preventDefault();

    section?.addEventListener("contextmenu", none);

    return () => section?.removeEventListener("contextmenu", none);
  }, []);

  // It rests while nobody sees it
  useEffect(() => {
    const node = video.current;

    if (!node) {
      return;
    }

    const seen = new IntersectionObserver(([entry]) => {
      if (entry.isIntersecting) {
        node.play().catch(() => undefined);
      } else {
        node.pause();
      }
    });

    seen.observe(node);

    return () => seen.disconnect();
  }, [scene]);

  return (
    <div ref={box} className={styles.scene}>
      {scenes.map(({ id, alt, wide, tall }) => (
        <picture key={id} data-scene={id}>
          {tall && <source media={heroTall} srcSet={tall.still} />}
          {/* Lazy, so that the ones that aren't on are never loaded */}
          <img className={styles.fill} src={wide.still} alt={alt} width={2560} height={1440} loading="lazy" />
        </picture>
      ))}

      {scene && (
        <video key={scene.id} ref={video} className={styles.fill} data-ready={ready === scene.id} onPlaying={() => setReady(scene.id)} muted loop playsInline disablePictureInPicture disableRemotePlayback preload="auto" aria-hidden="true" tabIndex={-1}>
          {scene.tall?.videos.map(({ src, type }) => <source key={src} media={heroTall} src={src} type={type} />)}
          {scene.wide.videos.map(({ src, type }) => <source key={src} src={src} type={type} />)}
        </video>
      )}

      <div className={styles.cover} />
    </div>
  );
}
