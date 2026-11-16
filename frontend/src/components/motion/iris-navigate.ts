export const irisEvent = "ansekai:iris";

export type IrisRequest = {
  href: string;
};

// Leaves the page from code, the way a clicked link leaves it, and reloads the session state
export function irisNavigate(href: string) {
  window.dispatchEvent(new CustomEvent<IrisRequest>(irisEvent, { detail: { href } }));
}
