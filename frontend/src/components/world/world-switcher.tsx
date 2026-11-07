"use client";

import { useEffect, useRef, useState } from "react";
import * as THREE from "three";

import { buildBlocks, buildKingdom, buildRacer, buildSpace, type World } from "./worlds";

import styles from "./world-switcher.module.css";

const worlds = [
  { id: "sandbox", label: "Sandbox", caption: "Persistent worlds", build: buildBlocks, sky: styles.sandbox },
  { id: "racing", label: "Racing", caption: "High tick rate lobbies", build: buildRacer, sky: styles.racing },
  { id: "space", label: "Space shooter", caption: "Fast UDP sessions", build: buildSpace, sky: styles.space },
  { id: "fantasy", label: "Fantasy", caption: "Guilds and economies", build: buildKingdom, sky: styles.fantasy },
];

const holdMs = 6000;
const closeMs = 420;

// One stage for every kind of game, an iris closes on a world and opens on the next
export function WorldSwitcher() {
  const holder = useRef<HTMLDivElement>(null);
  const select = useRef<(index: number) => void>(() => {});
  const [active, setActive] = useState(0);
  const [closed, setClosed] = useState(false);

  useEffect(() => {
    const node = holder.current;

    if (!node) {
      return;
    }

    let renderer: THREE.WebGLRenderer;

    try {
      renderer = new THREE.WebGLRenderer({ alpha: true, antialias: true });
    } catch {
      return;
    }

    const reduced = window.matchMedia("(prefers-reduced-motion: reduce)").matches;

    renderer.setPixelRatio(Math.min(window.devicePixelRatio, 1.75));
    node.appendChild(renderer.domElement);

    const scene = new THREE.Scene();
    const camera = new THREE.PerspectiveCamera(32, 1, 0.5, 400);

    scene.add(new THREE.HemisphereLight(0xffffff, 0x8c7fa8, 2.3));

    const sun = new THREE.DirectionalLight(0xfff4e0, 2.2);
    sun.position.set(14, 26, 18);
    scene.add(sun);

    const built: World[] = worlds.map(({ build }) => build());

    built.forEach((world, index) => {
      world.group.visible = index === 0;
      scene.add(world.group);
    });

    let current = 0;
    let frame = 0;
    let visible = true;
    let switching = 0;
    let timer = 0;

    const look = { x: 0, y: 0 };
    const target = { x: 0, y: 0 };

    const place = () => {
      const world = built[current];
      const wide = camera.aspect >= 1.2;

      camera.position.set(0, world.height, world.distance * (wide ? 1 : 1.5));
      camera.lookAt(0, 0.5, 0);
    };

    const resize = () => {
      renderer.setSize(node.clientWidth, node.clientHeight, false);
      camera.aspect = node.clientWidth / Math.max(node.clientHeight, 1);
      camera.updateProjectionMatrix();
      place();
    };

    const show = (index: number) => {
      window.clearTimeout(timer);
      window.clearTimeout(switching);

      setClosed(true);

      switching = window.setTimeout(
        () => {
          built[current].group.visible = false;
          current = index;
          built[current].group.visible = true;
          place();

          setActive(index);
          setClosed(false);

          if (!reduced) {
            timer = window.setTimeout(() => show((current + 1) % built.length), holdMs);
          } else {
            draw(0);
          }
        },
        reduced ? 0 : closeMs,
      );
    };

    const draw = (time: number) => {
      look.x += (target.x - look.x) * 0.05;
      look.y += (target.y - look.y) * 0.05;

      built[current].update(time / 1000, look);
      renderer.render(scene, camera);
    };

    const loop = (time: number) => {
      draw(time);
      frame = visible ? requestAnimationFrame(loop) : 0;
    };

    const pointer = (event: PointerEvent) => {
      target.x = event.clientX / window.innerWidth - 0.5;
      target.y = event.clientY / window.innerHeight - 0.5;
    };

    const observer = new IntersectionObserver(([entry]) => {
      visible = entry.isIntersecting;

      if (visible && !frame && !reduced) {
        frame = requestAnimationFrame(loop);
      }
    });

    const sized = new ResizeObserver(() => {
      resize();

      if (reduced) {
        draw(0);
      }
    });

    select.current = show;

    resize();
    sized.observe(node);
    observer.observe(node);
    window.addEventListener("pointermove", pointer, { passive: true });

    if (!reduced) {
      timer = window.setTimeout(() => show(1), holdMs);
    }

    return () => {
      cancelAnimationFrame(frame);
      window.clearTimeout(timer);
      window.clearTimeout(switching);
      observer.disconnect();
      sized.disconnect();
      window.removeEventListener("pointermove", pointer);
      renderer.dispose();
      renderer.forceContextLoss();
      renderer.domElement.remove();
    };
  }, []);

  return (
    <div className={`${styles.stage} ${worlds[active].sky}`}>
      <div ref={holder} className={`${styles.scene} ${closed ? styles.closed : ""}`} aria-hidden="true" />

      <p className={styles.caption}>{worlds[active].caption}</p>

      <div className={styles.tabs} role="group" aria-label="Game worlds">
        {worlds.map((world, index) => (
          <button key={world.id} type="button" aria-pressed={index === active} onClick={() => select.current(index)}>
            {world.label}
          </button>
        ))}
      </div>
    </div>
  );
}
