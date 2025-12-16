"use client";

import { useEffect, useRef } from "react";

import type JoltModule from "jolt-physics/wasm";
import type * as ThreeModule from "three";

import styles from "./physics-scenes.module.css";

type Three = typeof ThreeModule;
type Jolt = typeof JoltModule;

type Post = {
  EffectComposer: typeof import("three/examples/jsm/postprocessing/EffectComposer.js").EffectComposer;
  RenderPass: typeof import("three/examples/jsm/postprocessing/RenderPass.js").RenderPass;
  UnrealBloomPass: typeof import("three/examples/jsm/postprocessing/UnrealBloomPass.js").UnrealBloomPass;
  OutputPass: typeof import("three/examples/jsm/postprocessing/OutputPass.js").OutputPass;
};

type Kit = { three: Three; jolt: Jolt; post: Post };

const step = 1 / 60;
const tilt = 0.06; // The street falls toward the gutter, a can that lands rolls there
const canEvery = 1.6;
const maxCans = 22;
const drops = 900;
const ripples = 70;
const night = 0x0c0f24;

// Quaternius models, CC0, a street corner of Tokyo at night
const models = {
  truck: "/models/street/sushi-truck.glb",
  torii: "/models/street/torii-gate.glb",
  fridge: "/models/street/can-fridge.glb",
  light: "/models/street/streetlight.glb",
  signs: "/models/street/cyberpunk-signs.glb",
  ac: "/models/street/ac-stacked.glb",
  bench: "/models/street/bench.glb",
} as const;

type Models = Record<keyof typeof models, ThreeModule.Object3D>;

const staticLayer = 0;
const movingLayer = 1;

function canvasTexture(three: Three, width: number, height: number, paint: (context: CanvasRenderingContext2D) => void) {
  const canvas = document.createElement("canvas");
  const context = canvas.getContext("2d");

  canvas.width = width;
  canvas.height = height;

  if (context) {
    paint(context);
  }

  const texture = new three.CanvasTexture(canvas);

  texture.colorSpace = three.SRGBColorSpace;

  return texture;
}

// The windows of a building, some lit warm, some by a screen, most of them asleep
function windows(three: Three, seed: number) {
  let value = seed;
  const random = () => {
    value = (value * 1664525 + 1013904223) % 4294967296;

    return value / 4294967296;
  };

  return canvasTexture(three, 256, 256, (context) => {
    context.fillStyle = "#151a33";
    context.fillRect(0, 0, 256, 256);

    for (let row = 0; row < 16; row++) {
      for (let column = 0; column < 12; column++) {
        const lit = random();

        context.fillStyle = lit > 0.82 ? "#ffcf8a" : lit > 0.74 ? "#8fd8ff" : "#0b0e20";
        context.fillRect(8 + column * 20, 8 + row * 15, 12, 9);
      }
    }
  });
}

// A model brought to a height, standing on the ground at its middle, its lamps and signs glowing
function place(three: Three, model: ThreeModule.Object3D, height: number) {
  const box = new three.Box3().setFromObject(model);
  const size = box.getSize(new three.Vector3());
  const holder = new three.Group();

  model.scale.multiplyScalar(height / size.y);
  box.setFromObject(model);

  const center = box.getCenter(new three.Vector3());

  model.position.sub(new three.Vector3(center.x, box.min.y, center.z));
  holder.add(model);
  model.traverse((part) => {
    const mesh = part as ThreeModule.Mesh;

    if (!mesh.isMesh) {
      return;
    }

    mesh.castShadow = true;
    mesh.receiveShadow = true;

    for (const material of Array.isArray(mesh.material) ? mesh.material : [mesh.material]) {
      const standard = material as ThreeModule.MeshStandardMaterial;

      if (/light|sign|glass/i.test(standard.name)) {
        const glass = /glass/i.test(standard.name);

        standard.emissive = new three.Color(glass ? 0x6fb7ff : 0xffffff);
        standard.emissiveMap = glass ? null : standard.map;
        standard.emissiveIntensity = glass ? 0.35 : 1.4;
      }
    }
  });

  return holder;
}

// A quiet street corner in the rain: a vending machine drops a can now and then, it rolls down the wet street to the gutter
function run(host: HTMLDivElement, { three, jolt, post }: Kit, loaded: Models) {
  const renderer = new three.WebGLRenderer({ antialias: true });

  renderer.setPixelRatio(Math.min(window.devicePixelRatio, 1.75));
  renderer.toneMapping = three.ACESFilmicToneMapping;
  renderer.toneMappingExposure = 1.1;
  renderer.shadowMap.enabled = true;
  renderer.shadowMap.type = three.PCFSoftShadowMap;
  host.appendChild(renderer.domElement);

  const scene = new three.Scene();

  scene.background = new three.Color(night);
  scene.fog = new three.FogExp2(night, 0.035);

  const camera = new three.PerspectiveCamera(38, 1, 0.1, 80);

  scene.add(new three.HemisphereLight(0x6e7fd0, 0x0a0a18, 0.7));

  const moon = new three.DirectionalLight(0x9fb4ff, 0.6);

  moon.position.set(-4, 10, 6);
  moon.castShadow = true;
  moon.shadow.mapSize.set(1024, 1024);
  Object.assign(moon.shadow.camera, { left: -9, right: 9, top: 9, bottom: -9 });
  scene.add(moon);

  for (const [color, intensity, x, y, z] of [
    [0xffc27a, 22, 5.3, 3.9, -2.6],
    [0xff4fa3, 16, 0.8, 3.4, -3.4],
    [0x4fe3ff, 14, -2.6, 2.2, -2.6],
    [0xffb060, 10, 2.2, 1.4, 0.4],
  ] as const) {
    const lamp = new three.PointLight(color, intensity, 11, 1.6);

    lamp.position.set(x, y, z);
    scene.add(lamp);
  }

  // The street is wet: dark and shiny, the lights lie on it
  const street = new three.Mesh(new three.BoxGeometry(16, 0.4, 8), new three.MeshStandardMaterial({ color: 0x1a1e33, roughness: 0.16, metalness: 0.35 }));

  street.position.set(0, -0.2, 0.6);
  street.rotation.x = tilt;
  street.receiveShadow = true;
  scene.add(street);

  const stone = new three.MeshStandardMaterial({ color: 0x2a2f48, roughness: 0.6 });
  const sidewalk = new three.Mesh(new three.BoxGeometry(16, 0.3, 1.6), stone);

  sidewalk.position.set(0, 0.15, -3.8);
  sidewalk.receiveShadow = true;
  scene.add(sidewalk);

  const curb = new three.Mesh(new three.BoxGeometry(16, 0.3, 0.3), stone);

  curb.position.set(0, -0.15, 4.55);
  scene.add(curb);

  for (const [width, height, x, z, seed, glow] of [
    [16, 9, 0, -5.1, 5, 0.45],
    [9, 15, -6, -9, 9, 0.3],
  ] as const) {
    const lit = windows(three, seed);
    const building = new three.Mesh(new three.BoxGeometry(width, height, 1), new three.MeshStandardMaterial({ map: lit, emissiveMap: lit, emissive: 0xffffff, emissiveIntensity: glow, roughness: 0.8 }));

    building.position.set(x, height / 2, z);
    scene.add(building);
  }

  const props: [keyof typeof models, number, number, number, number, number][] = [
    ["fridge", 2, -3.2, 0.3, -4, 0],
    ["bench", 0.55, -1.2, 0.3, -3.9, 0],
    ["torii", 3.4, -5.8, 0.3, -3.7, 0],
    ["light", 4.3, 5.6, 0.3, -3.5, Math.PI],
    ["signs", 1.6, 1.4, 2.8, -4.5, 0],
    ["ac", 1.3, 4.2, 4.6, -4.55, 0],
    ["truck", 2.6, 2.6, -0.02, -1.2, -Math.PI / 2],
  ];

  for (const [name, height, x, y, z, turn] of props) {
    const holder = place(three, loaded[name], height);

    holder.position.set(x, y, z);
    holder.rotation.y = turn;
    scene.add(holder);
  }

  // Jolt: the street, the sidewalk, the curb and the truck stand still, the cans move
  const settings = new jolt.JoltSettings();
  const pairs = new jolt.ObjectLayerPairFilterTable(2);

  pairs.EnableCollision(staticLayer, movingLayer);
  pairs.EnableCollision(movingLayer, movingLayer);

  const broad = new jolt.BroadPhaseLayerInterfaceTable(2, 2);

  broad.MapObjectToBroadPhaseLayer(staticLayer, new jolt.BroadPhaseLayer(0));
  broad.MapObjectToBroadPhaseLayer(movingLayer, new jolt.BroadPhaseLayer(1));
  settings.mObjectLayerPairFilter = pairs;
  settings.mBroadPhaseLayerInterface = broad;
  settings.mObjectVsBroadPhaseLayerFilter = new jolt.ObjectVsBroadPhaseLayerFilterTable(broad, 2, pairs, 2);

  const world = new jolt.JoltInterface(settings);

  jolt.destroy(settings);

  const bodies = world.GetPhysicsSystem().GetBodyInterface();
  const position = new jolt.RVec3(0, 0, 0);
  const rotation = new jolt.Quat(0, 0, 0, 1);
  const vector = new jolt.Vec3(0, 0, 0);

  const addBody = (shape: InstanceType<Jolt["Shape"]>, x: number, y: number, z: number, motion: number, layer: number, configure?: (settings: InstanceType<Jolt["BodyCreationSettings"]>) => void) => {
    position.Set(x, y, z);

    const creation = new jolt.BodyCreationSettings(shape, position, rotation, motion, layer);

    configure?.(creation);

    const body = bodies.CreateBody(creation);

    jolt.destroy(creation);
    bodies.AddBody(body.GetID(), jolt.EActivation_Activate);

    return body;
  };

  const fixed = (halfX: number, halfY: number, halfZ: number, x: number, y: number, z: number, angle = 0) => {
    vector.Set(halfX, halfY, halfZ);
    rotation.Set(Math.sin(angle / 2), 0, 0, Math.cos(angle / 2));
    addBody(new jolt.BoxShape(vector, 0.02), x, y, z, jolt.EMotionType_Static, staticLayer, (creation) => {
      creation.mFriction = 0.5;
    });
    rotation.Set(0, 0, 0, 1);
  };

  fixed(8, 0.2, 4, 0, -0.2, 0.6, tilt);
  fixed(8, 0.15, 0.8, 0, 0.15, -3.8);
  fixed(8, 0.15, 0.15, 0, -0.15, 4.55);
  fixed(1.2, 1.3, 2.4, 2.6, 1.2, -1.2);
  fixed(0.2, 2, 5, -7.6, 1, 0.5);
  fixed(0.2, 2, 5, 7.6, 1, 0.5);

  const canShape = new jolt.CylinderShape(0.28, 0.17, 0.02);
  const canGeometry = new three.CylinderGeometry(0.17, 0.17, 0.56, 18);
  const canMaterials = ["#e8413c", "#2f7de1", "#f2c230", "#f4f4f6", "#35b37e"].map(
    (color) =>
      new three.MeshStandardMaterial({
        roughness: 0.3,
        metalness: 0.5,
        map: canvasTexture(three, 64, 32, (context) => {
          context.fillStyle = color;
          context.fillRect(0, 0, 64, 32);
          context.fillStyle = "rgb(255 255 255 / 85%)";
          context.fillRect(0, 13, 64, 6);
        }),
      }),
  );

  type Can = { body: InstanceType<Jolt["Body"]>; mesh: ThreeModule.Mesh };

  let cans: Can[] = [];
  let time = 0;
  let nextCan = 0.5;
  let dropped = 0;

  // The machine pushes a can out of its slot, lying down so it rolls
  const dropCan = () => {
    const side = ((dropped * 37) % 10) / 10 - 0.5;

    rotation.Set(0, 0, Math.sin(Math.PI / 4), Math.cos(Math.PI / 4));

    const body = addBody(canShape, -3.2 + side * 0.4, 0.75, -3.2, jolt.EMotionType_Dynamic, movingLayer, (creation) => {
      creation.mFriction = 0.4;
      creation.mRestitution = 0.3;
    });

    rotation.Set(0, 0, 0, 1);
    vector.Set(side * 0.8, 0.6, 1.9);
    bodies.SetLinearVelocity(body.GetID(), vector);

    const mesh = new three.Mesh(canGeometry, canMaterials[dropped % canMaterials.length]);

    mesh.castShadow = true;
    scene.add(mesh);
    cans.push({ body, mesh });
    dropped++;

    // The oldest can leaves when the gutter is full
    if (cans.length > maxCans) {
      const [oldest] = cans;

      bodies.RemoveBody(oldest.body.GetID());
      bodies.DestroyBody(oldest.body.GetID());
      scene.remove(oldest.mesh);
      cans = cans.slice(1);
    }
  };

  // Rain: lines that fall with a little wind, and rings where they land
  const rain = new Float32Array(drops * 6);
  const speeds = new Float32Array(drops);

  for (let drop = 0; drop < drops; drop++) {
    const x = Math.random() * 18 - 9;
    const y = Math.random() * 10;
    const z = Math.random() * 10 - 5;

    rain.set([x, y, z, x + 0.06, y + 0.42, z], drop * 6);
    speeds[drop] = 8 + Math.random() * 3;
  }

  const rainGeometry = new three.BufferGeometry();

  rainGeometry.setAttribute("position", new three.BufferAttribute(rain, 3));
  scene.add(new three.LineSegments(rainGeometry, new three.LineBasicMaterial({ color: 0x9fb8ff, transparent: true, opacity: 0.35 })));

  const rings = new three.InstancedMesh(
    new three.RingGeometry(0.06, 0.09, 20),
    new three.MeshBasicMaterial({ color: 0xbfd0ff, transparent: true, opacity: 0.22, depthWrite: false }),
    ripples,
  );
  const ringAge = new Float32Array(ripples).fill(1);
  const ringPlace = new Float32Array(ripples * 3);
  const matrix = new three.Matrix4();
  const ringAt = new three.Vector3();
  const ringSize = new three.Vector3();
  const ringTurn = new three.Quaternion().setFromAxisAngle(new three.Vector3(1, 0, 0), -Math.PI / 2 + tilt);
  let nextRing = 0;

  scene.add(rings);

  const advance = () => {
    time += step;

    if (time >= nextCan) {
      nextCan = time + canEvery;
      dropCan();
    }

    world.Step(step, 1);

    for (let drop = 0; drop < drops; drop++) {
      const at = drop * 6;

      for (const offset of [0, 3]) {
        rain[at + offset] += 0.9 * step;
        rain[at + offset + 1] -= speeds[drop] * step;
      }

      const z = rain[at + 2];
      const ground = z < -3 ? 0.3 : -Math.tan(tilt) * (z - 0.6);

      if (rain[at + 1] < ground) {
        // Some of the drops leave a ring on the street
        if (drop % 14 === 0 && z > -3 && z < 4.4) {
          ringAge[nextRing] = 0;
          ringPlace.set([rain[at], ground + 0.01, z], nextRing * 3);
          nextRing = (nextRing + 1) % ripples;
        }

        const x = Math.random() * 18 - 9;
        const y = 9 + Math.random() * 2;

        rain.set([x, y, z, x + 0.06, y + 0.42, z], at);
      }
    }

    for (let ring = 0; ring < ripples; ring++) {
      ringAge[ring] = Math.min(1, ringAge[ring] + step * 1.6);
    }
  };

  const composer = new post.EffectComposer(renderer);

  composer.addPass(new post.RenderPass(scene, camera));
  composer.addPass(new post.UnrealBloomPass(new three.Vector2(256, 256), 0.55, 0.5, 0.8));
  composer.addPass(new post.OutputPass());

  const draw = () => {
    for (const can of cans) {
      const at = can.body.GetPosition();
      const turn = can.body.GetRotation();

      can.mesh.position.set(at.GetX(), at.GetY(), at.GetZ());
      can.mesh.quaternion.set(turn.GetX(), turn.GetY(), turn.GetZ(), turn.GetW());
    }

    rainGeometry.attributes.position.needsUpdate = true;

    for (let ring = 0; ring < ripples; ring++) {
      const age = ringAge[ring];
      const scale = age >= 1 ? 0 : 0.6 + age * 2.4;

      ringAt.set(ringPlace[ring * 3], ringPlace[ring * 3 + 1], ringPlace[ring * 3 + 2]);
      ringSize.set(scale, scale, scale);
      matrix.compose(ringAt, ringTurn, ringSize);
      rings.setMatrixAt(ring, matrix);
    }

    rings.instanceMatrix.needsUpdate = true;
    composer.render();
  };

  // A narrow card moves the camera back, so the corner always fits
  const size = () => {
    const width = host.clientWidth;
    const height = host.clientHeight;
    const aspect = width / Math.max(height, 1);
    const back = aspect < 1.6 ? 1.6 / aspect : 1;

    renderer.setSize(width, height, false);
    composer.setSize(width, height);
    camera.aspect = aspect;
    camera.position.set(4.2 * back, 3.4 + back, 9.5 * back);
    camera.lookAt(0, 1.6, -1.2);
    camera.updateProjectionMatrix();
    draw();
  };

  const still = window.matchMedia("(prefers-reduced-motion: reduce)").matches;
  let frame = 0;
  let visible = true;
  let last = performance.now();
  let pending = 0;

  const render = (now: number) => {
    pending += Math.min((now - last) / 1000, 0.1);
    last = now;

    while (pending >= step) {
      advance();
      pending -= step;
    }

    draw();

    if (visible) {
      frame = requestAnimationFrame(render);
    }
  };

  if (still) {
    for (let index = 0; index < 900; index++) {
      advance();
    }
  }

  const resize = new ResizeObserver(size);
  const watch = new IntersectionObserver(([entry]) => {
    visible = entry?.isIntersecting ?? true;
    cancelAnimationFrame(frame);

    if (visible && !still) {
      last = performance.now();
      frame = requestAnimationFrame(render);
    }
  });

  resize.observe(host);
  watch.observe(host);

  return () => {
    cancelAnimationFrame(frame);
    resize.disconnect();
    watch.disconnect();
    jolt.destroy(world);
    jolt.destroy(position);
    jolt.destroy(rotation);
    jolt.destroy(vector);
    composer.dispose();
    renderer.dispose();
    renderer.forceContextLoss();
    renderer.domElement.remove();
  };
}

async function loadKit(): Promise<[Kit, Models]> {
  const [three, joltModule, { GLTFLoader }, { EffectComposer }, { RenderPass }, { UnrealBloomPass }, { OutputPass }] = await Promise.all([
    import("three"),
    import("jolt-physics/wasm"),
    import("three/examples/jsm/loaders/GLTFLoader.js"),
    import("three/examples/jsm/postprocessing/EffectComposer.js"),
    import("three/examples/jsm/postprocessing/RenderPass.js"),
    import("three/examples/jsm/postprocessing/UnrealBloomPass.js"),
    import("three/examples/jsm/postprocessing/OutputPass.js"),
  ]);
  const loader = new GLTFLoader();
  const [jolt, ...scenes] = await Promise.all([joltModule.default(), ...Object.values(models).map((url) => loader.loadAsync(url).then((gltf) => gltf.scene))]);
  const loaded = Object.fromEntries(Object.keys(models).map((name, index) => [name, scenes[index]])) as Record<string, ThreeModule.Object3D> as Models;

  return [{ three, jolt, post: { EffectComposer, RenderPass, UnrealBloomPass, OutputPass } }, loaded];
}

// The real Jolt, built for the browser, loads with the models when the card comes near the screen
export function Physics3d({ label }: { label: string }) {
  const host = useRef<HTMLDivElement>(null);

  useEffect(() => {
    const node = host.current;

    if (!node) {
      return;
    }

    let stop = () => {};
    let gone = false;

    const near = new IntersectionObserver(
      ([entry]) => {
        if (!entry?.isIntersecting) {
          return;
        }

        near.disconnect();
        void loadKit()
          .then(([kit, loaded]) => {
            if (!gone) {
              stop = run(node, kit, loaded);
            }
          })
          .catch(() => {});
      },
      { rootMargin: "400px" },
    );

    near.observe(node);

    return () => {
      gone = true;
      near.disconnect();
      stop();
    };
  }, []);

  return <div ref={host} className={`${styles.scene} ${styles.night}`} role="img" aria-label={label} />;
}
