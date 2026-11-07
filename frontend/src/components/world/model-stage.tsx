"use client";

import { useEffect, useRef, useState } from "react";
import * as THREE from "three";
import { DRACOLoader } from "three/addons/loaders/DRACOLoader.js";
import { GLTFLoader } from "three/addons/loaders/GLTFLoader.js";
import { RoomEnvironment } from "three/addons/environments/RoomEnvironment.js";

import { presets, type ModelName } from "./models";

import styles from "./model-stage.module.css";

type ModelStageProps = {
  model: ModelName;
  clip?: string;
  lookAway?: boolean;
  className?: string;
};

const fadeSeconds = 0.35;
const riseSeconds = 0.8;

// One glTF model in its own scene, lit the way the three.js examples light theirs
export function ModelStage({ model, clip, lookAway = false, className = "" }: ModelStageProps) {
  const holder = useRef<HTMLDivElement>(null);
  const away = useRef(lookAway);
  const wanted = useRef(clip);
  const [shown, setShown] = useState(false);

  useEffect(() => {
    away.current = lookAway;
    wanted.current = clip;
  });

  useEffect(() => {
    const node = holder.current;

    if (!node) {
      return;
    }

    const preset = presets[model];
    const reduced = window.matchMedia("(prefers-reduced-motion: reduce)").matches;

    let stop = () => {};
    let cancelled = false;

    const start = () => {
      let renderer: THREE.WebGLRenderer;

      try {
        renderer = new THREE.WebGLRenderer({ alpha: true, antialias: true });
      } catch {
        return;
      }

      renderer.setPixelRatio(Math.min(window.devicePixelRatio, 1.75));
      renderer.toneMapping = THREE.ACESFilmicToneMapping;
      renderer.toneMappingExposure = 1;
      renderer.shadowMap.enabled = true;
      renderer.shadowMap.type = THREE.PCFSoftShadowMap;
      node.appendChild(renderer.domElement);

      const scene = new THREE.Scene();
      const camera = new THREE.PerspectiveCamera(preset.fov, 1, 0.1, 200);

      const pmrem = new THREE.PMREMGenerator(renderer);
      const environment = pmrem.fromScene(new RoomEnvironment(), 0.04);

      scene.environment = environment.texture;
      scene.environmentIntensity = preset.light ?? 1;
      pmrem.dispose();

      camera.position.set(...preset.view);
      camera.lookAt(0, 0, 0);

      const pivot = new THREE.Group();
      scene.add(pivot);

      let mixer: THREE.AnimationMixer | null = null;
      let actions: Record<string, THREE.AnimationAction> = {};
      let playing: THREE.AnimationAction | null = null;
      let head: THREE.Object3D | null = null;
      let cells: { cell: THREE.Object3D; y: number; delay: number }[] = [];
      let age = reduced ? 100 : 0;

      const look = { x: 0, y: 0 };
      const target = { x: 0, y: 0 };
      const timer = new THREE.Timer();
      let visible = true;
      let frame = 0;

      const resize = () => {
        const width = Math.max(node.clientWidth, 1);
        const height = Math.max(node.clientHeight, 1);

        renderer.setSize(width, height, false);
        camera.aspect = width / height;

        // A narrow frame steps back, so the model still fits
        camera.position.set(...preset.view).multiplyScalar(camera.aspect < 1 ? 1.5 : 1);
        camera.lookAt(0, 0, 0);
        camera.updateProjectionMatrix();
      };

      const draw = () => {
        timer.update();

        const delta = timer.getDelta();

        look.x += (target.x - look.x) * 0.06;
        look.y += (target.y - look.y) * 0.06;

        pivot.rotation.y = look.x * 0.45;
        pivot.rotation.x = look.y * 0.08;

        const wish = wanted.current ?? preset.clip;
        const next = wish ? actions[wish] : undefined;

        if (next && next !== playing) {
          next.reset().fadeIn(0.3).play();
          playing?.fadeOut(0.3);
          playing = next;
        }

        mixer?.update(delta);

        age += delta;

        for (const { cell, y, delay } of cells) {
          const grown = Math.min(Math.max((age - delay) / riseSeconds, 0), 1);
          const eased = 1 + 2.2 * Math.pow(grown - 1, 3) + 1.2 * Math.pow(grown - 1, 2);

          cell.scale.setScalar(Math.max(eased, 0.001));
          cell.position.y = y - (1 - eased) * 2 + (cell.name.startsWith("cloud") ? Math.sin(age * 0.6 + delay * 9) * 0.25 : 0);
        }

        // The head turns after the clip, so it looks around while the body keeps moving
        if (head) {
          head.rotation.y += away.current ? 2.2 : look.x * 1.5;
          head.rotation.x += away.current ? 0 : look.y * 0.7;
        }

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

      const sized = new ResizeObserver(resize);

      const draco = new DRACOLoader().setDecoderPath("/draco/");
      const loader = new GLTFLoader().setDRACOLoader(draco);

      loader.load(`/models/${preset.file}`, (gltf) => {
        draco.dispose();

        if (cancelled) {
          return;
        }

        const root = gltf.scene;
        const box = new THREE.Box3().setFromObject(root);
        const size = box.getSize(new THREE.Vector3());
        const center = box.getCenter(new THREE.Vector3());
        const scale = preset.size / Math.max(size.x, size.y, size.z);

        root.scale.setScalar(scale);
        root.position.copy(center).multiplyScalar(-scale);
        root.position.y += preset.lift ?? 0;

        root.traverse((child) => {
          if (child instanceof THREE.Mesh) {
            child.castShadow = true;
            child.receiveShadow = true;
            child.frustumCulled = false;
          }
        });

        pivot.add(root);

        if (preset.shadow) {
          const sun = new THREE.DirectionalLight(0xffffff, 1.6);
          sun.position.set(6, 12, 5);
          sun.castShadow = true;
          sun.shadow.mapSize.set(1024, 1024);
          sun.shadow.radius = 6;
          sun.shadow.camera.left = -11;
          sun.shadow.camera.right = 11;
          sun.shadow.camera.top = 11;
          sun.shadow.camera.bottom = -11;
          scene.add(sun);

          const floor = new THREE.Mesh(new THREE.CircleGeometry(16, 64), new THREE.ShadowMaterial({ opacity: 0.22 }));
          floor.rotation.x = -Math.PI / 2;
          floor.position.y = -(size.y * scale) / 2;
          floor.receiveShadow = true;
          scene.add(floor);
        }

        if (gltf.animations.length > 0) {
          mixer = new THREE.AnimationMixer(root);
          actions = Object.fromEntries(gltf.animations.map((animation) => [animation.name, mixer!.clipAction(animation)]));
        }

        if (preset.rise) {
          cells = root.children[0].children.map((cell) => ({ cell, y: cell.position.y, delay: cell.position.length() * 0.09 }));

          // Clouds float too high to drop a shadow on the sky behind them
          for (const { cell } of cells.filter(({ cell }) => cell.name.startsWith("cloud"))) {
            cell.traverse((child) => {
              child.castShadow = false;
            });
          }
        }

        head = model === "robot" ? root.getObjectByName("Head") ?? null : null;

        resize();
        draw();

        setShown(true);

        if (!reduced) {
          frame = requestAnimationFrame(loop);
        }
      });

      resize();
      sized.observe(node);
      observer.observe(node);
      window.addEventListener("pointermove", pointer, { passive: true });

      stop = () => {
        cancelAnimationFrame(frame);
        observer.disconnect();
        sized.disconnect();
        window.removeEventListener("pointermove", pointer);

        scene.traverse((child) => {
          if (child instanceof THREE.Mesh) {
            child.geometry.dispose();

            for (const material of [child.material].flat()) {
              material.dispose();
            }
          }
        });

        environment.dispose();
        renderer.dispose();
        renderer.forceContextLoss();
        renderer.domElement.remove();
      };
    };

    // Models are heavy, nothing loads until the frame is close to the screen
    const nearby = new IntersectionObserver(
      ([entry]) => {
        if (entry.isIntersecting) {
          nearby.disconnect();
          start();
        }
      },
      { rootMargin: "400px" },
    );

    nearby.observe(node);

    return () => {
      cancelled = true;
      nearby.disconnect();
      stop();
    };
  }, [model]);

  return (
    <div
      ref={holder}
      className={`${styles.stage} ${shown ? styles.shown : ""} ${className}`}
      style={{ transitionDuration: `${fadeSeconds}s` }}
      aria-hidden="true"
    />
  );
}
