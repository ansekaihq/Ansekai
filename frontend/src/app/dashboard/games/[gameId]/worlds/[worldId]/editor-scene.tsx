"use client";

import { useEffect, useRef, useState } from "react";

import styles from "../../game.module.css";
import { type Shape, type Vec } from "./shapes";

// The same colors as the view of a locked world, what is picked is filled a little so it stands out from the lines
const lineColor = 0xc9c3e6;
const movingColor = 0x9b8cff;
const pickedColor = 0xffffff;

export type Mode = "translate" | "rotate" | "scale";

export type SceneApi = {
  target(): Vec; // Where the camera looks, a new shape goes there
  look(view: "perspective" | "top"): void;
};

type Props = {
  shapes: Shape[];
  selected: number | null;
  mode: Mode;
  snapMove: boolean;
  snapTurn: boolean;
  onApi: (api: SceneApi | null) => void; // What the bar asks of the camera, null once the scene is gone
  onPick: (id: number | null) => void;
  onMoved: (id: number, change: Partial<Shape>) => void; // A drag of the gizmo ended
};

type Three = typeof import("three");

type Drawn = { group: import("three").Group; signature: string };

// A turn in degrees around x, y and z, in the order three uses
function toDegrees(value: number) {
  return Math.round((value * 180) / Math.PI * 100) / 100;
}

function round(value: number) {
  return Math.round(value * 100) / 100;
}

// The edges of a shape and an invisible body a click can hit, built new when its size, kind or color changes
function build(THREE: Three, shape: Shape, picked: boolean): import("three").Group {
  let geometry: import("three").BufferGeometry;

  switch (shape.kind) {
    case "box":
      geometry = new THREE.BoxGeometry(...shape.size);
      break;
    case "sphere":
      geometry = new THREE.SphereGeometry(shape.radius, 16, 10);
      break;
    case "capsule":
      geometry = new THREE.CapsuleGeometry(shape.radius, Math.max(shape.height - shape.radius * 2, 0.01), 4, 12);
      break;
    case "cylinder":
      geometry = new THREE.CylinderGeometry(shape.radius, shape.radius, shape.height, 16, 1);
      break;
  }

  const group = new THREE.Group();
  const color = picked ? pickedColor : shape.motion !== "still" ? movingColor : lineColor;

  group.add(new THREE.LineSegments(new THREE.EdgesGeometry(geometry, 1), new THREE.LineBasicMaterial({ color, transparent: true, opacity: picked || shape.motion !== "still" ? 1 : 0.85 })));
  group.add(new THREE.Mesh(geometry, new THREE.MeshBasicMaterial({ color: movingColor, transparent: true, opacity: picked ? 0.18 : 0, depthWrite: false })));
  group.userData.id = shape.id;

  return group;
}

function dispose(group: import("three").Group) {
  group.traverse((object) => {
    const mesh = object as { geometry?: { dispose(): void }; material?: { dispose(): void } };

    mesh.geometry?.dispose();
    mesh.material?.dispose();
  });
}

// The scene of the editor: a drag turns around, a click picks a shape, the gizmo moves, turns or sizes the picked one
export function EditorScene({ shapes, selected, mode, snapMove, snapTurn, onApi, onPick, onMoved }: Props) {
  const host = useRef<HTMLDivElement>(null);
  const three = useRef<{
    THREE: Three;
    scene: import("three").Scene;
    gizmo: import("three/examples/jsm/controls/TransformControls.js").TransformControls;
    drawn: Map<number, Drawn>;
  } | null>(null);
  const [ready, setReady] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);
  const handlers = useRef({ onPick, onMoved, onApi, shapes });

  // The listeners of three were made once, they read the newest callbacks and shapes from here
  useEffect(() => {
    handlers.current = { onPick, onMoved, onApi, shapes };
  });

  useEffect(() => {
    let stopped = false;
    let cleanup = () => {};

    (async () => {
      const [THREE, { OrbitControls }, { TransformControls }] = await Promise.all([
        import("three"),
        import("three/examples/jsm/controls/OrbitControls.js"),
        import("three/examples/jsm/controls/TransformControls.js"),
      ]);

      if (stopped || !host.current) {
        return;
      }

      const element = host.current;
      const renderer = new THREE.WebGLRenderer({ antialias: true });
      const scene = new THREE.Scene();
      const camera = new THREE.PerspectiveCamera(50, 1, 0.1, 5000);
      const orbit = new OrbitControls(camera, renderer.domElement);
      const gizmo = new TransformControls(camera, renderer.domElement);
      const grid = new THREE.GridHelper(80, 80, 0x4b4560, 0x2c2838);
      const raycaster = new THREE.Raycaster();
      let down: { x: number; y: number } | null = null;
      let dragged = false;

      renderer.setPixelRatio(Math.min(window.devicePixelRatio, 2));
      renderer.setClearColor(0x17151f);
      element.appendChild(renderer.domElement);
      grid.position.y = -0.001;
      scene.add(grid);
      scene.add(gizmo.getHelper());
      camera.position.set(14, 11, 16);
      orbit.enableDamping = true;
      orbit.update();

      // The orbit stops while the gizmo is held; when it lets go, what it did goes into the shape, a size is baked and the scale is 1 again
      gizmo.addEventListener("dragging-changed", (event) => {
        orbit.enabled = !event.value;
        dragged = true;

        const object = gizmo.object;

        if (event.value || !object) {
          return;
        }

        const id = object.userData.id as number;
        const shape = handlers.current.shapes.find((item) => item.id === id);

        if (!shape) {
          return;
        }

        const turn = new THREE.Euler().setFromQuaternion(object.quaternion, "XYZ");
        const scale = object.scale;
        const change: Partial<Shape> = {
          position: [round(object.position.x), round(object.position.y), round(object.position.z)],
          turn: [toDegrees(turn.x), toDegrees(turn.y), toDegrees(turn.z)],
        };

        if (scale.x !== 1 || scale.y !== 1 || scale.z !== 1) {
          const across = Math.max(Math.abs(scale.x), Math.abs(scale.z));

          change.size = [round(shape.size[0] * Math.abs(scale.x)), round(shape.size[1] * Math.abs(scale.y)), round(shape.size[2] * Math.abs(scale.z))];
          change.radius = round(shape.radius * (shape.kind === "sphere" ? Math.max(across, Math.abs(scale.y)) : across));
          change.height = round(shape.height * Math.abs(scale.y));
          object.scale.set(1, 1, 1);
        }

        handlers.current.onMoved(id, change);
      });

      // A click that didn't drag picks what is under it, or nothing
      renderer.domElement.addEventListener("pointerdown", (event) => {
        down = { x: event.clientX, y: event.clientY };
        dragged = false;
      });
      renderer.domElement.addEventListener("pointerup", (event) => {
        if (!down || dragged || Math.hypot(event.clientX - down.x, event.clientY - down.y) > 4 || event.button !== 0) {
          return;
        }

        const bounds = renderer.domElement.getBoundingClientRect();
        const pointer = new THREE.Vector2(((event.clientX - bounds.left) / bounds.width) * 2 - 1, -((event.clientY - bounds.top) / bounds.height) * 2 + 1);
        const bodies = [...(three.current?.drawn.values() ?? [])].map((drawn) => drawn.group.children[1]!);

        raycaster.setFromCamera(pointer, camera);

        const hit = raycaster.intersectObjects(bodies, false)[0];

        handlers.current.onPick(hit ? (hit.object.parent!.userData.id as number) : null);
      });

      handlers.current.onApi({
        target: () => [round(orbit.target.x), 0, round(orbit.target.z)],
        look: (view) => {
          const distance = Math.max(camera.position.distanceTo(orbit.target), 5);

          camera.position.copy(orbit.target).add(view === "top" ? new THREE.Vector3(0, distance, 0.001) : new THREE.Vector3(distance * 0.55, distance * 0.5, distance * 0.65));
          orbit.update();
        },
      });

      const resize = () => {
        const { clientWidth, clientHeight } = element;

        renderer.setSize(clientWidth, clientHeight, false);
        camera.aspect = clientWidth / Math.max(clientHeight, 1);
        camera.updateProjectionMatrix();
      };
      const observer = new ResizeObserver(resize);

      observer.observe(element);
      resize();
      renderer.setAnimationLoop(() => {
        orbit.update();
        renderer.render(scene, camera);
      });

      three.current = { THREE, scene, gizmo, drawn: new Map() };
      setReady(true);

      // The first shapes decide where the camera starts, far enough that all of them fit
      const bounds = new THREE.Box3();

      for (const shape of handlers.current.shapes) {
        const reach = shape.kind === "box" ? Math.max(...shape.size) / 2 : Math.max(shape.radius, shape.height / 2);

        bounds.expandByPoint(new THREE.Vector3(...shape.position).addScalar(reach));
        bounds.expandByPoint(new THREE.Vector3(...shape.position).addScalar(-reach));
      }

      if (!bounds.isEmpty()) {
        const center = bounds.getCenter(new THREE.Vector3());
        const radius = Math.max(bounds.getSize(new THREE.Vector3()).length() / 2, 6);

        orbit.target.copy(center);
        camera.position.copy(center).add(new THREE.Vector3(radius * 0.9, radius * 0.8, radius * 1.1));
        orbit.update();
      }

      cleanup = () => {
        observer.disconnect();
        renderer.setAnimationLoop(null);
        gizmo.detach();
        gizmo.dispose();
        orbit.dispose();
        three.current?.drawn.forEach((drawn) => dispose(drawn.group));
        three.current = null;
        handlers.current.onApi(null);
        renderer.dispose();
        renderer.forceContextLoss();
        renderer.domElement.remove();
      };
    })().catch(() => setProblem("The editor couldn't start, WebGL may be off in this browser."));

    return () => {
      stopped = true;
      cleanup();
    };
  }, []);

  // Every change of the shapes reaches the scene: a shape that only moved keeps its lines, one of another size gets new ones
  useEffect(() => {
    const state = three.current;

    if (!ready || !state) {
      return;
    }

    const { THREE, scene, gizmo, drawn } = state;
    const kept = new Set<number>();

    for (const shape of shapes) {
      const picked = shape.id === selected;
      const signature = JSON.stringify([shape.kind, shape.size, shape.radius, shape.height, shape.motion, picked]);
      let item = drawn.get(shape.id);

      kept.add(shape.id);

      if (item?.signature !== signature) {
        const group = build(THREE, shape, picked);

        if (item) {
          if (gizmo.object === item.group) {
            gizmo.detach();
          }

          scene.remove(item.group);
          dispose(item.group);
        }

        item = { group, signature };
        drawn.set(shape.id, item);
        scene.add(group);
      }

      item.group.position.set(...shape.position);
      item.group.rotation.set(...(shape.turn.map((value) => (value * Math.PI) / 180) as Vec), "XYZ");
    }

    for (const [id, item] of drawn) {
      if (!kept.has(id)) {
        if (gizmo.object === item.group) {
          gizmo.detach();
        }

        scene.remove(item.group);
        dispose(item.group);
        drawn.delete(id);
      }
    }

    const picked = selected === null ? undefined : drawn.get(selected);

    if (!picked) {
      gizmo.detach();
    } else if (gizmo.object !== picked.group) {
      gizmo.attach(picked.group);
    }
  }, [ready, shapes, selected]);

  useEffect(() => {
    const gizmo = three.current?.gizmo;

    if (!ready || !gizmo) {
      return;
    }

    gizmo.setMode(mode);
    gizmo.setSpace(mode === "translate" ? "world" : "local");
    gizmo.setTranslationSnap(snapMove ? 0.5 : null);
    gizmo.setRotationSnap(snapTurn ? Math.PI / 12 : null);
    gizmo.setScaleSnap(snapMove ? 0.25 : null);
  }, [ready, mode, snapMove, snapTurn]);

  return (
    <div ref={host} className={styles.worldScene}>
      {problem && <p className={styles.codeError}>{problem}</p>}
    </div>
  );
}
