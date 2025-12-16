"use client";

import { useEffect, useRef } from "react";

import type { b2BodyId, b2BodyType, Box2DModule } from "box2d3-wasm/compat";

import styles from "./physics-scenes.module.css";

const step = 1 / 60;
const meter = 8; // Pixels of the map in one meter of the world

// Future City 27 by knekko, CC0: a night street from above, its cars and its people
const files = {
  city: "/landing/physics/city.png",
  cars: "/landing/physics/cars.png",
  people: "/landing/physics/people.png",
} as const;

type Pictures = Record<keyof typeof files, HTMLImageElement>;

// Where things are on the map, in its pixels
const road = { center: 202, down: 193, up: 211, left: 183, right: 222 };
const crossings = [121, 186];
const focus = 150; // The height of the map the card looks at
const carFrames = [
  [0, 9],
  [11, 9],
  [22, 7],
  [31, 7],
  [40, 7],
  [49, 7],
  [58, 7],
  [67, 7],
];
const peopleColumns = [0, 6, 13, 18, 23, 28];
const lamps = [
  [170, 84],
  [170, 107],
  [234, 107],
  [170, 172],
  [234, 172],
  [106, 238],
  [234, 236],
];
const neon = [
  [106, 72, "255 92 170"],
  [287, 103, "255 92 170"],
  [238, 226, "255 92 170"],
  [94, 188, "80 240 255"],
  [146, 115, "170 110 255"],
] as const;
const boxSpots = [
  [road.down, 96],
  [road.up, 150],
  [road.down + 4, 214],
];

function load(source: string) {
  return new Promise<HTMLImageElement>((resolve, reject) => {
    const image = new Image();

    image.onload = () => resolve(image);
    image.onerror = reject;
    image.src = source;
  });
}

// A rainy night on a street of the city: cars keep their lanes and wait for people, boxes that fell on the road get pushed aside
function run(canvas: HTMLCanvasElement, box2d: Box2DModule, pictures: Pictures) {
  const context = canvas.getContext("2d");

  if (!context) {
    return () => {};
  }

  const { b2Vec2, b2BodyType: types } = box2d;
  const worldDef = box2d.b2DefaultWorldDef();
  const none = new b2Vec2(0, 0);

  // Seen from above, nothing falls
  worldDef.gravity = none;

  const world = box2d.b2CreateWorld(worldDef);

  worldDef.delete();

  const body = (type: b2BodyType, x: number, y: number, halfWidth: number, halfHeight: number, options: { round?: boolean; damping?: number; locked?: boolean } = {}) => {
    const definition = box2d.b2DefaultBodyDef();
    const where = new b2Vec2(x / meter, y / meter);

    definition.type = type;
    definition.position = where;
    definition.linearDamping = options.damping ?? 0;
    definition.angularDamping = options.damping ?? 0;
    definition.motionLocks.angularZ = options.locked ?? false;
    where.delete();

    const id = box2d.b2CreateBody(world, definition);
    const shape = box2d.b2DefaultShapeDef();

    definition.delete();
    shape.material.friction = 0.4;

    if (options.round) {
      const circle = new box2d.b2Circle();

      circle.radius = halfWidth / meter;
      box2d.b2CreateCircleShape(id, shape, circle);
      circle.delete();
    } else {
      const polygon = box2d.b2MakeRoundedBox(halfWidth / meter, halfHeight / meter, 0.05);

      box2d.b2CreatePolygonShape(id, shape, polygon);
      polygon.delete();
    }

    shape.delete();

    return id;
  };

  const where = (id: b2BodyId) => {
    const position = box2d.b2Body_GetPosition(id);
    const answer = { x: position.x * meter, y: position.y * meter };

    position.delete();

    return answer;
  };

  const push = (id: b2BodyId, x: number, y: number) => {
    const velocity = new b2Vec2(x / meter, y / meter);

    box2d.b2Body_SetLinearVelocity(id, velocity);
    velocity.delete();
  };

  type Car = { id: b2BodyId; lane: 1 | -1; speed: number; cruise: number; frame: number };
  type Walker = { id: b2BodyId; direction: 1 | -1; person: number; walked: number };
  type Crate = { id: b2BodyId; shown: number };
  type Ripple = { x: number; y: number; age: number };

  let cars: Car[] = [];
  let walkers: Walker[] = [];
  let crates: Crate[] = [];
  let ripples: Ripple[] = [];
  let time = 0;
  let nextCar = 0;
  let nextWalker = 2;
  let nextCrates = 30;
  let made = 0;
  let view = { top: 60, bottom: 240 };

  // The boxes slide and turn on the wet road until it stops them
  const placeCrates = () => {
    crates.forEach((crate) => box2d.b2DestroyBody(crate.id));
    crates = boxSpots.map(([x, y]) => ({ id: body(types.b2_dynamicBody, x, y, 3.5, 3.5, { damping: 2.2 }), shown: 0 }));
  };

  placeCrates();

  const addCar = () => {
    const lane: 1 | -1 = made % 3 === 1 ? -1 : 1;
    const cruise = 26 + ((made * 7) % 5) * 4;
    const id = body(types.b2_dynamicBody, lane === 1 ? road.down : road.up, lane === 1 ? view.top - 16 : view.bottom + 16, 4, 7, { locked: true });

    cars.push({ id, lane, speed: cruise, cruise, frame: made % carFrames.length });
    made++;
  };

  const addWalker = () => {
    const direction: 1 | -1 = made % 2 === 0 ? 1 : -1;
    const y = crossings[made % crossings.length] + (made % 3) - 1;
    const id = body(types.b2_kinematicBody, direction === 1 ? road.left - 8 : road.right + 8, y, 2.5, 2.5, { round: true });

    walkers.push({ id, direction, person: made % peopleColumns.length, walked: 0 });
    made++;
  };

  const advance = () => {
    time += step;

    if (time >= nextCar) {
      nextCar = time + 1.4 + ((made * 13) % 10) / 6;
      addCar();
    }

    if (time >= nextWalker) {
      nextWalker = time + 5 + ((made * 7) % 4);
      addWalker();
    }

    // Every half minute the boxes are back where they fell
    if (time >= nextCrates) {
      nextCrates = time + 30;
      placeCrates();
    }

    for (const walker of walkers) {
      push(walker.id, walker.direction * 9, 0);
      walker.walked += step;
    }

    walkers = walkers.filter((walker) => {
      const { x } = where(walker.id);
      const gone = walker.direction === 1 ? x > road.right + 10 : x < road.left - 10;

      if (gone) {
        box2d.b2DestroyBody(walker.id);
      }

      return !gone;
    });

    const people = walkers.map((walker) => where(walker.id));
    const spots = cars.map((car) => where(car.id));

    cars.forEach((car, index) => {
      const { x, y } = spots[index];
      const ahead = (otherY: number) => (otherY - y) * car.lane;

      // It slows for the car ahead and for anyone on the crossing in front of it
      const blocked =
        cars.some((other, otherIndex) => other.lane === car.lane && otherIndex !== index && ahead(spots[otherIndex].y) > 0 && ahead(spots[otherIndex].y) < 26) ||
        people.some((person) => Math.abs(person.x - x) < 11 && ahead(person.y) > 4 && ahead(person.y) < 30);

      car.speed += ((blocked ? 0 : car.cruise) - car.speed) * Math.min(1, step * 2.4);
      push(car.id, ((car.lane === 1 ? road.down : road.up) - x) * 3, car.lane * car.speed);
    });

    cars = cars.filter((car, index) => {
      const gone = car.lane === 1 ? spots[index].y > view.bottom + 24 : spots[index].y < view.top - 24;

      if (gone) {
        box2d.b2DestroyBody(car.id);
      }

      return !gone;
    });

    for (const crate of crates) {
      crate.shown = Math.min(1, crate.shown + step * 1.5);
    }

    box2d.b2World_Step(world, step, 4);

    for (let drop = 0; drop < 3; drop++) {
      ripples.push({ x: Math.random() * 320, y: view.top - 10 + Math.random() * (view.bottom - view.top + 20), age: 0 });
    }

    ripples = ripples.filter((ripple) => (ripple.age += step) < 0.7);
  };

  const glow = (x: number, y: number, radius: number, color: string, alpha: number) => {
    const light = context.createRadialGradient(x, y, 0, x, y, radius);

    light.addColorStop(0, `rgb(${color} / ${Math.round(alpha * 100)}%)`);
    light.addColorStop(1, `rgb(${color} / 0%)`);
    context.fillStyle = light;
    context.fillRect(x - radius, y - radius, radius * 2, radius * 2);
  };

  const draw = () => {
    const width = canvas.clientWidth;
    const height = canvas.clientHeight;
    const mapWidth = pictures.city.naturalWidth;
    const pixel = Math.max(2, Math.round(height / focus), Math.ceil(width / mapWidth));

    // The road stays in the middle as far as the map lets it, the map always fills the card
    const left = Math.round(Math.min(0, Math.max(width - mapWidth * pixel, width / 2 - road.center * pixel)));
    const top = Math.round(height / 2 - 150 * pixel);
    const at = (x: number, y: number) => [left + x * pixel, top + y * pixel] as const;
    const breath = 0.75 + Math.sin(time * 0.8) * 0.15;

    view = { top: -top / pixel, bottom: (height - top) / pixel };
    context.imageSmoothingEnabled = false;
    context.fillStyle = "#0d1a20";
    context.fillRect(0, 0, width, height);
    context.drawImage(pictures.city, left, top, pictures.city.naturalWidth * pixel, pictures.city.naturalHeight * pixel);

    // The rain: rings where drops land
    context.lineWidth = 1;

    for (const ripple of ripples) {
      const [x, y] = at(ripple.x, ripple.y);
      const grow = ripple.age / 0.7;

      context.strokeStyle = `rgb(170 210 255 / ${Math.round((1 - grow) * 35)}%)`;
      context.beginPath();
      context.ellipse(x, y, (0.5 + grow * 3) * pixel, (0.35 + grow * 2) * pixel, 0, 0, Math.PI * 2);
      context.stroke();
    }

    for (const crate of crates) {
      const { x, y } = where(crate.id);
      const rotation = box2d.b2Body_GetRotation(crate.id);
      const [screenX, screenY] = at(x, y);
      const side = 7 * pixel;

      context.save();
      context.globalAlpha = crate.shown;
      context.translate(screenX, screenY);
      context.rotate(Math.atan2(rotation.s, rotation.c));
      context.fillStyle = "#a8743f";
      context.fillRect(-side / 2, -side / 2, side, side);
      context.fillStyle = "#c99a5d";
      context.fillRect(-side / 2, -side / 2, side, pixel);
      context.fillStyle = "#e8d7a8";
      context.fillRect(-pixel / 2, -side / 2, pixel, side);
      context.restore();
      rotation.delete();
    }

    for (const walker of walkers) {
      const { x, y } = where(walker.id);
      const [screenX, screenY] = at(x, y);

      context.drawImage(pictures.people, peopleColumns[walker.person], (Math.floor(walker.walked * 6) % 3) * 10, 5, 8, Math.round(screenX - 2.5 * pixel), Math.round(screenY - 4 * pixel), 5 * pixel, 8 * pixel);
    }

    // Light adds up: headlights on the wet road, the lamps and the signs breathe slowly
    context.globalCompositeOperation = "lighter";

    for (const car of cars) {
      const { x, y } = where(car.id);
      const [screenX, screenY] = at(x, y + car.lane * 13);

      glow(screenX, screenY, 16 * pixel, "255 230 160", 0.28);
    }

    for (const [x, y] of lamps) {
      glow(...at(x, y), 22 * pixel, "255 210 120", breath * 0.26);
    }

    for (const [x, y, color] of neon) {
      glow(...at(x, y), 18 * pixel, color, (1.1 - breath) * 0.7);
    }

    context.globalCompositeOperation = "source-over";

    for (const car of cars) {
      const { x, y } = where(car.id);
      const [screenX, screenY] = at(x, y);
      const [frameX, frameWidth] = carFrames[car.frame];

      context.save();
      context.translate(Math.round(screenX), Math.round(screenY));

      // The pictures face up, the cars going down are turned around
      if (car.lane === 1) {
        context.rotate(Math.PI);
      }

      context.drawImage(pictures.cars, frameX, 0, frameWidth, 14, (-frameWidth * pixel) / 2, -7 * pixel, frameWidth * pixel, 14 * pixel);
      context.restore();
    }

    // A haze of rain over everything, darker at the top and the bottom
    const haze = context.createLinearGradient(0, 0, 0, height);

    haze.addColorStop(0, "rgb(8 16 30 / 45%)");
    haze.addColorStop(0.5, "rgb(8 16 30 / 0%)");
    haze.addColorStop(1, "rgb(8 16 30 / 45%)");
    context.fillStyle = haze;
    context.fillRect(0, 0, width, height);
    context.strokeStyle = "rgb(190 215 255 / 10%)";

    for (let streak = 0; streak < 40; streak++) {
      const x = ((streak * 97 + time * 260) % (width + 60)) - 30;
      const y = ((streak * 53 + time * 520) % (height + 60)) - 30;

      context.beginPath();
      context.moveTo(x, y);
      context.lineTo(x - 4, y + 14);
      context.stroke();
    }
  };

  const size = () => {
    const ratio = Math.min(window.devicePixelRatio || 1, 2);

    canvas.width = canvas.clientWidth * ratio;
    canvas.height = canvas.clientHeight * ratio;
    context.setTransform(ratio, 0, 0, ratio, 0, 0);
    draw();
  };

  const calm = window.matchMedia("(prefers-reduced-motion: reduce)").matches;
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

  size();

  if (calm) {
    for (let index = 0; index < 420; index++) {
      advance();
    }

    draw();
  }

  const resize = new ResizeObserver(size);
  const watch = new IntersectionObserver(([entry]) => {
    visible = entry?.isIntersecting ?? true;
    cancelAnimationFrame(frame);

    if (visible && !calm) {
      last = performance.now();
      frame = requestAnimationFrame(render);
    }
  });

  resize.observe(canvas);
  watch.observe(canvas);

  return () => {
    cancelAnimationFrame(frame);
    resize.disconnect();
    watch.disconnect();
    none.delete();
    box2d.b2DestroyWorld(world);
  };
}

// Box2D v3 built for the browser, it loads with the pictures when the card comes near the screen
export function Physics2d({ label }: { label: string }) {
  const canvas = useRef<HTMLCanvasElement>(null);

  useEffect(() => {
    const node = canvas.current;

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
        void Promise.all([import("box2d3-wasm/compat").then((loaded) => loaded.default()), Promise.all(Object.values(files).map(load))])
          .then(([box2d, [city, cars, people]]) => {
            if (!gone) {
              stop = run(node, box2d, { city, cars, people });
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

  return <canvas ref={canvas} className={`${styles.scene} ${styles.night}`} role="img" aria-label={label} />;
}
