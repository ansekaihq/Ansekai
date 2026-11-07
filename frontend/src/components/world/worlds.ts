import * as THREE from "three";
import { RoundedBoxGeometry } from "three/addons/geometries/RoundedBoxGeometry.js";

// A world builds itself into a group and moves on every frame
export type World = {
  group: THREE.Group;
  distance: number;
  height: number;
  update: (seconds: number, look: { x: number; y: number }) => void;
};

function blockTexture(loader: THREE.TextureLoader, name: string) {
  const texture = loader.load(`/textures/${name}.png`);

  texture.magFilter = THREE.NearestFilter;
  texture.minFilter = THREE.NearestFilter;
  texture.colorSpace = THREE.SRGBColorSpace;

  return texture;
}

// Sandbox: a floating island of blocks
export function buildBlocks(): World {
  const group = new THREE.Group();
  const loader = new THREE.TextureLoader();
  const dirt = new THREE.MeshLambertMaterial({ map: blockTexture(loader, "dirt") });
  const grass = new THREE.MeshLambertMaterial({ map: blockTexture(loader, "grass") });
  const stone = new THREE.MeshLambertMaterial({ map: blockTexture(loader, "stone") });
  const radius = 9;
  const positions = { grass: [] as number[][], dirt: [] as number[][], stone: [] as number[][] };

  for (let x = -radius; x <= radius; x++) {
    for (let z = -radius; z <= radius; z++) {
      const distance = Math.hypot(x, z);

      if (distance > radius - 0.5) {
        continue;
      }

      const top = Math.round((Math.sin(x * 0.55) + Math.cos(z * 0.45)) * 0.9);
      const depth = Math.floor((radius - distance) * 0.8 + Math.abs(Math.sin(x * 1.7 + z * 2.3)) * 2);

      for (let y = 0; y <= depth; y++) {
        positions[y === 0 ? "grass" : y < 3 ? "dirt" : "stone"].push([x, top - y, z]);
      }
    }
  }

  const geometry = new THREE.BoxGeometry(1, 1, 1);
  const matrix = new THREE.Matrix4();
  const materials = { grass: [dirt, dirt, grass, dirt, dirt, dirt], dirt, stone };

  for (const type of ["grass", "dirt", "stone"] as const) {
    const mesh = new THREE.InstancedMesh(geometry, materials[type], positions[type].length);

    positions[type].forEach(([x, y, z], index) => {
      matrix.setPosition(x, y, z);
      mesh.setMatrixAt(index, matrix);
    });

    group.add(mesh);
  }

  const trunk = new THREE.MeshLambertMaterial({ color: 0x6d4a2c });
  const leaf = new THREE.MeshLambertMaterial({ color: 0x4d8f3c });

  for (const [x, z] of [[-4, -3], [4, -4], [3, 4]]) {
    const wood = new THREE.Mesh(new THREE.BoxGeometry(1, 3, 1), trunk);
    const crown = new THREE.Mesh(new THREE.BoxGeometry(3, 2, 3), leaf);
    const peak = new THREE.Mesh(new THREE.BoxGeometry(2, 1, 2), leaf);

    wood.position.set(x, 2.5, z);
    crown.position.set(x, 5, z);
    peak.position.set(x, 6.5, z);
    group.add(wood, crown, peak);
  }

  return {
    group,
    distance: 34,
    height: 11,
    update: (seconds, look) => {
      group.rotation.y = -0.6 + seconds * 0.12 + look.x * 0.5;
      group.position.y = Math.sin(seconds * 0.8) * 0.4;
    },
  };
}

// Arcade racer: a car on an endless neon road toward a low sun
export function buildRacer(): World {
  const group = new THREE.Group();

  const road = new THREE.Mesh(new THREE.PlaneGeometry(14, 160), new THREE.MeshStandardMaterial({ color: 0x1a1230, roughness: 0.4 }));
  road.rotation.x = -Math.PI / 2;
  road.position.z = -50;

  const ground = new THREE.Mesh(new THREE.PlaneGeometry(240, 200), new THREE.MeshStandardMaterial({ color: 0x24103f, roughness: 0.9 }));
  ground.rotation.x = -Math.PI / 2;
  ground.position.set(0, -0.05, -50);

  const sun = new THREE.Mesh(new THREE.CircleGeometry(20, 64), new THREE.MeshBasicMaterial({ color: 0xff5fa2 }));
  sun.position.set(0, 7, -110);

  const lines: THREE.Mesh[] = [];
  const lineMaterial = new THREE.MeshBasicMaterial({ color: 0xffd34d });

  for (let index = 0; index < 18; index++) {
    const line = new THREE.Mesh(new THREE.BoxGeometry(0.3, 0.02, 3), lineMaterial);
    line.position.z = 20 - index * 9;
    lines.push(line);
    group.add(line);
  }

  const posts: THREE.Mesh[] = [];
  const postMaterial = new THREE.MeshBasicMaterial({ color: 0x6ee7ff });

  for (let index = 0; index < 20; index++) {
    const post = new THREE.Mesh(new THREE.CapsuleGeometry(0.16, 2, 6, 12), postMaterial);
    post.position.set(index % 2 ? 9 : -9, 1.2, 20 - index * 8);
    posts.push(post);
    group.add(post);
  }

  const car = new THREE.Group();
  const paint = new THREE.MeshStandardMaterial({ color: 0xff3d6e, roughness: 0.25, metalness: 0.3 });
  const glass = new THREE.MeshStandardMaterial({ color: 0x1b2a4a, roughness: 0.1 });
  const tire = new THREE.MeshStandardMaterial({ color: 0x14141a, roughness: 0.8 });

  const chassis = new THREE.Mesh(new RoundedBoxGeometry(2.6, 0.75, 5, 6, 0.32), paint);
  chassis.position.y = 0.7;

  const cabin = new THREE.Mesh(new RoundedBoxGeometry(2.1, 0.75, 2.3, 6, 0.34), glass);
  cabin.position.set(0, 1.3, 0.1);

  car.add(chassis, cabin);

  const wheels: THREE.Mesh[] = [];

  for (const [x, z] of [[-1.3, 1.6], [1.3, 1.6], [-1.3, -1.6], [1.3, -1.6]]) {
    const wheel = new THREE.Mesh(new THREE.CylinderGeometry(0.46, 0.46, 0.4, 32), tire);
    wheel.rotation.z = Math.PI / 2;
    wheel.position.set(x, 0.46, z);
    wheels.push(wheel);
    car.add(wheel);
  }

  group.add(ground, road, sun, car);

  return {
    group,
    distance: 24,
    height: 7,
    update: (seconds, look) => {
      lines.forEach((line, index) => {
        line.position.z = 22 - (((index * 9 - seconds * 42) % 162) + 162) % 162;
      });

      posts.forEach((post, index) => {
        post.position.z = 22 - (((index * 8 - seconds * 42) % 160) + 160) % 160;
      });

      car.position.x = Math.sin(seconds * 0.9) * 2.4 + look.x * 3;
      car.rotation.y = Math.PI + Math.cos(seconds * 0.9) * -0.14;
      car.rotation.z = Math.cos(seconds * 0.9) * 0.03;
    },
  };
}

// Space shooter: a little ship passing a ringed planet
export function buildSpace(): World {
  const group = new THREE.Group();

  const points = new Float32Array(1200);

  for (let index = 0; index < points.length; index++) {
    points[index] = (Math.random() - 0.5) * 140;
  }

  const starGeometry = new THREE.BufferGeometry();
  starGeometry.setAttribute("position", new THREE.BufferAttribute(points, 3));

  const stars = new THREE.Points(starGeometry, new THREE.PointsMaterial({ color: 0xffffff, size: 0.28 }));

  const planet = new THREE.Mesh(new THREE.SphereGeometry(8, 64, 64), new THREE.MeshStandardMaterial({ color: 0x6a5cff, roughness: 0.75 }));
  planet.position.set(8, 1, -8);

  const ring = new THREE.Mesh(new THREE.TorusGeometry(12.5, 0.55, 8, 96), new THREE.MeshStandardMaterial({ color: 0xffd39b, roughness: 0.5 }));
  ring.position.copy(planet.position);
  ring.rotation.set(1.3, 0.25, 0);
  ring.scale.z = 0.25;

  const ship = new THREE.Group();
  const hull = new THREE.MeshStandardMaterial({ color: 0xf1f3fa, roughness: 0.3, metalness: 0.2 });
  const accent = new THREE.MeshStandardMaterial({ color: 0xff5f6d, roughness: 0.4 });
  const flame = new THREE.MeshBasicMaterial({ color: 0x7fe9ff });

  const body = new THREE.Mesh(new THREE.CapsuleGeometry(0.7, 2.6, 12, 32), hull);
  body.rotation.x = Math.PI / 2;

  const nose = new THREE.Mesh(new THREE.SphereGeometry(0.48, 24, 24), new THREE.MeshStandardMaterial({ color: 0x24305e, roughness: 0.1 }));
  nose.position.set(0, 0.42, 0.7);

  const wings = new THREE.Mesh(new RoundedBoxGeometry(4.6, 0.16, 1.2, 4, 0.08), accent);
  wings.position.z = -0.7;

  const trail = new THREE.Mesh(new THREE.ConeGeometry(0.42, 2.2, 24), flame);
  trail.rotation.x = -Math.PI / 2;
  trail.position.z = -2.9;

  ship.add(body, nose, wings, trail);
  ship.position.set(-5, 0, 6);
  ship.rotation.y = 0.9;

  group.add(stars, planet, ring, ship);

  return {
    group,
    distance: 32,
    height: 3,
    update: (seconds, look) => {
      planet.rotation.y = seconds * 0.08;
      stars.rotation.y = seconds * 0.006;

      ship.position.y = Math.sin(seconds * 1.2) * 1.2 - look.y * 3;
      ship.position.x = -5 + look.x * 4;
      ship.rotation.z = Math.sin(seconds * 1.2) * 0.25;
      trail.scale.y = 1 + Math.sin(seconds * 24) * 0.2;
    },
  };
}

// Fantasy: a small kingdom on a green hill
export function buildKingdom(): World {
  const group = new THREE.Group();
  const stone = new THREE.MeshStandardMaterial({ color: 0xd9d3c7, roughness: 0.8 });
  const roof = new THREE.MeshStandardMaterial({ color: 0x3f6fd8, roughness: 0.6 });
  const flag = new THREE.MeshStandardMaterial({ color: 0xffc23d, roughness: 0.6, side: THREE.DoubleSide });

  const hill = new THREE.Mesh(new THREE.SphereGeometry(16, 64, 32), new THREE.MeshStandardMaterial({ color: 0x69b34c, roughness: 0.9 }));
  hill.position.y = -11;
  hill.scale.y = 0.72;

  const keep = new THREE.Mesh(new THREE.CylinderGeometry(2.4, 2.8, 6, 32), stone);
  keep.position.y = 3.2;

  const top = new THREE.Mesh(new THREE.ConeGeometry(3, 3.4, 32), roof);
  top.position.y = 7.9;

  group.add(hill, keep, top);

  const flags: THREE.Mesh[] = [];

  for (const [x, z, height] of [[-5.2, 1, 4.5], [5.2, 1, 4.5], [-3.2, -4, 3.6], [3.4, -4, 3.6]]) {
    const tower = new THREE.Mesh(new THREE.CylinderGeometry(1.15, 1.3, height, 24), stone);
    const cap = new THREE.Mesh(new THREE.ConeGeometry(1.5, 2.2, 24), roof);
    const banner = new THREE.Mesh(new THREE.PlaneGeometry(1, 0.6), flag);

    tower.position.set(x, height / 2 + 0.2, z);
    cap.position.set(x, height + 1.3, z);
    banner.position.set(x + 0.55, height + 3, z);
    flags.push(banner);

    group.add(tower, cap, banner);
  }

  const clouds: THREE.Group[] = [];
  const white = new THREE.MeshStandardMaterial({ color: 0xffffff, roughness: 1 });

  for (const [x, y, z] of [[-13, 9, -4], [12, 11, -6]]) {
    const cloud = new THREE.Group();

    for (const [dx, size] of [[-1.6, 1.2], [0, 1.8], [1.7, 1.3]]) {
      const puff = new THREE.Mesh(new THREE.SphereGeometry(size, 24, 24), white);
      puff.position.x = dx;
      cloud.add(puff);
    }

    cloud.position.set(x, y, z);
    clouds.push(cloud);
    group.add(cloud);
  }

  return {
    group,
    distance: 34,
    height: 8,
    update: (seconds, look) => {
      group.rotation.y = Math.sin(seconds * 0.25) * 0.25 + look.x * 0.4;

      flags.forEach((banner, index) => {
        banner.scale.y = 1 + Math.sin(seconds * 6 + index) * 0.15;
      });

      clouds.forEach((cloud, index) => {
        cloud.position.x += Math.sin(seconds * 0.3 + index) * 0.006;
      });
    },
  };
}
