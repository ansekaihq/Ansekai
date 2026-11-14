import * as THREE from "three";

// The isles, drawn the same on every screen: the land comes from one height function, the rest from the room
const walk = 7;
const run = 12;
const gravity = 28;
const jumpSpeed = 9;
const deepWater = -1.4; // Nobody walks into water deeper than this
const pickReach = 2.6; // A little shorter than the room allows, so a pick never fails because of lag

// Value noise, a few octaves of it make soft hills
function hash(x, z) {
  const value = Math.sin(x * 127.1 + z * 311.7) * 43758.5453;

  return value - Math.floor(value);
}

function noise(x, z) {
  const ix = Math.floor(x);
  const iz = Math.floor(z);
  const fx = x - ix;
  const fz = z - iz;
  const ux = fx * fx * (3 - 2 * fx);
  const uz = fz * fz * (3 - 2 * fz);
  const top = hash(ix, iz) + (hash(ix + 1, iz) - hash(ix, iz)) * ux;
  const bottom = hash(ix, iz + 1) + (hash(ix + 1, iz + 1) - hash(ix, iz + 1)) * ux;

  return top + (bottom - top) * uz;
}

function smoothstep(low, high, value) {
  const t = Math.min(1, Math.max(0, (value - low) / (high - low)));

  return t * t * (3 - 2 * t);
}

const islets = [
  [92, -40, 16],
  [-88, -62, 13],
  [-30, 96, 11],
];

// The ground under a point, the sea is at zero
export function heightAt(x, z) {
  const distance = Math.hypot(x, z);
  const hills = noise(x * 0.035, z * 0.035) * 0.65 + noise(x * 0.09, z * 0.09) * 0.35;
  const land = 1 - smoothstep(42, 76, distance);
  let height = land * (1.8 + hills * 9 + 11 * Math.exp(-(distance * distance) / 500)) - (1 - land) * 7;

  for (const [cx, cz, radius] of islets) {
    const near = 1 - smoothstep(radius * 0.35, radius, Math.hypot(x - cx, z - cz));

    height = Math.max(height, near * (2.5 + hills * 5) - (1 - near) * 7);
  }

  return height;
}

const sand = new THREE.Color("#ecd3a0");
const grass = new THREE.Color("#7fbf6a");
const deep = new THREE.Color("#5e9f58");
const rock = new THREE.Color("#a49a8c");
const snow = new THREE.Color("#f4f1ea");
const seabed = new THREE.Color("#d9c08c");

function colorAt(height, color) {
  if (height < 0.2) {
    return color.copy(seabed);
  }

  if (height < 1.6) {
    return color.copy(sand);
  }

  if (height < 7) {
    return color.copy(grass).lerp(deep, (height - 1.6) / 5.4);
  }

  if (height < 12.5) {
    return color.copy(deep).lerp(rock, (height - 7) / 5.5);
  }

  return color.copy(rock).lerp(snow, Math.min(1, (height - 12.5) / 2));
}

function makeTerrain() {
  const geometry = new THREE.PlaneGeometry(320, 320, 160, 160).rotateX(-Math.PI / 2);
  const positions = geometry.attributes.position;
  const colors = [];
  const color = new THREE.Color();

  for (let index = 0; index < positions.count; index++) {
    const height = heightAt(positions.getX(index), positions.getZ(index));

    positions.setY(index, height);
    colorAt(height, color);
    colors.push(color.r, color.g, color.b);
  }

  geometry.setAttribute("color", new THREE.Float32BufferAttribute(colors, 3));
  geometry.computeVertexNormals();

  const mesh = new THREE.Mesh(geometry.toNonIndexed(), new THREE.MeshStandardMaterial({ vertexColors: true, flatShading: true, roughness: 0.95 }));

  mesh.receiveShadow = true;

  return mesh;
}

// Trees and rocks stand where the land allows them, the same on every screen
function makeScenery() {
  const group = new THREE.Group();
  const trunks = [];
  const crowns = [];
  const stones = [];

  for (let index = 0; index < 900 && crowns.length < 220; index++) {
    const x = (hash(index, 1) - 0.5) * 300;
    const z = (hash(index, 2) - 0.5) * 300;
    const height = heightAt(x, z);

    if (height > 2 && height < 9.5 && Math.hypot(x, z - 46) > 6) {
      trunks.push([x, height, z, 0.8 + hash(index, 3) * 0.6]);
      crowns.push([x, height, z, 0.8 + hash(index, 3) * 0.6]);
    } else if (height > 0.4 && hash(index, 4) > 0.7 && stones.length < 70) {
      stones.push([x, height, z, 0.4 + hash(index, 5) * 1.1]);
    }
  }

  const matrix = new THREE.Matrix4();
  const place = (mesh, list, lift) => {
    list.forEach(([x, y, z, size], index) => {
      matrix.makeRotationY(hash(index, 9) * Math.PI * 2);
      matrix.scale(new THREE.Vector3(size, size, size));
      matrix.setPosition(x, y + lift * size, z);
      mesh.setMatrixAt(index, matrix);
    });

    mesh.castShadow = true;
    mesh.receiveShadow = true;
    group.add(mesh);
  };

  place(new THREE.InstancedMesh(new THREE.CylinderGeometry(0.18, 0.28, 1.6, 6), new THREE.MeshStandardMaterial({ color: "#8a5a3b", flatShading: true }), trunks.length), trunks, 0.8);
  place(new THREE.InstancedMesh(new THREE.ConeGeometry(1.3, 3, 7), new THREE.MeshStandardMaterial({ color: "#3f8f55", flatShading: true }), crowns.length), crowns, 2.9);
  place(new THREE.InstancedMesh(new THREE.DodecahedronGeometry(1, 0), new THREE.MeshStandardMaterial({ color: "#9c9488", flatShading: true }), stones.length), stones, 0.3);

  return group;
}

function makeWater() {
  const geometry = new THREE.PlaneGeometry(900, 900, 90, 90).rotateX(-Math.PI / 2);
  const material = new THREE.MeshStandardMaterial({ color: "#3aa3c4", transparent: true, opacity: 0.82, roughness: 0.3, metalness: 0.05, flatShading: true });
  const mesh = new THREE.Mesh(geometry, material);

  mesh.userData.base = Float32Array.from(geometry.attributes.position.array);

  return mesh;
}

// Small waves, only the look of the sea moves
function moveWater(water, time) {
  const positions = water.geometry.attributes.position;
  const base = water.userData.base;

  for (let index = 0; index < positions.count; index++) {
    const x = base[index * 3];
    const z = base[index * 3 + 2];

    positions.setY(index, Math.sin(x * 0.12 + time * 1.1) * 0.12 + Math.cos(z * 0.1 + time * 0.8) * 0.12);
  }

  positions.needsUpdate = true;
}

function nameTag(name, color) {
  const canvas = document.createElement("canvas");
  const context = canvas.getContext("2d");

  canvas.width = 256;
  canvas.height = 64;
  context.font = "800 30px Nunito, ui-rounded, system-ui, sans-serif";

  const width = Math.min(240, context.measureText(name).width + 34);

  context.fillStyle = "rgba(255, 250, 242, 0.92)";
  context.beginPath();
  context.roundRect((256 - width) / 2, 10, width, 44, 22);
  context.fill();
  context.fillStyle = color;
  context.beginPath();
  context.arc((256 - width) / 2 + 18, 32, 6, 0, Math.PI * 2);
  context.fill();
  context.fillStyle = "#1d2433";
  context.textBaseline = "middle";
  context.fillText(name, (256 - width) / 2 + 30, 33, width - 38);

  const sprite = new THREE.Sprite(new THREE.SpriteMaterial({ map: new THREE.CanvasTexture(canvas), depthWrite: false, fog: false }));

  sprite.scale.set(4, 1, 1);
  sprite.position.y = 3.1;

  return sprite;
}

function bubble(text) {
  const canvas = document.createElement("canvas");
  const context = canvas.getContext("2d");

  canvas.width = 512;
  canvas.height = 96;
  context.font = "700 30px Nunito, ui-rounded, system-ui, sans-serif";

  const shown = text.length > 34 ? `${text.slice(0, 33)}…` : text;
  const width = Math.min(500, context.measureText(shown).width + 40);

  context.fillStyle = "white";
  context.beginPath();
  context.roundRect((512 - width) / 2, 8, width, 60, 26);
  context.moveTo(246, 66);
  context.lineTo(256, 86);
  context.lineTo(266, 66);
  context.fill();
  context.fillStyle = "#1d2433";
  context.textBaseline = "middle";
  context.textAlign = "center";
  context.fillText(shown, 256, 39);

  const sprite = new THREE.Sprite(new THREE.SpriteMaterial({ map: new THREE.CanvasTexture(canvas), depthWrite: false, fog: false }));

  sprite.scale.set(6, 1.125, 1);
  sprite.position.y = 4.3;

  return sprite;
}

// A round little drifter with a scarf in its color
function makeAvatar(name, color) {
  const group = new THREE.Group();
  const body = new THREE.Mesh(new THREE.CapsuleGeometry(0.55, 0.7, 4, 10), new THREE.MeshStandardMaterial({ color: "#fff6e8", flatShading: true }));
  const scarf = new THREE.Mesh(new THREE.TorusGeometry(0.5, 0.16, 6, 14), new THREE.MeshStandardMaterial({ color, flatShading: true }));
  const hat = new THREE.Mesh(new THREE.ConeGeometry(0.5, 0.7, 8), new THREE.MeshStandardMaterial({ color, flatShading: true }));
  const eyes = new THREE.Mesh(new THREE.BoxGeometry(0.42, 0.1, 0.05), new THREE.MeshStandardMaterial({ color: "#1d2433" }));

  body.position.y = 1.1;
  scarf.position.y = 1.35;
  scarf.rotation.x = Math.PI / 2;
  hat.position.y = 2.25;
  eyes.position.set(0, 1.7, 0.52);
  body.castShadow = true;
  hat.castShadow = true;
  group.add(body, scarf, hat, eyes, nameTag(name, color));

  return group;
}

function makeItem(kind) {
  const mesh =
    kind === "crystal"
      ? new THREE.Mesh(new THREE.OctahedronGeometry(0.55), new THREE.MeshStandardMaterial({ color: "#5ee0e6", emissive: "#1aa6b8", emissiveIntensity: 0.6, flatShading: true }))
      : new THREE.Mesh(new THREE.ConeGeometry(0.42, 0.5, 9, 1, true), new THREE.MeshStandardMaterial({ color: "#f5a3a8", side: THREE.DoubleSide, flatShading: true }));

  mesh.castShadow = true;

  return mesh;
}

export class World {
  constructor(canvas, events) {
    this.events = events; // move(x, z, angle), pick(id)
    this.renderer = new THREE.WebGLRenderer({ canvas, antialias: true });
    this.renderer.setPixelRatio(Math.min(window.devicePixelRatio, 2));
    this.renderer.shadowMap.enabled = true;
    this.renderer.shadowMap.type = THREE.PCFSoftShadowMap;

    this.scene = new THREE.Scene();
    this.scene.background = new THREE.Color("#9fd3e6");
    this.scene.fog = new THREE.Fog("#9fd3e6", 90, 260);
    this.camera = new THREE.PerspectiveCamera(55, 1, 0.1, 600);

    const sun = new THREE.DirectionalLight("#fff1d6", 2.4);

    sun.position.set(60, 90, 40);
    sun.castShadow = true;
    sun.shadow.mapSize.set(2048, 2048);
    Object.assign(sun.shadow.camera, { left: -60, right: 60, top: 60, bottom: -60, far: 260 });
    this.sun = sun;
    this.scene.add(sun, sun.target, new THREE.HemisphereLight("#cfeefe", "#7a9a6a", 1.1));

    this.water = makeWater();
    this.scene.add(makeTerrain(), makeScenery(), this.water);

    this.me = null;
    this.myId = null;
    this.others = new Map();
    this.items = new Map();
    this.keys = new Set();
    this.yaw = 0; // The camera starts out at sea and looks at the land
    this.pitch = 0.42;
    this.distance = 13;
    this.velocityY = 0;
    this.lastSent = { x: 0, z: 0, a: 0, at: 0 };
    this.asked = new Map(); // Items picked lately, a pick goes once
    this.clock = new THREE.Clock();
    this.typing = false;

    this.listen(canvas);
    this.resize();
    this.renderer.setAnimationLoop(() => this.frame());
  }

  listen(canvas) {
    window.addEventListener("resize", () => this.resize());
    window.addEventListener("keydown", (event) => {
      if (this.typing) {
        return;
      }

      this.keys.add(event.code);

      if (event.code === "KeyE") {
        this.pickNearest(Infinity);
      }
    });
    window.addEventListener("keyup", (event) => this.keys.delete(event.code));
    window.addEventListener("blur", () => this.keys.clear());

    let dragging = null;

    canvas.addEventListener("pointerdown", (event) => {
      dragging = { x: event.clientX, y: event.clientY };
      canvas.setPointerCapture(event.pointerId);
    });
    canvas.addEventListener("pointermove", (event) => {
      if (!dragging) {
        return;
      }

      this.yaw -= (event.clientX - dragging.x) * 0.006;
      this.pitch = Math.min(1.2, Math.max(0.12, this.pitch + (event.clientY - dragging.y) * 0.004));
      dragging = { x: event.clientX, y: event.clientY };
    });
    canvas.addEventListener("pointerup", () => (dragging = null));
    canvas.addEventListener("wheel", (event) => (this.distance = Math.min(30, Math.max(6, this.distance + event.deltaY * 0.01))), { passive: true });
  }

  resize() {
    this.renderer.setSize(window.innerWidth, window.innerHeight, false);
    this.camera.aspect = window.innerWidth / window.innerHeight;
    this.camera.updateProjectionMatrix();
  }

  // The room sent the whole world, everything before it goes
  welcome(state, me) {
    this.clear();
    this.myId = state.you;
    this.me = makeAvatar(me.name, me.color);
    this.me.position.set(state.x, heightAt(state.x, state.z), state.z);
    this.me.rotation.y = Math.PI; // Facing the land from the beach
    this.placed = false;
    this.scene.add(this.me);

    for (const item of Array.isArray(state.items) ? state.items : []) {
      this.addItem(item);
    }

    for (const player of Array.isArray(state.players) ? state.players : []) {
      this.addPlayer(player);
    }
  }

  clear() {
    for (const object of [...this.others.values(), ...this.items.values()]) {
      this.scene.remove(object);
    }

    if (this.me) {
      this.scene.remove(this.me);
    }

    this.others.clear();
    this.items.clear();
    this.me = null;
  }

  addPlayer(player) {
    if (player.id === this.myId || this.others.has(player.id)) {
      return;
    }

    const avatar = makeAvatar(player.name, player.color);

    avatar.position.set(player.x, heightAt(player.x, player.z), player.z);
    avatar.rotation.y = player.a ?? 0;
    avatar.userData.target = { x: player.x, z: player.z, a: player.a ?? 0 };
    this.others.set(player.id, avatar);
    this.scene.add(avatar);
  }

  removePlayer(id) {
    const avatar = this.others.get(id);

    if (avatar) {
      this.scene.remove(avatar);
      this.others.delete(id);
    }
  }

  // Where everyone stands now, a position of this player far from the screen means the room didn't take a move
  state(players) {
    for (const [id, [x, z, a]] of Object.entries(players)) {
      if (id === this.myId) {
        if (this.me && Math.hypot(this.me.position.x - x, this.me.position.z - z) > 6) {
          this.me.position.set(x, heightAt(x, z), z);
        }

        continue;
      }

      const avatar = this.others.get(id);

      if (avatar) {
        avatar.userData.target = { x, z, a };
      }
    }
  }

  addItem(item) {
    const mesh = makeItem(item.kind);

    mesh.position.set(item.x, heightAt(item.x, item.z) + 0.6, item.z);
    mesh.userData = { id: item.id, kind: item.kind, base: mesh.position.y, phase: Math.random() * 6 };
    this.items.set(item.id, mesh);
    this.scene.add(mesh);
  }

  removeItem(id) {
    const mesh = this.items.get(id);

    if (mesh) {
      this.scene.remove(mesh);
      this.items.delete(id);
    }

    this.asked.delete(id);
  }

  say(id, text) {
    const avatar = id === this.myId ? this.me : this.others.get(id);

    if (!avatar) {
      return;
    }

    if (avatar.userData.bubble) {
      avatar.remove(avatar.userData.bubble);
      clearTimeout(avatar.userData.bubbleTimer);
    }

    avatar.userData.bubble = bubble(text);
    avatar.add(avatar.userData.bubble);
    avatar.userData.bubbleTimer = setTimeout(() => avatar.remove(avatar.userData.bubble), 5000);
  }

  get playerCount() {
    return this.others.size + (this.me ? 1 : 0);
  }

  pickNearest(reach) {
    if (!this.me) {
      return;
    }

    let best = null;
    let bestDistance = Infinity;

    for (const [id, mesh] of this.items) {
      const distance = Math.hypot(mesh.position.x - this.me.position.x, mesh.position.z - this.me.position.z);

      if (distance < bestDistance) {
        best = id;
        bestDistance = distance;
      }
    }

    if (best && bestDistance <= Math.min(reach, pickReach) && performance.now() - (this.asked.get(best) ?? 0) > 1000) {
      this.asked.set(best, performance.now());
      this.events.pick(best);
    }
  }

  frame() {
    const delta = Math.min(this.clock.getDelta(), 0.1);
    const time = this.clock.elapsedTime;

    moveWater(this.water, time);

    for (const mesh of this.items.values()) {
      mesh.rotation.y += delta * (mesh.userData.kind === "crystal" ? 1.6 : 0.6);
      mesh.position.y = mesh.userData.base + Math.sin(time * 2 + mesh.userData.phase) * 0.15;
    }

    for (const avatar of this.others.values()) {
      const target = avatar.userData.target;
      const blend = 1 - Math.exp(-delta * 12);
      const turn = Math.atan2(Math.sin(target.a - avatar.rotation.y), Math.cos(target.a - avatar.rotation.y));

      avatar.position.x += (target.x - avatar.position.x) * blend;
      avatar.position.z += (target.z - avatar.position.z) * blend;
      avatar.position.y = Math.max(heightAt(avatar.position.x, avatar.position.z), -0.9);
      avatar.rotation.y += turn * blend;
    }

    if (this.me) {
      this.moveMe(delta);
    }

    this.renderer.render(this.scene, this.camera);
  }

  moveMe(delta) {
    const me = this.me;
    const forward = (this.keys.has("KeyW") || this.keys.has("ArrowUp") ? 1 : 0) - (this.keys.has("KeyS") || this.keys.has("ArrowDown") ? 1 : 0);
    const side = (this.keys.has("KeyD") || this.keys.has("ArrowRight") ? 1 : 0) - (this.keys.has("KeyA") || this.keys.has("ArrowLeft") ? 1 : 0);

    if (forward !== 0 || side !== 0) {
      // Walking goes where the camera looks
      const angle = this.yaw + Math.atan2(-side, forward) + Math.PI;
      const speed = this.keys.has("ShiftLeft") || this.keys.has("ShiftRight") ? run : walk;
      const x = me.position.x + Math.sin(angle) * speed * delta;
      const z = me.position.z + Math.cos(angle) * speed * delta;

      if (heightAt(x, z) > deepWater && Math.hypot(x, z) < 118) {
        me.position.x = x;
        me.position.z = z;
      }

      const turn = Math.atan2(Math.sin(angle - me.rotation.y), Math.cos(angle - me.rotation.y));

      me.rotation.y += turn * (1 - Math.exp(-delta * 14));
    }

    const ground = Math.max(heightAt(me.position.x, me.position.z), -0.9);

    if (this.keys.has("Space") && me.position.y <= ground + 0.01) {
      this.velocityY = jumpSpeed;
    }

    this.velocityY -= gravity * delta;
    me.position.y = Math.max(ground, me.position.y + this.velocityY * delta);

    if (me.position.y === ground) {
      this.velocityY = 0;
    }

    // Walking over something picks it up
    this.pickNearest(1.6);

    // Moves go out ten times a second and only when something changed
    const now = performance.now();
    const sent = this.lastSent;

    if (now - sent.at > 100 && (Math.hypot(me.position.x - sent.x, me.position.z - sent.z) > 0.05 || Math.abs(me.rotation.y - sent.a) > 0.05)) {
      this.lastSent = { x: me.position.x, z: me.position.z, a: me.rotation.y, at: now };
      this.events.move(Math.round(me.position.x * 100) / 100, Math.round(me.position.z * 100) / 100, Math.round(me.rotation.y * 100) / 100);
    }

    // The camera follows from behind and stays above the ground
    const look = new THREE.Vector3(me.position.x, me.position.y + 1.6, me.position.z);
    const offset = new THREE.Vector3(Math.sin(this.yaw) * Math.cos(this.pitch), Math.sin(this.pitch), Math.cos(this.yaw) * Math.cos(this.pitch)).multiplyScalar(this.distance);
    const eye = look.clone().add(offset);

    eye.y = Math.max(eye.y, heightAt(eye.x, eye.z) + 1, 0.8);
    this.camera.position.lerp(eye, this.placed ? 1 - Math.exp(-delta * 10) : 1);
    this.placed = true;
    this.camera.lookAt(look);

    this.sun.position.set(me.position.x + 60, 90, me.position.z + 40);
    this.sun.target.position.copy(me.position);
  }
}
