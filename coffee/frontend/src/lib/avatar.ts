/**
 * Resolve avatar path to full URL pointing to the API where profile pictures are hosted.
 */
export function getAvatarUrl(pp?: string): string {
  const apiUrl = process.env.NEXT_PUBLIC_API_URL || 'http://localhost:4000';
  if (!pp || typeof pp !== 'string') {
    return `${apiUrl}/pp/1791626085933.webp`;
  }
  if (pp.startsWith('http://') || pp.startsWith('https://') || pp.startsWith('data:')) {
    return pp;
  }
  const cleanPath = pp.startsWith('/') ? pp : `/${pp}`;
  return `${apiUrl}${cleanPath}`;
}
