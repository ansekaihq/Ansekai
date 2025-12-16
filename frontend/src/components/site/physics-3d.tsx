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
const round = 22; // Seconds before the stack stands again
const gusts = [5, 11, 16.5]; // When the wind comes in a round
const gustLength = 1.6;
const flakes = 1400;
const night = 0x141a35;

// Quaternius models, CC0, the machines that live on a roof
const models = {
  ac: "/models/rooftop/air-conditioner.glb",
  stacked: "/models/rooftop/ac-stacked.glb",
  antenna: "/models/rooftop/antenna.glb",
} as const;

type Models = Record<keyof typeof models, ThreeModule.Object3D>;

const staticLayer = 0;
const movingLayer = 1;

function seeded(seed: number) {
  let value = seed;

  return () => {
    value = (value * 1664525 + 1013904223) % 4294967296;

    return value / 4294967296;
  };
}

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

// Tokyo across the roofs: towers with a few lit windows, signs, and a red tower far away
function skyline(three: Three) {
  const random = seeded(17);

  return canvasTexture(three, 1024, 512, (context) => {
    const sky = context.createLinearGradient(0, 0, 0, 512);

    sky.addColorStop(0, "#0b1030");
    sky.addColorStop(0.6, "#262457");
    sky.addColorStop(1, "#4a3a74");
    context.fillStyle = sky;
    context.fillRect(0, 0, 1024, 512);

    // The tower: a lattice of red and white that thins to a point
    context.strokeStyle = "#ff7a4a";
    context.lineWidth = 3;
    context.beginPath();
    context.moveTo(700, 470);
    context.lineTo(740, 150);
    context.lineTo(780, 470);
    context.moveTo(712, 380);
    context.lineTo(768, 380);
    context.moveTo(724, 280);
    context.lineTo(756, 280);
    context.moveTo(740, 150);
    context.lineTo(740, 110);
    context.stroke();

    for (const [layer, color, tallest] of [
      [0, "#1b1f45", 260],
      [1, "#121533", 200],
    ] as const) {
      let x = -20;

      while (x < 1024) {
        const width = 40 + random() * 70;
        const height = 80 + random() * tallest;
        const top = 512 - height;

        context.fillStyle = color;
        context.fillRect(x, top, width, height);

        for (let row = top + 10; row < 500; row += 12) {
          for (let column = x + 6; column < x + width - 8; column += 10) {
            const lit = random();

            if (lit > 0.78 - layer * 0.1) {
              context.fillStyle = lit > 0.95 ? "#9fd8ff" : "#ffd59a";
              context.fillRect(column, row, 4, 5);
            }
          }
        }

        if (random() > 0.7) {
          context.fillStyle = random() > 0.5 ? "#ff5ca8" : "#5ef2ff";
          context.fillRect(x + width / 2 - 4, top + 14, 8, 30);
        }

        x += width + 4;
      }
    }
  });
}

// A soft round dot for snowflakes and the far lights out of focus
function dot(three: Three) {
  return canvasTexture(three, 64, 64, (context) => {
    const light = context.createRadialGradient(32, 32, 0, 32, 32, 32);

    light.addColorStop(0, "rgb(255 255 255 / 100%)");
    light.addColorStop(0.4, "rgb(255 255 255 / 60%)");
    light.addColorStop(1, "rgb(255 255 255 / 0%)");
    context.fillStyle = light;
    context.fillRect(0, 0, 64, 64);
  });
}

function crateTexture(three: Three) {
  return canvasTexture(three, 64, 64, (context) => {
    context.fillStyle = "#c08a55";
    context.fillRect(0, 0, 64, 64);
    context.fillStyle = "#a8763f";

    for (let plank = 0; plank < 4; plank++) {
      context.fillRect(6, 9 + plank * 13, 52, 2);
    }

    context.strokeStyle = "#7e5530";
    context.lineWidth = 7;
    context.strokeRect(3, 3, 58, 58);
  });
}

// A model brought to a height, standing on the ground at its middle, with snow on top
function place(three: Three, model: ThreeModule.Object3D, height: number, snow: ThreeModule.Material) {
  const box = new three.Box3().setFromObject(model);
  const holder = new three.Group();

  model.scale.multiplyScalar(height / box.getSize(new three.Vector3()).y);
  box.setFromObject(model);

  const center = box.getCenter(new three.Vector3());
  const size = box.getSize(new three.Vector3());

  model.position.sub(new three.Vector3(center.x, box.min.y, center.z));
  model.traverse((part) => {
    const mesh = part as ThreeModule.Mesh;

    if (mesh.isMesh) {
      mesh.castShadow = true;
      mesh.receiveShadow = true;
    }
  });
  holder.add(model);

  const cap = new three.Mesh(new three.BoxGeometry(size.x * 1.02, 0.06, size.z * 1.02), snow);

  cap.position.y = size.y + 0.03;
  cap.receiveShadow = true;
  holder.add(cap);

  return holder;
}

// A roof in Tokyo on a snowy night: paper lanterns sway, the wind now and then tips the crates and buckets over
function run(host: HTMLDivElement, { three, jolt, post }: Kit, loaded: Models) {
  const renderer = new three.WebGLRenderer({ antialias: true });

  renderer.setPixelRatio(Math.min(window.devicePixelRatio, 1.75));
  renderer.toneMapping = three.ACESFilmicToneMapping;
  renderer.shadowMap.enabled = true;
  renderer.shadowMap.type = three.PCFSoftShadowMap;
  host.appendChild(renderer.domElement);

  const scene = new three.Scene();

  scene.background = new three.Color(night);
  scene.fog = new three.FogExp2(night, 0.05);

  const camera = new three.PerspectiveCamera(42, 1, 0.1, 80);

  scene.add(new three.HemisphereLight(0x8c9ae0, 0x1a1a2e, 0.9));

  const moon = new three.DirectionalLight(0xb8c6ff, 0.8);

  moon.position.set(-3, 8, 4);
  moon.castShadow = true;
  moon.shadow.mapSize.set(1024, 1024);
  moon.shadow.radius = 5;
  Object.assign(moon.shadow.camera, { left: -6, right: 6, top: 6, bottom: -6 });
  scene.add(moon);

  const warm = new three.PointLight(0xff9a55, 7, 7, 1.6);

  warm.position.set(-0.5, 2.3, -1.4);
  scene.add(warm);

  // Tokyo behind the railing, and its lights out of focus between
  const city = new three.Mesh(new three.PlaneGeometry(64, 32), new three.MeshBasicMaterial({ map: skyline(three), fog: false }));

  city.position.set(0, 9, -22);
  scene.add(city);

  const soft = dot(three);
  const random = seeded(29);
  const bokehCount = 40;
  const bokehPlaces = new Float32Array(bokehCount * 3);
  const bokehColors = new Float32Array(bokehCount * 3);
  const palette = [new three.Color(0xffc27a), new three.Color(0xff5ca8), new three.Color(0x5ef2ff), new three.Color(0xffe1a8)];

  for (let light = 0; light < bokehCount; light++) {
    bokehPlaces.set([random() * 30 - 15, random() * 4 - 0.5, -8 - random() * 6], light * 3);
    bokehColors.set(palette[light % palette.length].toArray(), light * 3);
  }

  const bokehGeometry = new three.BufferGeometry();

  bokehGeometry.setAttribute("position", new three.BufferAttribute(bokehPlaces, 3));
  bokehGeometry.setAttribute("color", new three.BufferAttribute(bokehColors, 3));
  scene.add(
    new three.Points(
      bokehGeometry,
      new three.PointsMaterial({ size: 0.9, map: soft, vertexColors: true, transparent: true, opacity: 0.55, depthWrite: false, blending: three.AdditiveBlending, fog: false }),
    ),
  );

  // The roof: snow on concrete, a railing at its edge, a water tank and the machines
  const snow = new three.MeshStandardMaterial({ color: 0xe8eeff, roughness: 0.95 });
  const roof = new three.Mesh(new three.BoxGeometry(12, 0.4, 8), snow);

  roof.position.set(0, -0.2, 0);
  roof.receiveShadow = true;
  scene.add(roof);

  const iron = new three.MeshStandardMaterial({ color: 0x3a4060, roughness: 0.6, metalness: 0.4 });

  for (let spot = -5.5; spot <= 5.5; spot += 1.1) {
    const bar = new three.Mesh(new three.BoxGeometry(0.05, 1.1, 0.05), iron);

    bar.position.set(spot, 0.55, -3);
    scene.add(bar);
  }

  for (const height of [0.5, 1.08]) {
    const rail = new three.Mesh(new three.BoxGeometry(11.1, 0.05, 0.05), iron);

    rail.position.set(0, height, -3);
    scene.add(rail);
  }

  const railSnow = new three.Mesh(new three.BoxGeometry(11.1, 0.04, 0.09), snow);

  railSnow.position.set(0, 1.12, -3);
  scene.add(railSnow);

  const tank = new three.Group();
  const shell = new three.Mesh(new three.CylinderGeometry(0.75, 0.75, 1.3, 20), new three.MeshStandardMaterial({ color: 0x5f6f99, roughness: 0.7 }));

  shell.position.y = 1.35;
  shell.castShadow = true;
  tank.add(shell);

  const lid = new three.Mesh(new three.CylinderGeometry(0.78, 0.78, 0.08, 20), snow);

  lid.position.y = 2.04;
  tank.add(lid);

  for (const [x, z] of [
    [-0.5, -0.5],
    [0.5, -0.5],
    [-0.5, 0.5],
    [0.5, 0.5],
  ]) {
    const leg = new three.Mesh(new three.BoxGeometry(0.08, 0.7, 0.08), iron);

    leg.position.set(x, 0.35, z);
    tank.add(leg);
  }

  tank.position.set(4.4, 0, -2.2);
  scene.add(tank);

  for (const [name, height, x, z, turn] of [
    ["stacked", 1.4, -3.6, -2.2, 0.3],
    ["ac", 0.7, -2.2, -2.4, 0],
    ["antenna", 1.7, -4.8, -2.5, 0],
  ] as const) {
    const holder = place(three, loaded[name], height, snow);

    holder.position.set(x, 0, z);
    holder.rotation.y = turn;
    scene.add(holder);
  }

  // A string of paper lanterns across the roof, each one swings on its own
  const lanterns: ThreeModule.Group[] = [];
  const paper = new three.MeshStandardMaterial({ color: 0xff7a45, emissive: 0xff6a35, emissiveIntensity: 1.8, roughness: 0.8 });
  const capMaterial = new three.MeshStandardMaterial({ color: 0x1c1c26 });
  const from = new three.Vector3(-4.5, 2.7, -2.4);
  const to = new three.Vector3(4.2, 2.9, -1.2);
  const wire = new three.CatmullRomCurve3(
    Array.from({ length: 9 }, (_, index) => {
      const along = index / 8;
      const point = from.clone().lerp(to, along);

      point.y -= Math.sin(along * Math.PI) * 0.45;

      return point;
    }),
  );

  scene.add(new three.Mesh(new three.TubeGeometry(wire, 40, 0.012, 4), capMaterial));

  for (let index = 1; index <= 6; index++) {
    const lantern = new three.Group();
    const body = new three.Mesh(new three.SphereGeometry(0.17, 16, 12), paper);
    const top = new three.Mesh(new three.CylinderGeometry(0.08, 0.08, 0.05, 12), capMaterial);
    const bottom = top.clone();

    body.scale.y = 1.3;
    body.position.y = -0.28;
    top.position.y = -0.07;
    bottom.position.y = -0.5;
    lantern.add(body, top, bottom);
    lantern.position.copy(wire.getPoint(index / 7));
    scene.add(lantern);
    lanterns.push(lantern);
  }

  // Jolt: the roof and its edges stand still, the crates and the buckets move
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

  const addBody = (shape: InstanceType<Jolt["Shape"]>, x: number, y: number, z: number, motion: number, layer: number, friction: number) => {
    position.Set(x, y, z);

    const creation = new jolt.BodyCreationSettings(shape, position, rotation, motion, layer);

    creation.mFriction = friction;
    creation.mRestitution = 0.1;

    const body = bodies.CreateBody(creation);

    jolt.destroy(creation);
    bodies.AddBody(body.GetID(), jolt.EActivation_Activate);

    return body;
  };

  const fixed = (halfX: number, halfY: number, halfZ: number, x: number, y: number, z: number) => {
    vector.Set(halfX, halfY, halfZ);
    addBody(new jolt.BoxShape(vector, 0.02), x, y, z, jolt.EMotionType_Static, staticLayer, 0.35);
  };

  // Snow is slippery, what the wind tips over slides a little before it stops
  fixed(6, 0.2, 4, 0, -0.2, 0);
  fixed(6, 1, 0.1, 0, 1, -3);
  fixed(0.1, 1, 4, -6, 1, 0);
  fixed(0.1, 1, 4, 6, 1, 0);
  fixed(0.8, 1, 0.8, 4.4, 1, -2.2);

  vector.Set(0.3, 0.3, 0.3);

  const crateShape = new jolt.BoxShape(vector, 0.02);
  const bucketShape = new jolt.CylinderShape(0.2, 0.2, 0.02);
  const crateMaterial = new three.MeshStandardMaterial({ map: crateTexture(three), roughness: 0.85 });
  const bucketMaterial = new three.MeshStandardMaterial({ color: 0x3f7fbf, roughness: 0.5, metalness: 0.2 });

  type Thing = { body: InstanceType<Jolt["Body"]>; mesh: ThreeModule.Group; mass: number };

  let things: Thing[] = [];
  let time = 0;

  const addThing = (bucket: boolean, x: number, y: number, z: number) => {
    const body = addBody(bucket ? bucketShape : crateShape, x, y, z, jolt.EMotionType_Dynamic, movingLayer, 0.35);
    const mesh = new three.Group();
    const shape = bucket ? new three.Mesh(new three.CylinderGeometry(0.2, 0.17, 0.4, 16), bucketMaterial) : new three.Mesh(new three.BoxGeometry(0.6, 0.6, 0.6), crateMaterial);
    const cap = bucket ? new three.Mesh(new three.CylinderGeometry(0.19, 0.19, 0.05, 16), snow) : new three.Mesh(new three.BoxGeometry(0.62, 0.06, 0.62), snow);

    shape.castShadow = true;
    shape.receiveShadow = true;
    cap.position.y = bucket ? 0.2 : 0.32;
    mesh.add(shape, cap);
    scene.add(mesh);
    things.push({ body, mesh, mass: bucket ? 50 : 216 });
  };

  // Three crates, two on them, one on top, and the buckets around
  const build = () => {
    for (const thing of things) {
      bodies.RemoveBody(thing.body.GetID());
      bodies.DestroyBody(thing.body.GetID());
      scene.remove(thing.mesh);
    }

    things = [];

    for (let row = 0; row < 3; row++) {
      for (let column = 0; column < 3 - row; column++) {
        addThing(false, -1.2 + (column - (2 - row) / 2) * 0.62, 0.32 + row * 0.62, -0.6);
      }
    }

    addThing(true, -1.2, 2.18, -0.6);
    addThing(true, 0.4, 0.22, -0.3);
    addThing(true, 0.85, 0.22, 0.1);
  };

  build();

  // Snow falls slowly and sways, the wind carries it along
  const fall = new Float32Array(flakes * 3);
  const sway = new Float32Array(flakes);

  for (let flake = 0; flake < flakes; flake++) {
    fall.set([random() * 14 - 7, random() * 7, random() * 9 - 5], flake * 3);
    sway[flake] = random() * Math.PI * 2;
  }

  const snowGeometry = new three.BufferGeometry();

  snowGeometry.setAttribute("position", new three.BufferAttribute(fall, 3));
  scene.add(new three.Points(snowGeometry, new three.PointsMaterial({ size: 0.07, map: soft, transparent: true, opacity: 0.9, depthWrite: false })));

  const windAt = () => {
    const into = gusts.map((at) => (time % round) - at).find((since) => since >= 0 && since < gustLength);

    return into === undefined ? 0 : Math.sin((into / gustLength) * Math.PI);
  };

  const advance = () => {
    const before = time % round;

    time += step;

    if (time % round < before) {
      build();
    }

    const wind = windAt();

    // The wind pushes high on what stands tall, so it tips before it slides
    if (wind > 0) {
      for (const thing of things) {
        const at = thing.body.GetPosition();

        if (at.GetY() > 0.5) {
          vector.Set(thing.mass * 7 * wind, 0, thing.mass * 1.5 * wind);
          position.Set(at.GetX(), at.GetY() + 0.25, at.GetZ());
          bodies.AddForce(thing.body.GetID(), vector, position, jolt.EActivation_Activate);
        }
      }
    }

    world.Step(step, 1);

    for (let flake = 0; flake < flakes; flake++) {
      const at = flake * 3;

      fall[at] += (Math.sin(time * 0.9 + sway[flake]) * 0.15 + wind * 2.4) * step;
      fall[at + 1] -= (0.45 + (flake % 5) * 0.06) * step;

      if (fall[at + 1] < 0) {
        fall[at] = random() * 14 - 7 - wind * 3;
        fall[at + 1] = 7;
      }
    }
  };

  const composer = new post.EffectComposer(renderer);

  composer.addPass(new post.RenderPass(scene, camera));
  composer.addPass(new post.UnrealBloomPass(new three.Vector2(256, 256), 0.45, 0.6, 0.72));
  composer.addPass(new post.OutputPass());

  const draw = () => {
    for (const thing of things) {
      const at = thing.body.GetPosition();
      const turn = thing.body.GetRotation();

      thing.mesh.position.set(at.GetX(), at.GetY(), at.GetZ());
      thing.mesh.quaternion.set(turn.GetX(), turn.GetY(), turn.GetZ(), turn.GetW());
    }

    const wind = windAt();

    lanterns.forEach((lantern, index) => {
      lantern.rotation.z = Math.sin(time * 1.1 + index) * 0.06 - wind * 0.25;
      lantern.rotation.x = Math.sin(time * 0.8 + index * 2) * 0.04;
    });

    snowGeometry.attributes.position.needsUpdate = true;
    composer.render();
  };

  // A narrow card moves the camera back, so the stack and the lanterns fit
  const size = () => {
    const width = host.clientWidth;
    const height = host.clientHeight;
    const aspect = width / Math.max(height, 1);
    const back = aspect < 1.7 ? 1.7 / aspect : 1;

    renderer.setSize(width, height, false);
    composer.setSize(width, height);
    camera.aspect = aspect;
    camera.position.set(2.6 * back, 1.6 + back * 0.5, 5.4 * back);
    camera.lookAt(-0.4, 1.1, -1);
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
    for (let index = 0; index < 180; index++) {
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
