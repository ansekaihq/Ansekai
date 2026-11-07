import * as THREE from "three";
import { RoundedBoxGeometry } from "three/addons/geometries/RoundedBoxGeometry.js";

export type Hero = "bean" | "slime" | "robot" | "blocky";
export type Pose = "idle" | "wave";

// A character is a group, the part that looks at the pointer and its own idle motion
export type Figure = {
  group: THREE.Group;
  head: THREE.Object3D;
  animate: (seconds: number, pose: Pose) => void;
};

function soft(color: number) {
  return new THREE.MeshStandardMaterial({ color, roughness: 0.55 });
}

function eyes(parent: THREE.Object3D, y: number, z: number, gap: number, size: number) {
  const white = new THREE.MeshStandardMaterial({ color: 0xffffff, roughness: 0.3 });
  const dark = new THREE.MeshStandardMaterial({ color: 0x1b1a22, roughness: 0.2 });

  for (const side of [-1, 1]) {
    const eye = new THREE.Mesh(new THREE.SphereGeometry(size, 24, 24), white);
    const pupil = new THREE.Mesh(new THREE.SphereGeometry(size * 0.55, 20, 20), dark);

    eye.position.set(side * gap, y, z);
    pupil.position.set(side * gap, y, z + size * 0.6);
    parent.add(eye, pupil);
  }
}

// A round jelly friend in a party hat, for the party game crowd
function buildBean(): Figure {
  const group = new THREE.Group();
  const skin = soft(0xff7a59);
  const body = new THREE.Mesh(new THREE.SphereGeometry(1.05, 48, 48), skin);

  body.position.y = 1.25;
  body.scale.y = 1.12;

  const head = new THREE.Group();
  head.position.y = 1.65;

  eyes(head, 0.05, 0.76, 0.3, 0.17);

  const hat = new THREE.Mesh(new THREE.ConeGeometry(0.42, 0.85, 32), soft(0x5b4bff));
  const pom = new THREE.Mesh(new THREE.SphereGeometry(0.15, 20, 20), soft(0xffd24d));

  hat.position.y = 0.95;
  pom.position.y = 1.4;
  head.add(hat, pom);

  const left = new THREE.Mesh(new THREE.SphereGeometry(0.24, 20, 20), skin);
  const right = left.clone();
  left.position.set(-1.1, 1.15, 0);
  right.position.set(1.1, 1.15, 0);

  const footMaterial = soft(0x3b2a5e);
  const footLeft = new THREE.Mesh(new THREE.SphereGeometry(0.3, 20, 20), footMaterial);
  const footRight = footLeft.clone();
  footLeft.position.set(-0.4, 0.18, 0.1);
  footRight.position.set(0.4, 0.18, 0.1);

  group.add(body, head, left, right, footLeft, footRight);

  return {
    group,
    head,
    animate: (seconds, pose) => {
      group.scale.y = 1 + Math.sin(seconds * 3) * 0.02;
      right.position.y = pose === "wave" ? 1.95 + Math.sin(seconds * 9) * 0.14 : 1.15;
    },
  };
}

// A wobbling drop from every fantasy field
function buildSlime(): Figure {
  const group = new THREE.Group();
  const material = new THREE.MeshPhysicalMaterial({ color: 0x4fc3f7, roughness: 0.15, transmission: 0.25, thickness: 1, clearcoat: 1 });
  const body = new THREE.Mesh(new THREE.SphereGeometry(1.25, 48, 48), material);

  body.position.y = 1.1;
  body.scale.set(1.1, 0.85, 1.05);

  const head = new THREE.Group();
  head.position.y = 1.35;
  eyes(head, 0, 1.1, 0.42, 0.17);

  group.add(body, head);

  return {
    group,
    head,
    animate: (seconds) => {
      const squash = Math.sin(seconds * 2.6) * 0.06;

      body.scale.set(1.1 + squash, 0.85 - squash, 1.05 + squash);
    },
  };
}

// A small rounded mech for the science fiction crowd
function buildRobot(): Figure {
  const group = new THREE.Group();
  const shell = soft(0xe8ecf4);
  const dark = soft(0x2b3350);
  const glow = new THREE.MeshStandardMaterial({ color: 0x7c5cff, emissive: 0x7c5cff, emissiveIntensity: 1.4 });

  const body = new THREE.Mesh(new RoundedBoxGeometry(1.5, 1.3, 1, 6, 0.3), shell);
  body.position.y = 1.15;

  const core = new THREE.Mesh(new THREE.SphereGeometry(0.17, 20, 20), glow);
  core.position.set(0, 1.2, 0.52);

  const head = new THREE.Group();
  head.position.y = 2.25;

  const skull = new THREE.Mesh(new RoundedBoxGeometry(1.3, 0.95, 1, 6, 0.32), shell);
  const screen = new THREE.Mesh(new RoundedBoxGeometry(1, 0.55, 0.1, 4, 0.05), dark);
  screen.position.z = 0.48;

  const antenna = new THREE.Mesh(new THREE.SphereGeometry(0.1, 16, 16), glow);
  antenna.position.y = 0.72;

  head.add(skull, screen, antenna);

  for (const side of [-1, 1]) {
    const eye = new THREE.Mesh(new THREE.CapsuleGeometry(0.06, 0.14, 6, 12), glow);
    eye.position.set(side * 0.24, 0, 0.55);
    head.add(eye);
  }

  const leftArm = new THREE.Mesh(new THREE.CapsuleGeometry(0.17, 0.6, 8, 16), dark);
  const rightArm = leftArm.clone();
  leftArm.position.set(-1, 1.15, 0);
  rightArm.position.set(1, 1.15, 0);

  const leftLeg = new THREE.Mesh(new THREE.CapsuleGeometry(0.2, 0.25, 8, 16), dark);
  const rightLeg = leftLeg.clone();
  leftLeg.position.set(-0.38, 0.3, 0);
  rightLeg.position.set(0.38, 0.3, 0);

  group.add(body, core, head, leftArm, rightArm, leftLeg, rightLeg);

  return {
    group,
    head,
    animate: (seconds) => {
      group.position.y = Math.sin(seconds * 2) * 0.04;
      glow.emissiveIntensity = 1.1 + Math.sin(seconds * 3) * 0.5;
    },
  };
}

// A figure made of boxes from the sandbox worlds, drawn from scratch
function buildBlocky(): Figure {
  const group = new THREE.Group();
  const skin = soft(0xd9a066);
  const shirt = soft(0x2fa98c);
  const legs = soft(0x3f4a63);

  const part = (width: number, height: number, depth: number, material: THREE.Material, x: number, y: number) => {
    const mesh = new THREE.Mesh(new THREE.BoxGeometry(width, height, depth), material);

    mesh.position.set(x, y, 0);

    return mesh;
  };

  const head = new THREE.Group();
  head.position.y = 2.4;

  const skull = part(0.8, 0.8, 0.8, skin, 0, 0.4);
  const hair = part(0.84, 0.25, 0.84, soft(0x5a3a22), 0, 0.72);

  head.add(skull, hair);

  for (const side of [-1, 1]) {
    const eye = new THREE.Mesh(new THREE.BoxGeometry(0.16, 0.1, 0.02), new THREE.MeshStandardMaterial({ color: 0x1b1a22 }));
    eye.position.set(side * 0.2, 0.42, 0.41);
    head.add(eye);
  }

  const leftArm = part(0.4, 1.2, 0.4, skin, -0.6, 1.8);
  const rightArm = part(0.4, 1.2, 0.4, skin, 0.6, 1.8);

  group.add(part(0.8, 1.2, 0.4, shirt, 0, 1.8), head, leftArm, rightArm, part(0.38, 1.2, 0.4, legs, -0.2, 0.6), part(0.38, 1.2, 0.4, legs, 0.2, 0.6));

  return {
    group,
    head,
    animate: (seconds) => {
      leftArm.rotation.x = Math.sin(seconds * 2) * 0.1;
      rightArm.rotation.x = -Math.sin(seconds * 2) * 0.1;
    },
  };
}

export function buildFigure(hero: Hero): Figure {
  switch (hero) {
    case "bean":
      return buildBean();
    case "slime":
      return buildSlime();
    case "robot":
      return buildRobot();
    case "blocky":
      return buildBlocky();
  }
}
