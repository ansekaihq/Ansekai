import * as THREE from "three";

const count = 110000;
const radius = 1.3;
const land = -0.06; // Noise above this is land

const vertexShader = /* glsl */ `
  uniform float uTime;
  uniform float uFall;
  uniform float uDisk;
  uniform float uGlobe;
  uniform float uTurn;
  uniform float uPixel;

  attribute vec3 aRain;
  attribute vec3 aDisk;
  attribute vec3 aTone;
  attribute vec3 aColor;
  attribute float aSeed;

  varying vec3 vColor;

  mat3 aroundY(float angle) {
    float c = cos(angle);
    float s = sin(angle);
    return mat3(c, 0.0, -s, 0.0, 1.0, 0.0, s, 0.0, c);
  }

  mat3 aroundX(float angle) {
    float c = cos(angle);
    float s = sin(angle);
    return mat3(1.0, 0.0, 0.0, 0.0, c, s, 0.0, -s, c);
  }

  void main() {
    float toDisk = smoothstep(aSeed * 0.45, aSeed * 0.45 + 0.55, uDisk);
    float toGlobe = smoothstep(aSeed * 0.45, aSeed * 0.45 + 0.55, uGlobe);

    vec3 rain = aRain;
    rain.y = mod(aRain.y - uFall - uTime * (0.04 + aSeed * 0.08) + 4.0, 8.0) - 4.0;

    vec3 disk = aroundX(0.95) * aroundY(uTime * 0.07 + uFall * 0.25) * aDisk;
    vec3 globe = aroundX(0.32) * aroundY(uTurn) * position;

    vec3 place = mix(mix(rain, disk, toDisk), globe, toGlobe);

    // Each point drifts off its line on the way between two shapes
    float flight = sin(toDisk * 3.14159) + sin(toGlobe * 3.14159);
    place += vec3(sin(aSeed * 41.0 + uTime), cos(aSeed * 27.0 + uTime * 0.8), sin(aSeed * 63.0)) * flight * 0.4;

    vec4 view = modelViewMatrix * vec4(place, 1.0);

    // The far side of the globe stays as a faint glow behind the near side
    float facing = mix(1.0, 0.12 + smoothstep(-0.2, 0.6, globe.z / length(globe)) * 0.88, toGlobe);

    vColor = mix(aTone, aColor, toGlobe) * facing;

    gl_PointSize = mix(1.7 + aSeed * 3.4, 2.6, toGlobe) * uPixel * (5.6 / -view.z);
    gl_Position = projectionMatrix * view;
  }
`;

const fragmentShader = /* glsl */ `
  varying vec3 vColor;

  void main() {
    float reach = length(gl_PointCoord - 0.5);

    if (reach > 0.5) {
      discard;
    }

    gl_FragColor = vec4(vColor * smoothstep(0.5, 0.05, reach) * 0.85, 1.0);
  }
`;

const tones = [new THREE.Color("#ffb347"), new THREE.Color("#ff5f8f"), new THREE.Color("#6a5cff"), new THREE.Color("#35d6e0")];

const sea = new THREE.Color("#2c43b4");
const shore = new THREE.Color("#35d6e0");
const peak = new THREE.Color("#a78bff");
const regionLight = new THREE.Color("#ffc46b").multiplyScalar(3);

function tone(along: number) {
  const place = Math.min(along, 0.999) * (tones.length - 1);
  const index = Math.floor(place);

  return tones[index].clone().lerp(tones[index + 1], place - index);
}

// Layered waves over a sphere, enough to read as continents
function terrain(x: number, y: number, z: number) {
  return (
    Math.sin(x * 2.1 + 1.3) * Math.cos(y * 2.7 + 0.4) * Math.sin(z * 2.3 + 2.1) * 0.6 +
    Math.sin(x * 4.7 + y * 3.1) * Math.cos(z * 4.3 + 1.7) * 0.28 +
    Math.sin(y * 8.9 + z * 7.3) * Math.cos(x * 9.7) * 0.2
  );
}

// Points that fall as rain, gather into a galaxy and settle as a globe of regions
export function buildField() {
  const globe = new Float32Array(count * 3);
  const colors = new Float32Array(count * 3);
  const rain = new Float32Array(count * 3);
  const disk = new Float32Array(count * 3);
  const shades = new Float32Array(count * 3);
  const seeds = new Float32Array(count);

  for (let index = 0; index < count; index++) {
    const three = index * 3;

    // An even spiral over the sphere, dots at sea are mostly moved onto land
    let height = 1 - (2 * index + 1) / count;
    let spin = index * 2.39996;
    let ground = terrain(Math.cos(spin) * Math.sqrt(1 - height * height), height, Math.sin(spin) * Math.sqrt(1 - height * height));

    for (let tries = 0; ground < land && Math.random() < 0.9 && tries < 12; tries++) {
      height = Math.random() * 2 - 1;
      spin = Math.random() * Math.PI * 2;
      ground = terrain(Math.cos(spin) * Math.sqrt(1 - height * height), height, Math.sin(spin) * Math.sqrt(1 - height * height));
    }

    const ring = Math.sqrt(1 - height * height);

    globe[three] = Math.cos(spin) * ring * radius;
    globe[three + 1] = height * radius;
    globe[three + 2] = Math.sin(spin) * ring * radius;

    (ground < land ? sea : shore.clone().lerp(peak, Math.min((ground - land) * 1.8, 1))).toArray(colors, three);

    // A few bright dots stand for server regions
    if (ground >= land && Math.random() < 0.0012) {
      regionLight.toArray(colors, three);
    }

    rain[three] = (Math.random() - 0.5) * 14;
    rain[three + 1] = (Math.random() - 0.5) * 8;
    rain[three + 2] = Math.random() * 4.5 - 3;

    const out = Math.pow(Math.random(), 0.6);
    const arm = Math.floor(Math.random() * 3) * ((Math.PI * 2) / 3);
    const angle = arm + out * 5.5 + (Math.random() - 0.5) * (0.9 - out * 0.5);

    disk[three] = Math.cos(angle) * out * 2.9;
    disk[three + 1] = (Math.random() - 0.5) * 0.28 * (1.1 - out);
    disk[three + 2] = Math.sin(angle) * out * 2.9;

    tone(out).toArray(shades, three);
    seeds[index] = Math.random();
  }

  const geometry = new THREE.BufferGeometry();

  geometry.setAttribute("position", new THREE.BufferAttribute(globe, 3));
  geometry.setAttribute("aColor", new THREE.BufferAttribute(colors, 3));
  geometry.setAttribute("aRain", new THREE.BufferAttribute(rain, 3));
  geometry.setAttribute("aDisk", new THREE.BufferAttribute(disk, 3));
  geometry.setAttribute("aTone", new THREE.BufferAttribute(shades, 3));
  geometry.setAttribute("aSeed", new THREE.BufferAttribute(seeds, 1));

  const material = new THREE.ShaderMaterial({
    vertexShader,
    fragmentShader,
    transparent: true,
    depthWrite: false,
    blending: THREE.AdditiveBlending,
    uniforms: {
      uTime: { value: 0 },
      uFall: { value: 0 },
      uDisk: { value: 0 },
      uGlobe: { value: 0 },
      uTurn: { value: 0 },
      uPixel: { value: 1 },
    },
  });

  const points = new THREE.Points(geometry, material);
  points.frustumCulled = false;

  return { points, material };
}
