const mostBytes = 195 * 1000; // The server takes 200 KB
const widest = 1000;

// Any picture the browser can read as a small PNG in base64: every mail carries it, and the server keeps nothing but the picture itself
export async function pictureOf(file: File, most = widest): Promise<string> {
  const picture = await createImageBitmap(file);

  for (let width = Math.min(most, picture.width), step = 0; step < 12 && width >= 16; width = Math.round(width * 0.8), step++) {
    const height = Math.max(1, Math.round((picture.height / picture.width) * width));
    const canvas = document.createElement("canvas");

    if (height > 1200) {
      continue;
    }

    canvas.width = width;
    canvas.height = height;
    canvas.getContext("2d")?.drawImage(picture, 0, 0, width, height);

    const blob = await new Promise<Blob | null>((resolve) => canvas.toBlob(resolve, "image/png"));

    if (blob && blob.size <= mostBytes) {
      const bytes = new Uint8Array(await blob.arrayBuffer());
      let text = "";

      for (let at = 0; at < bytes.length; at += 8192) {
        text += String.fromCharCode(...bytes.subarray(at, at + 8192));
      }

      return btoa(text);
    }
  }

  throw new Error("no picture");
}
