"use client";

import { useEffect, useRef, useState } from "react";
import { preload } from "react-dom";

import type * as ThreeModule from "three";

import styles from "./hero-village.module.css";

type Three = typeof ThreeModule;
type Object3D = ThreeModule.Object3D;

// Kenney Holiday Kit, CC0: every model is a scene of one file, merged, deduplicated and compressed with gltf-transform (merge, dedup, prune, meshopt)
// One request of about 280 KB instead of 38 files and 1.3 MB, the scenes keep the names of the files they came from
const pack = "/models/village/village.glb";

// The still village of the first frames, the 3D takes over once it is ready
const posters = { desktop: "/landing/village-desktop.webp", phone: "/landing/village-phone.webp" };

const models = {
  wall: "cabin-wall",
  corner: "cabin-corner",
  window: "cabin-window-a",
  windowB: "cabin-window-b",
  doorway: "cabin-doorway",
  roofSlope: "cabin-roof-snow",
  chimney: "cabin-roof-snow-chimney",
  roofGreen: "cabin-roof",
  chimneyGreen: "cabin-roof-chimney",
  porch: "cabin-overhang-doorway",
  logs: "cabin-corner-logs",
  locomotive: "train-locomotive",
  tender: "train-tender",
  wagon: "train-wagon",
  presentB: "present-b-cube",
  patch: "snow-flat",
  ridge: "cabin-roof-top",
  gable: "cabin-wall-roof",
  pine: "tree-snow-a",
  pineB: "tree-snow-b",
  pineC: "tree-snow-c",
  festive: "tree-decorated-snow",
  snowman: "snowman-hat",
  lantern: "lantern",
  reindeer: "reindeer",
  sled: "sled",
  present: "present-a-cube",
  presentRound: "present-b-round",
  rocks: "rocks-medium",
  rocksLarge: "rocks-large",
  rocksSmall: "rocks-small",
  fir: "tree",
  pile: "snow-pile",
  bunker: "snow-bunker",
  fence: "cabin-fence",
  bench: "bench",
  wreath: "wreath-decorated",
  lights: "lights-colored",
} as const;

type Model = keyof typeof models;

type Asset = { scene: ThreeModule.Object3D };

const sky = { top: "#8f94dc", middle: "#c4b4e6", horizon: "#e8cbe3" };
const fog = 0xe8cbe3;

// A snowy village at dusk across the whole first screen, warm windows and snow falling on it
export function HeroVillage({ className }: { className?: string }) {
  const host = useRef<HTMLDivElement>(null);
  const [ready, setReady] = useState(false);

  // The file starts coming with the page, before its scripts ask for it
  preload(pack, { as: "fetch", crossOrigin: "anonymous", fetchPriority: "low" });

  useEffect(() => {
    const element = host.current;
    let stop = () => {};
    let cancelled = false;

    if (!element) {
      return;
    }

    void Promise.all([
      import("three"),
      import("three/examples/jsm/loaders/GLTFLoader.js"),
      import("three/examples/jsm/utils/SkeletonUtils.js"),
      import("three/examples/jsm/utils/BufferGeometryUtils.js"),
      import("three/examples/jsm/libs/meshopt_decoder.module.js"),
    ])
      .then(async ([three, loader, skeleton, geometries, meshopt]) => {
        const gltf = new loader.GLTFLoader().setMeshoptDecoder(meshopt.MeshoptDecoder);
        const loaded = await gltf.loadAsync(pack);
        const assets = {} as Record<Model, Asset>;

        for (const name of Object.keys(models) as Model[]) {
          const scene = loaded.scenes.find((item) => item.name === models[name]);

          if (!scene) {
            throw new Error(`the pack has no ${models[name]}`);
          }

          assets[name] = { scene };
        }

        if (!cancelled) {
          stop = start(element, three, skeleton.clone, geometries.mergeGeometries, assets);
          setReady(true);
        }
      })
      .catch(() => {});

    return () => {
      cancelled = true;
      stop();
    };
  }, []);

  return (
    <div ref={host} className={[styles.village, className].filter(Boolean).join(" ")} data-ready={ready} aria-hidden="true">
      <picture>
        <source media="(max-aspect-ratio: 1/1)" srcSet={posters.phone} />
        {/* A picture that is there before any script, the optimizer would only add a step */}
        <img className={styles.poster} src={posters.desktop} alt="" fetchPriority="high" decoding="async" />
      </picture>
    </div>
  );
}

type Merge = typeof import("three/examples/jsm/utils/BufferGeometryUtils.js").mergeGeometries;

// Frames a second: snow and a toy train move slowly, more would only warm the machine
const frameMs = 1000 / 30;

function start(element: HTMLDivElement, three: Three, clone: typeof import("three/examples/jsm/utils/SkeletonUtils.js").clone, merge: Merge, assets: Record<Model, Asset>) {
  const still = window.matchMedia("(prefers-reduced-motion: reduce)").matches;
  const renderer = new three.WebGLRenderer({ antialias: true });

  renderer.setPixelRatio(Math.min(window.devicePixelRatio, 1.5));
  renderer.shadowMap.enabled = true;
  renderer.shadowMap.type = three.VSMShadowMap;
  // The village doesn't move, its shadows are drawn once
  renderer.shadowMap.autoUpdate = false;
  renderer.shadowMap.needsUpdate = true;
  renderer.toneMapping = three.ACESFilmicToneMapping;
  renderer.toneMappingExposure = 1;
  element.appendChild(renderer.domElement);

  const scene = new three.Scene();

  scene.background = gradient(three);
  scene.fog = new three.Fog(fog, 30, 95);
  scene.add(new three.HemisphereLight(0xc4c3ff, 0xf6dcef, 1.5));

  const moon = new three.DirectionalLight(0xd9d6ff, 1.6);

  moon.position.set(-14, 20, 8);
  moon.castShadow = true;
  moon.shadow.mapSize.set(1536, 1536);
  moon.shadow.radius = 8;
  moon.shadow.blurSamples = 12;
  // The moon comes in low across the gables, a normal bias keeps a face from shadowing itself in stripes
  moon.shadow.bias = -0.0008;
  moon.shadow.normalBias = 0.04;
  Object.assign(moon.shadow.camera, { left: -30, right: 30, top: 20, bottom: -20, far: 80 });
  scene.add(moon);

  const village = build(three, clone, merge, assets, scene);
  const snow = snowfall(three, scene);
  // The nearest thing is twenty units away, a near plane close to it keeps the depth exact enough that touching pieces don't flicker
  const camera = new three.PerspectiveCamera(36, 1, 8, 140);
  const timer = new three.Timer();
  let frame = 0;
  let visible = true;
  let drawn = 0;

  // A narrow screen steps back and looks a little higher so the houses stay in
  function resize() {
    const width = element.clientWidth;
    const height = element.clientHeight;

    renderer.setSize(width, height, false);
    camera.aspect = width / Math.max(height, 1);
    camera.fov = camera.aspect < 1 ? 44 : 36;
    camera.userData.look = camera.aspect < 1 ? 8.6 : 6.5;
    camera.updateProjectionMatrix();
    render(0, 0);
  }

  function render(time: number, delta: number) {
    // The camera holds still: the logs are a pixel or two thin from here, any drift makes them shimmer
    camera.position.set(-4, 10, 40);
    camera.lookAt(-3, camera.userData.look as number, -4);
    village.update(time);
    snow.update(delta);
    renderer.render(scene, camera);
  }

  function loop(stamp: number) {
    frame = requestAnimationFrame(loop);

    if (!visible || stamp - drawn < frameMs) {
      return;
    }

    drawn = stamp;
    timer.update(stamp);
    // The first frame can come before the timer started, time never runs backward here
    render(Math.max(timer.getElapsed(), 0), Math.min(Math.max(timer.getDelta(), 0), 0.1));
  }

  const sizes = new ResizeObserver(resize);
  const seen = new IntersectionObserver(([entry]) => (visible = entry.isIntersecting));

  sizes.observe(element);
  resize();

  if (!still) {
    seen.observe(element);
    frame = requestAnimationFrame(loop);
  }

  return () => {
    cancelAnimationFrame(frame);
    sizes.disconnect();
    seen.disconnect();
    scene.traverse((node) => {
      if (node instanceof three.Mesh || node instanceof three.Points) {
        node.geometry.dispose();
        (Array.isArray(node.material) ? node.material : [node.material]).forEach((material) => material.dispose());
      }
    });
    (scene.background as ThreeModule.Texture).dispose();
    renderer.dispose();
    renderer.domElement.remove();
  };
}

// The dusk sky, lavender above and pink at the horizon where the fog meets it
function gradient(three: Three) {
  const canvas = document.createElement("canvas");
  const paint = canvas.getContext("2d");

  canvas.width = 4;
  canvas.height = 256;

  if (paint) {
    const fill = paint.createLinearGradient(0, 0, 0, 256);

    fill.addColorStop(0, sky.top);
    fill.addColorStop(0.5, sky.middle);
    fill.addColorStop(0.72, sky.horizon);
    fill.addColorStop(1, sky.horizon);
    paint.fillStyle = fill;
    paint.fillRect(0, 0, 4, 256);
  }

  const texture = new three.CanvasTexture(canvas);

  texture.colorSpace = three.SRGBColorSpace;

  return texture;
}

// Flakes falling slowly with a little wind, the ones that reach the ground start again above
function snowfall(three: Three, scene: ThreeModule.Scene) {
  const count = 900;
  const positions = new Float32Array(count * 3);
  const speeds = new Float32Array(count);

  for (let index = 0; index < count; index += 1) {
    positions[index * 3] = (Math.random() - 0.5) * 60;
    positions[index * 3 + 1] = Math.random() * 18;
    positions[index * 3 + 2] = -30 + Math.random() * 58;
    speeds[index] = 0.5 + Math.random() * 0.8;
  }

  const flake = document.createElement("canvas");
  const paint = flake.getContext("2d");

  flake.width = 32;
  flake.height = 32;

  if (paint) {
    const glow = paint.createRadialGradient(16, 16, 0, 16, 16, 16);

    glow.addColorStop(0, "rgba(255,255,255,1)");
    glow.addColorStop(0.45, "rgba(255,255,255,0.8)");
    glow.addColorStop(1, "rgba(255,255,255,0)");
    paint.fillStyle = glow;
    paint.fillRect(0, 0, 32, 32);
  }

  const geometry = new three.BufferGeometry();

  geometry.setAttribute("position", new three.BufferAttribute(positions, 3));

  const points = new three.Points(
    geometry,
    new three.PointsMaterial({ size: 0.16, map: new three.CanvasTexture(flake), transparent: true, depthWrite: false, fog: true }),
  );

  scene.add(points);

  let time = 0;

  return {
    update(delta: number) {
      time += delta;

      for (let index = 0; index < count; index += 1) {
        positions[index * 3] += Math.sin(time * 0.6 + index) * delta * 0.25 + delta * 0.2;
        positions[index * 3 + 1] -= speeds[index] * delta;

        if (positions[index * 3 + 1] < 0) {
          positions[index * 3] = (Math.random() - 0.5) * 60;
          positions[index * 3 + 1] = 18;
        }
      }

      geometry.attributes.position.needsUpdate = true;
    },
  };
}

// Every still piece of the village becomes one mesh for each material: a few hundred draws become a handful
// What moves stays apart, and the ground that only takes shadows too
function bake(three: Three, merge: Merge, scene: ThreeModule.Scene, apart: Set<Object3D>) {
  const groups = new Map<ThreeModule.Material, ThreeModule.BufferGeometry[]>();
  const done: ThreeModule.Mesh[] = [];
  let atlas: ThreeModule.Material | null = null; // Every model of the kit paints from the same colormap, one material is enough

  scene.updateMatrixWorld(true);
  scene.traverse((node) => {
    if (!(node instanceof three.Mesh) || Array.isArray(node.material)) {
      return;
    }

    for (let parent: Object3D | null = node; parent; parent = parent.parent) {
      if (apart.has(parent)) {
        return;
      }
    }

    const material = node.material as ThreeModule.MeshStandardMaterial;
    const key = material.map ? (atlas ??= material) : material;
    const geometry = node.geometry.index ? node.geometry.toNonIndexed() : node.geometry.clone();

    // The pack stores corners as small normalized integers, world coordinates don't fit in them
    for (const name of ["position", "normal", "uv"]) {
      const attribute = geometry.getAttribute(name) as ThreeModule.BufferAttribute | undefined;

      if (attribute && !(attribute.array instanceof Float32Array)) {
        const values = new Float32Array(attribute.count * attribute.itemSize);

        for (let index = 0; index < attribute.count; index += 1) {
          for (let part = 0; part < attribute.itemSize; part += 1) {
            values[index * attribute.itemSize + part] = attribute.getComponent(index, part);
          }
        }

        geometry.setAttribute(name, new three.BufferAttribute(values, attribute.itemSize));
      }
    }

    geometry.applyMatrix4(node.matrixWorld);

    // A mirrored piece turns its faces inside out, swapping two corners of every triangle turns them back
    if (node.matrixWorld.determinant() < 0) {
      for (const attribute of Object.values(geometry.attributes) as ThreeModule.BufferAttribute[]) {
        const values = attribute.array;
        const size = attribute.itemSize;

        for (let corner = 0; corner + 2 < attribute.count; corner += 3) {
          for (let part = 0; part < size; part += 1) {
            const one = (corner + 1) * size + part;
            const two = (corner + 2) * size + part;
            const kept = values[one];

            values[one] = values[two];
            values[two] = kept;
          }
        }
      }
    }

    // Only what every piece has, merged geometries must match
    for (const name of Object.keys(geometry.attributes)) {
      if (name !== "position" && name !== "normal" && name !== "uv") {
        geometry.deleteAttribute(name);
      }
    }

    if (!geometry.attributes.uv) {
      geometry.setAttribute("uv", new three.BufferAttribute(new Float32Array(geometry.attributes.position.count * 2), 2));
    }

    if (!geometry.attributes.normal) {
      geometry.computeVertexNormals();
    }

    const list = groups.get(key) ?? [];

    list.push(geometry);
    groups.set(key, list);
    done.push(node);
  });

  for (const node of done) {
    node.removeFromParent();
  }

  for (const [material, list] of groups) {
    const merged = merge(list);

    list.forEach((geometry) => geometry.dispose());

    if (merged) {
      const mesh = new three.Mesh(merged, material);

      mesh.castShadow = true;
      mesh.receiveShadow = true;
      scene.add(mesh);
    }
  }
}

function build(three: Three, clone: typeof import("three/examples/jsm/utils/SkeletonUtils.js").clone, merge: Merge, assets: Record<Model, Asset>, scene: ThreeModule.Scene) {
  const movers: ((time: number) => void)[] = [];
  const warmth = new three.MeshStandardMaterial({ color: 0xffb25e, emissive: 0xff9a3c, emissiveIntensity: 2.2 });

  for (const gltf of Object.values(assets)) {
    gltf.scene.traverse((node) => {
      if (node instanceof three.Mesh) {
        node.castShadow = true;
        node.receiveShadow = true;

        for (const material of Array.isArray(node.material) ? node.material : [node.material]) {
          if (material instanceof three.MeshStandardMaterial) {
            material.roughness = 0.85;
            material.metalness = 0;
          }
        }
      }
    });
  }

  function piece(name: Model, parent: Object3D, x: number, y: number, z: number, turn = 0, scale = 1) {
    const copy = clone(assets[name].scene);

    copy.position.set(x, y, z);
    copy.rotation.y = turn;
    copy.scale.setScalar(scale);
    parent.add(copy);

    return copy;
  }

  // A cabin two cells wide and long cells deep like Kenney's own: log walls, gables front and back and a roof with a chimney.
  // The lodge is the bigger kind: two floors, log corners, a porch over the door and a green roof the snow slid off
  function cabin(x: number, z: number, long: number, turn: number, scale: number, lodge = false) {
    const house = new three.Group();
    const front = (long - 1) / 2;
    const floors = lodge ? 2 : 1;
    const slope: Model = lodge ? "roofGreen" : "roofSlope";
    const corner: Model = lodge ? "logs" : "corner";

    for (let floor = 0; floor < floors; floor += 1) {
      for (let cell = 0; cell < long; cell += 1) {
        const at = cell - front;

        piece((cell + floor) % 2 ? "wall" : "window", house, 0.5, floor, at, Math.PI / 2);
        piece((cell + floor) % 2 ? "window" : "windowB", house, -0.5, floor, at, -Math.PI / 2);
      }

      piece(floor ? "window" : lodge ? "porch" : "doorway", house, 0.5, floor, front);
      piece(floor ? "window" : "windowB", house, -0.5, floor, front);
      piece("window", house, 0.5, floor, -front, Math.PI);
      piece(floor ? "window" : "wall", house, -0.5, floor, -front, Math.PI);
      piece(corner, house, -0.5, floor, front, 0);
      piece(corner, house, 0.5, floor, front, Math.PI / 2);
      piece(corner, house, 0.5, floor, -front, Math.PI);
      piece(corner, house, -0.5, floor, -front, -Math.PI / 2);
    }

    for (let cell = 0; cell < long; cell += 1) {
      const at = cell - front;

      // Kenney's roof pieces reach into their neighbours, every other one sits a hair higher so the overlaps don't fight
      const lift = (cell % 2) * 0.012;

      piece(cell === 1 ? (lodge ? "chimneyGreen" : "chimney") : slope, house, 0.5, floors + lift, at);
      piece(slope, house, -0.5, floors + lift, at, Math.PI);
      piece("ridge", house, 0, floors + (lodge ? 1.12 : 1.18) + 0.02, at);
    }

    // The gables slope up toward the middle, one half of each is the same piece mirrored.
    // They stand a little inside the ends of the roof, on the same plane the two would flicker against each other
    const inset = 0.03;

    piece("gable", house, 0.5, floors, front - inset);
    piece("gable", house, -0.5, floors, front - inset).scale.x = -1;
    piece("gable", house, -0.5, floors, -front + inset, Math.PI);
    piece("gable", house, 0.5, floors, -front + inset, Math.PI).scale.x = -1;
    piece("wreath", house, 0, floors + 0.3, front + 0.6, 0, 0.7);

    // The warm rooms inside show through every window and the open door. The box stays clear of the walls,
    // inside their logs it would show through the gaps between them and flicker as the camera moves
    const room = new three.Mesh(new three.BoxGeometry(1.5, floors - 0.15, long - 0.5), warmth);

    room.position.y = floors / 2;
    house.add(room);
    house.position.set(x, 0, z);
    house.rotation.y = turn;
    house.scale.setScalar(scale);
    scene.add(house);

    return house;
  }

  // Ground: a field of snow that goes into the fog
  const ground = new three.Mesh(new three.PlaneGeometry(200, 200), new three.MeshStandardMaterial({ color: 0xf6f1ff, roughness: 1 }));

  ground.rotation.x = -Math.PI / 2;
  ground.receiveShadow = true;
  scene.add(ground);

  // The village, from the front row to the houses fading in the fog behind
  cabin(-5.6, 1.4, 2, 0.35, 2);
  cabin(3.4, -2.4, 3, -0.25, 2, true);
  cabin(9.4, 2.6, 2, -0.6, 1.9);
  cabin(-12.6, -4.6, 2, 0.6, 1.9);
  cabin(-2.6, -10.6, 3, 0.1, 2, true);
  cabin(8.6, -12, 2, -0.3, 2);
  cabin(16.4, -6.4, 3, -0.8, 1.8, true);
  cabin(-19, 1.2, 2, 0.9, 1.8);

  // Trees all around, thicker at the back like a forest
  const trees: [Model, number, number, number][] = [
    ["pine", -9.4, 4.4, 1.8],
    ["pineB", 5.6, 4.2, 1.6],
    ["pineC", 13.4, 6.2, 2],
    ["pine", -15.6, 5.8, 2.2],
    ["pineB", 14, -1.6, 2.4],
    ["pine", -8.4, -7.6, 2.6],
    ["pineC", 3.6, -7.4, 2.2],
    ["pine", -16.4, -11, 3],
    ["pineB", 20, -13, 3],
    ["pine", -4, -18, 3.2],
    ["pineC", 4, -20, 3],
    ["pine", 13, -20, 3.4],
    ["pineB", -12, -20, 3.2],
    ["pine", 24, -4, 2.6],
    ["pineC", -24, -6, 2.8],
    ["pine", -22, 7, 2.2],
    ["pineB", 21, 6, 2.2],
  ];

  for (const [name, x, z, scale] of trees) {
    piece(name, scene, x, 0, z, Math.random() * Math.PI, scale);
  }

  // Behind and around the village: snowy pines and rocks scattered by a fixed seed, the same every visit, thicker toward the fog
  let seed = 7;
  const random = () => {
    seed = (seed * 16807) % 2147483647;

    return (seed - 1) / 2147483646;
  };
  const scatter: Model[] = ["pine", "pineB", "pineC", "fir", "pine", "pineB", "rocksLarge", "rocks", "rocksSmall"];
  const houses: [number, number][] = [
    [-5.6, 1.4],
    [2.6, -1.8],
    [9.4, 2.6],
    [-12.6, -4.6],
    [-2.6, -10],
    [8.6, -12],
    [16.4, -6.4],
    [-19, 1.2],
  ];

  for (let placed = 0; placed < 110; ) {
    const x = (random() - 0.5) * 110;
    const z = 8 - random() * 70;
    const open = Math.abs(x) < 13 && z > -16;
    const nearHouse = houses.some(([hx, hz]) => Math.hypot(x - hx, z - hz) < 4.5);

    // The square in front stays clear and nothing grows into a house
    if (open || nearHouse || z > 9 - Math.abs(x) * 0.1) {
      continue;
    }

    const name = scatter[Math.floor(random() * scatter.length)];
    const far = Math.min(1, -z / 50);

    piece(name, scene, x, 0, z, random() * Math.PI * 2, (name.startsWith("rocks") ? 1.6 : 1.8) + random() * 1.2 + far * 1.4);
    placed += 1;
  }

  // The square: the decorated tree with presents under it and a toy train going round on its own little track
  const square = { x: 0.4, z: 9.6, radius: 2.7 };

  piece("festive", scene, square.x, 0, square.z, 0.4, 2.2);

  const rail = new three.MeshStandardMaterial({ color: 0x8d8aa8, roughness: 0.5 });
  const sleeper = new three.MeshStandardMaterial({ color: 0x9a6243, roughness: 0.9 });

  for (const offset of [-0.18, 0.18]) {
    const ring = new three.Mesh(new three.TorusGeometry(square.radius + offset, 0.035, 6, 96), rail);

    ring.rotation.x = Math.PI / 2;
    ring.position.set(square.x, 0.1, square.z);
    ring.receiveShadow = true;
    scene.add(ring);
  }

  for (let index = 0; index < 40; index += 1) {
    const angle = (index / 40) * Math.PI * 2;
    const tie = new three.Mesh(new three.BoxGeometry(0.55, 0.06, 0.12), sleeper);

    tie.position.set(square.x + Math.cos(angle) * square.radius, 0.04, square.z - Math.sin(angle) * square.radius);
    tie.rotation.y = angle;
    tie.receiveShadow = true;
    scene.add(tie);
  }

  const train = (["locomotive", "tender", "wagon", "wagon"] as const).map((name) => piece(name, scene, 0, 0.06, 0, 0, 1.7));
  const gaps = [0, 0.36, 0.7, 1.08];

  movers.push((time) => {
    train.forEach((car, index) => {
      const angle = time * 0.35 - gaps[index];

      car.position.x = square.x + Math.cos(angle) * square.radius;
      car.position.z = square.z - Math.sin(angle) * square.radius;
      car.rotation.y = angle + Math.PI / 2;
    });
  });

  for (const [name, angle, reach] of [
    ["present", 0.3, 1.1],
    ["presentB", 1.4, 1.2],
    ["presentRound", 2.6, 1],
    ["present", 3.9, 1.2],
    ["presentB", 5.1, 1.05],
  ] as const) {
    piece(name, scene, square.x + Math.cos(angle) * reach, 0, square.z - Math.sin(angle) * reach, angle, 1.4);
  }

  // Soft drifts of snow on the field in front so it isn't one flat white
  for (const [x, z, scale] of [
    [-14, 12, 2.6],
    [-6.6, 13.4, 2],
    [8.6, 13.6, 2.4],
    [15.6, 11.2, 2.2],
    [-19, 8, 2.2],
    [20, 4.4, 2],
  ]) {
    piece("patch", scene, x, 0, z, x * 0.3, scale);
  }

  // Life in the square: a snowman, lanterns, a sled with presents and a reindeer waiting by it
  piece("snowman", scene, -4.8, 0, 10.6, 0.3, 1.6);
  piece("bench", scene, -6.8, 0, 7.4, 0.3, 1.6);
  piece("sled", scene, 5.6, 0, 8, -0.8, 1.8);
  piece("present", scene, 6.4, 0.3, 8.3, 0.4, 1.2);
  piece("presentRound", scene, 5.2, 0.3, 7.6, 0, 1.1);

  const deer = piece("reindeer", scene, 7.8, 0, 6.6, -1.2, 1.7);

  piece("rocks", scene, -8, 0, 7.4, 0, 1.6);
  piece("pile", scene, 10.4, 0, 8.4, 0, 2);
  piece("bunker", scene, -12, 0, 6.6, 0.4, 1.8);
  piece("fence", scene, -7.4, 0, 3.6, 0.35, 2);
  piece("fence", scene, -9.4, 0, 3, 0.35, 2);
  piece("lights", scene, 2.6, 0, 4.8, 0, 2);

  for (const [x, z] of [
    [-2.2, 5],
    [4.2, 5.4],
    [11.4, 6],
    [-10, 4.6],
  ]) {
    piece("lantern", scene, x, 0, z, 0, 1.6);
  }

  movers.push((time) => {
    deer.rotation.y = -1.2 + Math.sin(time * 0.5) * 0.15;
  });

  // The shadows are drawn once, what moves casts none or its shadow would stay behind
  const apart = new Set<Object3D>([...train, deer, ground]);

  for (const node of [...train, deer]) {
    node.traverse((part) => (part.castShadow = false));
  }

  bake(three, merge, scene, apart);

  return {
    update(time: number) {
      for (const move of movers) {
        move(time);
      }
    },
  };
}
