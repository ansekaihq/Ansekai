"use client";

import { useEffect, useRef, useState } from "react";

import { readWorld, type WorldBody } from "@/lib/world-file";

import styles from "../../game.module.css";

// Every line of still collision has one color, light on the dark console, and what moves has the color of the brand
const lineColor = 0xc9c3e6;
const movingColor = 0x9b8cff;

// Draws the file of a version: every body in its place, turned by its rotation; drag to turn around, scroll to come closer
export function WorldScene({ url, onBodies }: { url: string; onBodies?: (bodies: WorldBody[]) => void }) {
  const host = useRef<HTMLDivElement>(null);
  const [problem, setProblem] = useState<string | null>(null);

  useEffect(() => {
    let stopped = false;
    let cleanup = () => {};

    (async () => {
      const [THREE, { OrbitControls }, { ConvexGeometry }] = await Promise.all([
        import("three"),
        import("three/examples/jsm/controls/OrbitControls.js"),
        import("three/examples/jsm/geometries/ConvexGeometry.js"),
      ]);
      const response = await fetch(url);

      if (!response.ok || stopped || !host.current) {
        setProblem(response.ok ? null : "The file of this version couldn't be read.");
        return;
      }

      const bodies = readWorld(await response.arrayBuffer());
      const element = host.current;
      const renderer = new THREE.WebGLRenderer({ antialias: true });
      const scene = new THREE.Scene();
      const camera = new THREE.PerspectiveCamera(50, 1, 0.1, 5000);
      const controls = new OrbitControls(camera, renderer.domElement);
      const bounds = new THREE.Box3();

      onBodies?.(bodies);
      renderer.setPixelRatio(Math.min(window.devicePixelRatio, 2));
      renderer.setClearColor(0x17151f); // The color of the console it sits in
      element.appendChild(renderer.domElement);
      for (const body of bodies) {
        const shape = body.shape;
        let geometry: import("three").BufferGeometry;

        switch (shape.type) {
          case "box":
            geometry = new THREE.BoxGeometry(shape.halfExtents[0] * 2, shape.halfExtents[1] * 2, shape.halfExtents[2] * 2);
            break;
          case "sphere":
            geometry = new THREE.SphereGeometry(shape.radius, 16, 10);
            break;
          case "capsule":
            geometry = new THREE.CapsuleGeometry(shape.radius, shape.halfHeight * 2, 4, 12);
            break;
          case "cylinder":
            geometry = new THREE.CylinderGeometry(shape.radius, shape.radius, shape.halfHeight * 2, 16, 1);
            break;
          case "convex": {
            const points = [];

            for (let index = 0; index < shape.points.length; index += 3) {
              points.push(new THREE.Vector3(shape.points[index], shape.points[index + 1], shape.points[index + 2]));
            }

            geometry = new ConvexGeometry(points);
            break;
          }
          case "mesh":
            geometry = new THREE.BufferGeometry();
            geometry.setAttribute("position", new THREE.BufferAttribute(shape.vertices, 3));
            geometry.setIndex(new THREE.BufferAttribute(shape.indices, 1));
            geometry.computeVertexNormals();
            break;
          case "heightfield": {
            // Row z, column x from the corner of the body, the height of a sample times the scale in y
            const positions = new Float32Array(shape.size * shape.size * 3);
            const indices: number[] = [];

            for (let z = 0; z < shape.size; z++) {
              for (let x = 0; x < shape.size; x++) {
                const at = (z * shape.size + x) * 3;

                positions[at] = x * shape.scale[0];
                positions[at + 1] = shape.samples[z * shape.size + x] * shape.scale[1];
                positions[at + 2] = z * shape.scale[2];

                if (x + 1 < shape.size && z + 1 < shape.size) {
                  const corner = z * shape.size + x;

                  indices.push(corner, corner + shape.size, corner + 1, corner + 1, corner + shape.size, corner + shape.size + 1);
                }
              }
            }

            geometry = new THREE.BufferGeometry();
            geometry.setAttribute("position", new THREE.BufferAttribute(positions, 3));
            geometry.setIndex(indices);
            geometry.computeVertexNormals();
            break;
          }
        }

        // Collision is drawn like the gizmos of an engine: the edges of its polygons, nothing filled, so what is behind and inside shows too.
        // Only edges between faces that turn, the diagonal that cuts a flat side in two triangles isn't one
        const mesh = new THREE.LineSegments(new THREE.EdgesGeometry(geometry, 1), new THREE.LineBasicMaterial({ color: body.motion ? movingColor : lineColor, transparent: true, opacity: body.motion ? 1 : 0.85 }));

        geometry.dispose();
        mesh.position.set(...body.position);
        mesh.quaternion.set(...body.rotation);
        mesh.userData.name = body.name;
        scene.add(mesh);
        bounds.expandByObject(mesh);
      }

      // The camera looks at the whole world from above at an angle, far enough that all of it fits
      const center = bounds.isEmpty() ? new THREE.Vector3() : bounds.getCenter(new THREE.Vector3());
      const radius = bounds.isEmpty() ? 10 : bounds.getSize(new THREE.Vector3()).length() / 2;
      const grid = new THREE.GridHelper(Math.ceil(radius * 3), Math.ceil(radius * 3) / 2, 0x4b4560, 0x2c2838);

      grid.position.y = bounds.isEmpty() ? 0 : bounds.min.y - 0.01;
      scene.add(grid);
      camera.position.copy(center).add(new THREE.Vector3(radius * 0.9, radius * 0.8, radius * 1.1));
      controls.target.copy(center);
      controls.enableDamping = true;
      controls.update();

      const resize = () => {
        const { clientWidth, clientHeight } = element;

        renderer.setSize(clientWidth, clientHeight, false);
        camera.aspect = clientWidth / Math.max(clientHeight, 1);
        camera.updateProjectionMatrix();
      };
      const observer = new ResizeObserver(resize);

      observer.observe(element);
      resize();
      renderer.setAnimationLoop(() => {
        controls.update();
        renderer.render(scene, camera);
      });

      cleanup = () => {
        observer.disconnect();
        renderer.setAnimationLoop(null);
        controls.dispose();
        scene.traverse((object) => {
          const mesh = object as { geometry?: { dispose(): void }; material?: { dispose(): void } };

          mesh.geometry?.dispose();
          mesh.material?.dispose();
        });
        renderer.dispose();
        renderer.forceContextLoss();
        renderer.domElement.remove();
      };
    })().catch(() => setProblem("This world couldn't be drawn."));

    return () => {
      stopped = true;
      cleanup();
    };
  }, [url, onBodies]);

  return (
    <div ref={host} className={styles.worldScene}>
      {problem && <p className={styles.codeError}>{problem}</p>}
    </div>
  );
}
