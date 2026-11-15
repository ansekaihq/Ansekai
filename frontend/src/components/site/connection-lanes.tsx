"use client";

import { useEffect, useRef, useState } from "react";

import styles from "./connection-lanes.module.css";

type Mode = { name: string; text: string; browsers: string; lost: string };

type Labels = { browsers: string; lost: string; waits: string; drops: string };

const brand = "#7b6dff";
const lostColor = "#ff5f6d";
const resentColor = "#ffb37a";
const replyColor = "#5fd1b0";
const every = 0.16; // Seconds between two packets of the player
const travel = 1.05; // Seconds from the player to the room
const resend = 0.55; // A reliable road notices the loss and sends it again
const graphSeconds = 3.2;

// The same packets every time, a little jitter so the graph breathes
function jitter(index: number) {
  const value = Math.sin(index * 12.9898) * 43758.5453;

  return (value - Math.floor(value)) * 0.12;
}

function isLost(index: number) {
  return index % 11 === 5;
}

type Packet = { index: number; sent: number; arrives: number; delivered: number | null; lane: number; lost: boolean };

// When every packet arrives: on one road a packet behind a lost one waits for it, on separate roads nobody waits
function packet(index: number, separate: boolean, ordered: (index: number) => number | null): Packet {
  const sent = index * every;
  const lost = isLost(index);
  const arrives = sent + travel + jitter(index);
  let delivered: number | null = separate && lost ? null : lost ? sent + resend + travel + jitter(index + 7) : arrives;

  if (!separate && delivered !== null) {
    const before = ordered(index - 1);

    delivered = Math.max(delivered, before ?? 0);
  }

  return { index, sent, arrives, delivered, lane: separate ? ((index % 3) + 3) % 3 : 1, lost };
}

// A point on the road of a lane, the roads bend like the paths of a map
function pointOn(lane: number, progress: number, width: number, top: number, height: number, separate: boolean) {
  const left = 64;
  const right = width - 64;
  const middle = top + height / 2;
  const offset = separate ? (lane - 1) * height * 0.3 : 0;
  const x = left + (right - left) * progress;
  const bend = Math.sin(progress * Math.PI) * offset;

  return { x, y: middle + bend };
}

function drawNode(context: CanvasRenderingContext2D, x: number, y: number, kind: "player" | "room") {
  context.save();
  context.fillStyle = "#2b2550";
  context.beginPath();
  context.roundRect(x - 26, y - 26, 52, 52, 16);
  context.fill();
  context.fillStyle = "#fff";

  if (kind === "player") {
    // A gamepad: a rounded body and two thumbs
    context.beginPath();
    context.roundRect(x - 15, y - 8, 30, 16, 8);
    context.fill();
    context.fillStyle = "#2b2550";
    context.beginPath();
    context.arc(x - 7, y, 3, 0, Math.PI * 2);
    context.arc(x + 7, y, 3, 0, Math.PI * 2);
    context.fill();
  } else {
    // A rack of a server with its lights
    for (let row = -1; row <= 1; row++) {
      context.fillStyle = "#fff";
      context.beginPath();
      context.roundRect(x - 13, y - 4 + row * 9, 26, 6, 3);
      context.fill();
      context.fillStyle = replyColor;
      context.beginPath();
      context.arc(x + 8, y - 1 + row * 9, 1.6, 0, Math.PI * 2);
      context.fill();
    }
  }

  context.restore();
}

function draw(context: CanvasRenderingContext2D, width: number, height: number, time: number, separate: boolean, replies: boolean) {
  const trackTop = 14;
  const trackHeight = height - 110;
  const graphTop = height - 82;

  context.clearRect(0, 0, width, height);

  // The roads
  context.lineWidth = 2;
  context.setLineDash([2, 7]);

  for (let lane = 0; lane < 3; lane++) {
    if (!separate && lane !== 1) {
      continue;
    }

    context.strokeStyle = "rgba(255, 255, 255, 0.16)";
    context.beginPath();

    for (let step = 0; step <= 40; step++) {
      const point = pointOn(lane, step / 40, width, trackTop, trackHeight, separate);

      if (step === 0) {
        context.moveTo(point.x, point.y);
      } else {
        context.lineTo(point.x, point.y);
      }
    }

    context.stroke();
  }

  context.setLineDash([]);

  // The packets that are on the way now
  const cache = new Map<number, Packet>();
  const ordered = (index: number): number | null => {
    if (index < 0) {
      return null;
    }

    let found = cache.get(index);

    if (!found) {
      found = packet(index, separate, (before) => (before < Math.floor((time - 8) / every) ? null : ordered(before)));
      cache.set(index, found);
    }

    return found.delivered;
  };

  const first = Math.max(0, Math.floor((time - 6) / every));
  const last = Math.floor(time / every);
  const packets: Packet[] = [];

  for (let index = first; index <= last; index++) {
    ordered(index);
    packets.push(cache.get(index)!);
  }

  let waiting = 0;

  for (const item of packets) {
    // The lost one breaks into pieces halfway
    if (item.lost) {
      const breakAt = item.sent + travel * 0.45;

      if (time >= item.sent && time < breakAt) {
        const point = pointOn(item.lane, (time - item.sent) / travel, width, trackTop, trackHeight, separate);

        drawPacket(context, point.x, point.y, brand, 1);
      } else if (time >= breakAt && time < breakAt + 0.45) {
        const point = pointOn(item.lane, 0.45, width, trackTop, trackHeight, separate);
        const spread = (time - breakAt) / 0.45;

        context.fillStyle = lostColor;
        context.globalAlpha = 1 - spread;

        for (let piece = 0; piece < 7; piece++) {
          const angle = (piece / 7) * Math.PI * 2;

          context.beginPath();
          context.arc(point.x + Math.cos(angle) * spread * 22, point.y + Math.sin(angle) * spread * 22, 3, 0, Math.PI * 2);
          context.fill();
        }

        context.globalAlpha = 1;
      }

      // On one road it comes again, in another color
      if (!separate && item.delivered !== null) {
        const again = item.sent + resend;

        if (time >= again && time < Math.min(item.delivered, again + travel)) {
          const point = pointOn(item.lane, (time - again) / travel, width, trackTop, trackHeight, separate);

          drawPacket(context, point.x, point.y, resentColor, 1);
        }
      }

      continue;
    }

    if (time < item.sent || item.delivered === null) {
      continue;
    }

    if (time < item.arrives) {
      const point = pointOn(item.lane, (time - item.sent) / travel, width, trackTop, trackHeight, separate);

      drawPacket(context, point.x, point.y, brand, 1);
    } else if (time < item.delivered) {
      // It came, but it waits at the door for the one before it
      const point = pointOn(item.lane, 1, width, trackTop, trackHeight, separate);

      drawPacket(context, point.x - 34 - waiting * 30, point.y, brand, 0.85);
      drawRing(context, point.x - 34 - waiting * 30, point.y);
      waiting++;
    }

    // HTTP answers every request on the same road
    if (replies && time >= item.delivered && time < item.delivered + travel * 0.9) {
      const point = pointOn(item.lane, 1 - (time - item.delivered) / (travel * 0.9), width, trackTop, trackHeight, separate);

      drawPacket(context, point.x, point.y + 9, replyColor, 0.9, 0.6);
    }
  }

  const left = pointOn(1, 0, width, trackTop, trackHeight, separate);
  const right = pointOn(1, 1, width, trackTop, trackHeight, separate);

  drawNode(context, left.x - 30, left.y, "player");
  drawNode(context, right.x + 30, right.y, "room");

  // The net graph: one bar for every packet by the time it took, a lost one is a red mark at the bottom
  context.fillStyle = "rgba(255, 255, 255, 0.05)";
  context.beginPath();
  context.roundRect(14, graphTop, width - 28, 68, 14);
  context.fill();

  const graphLeft = 26;
  const graphRight = width - 26;
  const floor = graphTop + 58;

  for (const item of packets) {
    const shown = item.delivered ?? item.sent + travel * 0.6;

    if (shown > time || shown < time - graphSeconds) {
      continue;
    }

    const x = graphRight - ((time - shown) / graphSeconds) * (graphRight - graphLeft);

    if (item.delivered === null) {
      context.fillStyle = lostColor;
      context.fillRect(x - 2, floor - 5, 4, 5);
      continue;
    }

    // A packet that came on time is a short bar, one that waited behind a lost one stands out
    const took = item.delivered - item.sent;
    const tall = Math.min(46, Math.max(6, 8 + (took - travel - 0.12) * 70));

    context.fillStyle = took > travel + 0.2 ? lostColor : brand;
    context.fillRect(x - 2, floor - tall, 4, tall);
  }
}

// A packet that waits at the door blinks its outline
function drawRing(context: CanvasRenderingContext2D, x: number, y: number) {
  context.save();
  context.strokeStyle = resentColor;
  context.globalAlpha = 0.5 + Math.sin(performance.now() / 120) * 0.4;
  context.lineWidth = 2;
  context.beginPath();
  context.roundRect(x - 16, y - 11, 32, 22, 8);
  context.stroke();
  context.restore();
}

function drawPacket(context: CanvasRenderingContext2D, x: number, y: number, color: string, alpha: number, size = 1) {
  context.save();
  context.globalAlpha = alpha;
  context.fillStyle = color;
  context.shadowColor = color;
  context.shadowBlur = 12;
  context.beginPath();
  context.roundRect(x - 13 * size, y - 8 * size, 26 * size, 16 * size, 6 * size);
  context.fill();
  context.restore();
}

// Packets on their way from a player to its room, with the net graph of a shooter under them
export function ConnectionLanes({ modes, labels }: { modes: Mode[]; labels: Labels }) {
  const [picked, setPicked] = useState(Math.min(2, modes.length - 1));
  const canvas = useRef<HTMLCanvasElement>(null);
  const mode = modes[picked];
  const drops = mode?.lost === "drops";
  const replies = mode?.name === "HTTP";

  useEffect(() => {
    const element = canvas.current;
    const context = element?.getContext("2d");

    if (!element || !context) {
      return;
    }

    const still = window.matchMedia("(prefers-reduced-motion: reduce)").matches;
    let frame = 0;
    let visible = true;
    const started = performance.now() - 4000;

    const size = () => {
      const ratio = Math.min(window.devicePixelRatio || 1, 2);

      element.width = element.clientWidth * ratio;
      element.height = element.clientHeight * ratio;
      context.setTransform(ratio, 0, 0, ratio, 0, 0);
    };

    const render = (at: number) => {
      draw(context, element.clientWidth, element.clientHeight, still ? 6.3 : (at - started) / 1000, drops, replies);

      if (!still && visible) {
        frame = requestAnimationFrame(render);
      }
    };

    const resize = new ResizeObserver(() => {
      size();
      render(performance.now());
    });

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
      cancelAnimationFrame(frame);
      resize.disconnect();
      watch.disconnect();
    };
  }, [drops, replies]);

  if (!mode) {
    return null;
  }

  return (
    <div className={styles.picker}>
      <div className={styles.modes} role="radiogroup" aria-label={labels.lost}>
        {modes.map((item, index) => (
          <button key={index} type="button" role="radio" aria-checked={index === picked} onClick={() => setPicked(index)}>
            {item.name}
          </button>
        ))}
      </div>

      <canvas ref={canvas} className={styles.track} aria-hidden="true" />

      <p className={styles.text}>{mode.text}</p>

      <dl className={styles.facts}>
        <div>
          <dt>{labels.browsers}</dt>
          <dd className={mode.browsers === "yes" ? styles.yes : styles.no}>{mode.browsers === "yes" ? "✓" : "—"}</dd>
        </div>
        <div>
          <dt>{labels.lost}</dt>
          <dd className={drops ? styles.yes : styles.no}>{drops ? labels.drops : labels.waits}</dd>
        </div>
      </dl>
    </div>
  );
}
