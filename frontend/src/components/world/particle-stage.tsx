"use client";

import { useEffect, useRef, type RefObject } from "react";
import * as THREE from "three";

import { buildField } from "./particle-field";

import styles from "./particle-stage.module.css";

const distance = 5.6;
const sideShift = 0.2;

const ramp = THREE.MathUtils.smoothstep;

// Every point is moved by the graphics card, a frame only updates a few numbers
export function ParticleStage({ progress }: { progress: RefObject<number> }) {
  const holder = useRef<HTMLDivElement>(null);

  useEffect(() => {
    const node = holder.current;

    if (!node) {
      return;
    }

    let stop = () => {};

    const start = () => {
      let renderer: THREE.WebGLRenderer;

      try {
        renderer = new THREE.WebGLRenderer({ alpha: true, antialias: false });
      } catch {
        return;
      }

      const reduced = window.matchMedia("(prefers-reduced-motion: reduce)").matches;
      const scene = new THREE.Scene();
      const camera = new THREE.PerspectiveCamera(35, 1, 0.1, 40);
      const timer = new THREE.Timer();
      const look = { x: 0, y: 0 };
      const target = { x: 0, y: 0 };

      renderer.setPixelRatio(Math.min(window.devicePixelRatio, 1.75));
      node.appendChild(renderer.domElement);

      const field = buildField();
      scene.add(field.points);

      let eased = reduced ? 1 : progress.current;
      let visible = true;
      let frame = 0;
      let reach = distance;

      const resize = () => {
        const width = Math.max(node.clientWidth, 1);
        const height = Math.max(node.clientHeight, 1);
        const aspect = width / height;

        renderer.setSize(width, height, false);
        camera.aspect = aspect;
        reach = distance / Math.min(aspect * 1.15, 1);

        // Wide frames leave the right side to the words, tall ones the top
        camera.setViewOffset(aspect, 1, aspect > 1.2 ? aspect * sideShift : 0, aspect > 1.2 ? 0 : -0.13, aspect, 1);

        field.material.uniforms.uPixel.value = renderer.getPixelRatio() * Math.max(height / 900, 0.8);
      };

      const draw = () => {
        timer.update();

        const delta = timer.getDelta();
        const uniforms = field.material.uniforms;

        if (!reduced) {
          eased += (progress.current - eased) * (1 - Math.exp(-delta * 6));
        }

        look.x += (target.x - look.x) * 0.05;
        look.y += (target.y - look.y) * 0.05;

        uniforms.uTime.value += delta;
        uniforms.uFall.value = eased * 6;
        uniforms.uDisk.value = ramp(eased, 0.12, 0.42);
        uniforms.uGlobe.value = ramp(eased, 0.56, 0.86);
        uniforms.uTurn.value = eased * 2.6 + uniforms.uTime.value * 0.05;

        camera.position.set(look.x * 0.5, -look.y * 0.3, reach);
        camera.lookAt(0, 0, 0);

        renderer.render(scene, camera);
      };

      const loop = () => {
        draw();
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
          draw();
        }
      });

      resize();
      draw();

      if (!reduced) {
        frame = requestAnimationFrame(loop);
      }

      sized.observe(node);
      observer.observe(node);
      window.addEventListener("pointermove", pointer, { passive: true });

      stop = () => {
        cancelAnimationFrame(frame);
        observer.disconnect();
        sized.disconnect();
        window.removeEventListener("pointermove", pointer);
        field.points.geometry.dispose();
        field.material.dispose();
        renderer.dispose();
        renderer.forceContextLoss();
        renderer.domElement.remove();
      };
    };

    // Building the points takes a moment, nothing happens until the section is near
    const nearby = new IntersectionObserver(
      ([entry]) => {
        if (entry.isIntersecting) {
          nearby.disconnect();
          start();
        }
      },
      { rootMargin: "100% 0px" },
    );

    nearby.observe(node);

    return () => {
      nearby.disconnect();
      stop();
    };
  }, [progress]);

  return <div ref={holder} className={styles.stage} aria-hidden="true" />;
}
