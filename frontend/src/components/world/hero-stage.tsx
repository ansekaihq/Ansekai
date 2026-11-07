"use client";

import { useEffect, useRef } from "react";
import * as THREE from "three";

import { buildFigure, type Hero, type Pose } from "./characters";

import styles from "./hero-stage.module.css";

type HeroStageProps = {
  hero: Hero;
  pose?: Pose;
  lookAway?: boolean;
  className?: string;
};

const followSpeed = 0.1;

// One character in a small scene, it watches the pointer anywhere on the page
export function HeroStage({ hero, pose = "idle", lookAway = false, className = "" }: HeroStageProps) {
  const holder = useRef<HTMLDivElement>(null);
  const away = useRef(lookAway);

  useEffect(() => {
    away.current = lookAway;
  }, [lookAway]);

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

    renderer.setPixelRatio(Math.min(window.devicePixelRatio, 2));
    node.appendChild(renderer.domElement);

    const scene = new THREE.Scene();
    const camera = new THREE.PerspectiveCamera(26, 1, 0.1, 50);

    camera.position.set(0, 2.2, 9.5);
    camera.lookAt(0, 1.5, 0);

    scene.add(new THREE.HemisphereLight(0xffffff, 0xb9a9c9, 2.4));

    const sun = new THREE.DirectionalLight(0xffffff, 2);
    sun.position.set(3, 6, 5);
    scene.add(sun);

    const figure = buildFigure(hero);
    scene.add(figure.group);

    const look = { x: 0, y: 0 };
    const target = { x: 0, y: 0 };
    let hopping = 0;
    let visible = true;
    let frame = 0;

    const resize = () => {
      renderer.setSize(node.clientWidth, node.clientHeight, false);
      camera.aspect = node.clientWidth / Math.max(node.clientHeight, 1);
      camera.updateProjectionMatrix();
    };

    const pointer = (event: PointerEvent) => {
      const box = node.getBoundingClientRect();

      target.x = Math.max(-1, Math.min(1, (event.clientX - (box.left + box.width / 2)) / 500));
      target.y = Math.max(-1, Math.min(1, (event.clientY - (box.top + box.height * 0.3)) / 400));
    };

    const hop = () => {
      hopping = 1;
    };

    const draw = (time: number) => {
      const seconds = time / 1000;
      const facing = away.current ? 3 : target.x * 0.75;
      const tilt = away.current ? 0 : target.y * 0.4;

      look.x += (facing - look.x) * followSpeed;
      look.y += (tilt - look.y) * followSpeed;

      figure.head.rotation.y = look.x;
      figure.head.rotation.x = look.y;
      figure.animate(seconds, pose);

      hopping = Math.max(0, hopping - 0.035);
      figure.group.position.y = Math.sin(hopping * Math.PI) * 0.5;

      renderer.render(scene, camera);
    };

    const loop = (time: number) => {
      draw(time);
      frame = visible ? requestAnimationFrame(loop) : 0;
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

    const card = node.closest("[data-hop]") ?? node;

    resize();
    sized.observe(node);
    observer.observe(node);
    window.addEventListener("pointermove", pointer, { passive: true });
    card.addEventListener("pointerenter", hop);

    return () => {
      cancelAnimationFrame(frame);
      observer.disconnect();
      sized.disconnect();
      window.removeEventListener("pointermove", pointer);
      card.removeEventListener("pointerenter", hop);
      renderer.dispose();
      renderer.forceContextLoss();
      renderer.domElement.remove();
    };
  }, [hero, pose]);

  return <div ref={holder} className={`${styles.stage} ${className}`} aria-hidden="true" />;
}
