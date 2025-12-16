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
const dropEvery = 0.28;
const maxLoot = 70;
const fadeTime = 0.4;

// Quaternius models, CC0: the Pirate Kit and the Sushi Restaurant Kit
const models = {
  barrel: "/models/tavern/barrel.glb",
  bottles: "/models/tavern/bottles.glb",
  chest: "/models/tavern/chest-gold.glb",
  coins: "/models/tavern/coins.glb",
  counter: "/models/tavern/counter-straight.glb",
  gemBlue: "/models/tavern/gem-blue.glb",
  gemGreen: "/models/tavern/gem-green.glb",
  gemPink: "/models/tavern/gem-pink.glb",
  lute: "/models/tavern/lute.glb",
  bottle: "/models/tavern/prop-bottle.glb",
  stool: "/models/tavern/stool.glb",
  table: "/models/tavern/table.glb",
  shelves: "/models/tavern/wall-with-shelves.glb",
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

// Two arched windows onto the deep blue sea, framed by round stones
function paintWindows(context: CanvasRenderingContext2D, glowOnly: boolean) {
  for (const center of [300, 760]) {
    const left = center - 110;
    const water = context.createLinearGradient(0, 120, 0, 470);

    water.addColorStop(0, "#22c6f0");
    water.addColorStop(0.55, "#1570c8");
    water.addColorStop(1, "#122f86");
    context.fillStyle = water;
    context.beginPath();
    context.moveTo(left, 470);
    context.lineTo(left, 230);
    context.arc(center, 230, 110, Math.PI, 0);
    context.lineTo(center + 110, 470);
    context.closePath();
    context.fill();

    // Light falls through the water in soft rays, a hill of rock far away
    context.fillStyle = "rgb(255 255 255 / 10%)";

    for (const ray of [-60, 10, 70]) {
      context.beginPath();
      context.moveTo(center + ray, 120);
      context.lineTo(center + ray + 26, 120);
      context.lineTo(center + ray - 30, 470);
      context.lineTo(center + ray - 70, 470);
      context.fill();
    }

    context.fillStyle = "#24407e";
    context.beginPath();
    context.ellipse(center + 40, 470, 90, 60, 0, Math.PI, 0);
    context.fill();

    if (glowOnly) {
      continue;
    }

    context.fillStyle = "#c3b6e8";
    context.strokeStyle = "#8f80c4";
    context.lineWidth = 4;

    for (let stone = 0; stone <= 12; stone++) {
      const angle = Math.PI + (stone / 12) * Math.PI;
      const x = center + Math.cos(angle) * 128;
      const y = 230 + Math.sin(angle) * 128;

      context.beginPath();
      context.roundRect(x - 22, y - 16, 44, 32, 12);
      context.fill();
      context.stroke();
    }

    for (let stone = 0; stone < 6; stone++) {
      for (const side of [-1, 1]) {
        context.beginPath();
        context.roundRect(center + side * 128 - 22, 250 + stone * 38, 44, 32, 12);
        context.fill();
        context.stroke();
      }
    }
  }
}

function wallTextures(three: Three) {
  const color = canvasTexture(three, 1024, 512, (context) => {
    const plaster = context.createLinearGradient(0, 0, 0, 512);

    plaster.addColorStop(0, "#9e5f74");
    plaster.addColorStop(1, "#d9967f");
    context.fillStyle = plaster;
    context.fillRect(0, 0, 1024, 512);

    // A few stones show through the plaster
    context.fillStyle = "#b0a3d6";

    for (const [x, y, w, h] of [
      [60, 120, 70, 40],
      [90, 380, 60, 34],
      [520, 300, 64, 38],
      [940, 160, 56, 36],
      [900, 420, 70, 40],
    ]) {
      context.beginPath();
      context.roundRect(x, y, w, h, 14);
      context.fill();
    }

    paintWindows(context, false);
  });
  const glow = canvasTexture(three, 1024, 512, (context) => {
    context.fillStyle = "#000";
    context.fillRect(0, 0, 1024, 512);
    paintWindows(context, true);
  });

  return { color, glow };
}

function floorTexture(three: Three) {
  const texture = canvasTexture(three, 512, 512, (context) => {
    for (let plank = 0; plank < 8; plank++) {
      context.fillStyle = plank % 2 === 0 ? "#e8973f" : "#dc8a35";
      context.fillRect(0, plank * 64, 512, 64);
      context.fillStyle = "#a35a24";
      context.fillRect(0, plank * 64 + 61, 512, 3);

      const seam = ((plank * 197) % 400) + 40;

      context.fillRect(seam, plank * 64, 3, 64);
    }
  });

  texture.wrapS = three.RepeatWrapping;
  texture.wrapT = three.RepeatWrapping;
  texture.repeat.set(2, 1.4);

  return texture;
}

// A model brought to a size, standing on the floor at its middle
function place(three: Three, model: ThreeModule.Object3D, height: number) {
  const box = new three.Box3().setFromObject(model);
  const holder = new three.Group();

  model.scale.multiplyScalar(height / box.getSize(new three.Vector3()).y);
  box.setFromObject(model);

  const center = box.getCenter(new three.Vector3());

  model.position.sub(new three.Vector3(center.x, box.min.y, center.z));
  model.traverse((part) => {
    const mesh = part as ThreeModule.Mesh;

    if (mesh.isMesh) {
      mesh.castShadow = true;
      mesh.receiveShadow = true;
    }
  });
  holder.add(model);

  return holder;
}

// A pirate tavern under the sea, warm inside: coins and gems pour into an open chest and pile up where they land
function run(host: HTMLDivElement, { three, jolt, post }: Kit, loaded: Models) {
  const renderer = new three.WebGLRenderer({ antialias: true });

  renderer.setPixelRatio(Math.min(window.devicePixelRatio, 1.75));
  renderer.toneMapping = three.ACESFilmicToneMapping;
  renderer.toneMappingExposure = 1;
  renderer.shadowMap.enabled = true;
  renderer.shadowMap.type = three.PCFSoftShadowMap;
  host.appendChild(renderer.domElement);

  const scene = new three.Scene();

  scene.background = new three.Color(0x2a1f45);

  const camera = new three.PerspectiveCamera(40, 1, 0.1, 60);

  scene.add(new three.HemisphereLight(0xffc89a, 0x4a2a6a, 0.55));

  // The warm light of the lanterns from the front, the blue of the sea from behind
  const key = new three.DirectionalLight(0xffb878, 1.1);

  key.position.set(-3, 6, 5);
  key.castShadow = true;
  key.shadow.mapSize.set(1024, 1024);
  key.shadow.radius = 4;
  Object.assign(key.shadow.camera, { left: -6, right: 6, top: 6, bottom: -6 });
  scene.add(key);

  const sea = new three.DirectionalLight(0x4fb3ff, 1.6);

  sea.position.set(1, 3, -6);
  scene.add(sea);

  // The room: planks on the floor, a plaster wall with its windows, beams above
  const floor = new three.Mesh(new three.BoxGeometry(10, 0.3, 7), new three.MeshStandardMaterial({ map: floorTexture(three), roughness: 0.75 }));

  floor.position.set(0, -0.15, 0.6);
  floor.receiveShadow = true;
  scene.add(floor);

  const walls = wallTextures(three);
  const back = new three.Mesh(
    new three.PlaneGeometry(10, 5),
    new three.MeshStandardMaterial({ map: walls.color, emissiveMap: walls.glow, emissive: 0xffffff, emissiveIntensity: 0.4, roughness: 0.9 }),
  );

  back.position.set(0, 2.5, -2.9);
  back.receiveShadow = true;
  scene.add(back);

  const wood = new three.MeshStandardMaterial({ color: 0x7a3f2e, roughness: 0.8 });

  for (const x of [-4.6, 4.6]) {
    const pillar = new three.Mesh(new three.BoxGeometry(0.5, 5, 0.5), wood);

    pillar.position.set(x, 2.5, -2.6);
    pillar.castShadow = true;
    scene.add(pillar);
  }

  for (const z of [-2.4, -0.6, 1.2]) {
    const beam = new three.Mesh(new three.BoxGeometry(10, 0.32, 0.36), wood);

    beam.position.set(0, 4.3, z);
    scene.add(beam);
  }

  const props: [keyof typeof models, number, number, number, number, number][] = [
    ["shelves", 2.2, -3.4, 0, -2.6, 0],
    ["counter", 1.1, -1.4, 0, -1.9, 0],
    ["counter", 1.1, 0.2, 0, -1.9, 0],
    ["bottles", 0.42, -1.6, 1.1, -1.95, 0.3],
    ["bottle", 0.42, -0.4, 1.1, -1.85, 0],
    ["bottle", 0.36, 0.5, 1.1, -2, 0],
    ["stool", 0.65, -1.9, 0, -0.9, 0.2],
    ["stool", 0.65, -0.9, 0, -0.9, -0.1],
    ["stool", 0.65, 0.1, 0, -0.9, 0.15],
    ["barrel", 1.05, 2.6, 0, -2.1, 0.4],
    ["barrel", 1.05, 3.6, 0, -1.7, 1.1],
    ["table", 0.8, 3.1, 0, 0.6, 0.3],
    ["lute", 0.7, 3, 0.8, 0.5, -0.6],
    ["coins", 0.32, -0.3, 0, 1.2, 0.4],
    ["chest", 1, 1, 0, 0.4, -0.35],
  ];
  const solids: ThreeModule.Box3[] = [];

  for (const [name, height, x, y, z, turn] of props) {
    const holder = place(three, loaded[name].clone(), height);

    holder.position.set(x, y, z);
    holder.rotation.y = turn;
    scene.add(holder);

    if (y === 0 && name !== "coins") {
      const box = new three.Box3().setFromObject(holder);

      // Only the body of the chest stops things, its open lid stands behind and loot falls in
      if (name === "chest") {
        box.max.y = box.min.y + (box.max.y - box.min.y) * 0.42;
      }

      solids.push(box);
    }
  }

  // Copper lanterns hang on chains and sway, each one lights the room around it
  const copper = new three.MeshStandardMaterial({ color: 0xa8643a, metalness: 0.6, roughness: 0.4 });
  const flame = new three.MeshStandardMaterial({ color: 0xffd36b, emissive: 0xffb02e, emissiveIntensity: 2.4 });
  const lanterns: ThreeModule.Group[] = [];

  for (const [x, z, drop] of [
    [-2.8, -0.4, 1.2],
    [0.6, 0.6, 1.5],
    [3.4, -0.6, 1.1],
  ]) {
    const lantern = new three.Group();
    const chain = new three.Mesh(new three.CylinderGeometry(0.015, 0.015, drop, 6), copper);
    const glass = new three.Mesh(new three.CylinderGeometry(0.16, 0.13, 0.32, 8), flame);
    const hat = new three.Mesh(new three.ConeGeometry(0.24, 0.2, 8), copper);
    const tip = new three.Mesh(new three.ConeGeometry(0.1, 0.16, 8), copper);
    const light = new three.PointLight(0xffa64a, 9, 5.5, 1.5);

    chain.position.y = -drop / 2;
    glass.position.y = -drop - 0.2;
    hat.position.y = -drop - 0.02;
    tip.position.y = -drop - 0.44;
    tip.rotation.x = Math.PI;
    light.position.y = -drop - 0.2;
    lantern.add(chain, glass, hat, tip, light);
    lantern.position.set(x, 4.15, z);
    scene.add(lantern);
    lanterns.push(lantern);
  }

  // Jolt: the room and its furniture stand still, the loot moves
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

  const addBody = (shape: InstanceType<Jolt["Shape"]>, x: number, y: number, z: number, motion: number, layer: number) => {
    position.Set(x, y, z);

    const creation = new jolt.BodyCreationSettings(shape, position, rotation, motion, layer);

    creation.mFriction = 0.55;
    creation.mRestitution = 0.25;

    const body = bodies.CreateBody(creation);

    jolt.destroy(creation);
    bodies.AddBody(body.GetID(), jolt.EActivation_Activate);

    return body;
  };

  const fixed = (box: ThreeModule.Box3) => {
    const size = box.getSize(new three.Vector3());
    const center = box.getCenter(new three.Vector3());

    vector.Set(size.x / 2, size.y / 2, size.z / 2);
    addBody(new jolt.BoxShape(vector, 0.02), center.x, center.y, center.z, jolt.EMotionType_Static, staticLayer);
  };

  fixed(new three.Box3(new three.Vector3(-5, -0.3, -3), new three.Vector3(5, 0, 4.1)));
  fixed(new three.Box3(new three.Vector3(-5, 0, -3.2), new three.Vector3(5, 5, -2.9)));
  solids.forEach(fixed);

  // A gem collides with its own shape, the corners of its picture make the hull
  const hullOf = (model: ThreeModule.Object3D, height: number) => {
    const holder = place(three, model.clone(), height);
    const hull = new jolt.ConvexHullShapeSettings();
    const point = new three.Vector3();
    const center = new three.Box3().setFromObject(holder).getCenter(new three.Vector3());

    holder.updateMatrixWorld(true);
    holder.traverse((part) => {
      const mesh = part as ThreeModule.Mesh;

      if (!mesh.isMesh) {
        return;
      }

      const corners = mesh.geometry.attributes.position;

      for (let index = 0; index < corners.count; index += Math.max(1, Math.floor(corners.count / 40))) {
        point.fromBufferAttribute(corners, index).applyMatrix4(mesh.matrixWorld).sub(center);
        vector.Set(point.x, point.y, point.z);
        hull.mPoints.push_back(vector);
      }
    });

    const shape = hull.Create().Get();

    // The settings keep the shape alive only while they live, the gem keeps its own hold on it
    shape.AddRef();
    jolt.destroy(hull);

    // The picture is moved so its middle is where the body is
    holder.children[0].position.sub(center);

    return { shape, picture: holder };
  };

  const gems = [hullOf(loaded.gemBlue, 0.32), hullOf(loaded.gemGreen, 0.26), hullOf(loaded.gemPink, 0.3)];
  const coinShape = new jolt.CylinderShape(0.025, 0.11, 0.01);
  const coinGeometry = new three.CylinderGeometry(0.11, 0.11, 0.05, 16);
  const gold = new three.MeshStandardMaterial({ color: 0xffc23d, metalness: 0.75, roughness: 0.3, emissive: 0x2a1800 });

  type Loot = { body: InstanceType<Jolt["Body"]>; mesh: ThreeModule.Object3D; leaving: number };

  let loot: Loot[] = [];
  let time = 0;
  let nextDrop = 0.3;
  let dropped = 0;

  // Loot falls from above the chest, a little apart each time, turning as it falls
  const drop = () => {
    const gem = dropped % 3 === 2;
    const angle = dropped * 2.39;
    const spread = 0.25 + (dropped % 5) * 0.08;
    const tilt = new three.Quaternion().setFromEuler(new three.Euler(angle, angle * 0.7, angle * 0.3));

    rotation.Set(tilt.x, tilt.y, tilt.z, tilt.w);

    const kind = gems[Math.floor(dropped / 3) % gems.length];
    const body = addBody(gem ? kind.shape : coinShape, 1 + Math.cos(angle) * spread, 3.4, 0.45 + Math.sin(angle) * spread, jolt.EMotionType_Dynamic, movingLayer);

    rotation.Set(0, 0, 0, 1);

    const mesh = gem ? kind.picture.clone() : new three.Mesh(coinGeometry, gold);

    mesh.traverse((part) => {
      (part as ThreeModule.Mesh).castShadow = true;
    });
    scene.add(mesh);
    loot.push({ body, mesh, leaving: 0 });
    dropped++;

    // The oldest piece shrinks away when the room has enough
    const staying = loot.filter((piece) => piece.leaving === 0);

    if (staying.length > maxLoot) {
      staying[0].leaving = step;
    }
  };

  const advance = () => {
    time += step;

    if (time >= nextDrop) {
      nextDrop = time + dropEvery;
      drop();
    }

    world.Step(step, 1);

    loot = loot.filter((piece) => {
      if (piece.leaving === 0) {
        return true;
      }

      piece.leaving += step;

      if (piece.leaving < fadeTime) {
        return true;
      }

      bodies.RemoveBody(piece.body.GetID());
      bodies.DestroyBody(piece.body.GetID());
      scene.remove(piece.mesh);

      return false;
    });
  };

  const composer = new post.EffectComposer(renderer);

  composer.addPass(new post.RenderPass(scene, camera));
  composer.addPass(new post.UnrealBloomPass(new three.Vector2(256, 256), 0.45, 0.55, 0.9));
  composer.addPass(new post.OutputPass());

  const draw = () => {
    for (const piece of loot) {
      const at = piece.body.GetPosition();
      const turn = piece.body.GetRotation();

      piece.mesh.position.set(at.GetX(), at.GetY(), at.GetZ());
      piece.mesh.quaternion.set(turn.GetX(), turn.GetY(), turn.GetZ(), turn.GetW());
      piece.mesh.scale.setScalar(piece.leaving === 0 ? 1 : Math.max(0.001, 1 - piece.leaving / fadeTime));
    }

    lanterns.forEach((lantern, index) => {
      lantern.rotation.z = Math.sin(time * 0.9 + index * 1.7) * 0.05;
      lantern.rotation.x = Math.sin(time * 0.7 + index) * 0.03;
    });

    composer.render();
  };

  // A narrow card moves the camera back, so the chest and the counter fit
  const size = () => {
    const width = host.clientWidth;
    const height = host.clientHeight;
    const aspect = width / Math.max(height, 1);
    const back = aspect < 1.9 ? 1.9 / aspect : 1;

    renderer.setSize(width, height, false);
    composer.setSize(width, height);
    camera.aspect = aspect;
    camera.position.set(0.6, 1.3 + back * 0.3, 4.9 * back);
    camera.lookAt(0.4, 1.45, -1);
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

  return <div ref={host} className={`${styles.scene} ${styles.tavern}`} role="img" aria-label={label} />;
}
