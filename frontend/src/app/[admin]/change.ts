import type { LockedState } from "@/lib/site-fetch";

// What the server said to a change. Cancelled means that the admin closed the question for the codes: nothing happened and nothing has to be told
export type AdminAnswer<Body = unknown> = { ok: boolean; cancelled: boolean; status: number; body: (Body & { error?: string; retryAfter?: number }) | null };

export type Change = {
  path: string; // The whole path, the server keeps the codes for exactly this one
  body: object | Blob;
  type?: string; // Of a file
  onProgress?: (sent: number) => void; // Bytes of a file that are on their way
};

export const cancelledAnswer: AdminAnswer<never> = { ok: false, cancelled: true, status: 0, body: null };

// Every request of the admin side goes over this file, `npm test` looks that none is made past it

// Reads one thing. Status 0 says that nobody answered, a read that was called off is cancelled
export function sendRead<Body>(adminPath: string, path: string, signal?: AbortSignal): Promise<AdminAnswer<Body>> {
  return fetch(path, { headers: { "X-Ansekai-Admin": adminPath }, cache: "no-store", signal }).then(
    async (response) => {
      const body = (await response.json().catch(() => null)) as AdminAnswer<Body>["body"];

      return signal?.aborted ? cancelledAnswer : { ok: response.ok, cancelled: false, status: response.status, body };
    },
    () => (signal?.aborted ? cancelledAnswer : { ok: false, cancelled: false, status: 0, body: null }),
  );
}

// One request as it is, without questions. Status 0 says that nobody answered. Only the old way of the browser tells how far a file is
export function sendChange<Body>(adminPath: string, { path, body, type, onProgress }: Change, confirm = ""): Promise<AdminAnswer<Body>> {
  const file = body instanceof Blob;
  const headers: Record<string, string> = {
    "X-Ansekai-Admin": adminPath,
    "Content-Type": file ? (type ?? body.type) : "application/json",
    ...(confirm ? { "X-Ansekai-Confirm": confirm } : {}),
  };
  const nobody: AdminAnswer<Body> = { ok: false, cancelled: false, status: 0, body: null };

  if (file && onProgress) {
    return new Promise((resolve) => {
      const request = new XMLHttpRequest();

      request.open("POST", path);
      Object.entries(headers).forEach(([name, value]) => request.setRequestHeader(name, value));
      request.responseType = "json";
      request.upload.onprogress = (event) => onProgress(event.loaded);
      request.onerror = () => resolve(nobody);
      request.onload = () => resolve({ ok: request.status >= 200 && request.status < 300, cancelled: false, status: request.status, body: request.response as AdminAnswer<Body>["body"] });
      request.send(body);
    });
  }

  return fetch(path, { method: "POST", headers, body: file ? body : JSON.stringify(body), cache: "no-store" }).then(
    async (response) => ({ ok: response.ok, cancelled: false, status: response.status, body: (await response.json().catch(() => null)) as AdminAnswer<Body>["body"] }),
    () => nobody,
  );
}

// A session that was open longer than its hours finds nothing under any path of the admin side, this says whether that is the reason
export async function lockedState(adminPath: string): Promise<LockedState | null> {
  const { ok, body } = await sendRead<LockedState | { locked?: false }>(adminPath, "/api/admin/state");

  return ok && body?.locked ? body : null;
}
