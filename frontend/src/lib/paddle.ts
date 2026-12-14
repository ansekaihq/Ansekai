// Paddle.js, the checkout of Paddle in the page: it takes the card, so no card ever reaches this site or the backend
// It loads from the CDN of Paddle only, as Paddle asks, and initializes once for the page

// What the checkout tells the page: the totals of checkout.loaded and checkout.updated, in the units of the currency
export type CheckoutTotals = { subtotal: number; tax: number; total: number };

export type PaddleEvent = {
  name?: string;
  data?: { currency_code?: string; totals?: CheckoutTotals; recurring_totals?: CheckoutTotals; items?: { trial_period?: { interval: string; frequency: number } | null }[] };
};

// The customer is made by the backend, the page gives its country and postal code so Paddle opens straight at the payment
// A balance opens with the transaction the backend made instead, its amount and customer are in it
export type CheckoutOptions =
  | {
      items: { priceId: string; quantity: number }[];
      customer: { id: string; address: { countryCode: string; postalCode?: string } };
      customData: Record<string, string>;
      settings: Record<string, string | boolean>;
    }
  | { transactionId: string; settings: Record<string, string | boolean> };

type Paddle = {
  Environment: { set(environment: "sandbox" | "production"): void };
  Initialize(options: { token: string; eventCallback?: (event: PaddleEvent) => void }): void;
  Checkout: { open(options: CheckoutOptions): void; close(): void };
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
