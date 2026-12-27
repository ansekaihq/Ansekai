// What the panel finds out about a video before it goes to the server: whether a browser plays it, and the pictures and colors that come from its first frame

export type ReadVideo = { file: File; still: Blob; preview: string; width: number; height: number; sky: string; words: "light" | "dark" };

const mostWide = 2560;
const mostBytes = 1.9 * 1024 * 1024; // The server takes 2 MB for a picture

function picture(canvas: HTMLCanvasElement, type: string, quality: number) {
  return new Promise<Blob | null>((resolve) => canvas.toBlob(resolve, type, quality));
}

// The average color of a part of the first frame, in parts of its size
function average(canvas: HTMLCanvasElement, left: number, top: number, width: number, height: number) {
  const small = document.createElement("canvas");

  small.width = 16;
  small.height = 16;

  const pen = small.getContext("2d", { willReadFrequently: true }) as CanvasRenderingContext2D;

  pen.drawImage(canvas, canvas.width * left, canvas.height * top, canvas.width * width, canvas.height * height, 0, 0, 16, 16);

  const { data } = pen.getImageData(0, 0, 16, 16);
  const sum = [0, 0, 0];

  for (let at = 0; at < data.length; at += 4) {
    sum[0] += data[at];
    sum[1] += data[at + 1];
    sum[2] += data[at + 2];
  }

  return sum.map((value) => Math.round(value / 256));
}

/** Throws an Error whose message is the name of what is wrong with the file. */
export async function readVideo(file: File, tall: boolean): Promise<ReadVideo> {
  if (file.size > 16 * 1024 * 1024) {
    throw new Error("file_too_large");
  }

  const address = URL.createObjectURL(file);
  const video = document.createElement("video");

  video.muted = true;
  video.playsInline = true;
  video.preload = "auto";

  try {
    await new Promise<void>((resolve, reject) => {
      const timer = window.setTimeout(() => reject(new Error("unreadable")), 15000);

      video.onloadeddata = () => {
        window.clearTimeout(timer);
        resolve();
      };
      video.onerror = () => {
        window.clearTimeout(timer);
        reject(new Error("unreadable"));
      };
      video.src = address;
    });

    const { videoWidth: width, videoHeight: height, duration } = video;

    if (!width || !height) {
      throw new Error("unreadable");
    }

    if (tall ? width >= height : width <= height) {
      throw new Error(tall ? "wide" : "upright");
    }

    if ((tall ? height : width) < 1280) {
      throw new Error("small");
    }

    if (duration > 60) {
      throw new Error("long");
    }

    const canvas = document.createElement("canvas");
    const scale = Math.min(1, mostWide / Math.max(width, height));

    canvas.width = Math.round(width * scale);
    canvas.height = Math.round(height * scale);
    canvas.getContext("2d")?.drawImage(video, 0, 0, canvas.width, canvas.height);

    let still: Blob | null = null;

    // A browser that writes no WebP gives a PNG instead, a JPEG is far smaller then
    for (const quality of [0.84, 0.72, 0.6]) {
      still = await picture(canvas, "image/webp", quality);
      still = still?.type === "image/webp" ? still : await picture(canvas, "image/jpeg", quality);

      if (still && still.size <= mostBytes) {
        break;
      }
    }

    if (!still || still.size > mostBytes) {
      throw new Error("invalid_picture");
    }

    // Where the headline stands, light words are read best on what is dark there
    const [red, green, blue] = average(canvas, 0.2, 0.14, 0.6, 0.3);
    const sky = `#${average(canvas, 0, 0, 1, 0.12).map((value) => value.toString(16).padStart(2, "0")).join("")}`;

    return { file, still, preview: URL.createObjectURL(still), width, height, sky, words: 0.2126 * red + 0.7152 * green + 0.0722 * blue < 165 ? "light" : "dark" };
  } finally {
    video.removeAttribute("src");
    video.load();
    URL.revokeObjectURL(address);
  }
}

/** Sends a file and tells how far it is. Throws an Error whose message is the word of the server. */
export function sendFile(body: Blob, kind: "video" | "picture", adminPath: string, onProgress: (sent: number) => void): Promise<string> {
  return new Promise((resolve, reject) => {
    const request = new XMLHttpRequest();

    request.open("POST", `/api/admin/hero/upload?kind=${kind}`);
    request.setRequestHeader("X-Ansekai-Admin", adminPath);
    request.setRequestHeader("Content-Type", "application/octet-stream");
    request.responseType = "json";
    request.upload.onprogress = (event) => onProgress(event.loaded);
    request.onerror = () => reject(new Error("failed"));
    request.onload = () => {
      const answer = request.response as { id?: string; error?: string } | null;

      if (request.status === 201 && answer?.id) {
        onProgress(body.size);
        resolve(answer.id);
      } else {
        reject(new Error(answer?.error ?? "failed"));
      }
    };
    request.send(body);
  });
}
