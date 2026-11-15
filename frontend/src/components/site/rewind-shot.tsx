"use client";

import { useEffect, useRef } from "react";

import styles from "./rewind-shot.module.css";

type Labels = { saw: string; now: string };

// Pixel art of Warped City by ansimuz, public domain: a shooter on the left, a rival in red runs at it
const files = {
  run: "/landing/rewind/rival-run.png",
  shoot: "/landing/rewind/shoot.png",
  sky: "/landing/rewind/skyline-a.png",
  far: "/landing/rewind/buildings-bg.png",
  near: "/landing/rewind/near-buildings-bg.png",
} as const;

type Pictures = Record<keyof typeof files, HTMLImageElement> & { ghost: HTMLCanvasElement };

const frameWidth = 71;
const frameHeight = 67;
const frames = 8;
const brand = "#9b8cff";
const hitColor = "#ff4d6d";
const warm = "#ffd27a";
const loop = 6.4; // Seconds of one round of the replay
const slow = 0.25; // A killcam plays in slow motion, so a tenth of a second is something to see
const history = 1; // The room keeps this many seconds
const trail = 0.25; // Seconds of the past drawn behind the runner
const ping = 0.068;
const delay = 0.05;
const rewind = ping + delay;

// The rival runs from the right at the shooter and stops short of it, a little faster than a player could aim
function runnerX(time: number, width: number, pixel: number) {
  const run = Math.min(Math.max(time / (2.6 * slow), 0), 1);
  const eased = run < 0.5 ? 2 * run * run : 1 - (-2 * run + 2) ** 2 / 2;
  const start = width * 0.88;
  const end = Math.max(width * 0.4, 8 + frameWidth * pixel * 1.6);

  return start - (start - end) * eased;
}

// The moments of a round: it runs, the shot leaves, the room freezes and rewinds, the hit shows, the round goes on
function phases(time: number) {
  const shotAt = 1.9;

  return {
    shotAt,
    frozen: time >= shotAt && time < shotAt + 2.6,
    rewound: Math.min(Math.max((time - shotAt - 0.35) / 0.9, 0), 1),
    ray: time >= shotAt + 1.35 && time < shotAt + 2.6,
    hit: time >= shotAt + 1.55 && time < shotAt + 2.6,
  };
}

function roundRect(context: CanvasRenderingContext2D, x: number, y: number, width: number, height: number, radius: number) {
  context.beginPath();
  context.roundRect(x, y, width, height, radius);
}

// One frame of the run, turned to face the shooter on the left
function drawRunner(context: CanvasRenderingContext2D, picture: CanvasImageSource, x: number, ground: number, pixel: number, frame: number, alpha: number) {
  context.save();
  context.globalAlpha = alpha;
  context.translate(Math.round(x), Math.round(ground));
  context.scale(-1, 1);
  context.drawImage(picture, frame * frameWidth, 0, frameWidth, frameHeight, (-frameWidth * pixel) / 2, -frameHeight * pixel, frameWidth * pixel, frameHeight * pixel);
  context.restore();
}

// The parts of a frame in its own pixels, turned like the runner: the head and the body the room checks a shot against
function partsOf(x: number, ground: number, pixel: number) {
  const left = x - (frameWidth * pixel) / 2;
  const top = ground - frameHeight * pixel;

  return {
    head: { x: left + (frameWidth - 44) * pixel, y: top + 22 * pixel, radius: 8 * pixel },
    body: { x: left + 25 * pixel, y: top + 28 * pixel, width: 20 * pixel, height: 26 * pixel },
  };
}

function drawHitboxes(context: CanvasRenderingContext2D, x: number, ground: number, pixel: number, color: string, dashed: boolean) {
  const { head, body } = partsOf(x, ground, pixel);

  context.save();
  context.strokeStyle = color;
  context.lineWidth = 2;
  context.setLineDash(dashed ? [5, 4] : []);
  context.beginPath();
  context.arc(head.x, head.y, head.radius, 0, Math.PI * 2);
  context.stroke();
  roundRect(context, body.x, body.y, body.width, body.height, body.width / 2);
  context.stroke();
  context.restore();
}

function label(context: CanvasRenderingContext2D, text: string, x: number, y: number, background: string, color: string) {
  context.save();
  context.font = "700 12px system-ui, sans-serif";

  const width = context.measureText(text).width + 18;

  roundRect(context, x - width / 2, y - 12, width, 24, 12);
  context.fillStyle = background;
  context.fill();
  context.fillStyle = color;
  context.textAlign = "center";
  context.textBaseline = "middle";
  context.fillText(text, x, y + 0.5);
  context.restore();
}

// A layer of the city repeated along the bottom, it slides by its own speed
function drawLayer(context: CanvasRenderingContext2D, picture: HTMLImageElement, width: number, bottom: number, scale: number, offset: number) {
  const tileWidth = picture.naturalWidth * scale;
  const tileHeight = picture.naturalHeight * scale;
  const start = -(((offset % tileWidth) + tileWidth) % tileWidth);

  for (let x = start; x < width; x += tileWidth) {
    context.drawImage(picture, Math.round(x), Math.round(bottom - tileHeight), Math.ceil(tileWidth), Math.ceil(tileHeight));
  }
}

function draw(context: CanvasRenderingContext2D, width: number, height: number, time: number, labels: Labels, pictures: Pictures | null) {
  const phase = phases(time);
  const pixel = Math.max(2, Math.floor(height / 110));
  const ground = height - 76;
  // While the room is frozen the clock of the game stands at the shot, it runs at a quarter of the real one
  const now = (phase.frozen ? phase.shotAt : time > phase.shotAt ? time - 2.6 : time) * slow;
  const seen = now - rewind;
  const lookingAt = now - rewind * phase.rewound;
  const frameAt = (at: number) => ((Math.floor(at * 48) % frames) + frames) % frames;

  context.imageSmoothingEnabled = false;
  context.fillStyle = "#1b1534";
  context.fillRect(0, 0, width, height);

  if (pictures) {
    const skyScale = height / pictures.sky.naturalHeight;

    drawLayer(context, pictures.sky, width, height, skyScale, now * 20);
    drawLayer(context, pictures.far, width, ground + 6, pixel, now * 60);
    drawLayer(context, pictures.near, width, ground + 6, pixel, now * 160);
  }

  // The street, the colors go cold while the room looks back
  if (phase.frozen) {
    context.fillStyle = "rgba(30, 20, 70, 0.45)";
    context.fillRect(0, 0, width, height);
  }

  context.fillStyle = "#120d26";
  context.fillRect(0, ground, width, height - ground);
  context.fillStyle = "#ff4fd8";
  context.fillRect(0, ground, width, 2);

  const nowX = runnerX(now, width, pixel);
  const seenX = runnerX(seen, width, pixel);
  const backX = runnerX(lookingAt, width, pixel);

  if (pictures) {
    // The frames the room keeps, one for every fourth of its 128 ticks, older ones fade
    for (let frame = 8; frame >= 1; frame--) {
      const at = now - (frame * trail) / 8;

      if (at >= 0) {
        drawRunner(context, pictures.ghost, runnerX(at, width, pixel), ground, pixel, frameAt(at), 0.08 + (1 - frame / 8) * 0.3);
      }
    }

    drawRunner(context, pictures.run, nowX, ground, pixel, frameAt(now), 1);

    // The shooter stands at the left, aiming at the rival
    context.drawImage(pictures.shoot, 8, ground - frameHeight * pixel, frameWidth * pixel, frameHeight * pixel);
  }

  const muzzle = { x: 8 + 56 * pixel, y: ground - (frameHeight - 24) * pixel };
  const { head } = partsOf(seenX, ground, pixel);

  if (phase.frozen) {
    drawHitboxes(context, nowX, ground, pixel, "rgba(255, 255, 255, 0.4)", true);
    drawHitboxes(context, backX, ground, pixel, phase.hit ? hitColor : brand, phase.rewound < 1);
    label(context, labels.saw, partsOf(backX, ground, pixel).head.x, head.y - head.radius - 18, brand, "#fff");
    label(context, labels.now, nowX, ground + 20, "rgba(255, 255, 255, 0.92)", "#17151f");
  }

  if (time >= phase.shotAt && time < phase.shotAt + 0.18) {
    context.fillStyle = warm;
    context.beginPath();
    context.arc(muzzle.x, muzzle.y, 4 * pixel, 0, Math.PI * 2);
    context.fill();
  }

  if (phase.ray) {
    const grow = Math.min((time - phase.shotAt - 1.35) / 0.2, 1);

    context.save();
    context.strokeStyle = warm;
    context.lineWidth = 3;
    context.shadowColor = warm;
    context.shadowBlur = 12;
    context.beginPath();
    context.moveTo(muzzle.x, muzzle.y);
    context.lineTo(muzzle.x + (head.x - muzzle.x) * grow, muzzle.y + (head.y - muzzle.y) * grow);
    context.stroke();
    context.restore();
  }

  if (phase.hit) {
    const pop = Math.min((time - phase.shotAt - 1.55) / 0.15, 1);

    context.save();
    context.strokeStyle = "#fff";
    context.lineWidth = 3;

    for (const [dx, dy] of [
      [-1, -1],
      [1, -1],
      [-1, 1],
      [1, 1],
    ] as const) {
      context.beginPath();
      context.moveTo(head.x + dx * 8, head.y + dy * 8);
      context.lineTo(head.x + dx * (8 + 9 * pop), head.y + dy * (8 + 9 * pop));
      context.stroke();
    }

    context.restore();
    label(context, "HEADSHOT", head.x + 62, head.y + 2, hitColor, "#fff");
  }

  // The timeline of the replay: the last second in ticks, the head runs back by the ping and the delay
  const barY = height - 22;
  const barLeft = 16;
  const barRight = width - 16;

  roundRect(context, barLeft - 6, barY - 13, barRight - barLeft + 12, 26, 13);
  context.fillStyle = "rgba(10, 8, 24, 0.85)";
  context.fill();

  const span = barRight - barLeft - 24;

  for (let tick = 0; tick <= 128; tick += 4) {
    const x = barLeft + 12 + (span * tick) / 128;

    context.fillStyle = tick % 32 === 0 ? "rgba(255,255,255,0.7)" : "rgba(255,255,255,0.25)";
    context.fillRect(x, barY - (tick % 32 === 0 ? 6 : 3), 1.5, tick % 32 === 0 ? 12 : 6);
  }

  const headX = barLeft + 12 + span * (1 - (rewind * phase.rewound) / history);

  if (phase.frozen) {
    context.fillStyle = "rgba(155, 140, 255, 0.4)";
    context.fillRect(headX, barY - 6, barLeft + 12 + span - headX, 12);
  }

  context.fillStyle = phase.frozen ? brand : "#fff";
  roundRect(context, headX - 3, barY - 10, 6, 20, 3);
  context.fill();

  if (phase.frozen && phase.rewound > 0) {
    const text = `−${Math.round(rewind * phase.rewound * 1000)} ms  ·  ping ${Math.round(ping * 1000)} + ${Math.round(delay * 1000)}`;

    label(context, text, Math.min(Math.max(headX - 60, barLeft + 90), barRight - 90), 22, "rgba(255,255,255,0.92)", "#17151f");
  }

  // The badge of a replay
  label(context, phase.frozen ? "❚❚" : "×0.25", width - 36, 22, "rgba(255,255,255,0.16)", "#fff");
}

function load(source: string) {
  return new Promise<HTMLImageElement>((resolve, reject) => {
    const image = new Image();

    image.onload = () => resolve(image);
    image.onerror = reject;
    image.src = source;
  });
}

// A killcam of a shooter: the room freezes at the shot, rewinds by the ping and checks the hit boxes of that moment
export function RewindShot({ saw, now }: Labels) {
  const canvas = useRef<HTMLCanvasElement>(null);

  useEffect(() => {
    const element = canvas.current;
    const context = element?.getContext("2d");

    if (!element || !context) {
      return;
    }

    const still = window.matchMedia("(prefers-reduced-motion: reduce)").matches;
    let frame = 0;
    let visible = true;
    let pictures: Pictures | null = null;
    let gone = false;
    const started = performance.now();

    const size = () => {
      const ratio = Math.min(window.devicePixelRatio || 1, 2);

      element.width = element.clientWidth * ratio;
      element.height = element.clientHeight * ratio;
      context.setTransform(ratio, 0, 0, ratio, 0, 0);
    };

    const render = (at: number) => {
      const time = still ? 3.6 : ((at - started) / 1000) % loop;

      draw(context, element.clientWidth, element.clientHeight, time, { saw, now }, pictures);

      if (!still && visible) {
        frame = requestAnimationFrame(render);
      }
    };

    // The past frames are the same rival filled with one color
    void Promise.all(Object.values(files).map(load)).then((loaded) => {
      const [run, shoot, sky, far, near] = loaded as [HTMLImageElement, HTMLImageElement, HTMLImageElement, HTMLImageElement, HTMLImageElement];
      const ghost = document.createElement("canvas");
      const paint = ghost.getContext("2d");

      ghost.width = run.naturalWidth;
      ghost.height = run.naturalHeight;

      if (paint) {
        paint.drawImage(run, 0, 0);
        paint.globalCompositeOperation = "source-in";
        paint.fillStyle = "#b9b0ff";
        paint.fillRect(0, 0, ghost.width, ghost.height);
      }

      if (!gone) {
        pictures = { run, shoot, sky, far, near, ghost };
        render(performance.now());
      }
    });

    const resize = new ResizeObserver(() => {
      size();
      render(performance.now());
    });

    // Off the screen it doesn't draw
    const watch = new IntersectionObserver(([entry]) => {
      visible = entry?.isIntersecting ?? true;
      cancelAnimationFrame(frame);

      if (visible && !still) {
        frame = requestAnimationFrame(render);
      }
    });

    resize.observe(element);
    watch.observe(element);

    return () => {
      gone = true;
      cancelAnimationFrame(frame);
      resize.disconnect();
      watch.disconnect();
    };
  }, [saw, now]);

  return <canvas ref={canvas} className={styles.scene} aria-hidden="true" />;
}
