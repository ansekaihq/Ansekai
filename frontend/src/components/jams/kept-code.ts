import { isJamCode, isSlug } from "@/lib/jams";

const key = "ansekai-jam-code";

// Somebody may type a code in groups with spaces, an address and the tab keep it in one piece
export function plainCode(code: string) {
  return code.replace(/\s/g, "");
}

// The sign in with itch.io leaves this site and comes back without the code of the jam, so the tab keeps it meanwhile
export function keepCode(slug: string, code: string) {
  try {
    sessionStorage.setItem(key, `${slug} ${plainCode(code)}`);
  } catch {}
}

// Taken once, a code that was kept for another jam is of no use here
export function takeCode(slug: string): string {
  try {
    const [jam, code] = (sessionStorage.getItem(key) ?? "").split(" ");

    sessionStorage.removeItem(key);

    return isSlug(jam) && jam === slug && isJamCode(code) ? code : "";
  } catch {
    return "";
  }
}
