// Paddle.js, the checkout of Paddle in the page: it takes the card, so no card ever reaches this site or the backend
// It loads from the CDN of Paddle only, as Paddle asks, and initializes once for the page

type PaddleEvent = { name?: string; data?: unknown };

type Paddle = {
  Environment: { set(environment: "sandbox" | "production"): void };
  Initialize(options: { token: string; eventCallback?: (event: PaddleEvent) => void }): void;
  Checkout: { open(options: { transactionId: string; settings?: Record<string, string | boolean> }): void; close(): void };
};

declare global {
  interface Window {
    Paddle?: Paddle;
  }
}

const scriptUrl = "https://cdn.paddle.com/paddle/v2/paddle.js";
const listeners = new Set<(event: PaddleEvent) => void>();
let loading: Promise<Paddle> | null = null;

// Load and initialize Paddle.js, the events of every checkout on the page go to whoever listens
export function loadPaddle(environment: "sandbox" | "production", token: string): Promise<Paddle> {
  loading ??= new Promise<Paddle>((resolve, reject) => {
    const ready = () => {
      const paddle = window.Paddle;

      if (!paddle) {
        reject(new Error("Paddle.js didn't load"));
        return;
      }

      if (environment === "sandbox") {
        paddle.Environment.set("sandbox");
      }

      paddle.Initialize({ token, eventCallback: (event) => listeners.forEach((listener) => listener(event)) });
      resolve(paddle);
    };

    if (window.Paddle) {
      ready();
      return;
    }

    const script = document.createElement("script");

    script.src = scriptUrl;
    script.async = true;
    script.onload = ready;
    script.onerror = () => {
      loading = null;
      reject(new Error("Paddle.js didn't load"));
    };
    document.head.appendChild(script);
  });

  return loading;
}

export function onPaddleEvent(listener: (event: PaddleEvent) => void) {
  listeners.add(listener);

  return () => {
    listeners.delete(listener);
  };
}
