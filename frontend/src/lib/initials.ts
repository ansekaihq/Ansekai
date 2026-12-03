// Two letters for an account without a picture, from its name or else its email
export function initials(name: string, email: string) {
  const words = (name || email).split(/[\s@._-]+/).filter(Boolean);

  return (words.length > 1 ? words[0][0] + words[1][0] : (words[0] ?? "?").slice(0, 2)).toUpperCase();
}
