"use client";

import { useEffect, useRef, useState } from "react";

import type * as ThreeModule from "three";

import type { LandingContent } from "@/lib/landing";

import styles from "./world-layers.module.css";

type Three = typeof ThreeModule;
type Object3D = ThreeModule.Object3D;
type Merge = typeof import("three/examples/jsm/utils/BufferGeometryUtils.js").mergeGeometries;
type Point = [number, number];
type Place = { x: number; z: number; turn: number };

// Kenney's Starter Kit Racing, CC0: every model is a scene of one file, merged, deduplicated and compressed with gltf-transform (dedup, prune, meshopt)
const pack = "/models/race/track.glb";

const models = {
  corner: "track-corner",
  straight: "track-straight",
  finish: "track-finish",
  pit: "decoration-tents",
  forest: "decoration-forest",
  red: "vehicle-truck-red",
  yellow: "vehicle-truck-yellow",
  purple: "vehicle-truck-purple",
} as const;

type Models = Record<keyof typeof models, Object3D>;

// The track is four tiles wide and three deep, a tile is ten meters; the middle of it is the middle of the scene
const tile = 10;
const size = { width: 40, depth: 30, height: 7 };
const middle = { x: 15, z: 10 };
const carScale = 1.45;
const cruise = 15.5; // Meters a second

const colors = { line: 0xc8eed9, face: 0x0c1c17, slab: 0x2f7d5f, mine: 0x8f7dff, others: 0x86a89a, wrong: 0xff4d6a };

// What happens in one round, in seconds: the level as one piece, its shapes come out under it, and near the end both are one again
const lifts = 1.5;
const liftTime = 1.2;
const checks = 3.2;
const joinTime = 1.1;
const claimTime = 1.5;
const backTime = 0.4;
const waitTime = 0.8;

const clamp = (value: number, low = 0, high = 1) => Math.min(high, Math.max(low, value));
const mix = (from: number, to: number, part: number) => from + (to - from) * part;

function ease(part: number) {
  const at = clamp(part);

  return at * at * (3 - 2 * at);
}

type Frame = { x: number; y: number };

type Labels = { scene: HTMLDivElement; link: SVGLineElement; sees: HTMLSpanElement; checks: HTMLSpanElement; verdict: HTMLSpanElement };

// A level twice: as its players see it, and lifted off it the bare shapes a room checks every move against
// A car that cuts the lap through the pit is taken back, then both are one again and it starts over, the steps beside it too
export function WorldLayers({ content }: { content: LandingContent["worlds"] }) {
  const scene = useRef<HTMLDivElement>(null);
  const link = useRef<SVGLineElement>(null);
  const sees = useRef<HTMLSpanElement>(null);
  const shapes = useRef<HTMLSpanElement>(null);
  const verdict = useRef<HTMLSpanElement>(null);
  const [step, setStep] = useState(0);
  const { wall, back } = content;

  useEffect(() => {
    if (!scene.current || !link.current || !sees.current || !shapes.current || !verdict.current) {
      return;
    }

    const labels = { scene: scene.current, link: link.current, sees: sees.current, checks: shapes.current, verdict: verdict.current };
    let stop = () => {};
    let gone = false;

    const near = new IntersectionObserver(
      ([entry]) => {
        if (!entry?.isIntersecting) {
          return;
        }

        near.disconnect();
        void load()
          .then(([three, merge, loaded]) => {
            if (!gone) {
              stop = run(labels, { wall, back }, setStep, three, merge, loaded);
            }
          })
          .catch(() => {});
      },
      { rootMargin: "400px" },
    );

    near.observe(scene.current);

    return () => {
      gone = true;
      near.disconnect();
      stop();
    };
  }, [wall, back]);

  return (
    <div className={styles.card}>
      <div className={styles.text}>
        <h2>{content.title}</h2>
        <p>{content.text}</p>

        <ol className={styles.steps}>
          {content.steps.map((item, index) => (
            <li key={index} data-on={index === step}>
              <h3>{item.title}</h3>
              <p>{item.text}</p>
            </li>
          ))}
        </ol>
      </div>

      <div ref={scene} className={styles.scene} aria-hidden="true">
        <svg>
          <line ref={link} opacity="0" />
        </svg>
        <span ref={sees} className={styles.pill}>
          {content.sees}
        </span>
        <span ref={shapes} className={styles.pill}>
          {content.checks}
        </span>
        <span ref={verdict} className={`${styles.pill} ${styles.verdict}`} />
      </div>
    </div>
  );
}

async function load(): Promise<[Three, Merge, Models]> {
  const [three, { GLTFLoader }, { mergeGeometries }, { MeshoptDecoder }] = await Promise.all([
    import("three"),
    import("three/examples/jsm/loaders/GLTFLoader.js"),
    import("three/examples/jsm/utils/BufferGeometryUtils.js"),
    import("three/examples/jsm/libs/meshopt_decoder.module.js"),
  ]);
  const { scenes } = await new GLTFLoader().setMeshoptDecoder(MeshoptDecoder).loadAsync(pack);
  const loaded = {} as Models;

  for (const name of Object.keys(models) as (keyof Models)[]) {
    const scene = scenes.find((item) => item.name === models[name]);

    if (!scene) {
      throw new Error(`the pack has no ${models[name]}`);
    }

    loaded[name] = scene;
  }

  return [three, mergeGeometries, loaded];
}

// Points on a quarter of a circle, the lanes go around the corners on them
function bend(x: number, z: number, radius: number, from: number, to: number): Point[] {
  return Array.from({ length: 7 }, (_, index) => {
    const angle = mix(from, to, index / 6);

    return [x + Math.cos(angle) * radius, z + Math.sin(angle) * radius];
  });
}

// A way through points of the track: where a car is after so many meters and which way it looks
function road(three: Three, points: Point[], closed = false) {
  const curve = new three.CatmullRomCurve3(
    points.map(([x, z]) => new three.Vector3(x - middle.x, 0, z - middle.z)),
    closed,
    "centripetal",
  );

  curve.arcLengthDivisions = 400;

  const length = curve.getLength();
  const at = new three.Vector3();
  const ahead = new three.Vector3();

  return {
    length,
    place(meters: number): Place {
      const part = closed ? (((meters / length) % 1) + 1) % 1 : clamp(meters / length);

      curve.getPointAt(part, at);
      curve.getTangentAt(part, ahead);

      return { x: at.x, z: at.z, turn: Math.atan2(ahead.x, ahead.z) };
    },
  };
}

type Road = ReturnType<typeof road>;

// How far a car leans in a turn, from the way it looks a little before and a little after
function leanOf(way: Road, meters: number) {
  const before = way.place(meters - 1.7).turn;
  const after = way.place(meters + 1.7).turn;

  return clamp(Math.atan2(Math.sin(after - before), Math.cos(after - before)) * 0.2, -0.12, 0.12);
}

// A lane around the whole track, so many meters outside of its middle
function lane(three: Three, out: number) {
  const radius = 5 + out;
  const quarter = Math.PI / 2;

  return road(
    three,
    [
      [10, -out],
      ...bend(5, 5, radius, -quarter, -2 * quarter),
      [-out, 10],
      ...bend(5, 15, radius, 2 * quarter, quarter),
      [15, 20 + out],
      ...bend(25, 15, radius, quarter, 0),
      [30 + out, 10],
      ...bend(25, 5, radius, 0, -quarter),
      [20, -out],
    ],
    true,
  );
}

function build(three: Three, merge: Merge, loaded: Models) {
  const look = new three.Scene();
  const shapes = new three.Scene();
  const claims = new three.Scene(); // Drawn over the level, a claim shows through what it went through
  const line = new three.LineBasicMaterial({ color: colors.line });
  const face = new three.MeshBasicMaterial({ color: colors.face, polygonOffset: true, polygonOffsetFactor: 1, polygonOffsetUnits: 1 });
  const hit = { line: line.clone(), face: face.clone() };
  const faces: ThreeModule.BufferGeometry[] = [];
  const edges: ThreeModule.BufferGeometry[] = [];

  look.add(new three.HemisphereLight(0xffffff, 0xb9b4d8, 2.1));
  claims.add(new three.HemisphereLight(0xffffff, 0xff8aa0, 2.6));

  const sun = new three.DirectionalLight(0xfff1dc, 2.3);

  sun.position.set(-17, 37, 19);
  sun.castShadow = true;
  sun.shadow.mapSize.set(2048, 2048);
  sun.shadow.normalBias = 0.1;
  sun.shadow.bias = -0.0004;
  Object.assign(sun.shadow.camera, { left: -25, right: 25, top: 25, bottom: -25, near: 1, far: 100 });
  look.add(sun);

  function piece(model: Object3D, x: number, z: number, turn = 0) {
    const copy = model.clone();

    copy.position.set(x * tile - middle.x, 0, z * tile - middle.z);
    copy.rotation.y = turn;
    copy.traverse((node) => {
      if (node instanceof three.Mesh) {
        node.castShadow = true;
        node.receiveShadow = true;
      }
    });
    look.add(copy);
  }

  // One still shape of the room, all of them become one mesh and one set of lines at the end. The rail that is hit keeps its own to turn red
  function shape(geometry: ThreeModule.BufferGeometry, x: number, y: number, z: number, turn = 0, angle = 20) {
    const place = new three.Matrix4().makeRotationY(turn).setPosition(x, y, z);
    const flat = (geometry.index ? geometry.toNonIndexed() : geometry).applyMatrix4(place);
    const drawn = new three.EdgesGeometry(flat, angle);

    flat.deleteAttribute("uv");
    flat.deleteAttribute("normal");

    return [flat, drawn] as const;
  }

  function still(...values: Parameters<typeof shape>) {
    const [flat, drawn] = shape(...values);

    faces.push(flat);
    edges.push(drawn);
  }

  // The ground of both: a slab with the track on it, and a plate with a grid
  const slab = new three.Mesh(new three.BoxGeometry(size.width, 1.5, size.depth), new three.MeshStandardMaterial({ color: colors.slab, roughness: 1 }));

  slab.position.y = -0.76;
  slab.receiveShadow = true;
  look.add(slab);
  still(new three.BoxGeometry(size.width, 0.6, size.depth), 0, -0.31, 0);

  const grid: number[] = [];

  for (let at = -16; at <= 16; at += 4) {
    grid.push(at, 0, -size.depth / 2, at, 0, size.depth / 2);
  }

  for (let at = -12; at <= 12; at += 4) {
    grid.push(-size.width / 2, 0, at, size.width / 2, 0, at);
  }

  const gridLines = new three.BufferGeometry();

  gridLines.setAttribute("position", new three.Float32BufferAttribute(grid, 3));
  shapes.add(new three.LineSegments(gridLines, new three.LineBasicMaterial({ color: new three.Color(colors.line).lerp(new three.Color(colors.face), 0.78) })));

  const quarter = Math.PI / 2;

  for (const [x, z, turn] of [
    [0, 0, quarter],
    [3, 0, 0],
    [3, 2, -quarter],
    [0, 2, 2 * quarter],
  ]) {
    piece(loaded.corner, x, z, turn);

    // The rails of a corner are two bent walls around the inner end of its tile
    for (const [inner, outer] of [
      [9.3, 10],
      [0.05, 0.7],
    ]) {
      const wall = new three.Shape();

      wall.absarc(0, 0, outer, 0, quarter, false);
      wall.absarc(0, 0, inner, quarter, 0, true);
      still(
        new three.ExtrudeGeometry(wall, { depth: 0.8, bevelEnabled: false, curveSegments: outer > 5 ? 9 : 3 }).rotateX(-quarter).translate(-5, 0, 5),
        x * tile - middle.x,
        0,
        z * tile - middle.z,
        turn,
        8,
      );
    }
  }

  for (const [x, z, turn] of [
    [1, 0, quarter],
    [2, 0, quarter],
    [1, 2, quarter],
    [2, 2, quarter],
    [0, 1, 0],
    [3, 1, 0],
  ]) {
    piece(x === 1 && z === 0 ? loaded.finish : loaded.straight, x, z, turn);

    for (const side of [-4.65, 4.65]) {
      const along = turn !== 0;
      const box = new three.BoxGeometry(along ? tile : 0.7, 0.8, along ? 0.7 : tile);
      const at = [x * tile - middle.x + (along ? 0 : side), 0.4, z * tile - middle.z + (along ? side : 0)] as const;

      // The inner rail of the front straight, in front of the pit, is the one the red car runs into
      if (x === 1 && z === 2 && side < 0) {
        const [flat, drawn] = shape(box, ...at);

        shapes.add(new three.Mesh(flat, hit.face), new three.LineSegments(drawn, hit.line));
      } else {
        still(box, ...at);
      }
    }
  }

  piece(loaded.pit, 1, 1);
  piece(loaded.forest, 2, 1);

  // The arch over the finish, the two tents and the trees
  still(new three.TorusGeometry(6.1, 0.8, 5, 10, Math.PI), tile - middle.x, 0, -middle.z, quarter, 5);
  still(new three.BoxGeometry(3.8, 2.7, 4), tile - middle.x - 2.4, 1.35, -2.2, 0.06);
  still(new three.BoxGeometry(3.8, 2.7, 4), tile - middle.x + 2.3, 1.35, 2.1, -0.12);

  for (const [x, z, height] of [
    [-3.4, -3.2, 3.6],
    [1.4, -2.8, 4],
    [3.6, -1.2, 3.4],
    [0.8, 1, 4.2],
    [-2.2, 1.4, 3.8],
    [3.2, 2.8, 3.2],
    [0.6, 3, 3.6],
    [-3.6, 3.6, 3],
  ]) {
    still(new three.ConeGeometry(0.9, height, 7), 2 * tile - middle.x + x, height / 2 + 0.4, z);
  }

  const allFaces = merge(faces);
  const allEdges = merge(edges);

  if (allFaces && allEdges) {
    shapes.add(new three.Mesh(allFaces, face), new three.LineSegments(allEdges, line));
  }

  // A car above with its wheels and its body, and below only the box that a room moves for it
  function car(model: Object3D) {
    const copy = model.clone();
    const wheels: Object3D[] = [];

    copy.scale.setScalar(carScale);
    copy.traverse((node) => {
      if (node instanceof three.Mesh) {
        node.castShadow = true;
      }

      if (node.name.startsWith("wheel")) {
        wheels.push(node);
      }
    });

    const body = copy.getObjectByName("body");

    return {
      copy,
      set(place: Place, meters: number, lean = 0, pitch = 0) {
        copy.position.set(place.x, 0, place.z);
        copy.rotation.y = place.turn;
        body?.rotation.set(pitch, 0, lean);

        for (const wheel of wheels) {
          wheel.rotation.x = meters / 0.6;
        }
      },
    };
  }

  function box(color: number, over: boolean) {
    const geometry = new three.BoxGeometry(2.4, 1.6, 4.4).translate(0, 0.9, 0);
    const group = new three.Group();

    group.add(
      new three.Mesh(geometry, new three.MeshBasicMaterial({ color, transparent: true, opacity: 0.3, depthTest: !over })),
      new three.LineSegments(new three.EdgesGeometry(geometry), new three.LineBasicMaterial({ color, depthTest: !over })),
    );
    group.renderOrder = over ? 2 : 1;
    shapes.add(group);

    return group;
  }

  const mine = { ...car(loaded.red), box: box(colors.mine, true) };
  const others = [loaded.yellow, loaded.purple].map((model) => ({ ...car(model), box: box(colors.others, false) }));

  look.add(mine.copy, ...others.map((other) => other.copy));

  // What the client claims: the car once more in red with two that fade behind it, its box and the way it says it went
  const ghosts = [0.8, 0.4, 0.2].map((opacity) => {
    const material = new three.MeshLambertMaterial({ color: colors.wrong, transparent: true });
    const ghost = car(loaded.red);

    ghost.copy.traverse((node) => {
      if (node instanceof three.Mesh) {
        node.material = material;
        node.castShadow = false;
      }
    });
    claims.add(ghost.copy);

    return { ...ghost, material, opacity };
  });
  const claim = box(colors.wrong, true);
  const swept = new three.Line(
    new three.BufferGeometry().setAttribute("position", new three.BufferAttribute(new Float32Array(6), 3)),
    new three.LineBasicMaterial({ color: colors.wrong, depthTest: false }),
  );

  swept.frustumCulled = false;
  shapes.add(swept);

  const calm = { line: new three.Color(colors.line), face: new three.Color(colors.face) };
  const alarm = { line: new three.Color(colors.wrong), face: new three.Color(colors.face).lerp(new three.Color(colors.wrong), 0.35) };

  return {
    look,
    shapes,
    claims,
    mine,
    others,
    blush(on: boolean) {
      hit.line.color.copy(on ? alarm.line : calm.line);
      hit.face.color.copy(on ? alarm.face : calm.face);
    },
    // The claim is part of the way from the car to where its client says it is, null hides it
    claimed(from: Place, to: Point, part: number | null, fade: number) {
      const shown = part !== null && part > 0.01;

      claim.visible = shown;
      swept.visible = shown;

      for (const [index, ghost] of ghosts.entries()) {
        ghost.copy.visible = shown;

        if (shown) {
          const at = part * (1 - index * 0.27);

          ghost.material.opacity = ghost.opacity * fade;
          ghost.set({ x: mix(from.x, to[0], at), z: mix(from.z, to[1], at), turn: from.turn }, 0);
        }
      }

      if (shown) {
        const x = mix(from.x, to[0], part);
        const z = mix(from.z, to[1], part);
        const ends = swept.geometry.attributes.position;

        claim.position.set(x, 0, z);
        claim.rotation.y = from.turn;
        ends.setXYZ(0, from.x, 0.2, from.z);
        ends.setXYZ(1, x, 0.2, z);
        ends.needsUpdate = true;
      }
    },
  };
}

function run(labels: Labels, words: { wall: string; back: string }, tell: (step: number) => void, three: Three, merge: Merge, loaded: Models) {
  const { scene: host, link, sees, checks: below, verdict } = labels;
  const still = window.matchMedia("(prefers-reduced-motion: reduce)").matches;
  const renderer = new three.WebGLRenderer({ antialias: true, alpha: true });

  renderer.setPixelRatio(Math.min(window.devicePixelRatio, 1.75));
  renderer.shadowMap.enabled = true;
  renderer.shadowMap.type = three.PCFShadowMap;
  renderer.toneMapping = three.NeutralToneMapping;
  renderer.toneMappingExposure = 0.92;
  renderer.autoClear = false;
  host.prepend(renderer.domElement);

  const world = build(three, merge, loaded);
  const quarter = Math.PI / 2;

  // One lap of the red car in three parts: up to the rail, back onto its lane, and home the honest way
  const swing: Point[] = [
    [6.4, 19],
    [9.2, 18.75],
    [11.4, 17.85],
  ];
  const start = road(three, [[29, 7], ...bend(25, 5, 4, 0, -quarter), [15, 1], ...bend(5, 5, 4, -quarter, -2 * quarter), [1, 10], ...bend(5, 15, 4, 2 * quarter, quarter), ...swing]);
  const reverse = road(three, swing);
  const home = road(three, [[6.4, 19], [15, 19], ...bend(25, 15, 4, quarter, 0), [29, 7]]);
  const target: Point = [16.5 - middle.x, 1 - middle.z]; // The other side of the lap, where its client claims to be
  const outside = [lane(three, 2.3), lane(three, 2)];

  // It brakes on the last meters and needs a moment to get going again
  const brake = 1.6;
  const hitAt = (start.length + brake) / cruise;
  const backAt = hitAt + claimTime;
  const waitAt = backAt + backTime;
  const reverseAt = waitAt + waitTime;
  const reverseTime = reverse.length / 6;
  const homeAt = reverseAt + reverseTime;
  const launch = 5;
  const round = homeAt + (home.length + launch) / cruise;

  const camera = new three.OrthographicCamera();

  camera.position.set(0.5, 1.05, 1).normalize().multiplyScalar(160);
  camera.near = 1;
  camera.far = 480;
  camera.lookAt(0, 0, 0);
  camera.updateMatrixWorld();

  // How much room one layer takes as this camera sees it
  const point = new three.Vector3();
  const seen = { left: Infinity, right: -Infinity, bottom: Infinity, top: -Infinity, ground: 0 };
  const ground = [Infinity, -Infinity];

  for (const x of [-size.width / 2, size.width / 2]) {
    for (const z of [-size.depth / 2, size.depth / 2]) {
      for (const y of [0, z < 0 ? size.height : size.height / 2]) {
        point.set(x, y, z).applyMatrix4(camera.matrixWorldInverse);
        seen.left = Math.min(seen.left, point.x);
        seen.right = Math.max(seen.right, point.x);
        seen.bottom = Math.min(seen.bottom, point.y);
        seen.top = Math.max(seen.top, point.y);

        if (y === 0) {
          ground[0] = Math.min(ground[0], point.y);
          ground[1] = Math.max(ground[1], point.y);
        }
      }
    }
  }

  const gap = (ground[1] - ground[0]) * 0.8;
  let width = 0;
  let height = 0;
  let step = -1;

  function resize() {
    width = host.clientWidth;
    height = host.clientHeight;
    renderer.setSize(width, height, false);
  }

  // The camera looks half the gap higher or lower, so one scene is drawn above the other
  function aim(offset: number) {
    const unit = Math.max((seen.right - seen.left) / (width * 0.94), (seen.top - seen.bottom + gap) / (height * 0.93));
    const x = (seen.left + seen.right) / 2;
    const y = (seen.bottom + seen.top) / 2 + offset;

    camera.left = x - (width * unit) / 2;
    camera.right = x + (width * unit) / 2;
    camera.top = y + (height * unit) / 2;
    camera.bottom = y - (height * unit) / 2;
    camera.updateProjectionMatrix();
  }

  function onScreen(x: number, y: number, z: number): Frame {
    point.set(x, y, z).project(camera);

    return { x: ((point.x + 1) / 2) * width, y: ((1 - point.y) / 2) * height };
  }

  // Where the red car is, what its client claims, and how far the two layers are apart, all of it from the second of the round
  function draw(total: number) {
    const time = total % round;
    const laps = Math.floor(total / round);
    let place: Place;
    let meters: number;
    let lean = 0;
    let pitch = 0;
    let part: number | null = null;
    let fade = 1;

    if (time < hitAt) {
      const left = hitAt - time;
      const slow = (2 * brake) / cruise;

      meters = left > slow ? time * cruise : start.length - (cruise * left * left) / (2 * slow);
      place = start.place(meters);
      lean = meters > 2 && meters < start.length - 3 ? leanOf(start, meters) : 0;
    } else if (time < reverseAt) {
      const since = time - hitAt;

      meters = start.length;
      place = start.place(meters);
      pitch = 0.05 * Math.exp(-since * 6) * Math.cos(since * 22);

      if (time < backAt) {
        part = ease((since / claimTime) * 1.5);
      } else if (time < waitAt) {
        fade = 1 - (time - backAt) / backTime;
        part = 1 - ease(1 - fade) * 0.6;
      }
    } else if (time < homeAt) {
      const behind = reverse.length * ease((time - reverseAt) / reverseTime);

      meters = start.length - behind;
      place = reverse.place(reverse.length - behind);
    } else {
      const since = time - homeAt;
      const slow = (2 * launch) / cruise;
      const driven = since < slow ? (cruise * since * since) / (2 * slow) : since * cruise - launch;

      meters = start.length - reverse.length + driven;
      place = home.place(driven);
      lean = driven > 2 && driven < home.length - 2 ? leanOf(home, driven) : 0;
    }

    const refused = time >= hitAt && time < reverseAt;
    const apart = ease((time - lifts) / liftTime) * (1 - ease((time - (round - joinTime)) / joinTime));

    world.mine.set(place, laps * (start.length - reverse.length + home.length) + meters, lean, pitch);
    world.mine.box.position.set(place.x, 0, place.z);
    world.mine.box.rotation.y = place.turn;
    world.claimed(place, target, part, fade);
    world.blush(refused);

    // The two others drive on in the lane outside, whatever happens in the one of the red car
    for (const [index, other] of world.others.entries()) {
      const way = outside[index];
      const driven = 74 + index * 13 + total * cruise * 0.94;
      const at = way.place(driven);

      other.set(at, driven, leanOf(way, driven));
      other.box.position.set(at.x, 0, at.z);
      other.box.rotation.y = at.turn;
    }

    renderer.clear();

    // As one piece there is nothing to see below
    aim((gap / 2) * apart);

    const low = onScreen(place.x, 1.2, place.z);
    const lowCorner = onScreen(-size.width / 2, 0, size.depth / 2);

    if (apart > 0.002) {
      renderer.render(world.shapes, camera);
      renderer.clearDepth();
    }

    aim((-gap / 2) * apart);

    const high = onScreen(place.x, 0, place.z);
    const head = onScreen(place.x, 3.6, place.z);
    const highCorner = onScreen(-size.width / 2, 0, size.depth / 2);

    renderer.render(world.look, camera);

    if (part !== null) {
      renderer.clearDepth();
      renderer.render(world.claims, camera);
    }

    link.setAttribute("x1", high.x.toFixed(1));
    link.setAttribute("y1", (high.y + 5).toFixed(1));
    link.setAttribute("x2", low.x.toFixed(1));
    link.setAttribute("y2", low.y.toFixed(1));
    link.setAttribute("opacity", apart.toFixed(2));

    for (const [label, corner] of [
      [sees, highCorner],
      [below, lowCorner],
    ] as const) {
      const x = clamp(corner.x + width * 0.02, 12, width);
      const y = Math.min(height - 34, corner.y + height * 0.085);

      label.style.transform = `translate(${x.toFixed(1)}px, ${y.toFixed(1)}px)`;
      label.style.opacity = apart.toFixed(2);
    }

    if (refused) {
      const word = part !== null && time < backAt ? words.wall : words.back;

      if (verdict.textContent !== word) {
        verdict.textContent = word;
      }

      verdict.dataset.back = String(time >= backAt);
      verdict.style.transform = `translate(${clamp(head.x, 80, width - 80).toFixed(1)}px, ${Math.max(36, head.y - 6).toFixed(1)}px) translate(-50%, -100%)`;
    }

    verdict.dataset.on = String(refused);

    const now = time < lifts || time > round - joinTime * 0.4 ? 0 : time < checks ? 1 : 2;

    if (now !== step) {
      step = now;
      tell(now);
    }
  }

  let frame = 0;
  let clock = 0;
  let last = 0;
  let visible = true;

  // Time only passes while somebody can see it, the round goes on where it was
  function loop(stamp: number) {
    frame = requestAnimationFrame(loop);

    if (visible) {
      clock += clamp((stamp - last) / 1000, 0, 0.1);
      draw(clock);
    }

    last = stamp;
  }

  // Without motion it is one picture: both layers apart and the claim that is refused
  const picture = hitAt + claimTime * 0.6;
  const sizes = new ResizeObserver(() => {
    resize();
    draw(still ? picture : clock);
  });
  const eyes = new IntersectionObserver(([entry]) => (visible = entry?.isIntersecting ?? true));

  resize();
  sizes.observe(host);

  if (!still) {
    eyes.observe(host);
    frame = requestAnimationFrame(loop);
  }

  return () => {
    cancelAnimationFrame(frame);
    sizes.disconnect();
    eyes.disconnect();

    for (const scene of [world.look, world.shapes, world.claims]) {
      scene.traverse((node) => {
        if (node instanceof three.Mesh || node instanceof three.LineSegments || node instanceof three.Line) {
          node.geometry.dispose();
          (Array.isArray(node.material) ? node.material : [node.material]).forEach((material: ThreeModule.Material) => material.dispose());
        }
      });
    }

    renderer.dispose();
    renderer.domElement.remove();
  };
}
