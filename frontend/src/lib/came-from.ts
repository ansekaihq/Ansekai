// The short name in the link somebody came with, like news in /?from=news. The admin sees which links bring accounts, nobody else hears of it.
// It lives in the memory of the page alone until a sign up takes it along: nothing is kept in the browser, and a tab that closes forgot it
const shape = /^[a-z0-9-]{1,32}$/;

let kept = "";

export function labelIn(address: string): string {
  const label = URL.canParse(address) ? (new URL(address).searchParams.get("from") ?? "") : "";

  return shape.test(label) ? label : "";
}

// The first link counts. A page of the site that opens in a tab of its own has the label in the address it was opened from
export function cameFrom(): string {
  if (typeof window !== "undefined" && !kept) {
    const before = document.referrer.startsWith(`${window.location.origin}/`) ? document.referrer : "";

    kept = labelIn(window.location.href) || labelIn(before);
  }

  return kept;
}
