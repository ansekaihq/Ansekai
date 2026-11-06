"use client";

import { useEffect, useState } from "react";

type Hello = {
  message: string;
};

export default function Home() {
  const [message, setMessage] = useState("Connecting to the backend...");

  useEffect(() => {
    fetch("/api/hello")
      .then((response) => {
        if (!response.ok) {
          throw new Error(`status ${response.status}`);
        }

        return response.json() as Promise<Hello>;
      })
      .then((hello) => setMessage(hello.message))
      .catch((error: Error) => setMessage(`Backend is not reachable: ${error.message}`));
  }, []);

  return (
    <main>
      <h1>Anteiku</h1>
      <p>{message}</p>
    </main>
  );
}
