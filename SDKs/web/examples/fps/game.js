import * as THREE from "three";

import { boxes, bounds, eye, radius, size, speed } from "./arena.js";

// The arena in Three.js: the floor, the walls, the player who looks through the camera and the others the room sends
// It only draws and moves the local player, app.js talks to Ansekai

const gravity = 22;
const jump = 7.2;
const colors = { wall: 0x39404d, tower: 0xc9733a, cover: 0x3f7f6e, crate: 0x8a6a3f, pillar: 0x5d5a8c };
const teamColors = [0xe8794a, 0x4aa8e8, 0x6cc46a, 0xd65a8c, 0xe0c23c, 0x8d6ad6, 0x3cc4b4, 0xe85a5a];

function colorOf(id) {
  let hash = 0;

  for (const char of id) {
    hash = (hash * 31 + char.charCodeAt(0)) >>> 0;
  }

  return teamColors[hash % teamColors.length];
}

// A floor of tiles drawn once on a canvas
function floorTexture() {
  const canvas = document.createElement("canvas");
  const draw = canvas.getContext("2d");

  canvas.width = canvas.height = 256;
  draw.fillStyle = "#23272f";
  draw.fillRect(0, 0, 256, 256);
  draw.strokeStyle = "#2f3540";
  draw.lineWidth = 4;
  draw.strokeRect(0, 0, 256, 256);
  draw.strokeStyle = "#292e37";
  draw.lineWidth = 2;
  draw.strokeRect(64, 64, 128, 128);

  const texture = new THREE.CanvasTexture(canvas);

  texture.wrapS = texture.wrapT = THREE.RepeatWrapping;
  texture.repeat.set(size / 4, size / 4);
  texture.anisotropy = 8;
  return texture;
}

function nameTag(text) {
  const canvas = document.createElement("canvas");
  const draw = canvas.getContext("2d");

  canvas.width = 256;
  canvas.height = 64;
  draw.font = "600 30px system-ui, sans-serif";
  draw.textAlign = "center";
  draw.fillStyle = "rgba(10, 12, 16, 0.55)";
  draw.beginPath();
  draw.roundRect(8, 10, 240, 44, 22);
  draw.fill();
  draw.fillStyle = "#f4f1ea";
  draw.fillText(text.slice(0, 16), 128, 43);

  const sprite = new THREE.Sprite(new THREE.SpriteMaterial({ map: new THREE.CanvasTexture(canvas), depthTest: false, transparent: true }));

  sprite.scale.set(1.6, 0.4, 1);
  sprite.renderOrder = 10;
  return sprite;
}

// The shortest way from one angle to another, so a turn across the back doesn't spin around
function lerpAngle(from, to, amount) {
  let delta = (to - from) % (Math.PI * 2);

  if (delta > Math.PI) {
    delta -= Math.PI * 2;
  } else if (delta < -Math.PI) {
    delta += Math.PI * 2;
  }

  return from + delta * amount;
}

export class Arena {
  constructor(host) {
    this.renderer = new THREE.WebGLRenderer({ antialias: true });
    this.renderer.setPixelRatio(Math.min(devicePixelRatio, 2));
    this.renderer.shadowMap.enabled = true;
    this.renderer.shadowMap.type = THREE.PCFSoftShadowMap;
    host.appendChild(this.renderer.domElement);

    this.scene = new THREE.Scene();
    this.scene.background = new THREE.Color(0x9fb4c7);
    this.scene.fog = new THREE.Fog(0x9fb4c7, 40, 110);

    this.camera = new THREE.PerspectiveCamera(75, 1, 0.05, 300);
    this.camera.rotation.order = "YXZ";
    this.scene.add(this.camera);

    this.solid = boxes.map((box) => ({
      min: box.at.map((value, axis) => value - box.size[axis] / 2),
      max: box.at.map((value, axis) => value + box.size[axis] / 2),
    }));

    this.player = { position: new THREE.Vector3(0, 0, 0), fall: 0, grounded: true, yaw: 0, pitch: 0 };
    this.keys = new Set();
    this.others = new Map(); // Player id to its avatar
    this.effects = [];
    this.recoil = 0;
    this.alive = false;

    this.build();
    this.listen(host);
    this.resize();
  }

  build() {
    const hemi = new THREE.HemisphereLight(0xdfe9f3, 0x3a3328, 1.1);
    const sun = new THREE.DirectionalLight(0xfff1dc, 2.2);

    sun.position.set(30, 50, 18);
    sun.castShadow = true;
    sun.shadow.mapSize.set(2048, 2048);
    Object.assign(sun.shadow.camera, { left: -40, right: 40, top: 40, bottom: -40, far: 140 });
    sun.shadow.camera.updateProjectionMatrix();
    this.scene.add(hemi, sun);

    const floor = new THREE.Mesh(new THREE.PlaneGeometry(size, size), new THREE.MeshStandardMaterial({ map: floorTexture(), roughness: 0.95 }));

    floor.rotation.x = -Math.PI / 2;
    floor.receiveShadow = true;
    this.scene.add(floor);

    for (const box of boxes) {
      const mesh = new THREE.Mesh(new THREE.BoxGeometry(...box.size), new THREE.MeshStandardMaterial({ color: colors[box.kind], roughness: 0.8 }));

      mesh.position.set(...box.at);
      mesh.castShadow = mesh.receiveShadow = true;
      this.scene.add(mesh);
    }

    // The gun sits in front of the camera, it kicks back when it fires
    this.gun = new THREE.Group();

    const metal = new THREE.MeshStandardMaterial({ color: 0x2a2d33, roughness: 0.4, metalness: 0.6 });
    const grip = new THREE.MeshStandardMaterial({ color: 0x5a4632, roughness: 0.9 });
    const barrel = new THREE.Mesh(new THREE.BoxGeometry(0.07, 0.08, 0.55), metal);
    const body = new THREE.Mesh(new THREE.BoxGeometry(0.1, 0.14, 0.3), metal);
    const handle = new THREE.Mesh(new THREE.BoxGeometry(0.07, 0.18, 0.08), grip);

    barrel.position.set(0, 0.03, -0.3);
    handle.position.set(0, -0.12, 0.06);
    handle.rotation.x = 0.3;
    this.gun.add(barrel, body, handle);

    this.flash = new THREE.PointLight(0xffc77a, 0, 6);
    this.flash.position.set(0, 0.03, -0.62);
    this.gun.add(this.flash);
    this.gun.position.set(0.22, -0.2, -0.45);
    this.camera.add(this.gun);
  }

  listen(host) {
    this.canvas = this.renderer.domElement;

    addEventListener("resize", () => this.resize());
    addEventListener("keydown", (event) => this.keys.add(event.code));
    addEventListener("keyup", (event) => this.keys.delete(event.code));
    addEventListener("blur", () => this.keys.clear());

    this.canvas.addEventListener("click", () => {
      if (document.pointerLockElement !== this.canvas) {
        this.canvas.requestPointerLock();
      }
    });

    addEventListener("mousemove", (event) => {
      if (document.pointerLockElement !== this.canvas) {
        return;
      }

      this.player.yaw -= event.movementX * 0.0022;
      this.player.pitch = Math.max(-1.45, Math.min(1.45, this.player.pitch - event.movementY * 0.0022));
    });

    addEventListener("mousedown", (event) => {
      if (event.button === 0 && document.pointerLockElement === this.canvas) {
        this.firing = true;
      }
    });

    addEventListener("mouseup", (event) => {
      if (event.button === 0) {
        this.firing = false;
      }
    });

    this.host = host;
  }

  get locked() {
    return document.pointerLockElement === this.canvas;
  }

  resize() {
    const width = this.host?.clientWidth || innerWidth;
    const height = this.host?.clientHeight || innerHeight;

    this.renderer.setSize(width, height);
    this.camera.aspect = width / height;
    this.camera.updateProjectionMatrix();
  }

  // The room put the player somewhere, at the start and after a respawn
  place(at) {
    this.player.position.set(at.x, at.y, at.z);
    this.player.fall = 0;
    this.player.yaw = Math.atan2(-at.x, -at.z) + Math.PI; // Facing the middle
    this.player.pitch = 0;
  }

  // Walking with the same boxes the room has, a box stops the player unless it stands above it
  move(dt) {
    const player = this.player;

    if (!this.alive) {
      return;
    }

    const forward = (this.keys.has("KeyW") ? 1 : 0) - (this.keys.has("KeyS") ? 1 : 0);
    const side = (this.keys.has("KeyD") ? 1 : 0) - (this.keys.has("KeyA") ? 1 : 0);
    const length = Math.hypot(forward, side) || 1;
    const sin = Math.sin(player.yaw);
    const cos = Math.cos(player.yaw);
    const step = (speed * dt) / length;
    const dx = (-sin * forward + cos * side) * step;
    const dz = (-cos * forward - sin * side) * step;

    if (this.keys.has("Space") && player.grounded) {
      player.fall = jump;
      player.grounded = false;
    }

    player.fall -= gravity * dt;
    player.position.y = Math.max(0, player.position.y + player.fall * dt);

    if (player.position.y === 0) {
      player.fall = 0;
      player.grounded = true;
    }

    // One axis after the other, so the player slides along a wall instead of sticking to it
    for (const [axis, delta] of [["x", dx], ["z", dz]]) {
      const before = player.position[axis];

      player.position[axis] = Math.max(-bounds, Math.min(bounds, before + delta));

      if (this.blocked(player.position)) {
        player.position[axis] = before;
      }
    }
  }

  blocked(position) {
    return this.solid.some(
      (box) =>
        position.y < box.max[1] &&
        position.x + radius > box.min[0] &&
        position.x - radius < box.max[0] &&
        position.z + radius > box.min[2] &&
        position.z - radius < box.max[2],
    );
  }

  // Where the camera looks, the direction a shot goes
  aim() {
    const direction = new THREE.Vector3();

    this.camera.getWorldDirection(direction);
    return direction;
  }

  eye() {
    return new THREE.Vector3(this.player.position.x, this.player.position.y + eye, this.player.position.z);
  }

  fire() {
    this.recoil = 1;
    this.flash.intensity = 6;
  }

  // A line of a shot that fades out, the impact gets a small spark
  tracer(from, to, own) {
    const geometry = new THREE.BufferGeometry().setFromPoints([new THREE.Vector3(from.x, from.y - (own ? 0.12 : 0), from.z), new THREE.Vector3(to.x, to.y, to.z)]);
    const line = new THREE.Line(geometry, new THREE.LineBasicMaterial({ color: own ? 0xffe1a8 : 0xff9a6a, transparent: true, opacity: 0.9 }));
    const spark = new THREE.Mesh(new THREE.SphereGeometry(0.06, 8, 6), new THREE.MeshBasicMaterial({ color: 0xffd38a, transparent: true }));

    spark.position.set(to.x, to.y, to.z);
    this.scene.add(line, spark);
    this.effects.push({ objects: [line, spark], life: 0.14, age: 0 });
  }

  // Someone else in the room, drawn from its timeline
  avatar(id, name) {
    let other = this.others.get(id);

    if (!other) {
      const group = new THREE.Group();
      const material = new THREE.MeshStandardMaterial({ color: colorOf(id), roughness: 0.6 });
      const body = new THREE.Mesh(new THREE.CapsuleGeometry(0.35, 0.75, 6, 12), material);
      const head = new THREE.Mesh(new THREE.SphereGeometry(0.25, 16, 12), new THREE.MeshStandardMaterial({ color: 0xf0d2b0, roughness: 0.7 }));
      const visor = new THREE.Mesh(new THREE.BoxGeometry(0.32, 0.08, 0.1), new THREE.MeshStandardMaterial({ color: 0x1d2128, metalness: 0.5, roughness: 0.3 }));
      const gun = new THREE.Mesh(new THREE.BoxGeometry(0.08, 0.1, 0.6), new THREE.MeshStandardMaterial({ color: 0x2a2d33 }));

      body.position.y = 0.725;
      head.position.y = eye;
      visor.position.set(0, eye + 0.03, -0.2);
      gun.position.set(0.3, 1.2, -0.3);
      body.castShadow = head.castShadow = true;
      group.add(body, head, visor, gun);

      const tag = nameTag(name || "Player");

      tag.position.y = 2.15;
      group.add(tag);
      this.scene.add(group);
      other = { group, tag, name, yaw: 0 };
      this.others.set(id, other);
    }

    if (name && other.name !== name) {
      other.group.remove(other.tag);
      other.tag = nameTag(name);
      other.tag.position.y = 2.15;
      other.group.add(other.tag);
      other.name = name;
    }

    return other;
  }

  // Put another player where its timeline says for this moment, a dead one lies down
  show(id, moment, name) {
    const other = this.avatar(id, name);
    const { before, after, amount } = moment;

    other.group.visible = after.alive || before.alive;
    other.group.position.set(before.at.x + (after.at.x - before.at.x) * amount, before.at.y + (after.at.y - before.at.y) * amount, before.at.z + (after.at.z - before.at.z) * amount);
    other.group.rotation.y = lerpAngle(before.yaw, after.yaw, amount);
    other.group.rotation.z = after.alive ? 0 : Math.PI / 2;
  }

  forget(id) {
    const other = this.others.get(id);

    if (other) {
      this.scene.remove(other.group);
      this.others.delete(id);
    }
  }

  draw(dt) {
    const player = this.player;

    this.camera.position.set(player.position.x, player.position.y + eye, player.position.z);
    this.camera.rotation.set(player.pitch, player.yaw, 0);

    // The gun bobs while walking and kicks back after a shot
    const walking = this.alive && ["KeyW", "KeyA", "KeyS", "KeyD"].some((key) => this.keys.has(key)) && player.grounded;

    this.bob = (this.bob ?? 0) + (walking ? dt * 9 : 0);
    this.recoil = Math.max(0, this.recoil - dt * 9);
    this.flash.intensity = Math.max(0, this.flash.intensity - dt * 80);
    this.gun.position.set(0.22 + Math.cos(this.bob) * 0.008, -0.2 + Math.abs(Math.sin(this.bob)) * 0.012, -0.45 + this.recoil * 0.06);
    this.gun.rotation.x = this.recoil * 0.12;
    this.gun.visible = this.alive;

    for (const effect of this.effects) {
      effect.age += dt;

      for (const object of effect.objects) {
        object.material.opacity = Math.max(0, 1 - effect.age / effect.life);
      }
    }

    for (const effect of this.effects.filter((item) => item.age >= item.life)) {
      for (const object of effect.objects) {
        this.scene.remove(object);
        object.geometry.dispose();
        object.material.dispose();
      }
    }

    this.effects = this.effects.filter((item) => item.age < item.life);
    this.renderer.render(this.scene, this.camera);
  }
}
