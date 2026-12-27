import type { Language } from "@/lib/i18n";

// The scenes behind the headline of the landing: a picture first, then its video, which starts on that very picture. Some come with the site, the admin adds
// others, hides them and sets their order on the Landing page of the admin side

export type SceneFiles = { still: string; videos: { src: string; type?: string }[] };

export type Scene = {
  id: string;
  alt: string;
  focus: number; // What stays in sight when the window is narrower than the picture, in percent from the left
  colors: { sky: string; shade: string; title: string; text: string };
  wide: SceneFiles;
  tall: SceneFiles | null;
};

// What the admin saved. One that comes with the site has nothing but its name and whether it is shown
export type SavedScene = {
  id: string;
  shown: boolean;
  words?: "light" | "dark";
  sky?: string;
  focus?: number;
  alt?: Partial<Record<Language, string>>;
  wide?: string;
  wideStill?: string;
  tall?: string;
  tallStill?: string;
};

export type HeroOrder = "turn" | "random";
export type SavedHero = { order?: HeroOrder; scenes?: SavedScene[] };

export const heroTall = "(max-width: 44rem) and (orientation: portrait)";

const light = { title: "#ffffff", text: "#eceffc", shade: "rgb(10 14 36 / 0.42)" };
const dark = { title: "#17303c", text: "#22414e", shade: "rgb(255 255 255 / 0.42)" };

const builtIn: Record<string, { alt: Record<Language, string>; colors: Scene["colors"] }> = {
  fjord: {
    alt: {
      en: "A small harbor in a snowy fjord at night: red, yellow and green wooden houses with lit windows, three boats, and green and violet northern lights over the mountains",
      tr: "Gece vakti karlı bir fiyortta küçük bir liman: pencereleri aydınlık kırmızı, sarı ve yeşil ahşap evler, üç tekne ve dağların üstünde yeşil mor kuzey ışıkları",
    },
    colors: { sky: "#14265c", shade: "rgb(8 18 56 / 0.42)", title: "#ffffff", text: "#dfe5ff" },
  },
  valley: {
    alt: {
      en: "A snowy valley at dusk with a castle, a pirate ship in the ice, two small cars on a frozen race track, a rocket on its pad and a house made of cubes",
      tr: "Alacakaranlıkta karlı bir vadi: bir kale, buzun içinde bir korsan gemisi, donmuş yarış pistinde iki küçük araba, pistinde bir roket ve küplerden bir ev",
    },
    colors: { sky: "#7f7cc0", shade: "rgb(44 30 104 / 0.5)", title: "#ffffff", text: "#f1ebff" },
  },
  cave: {
    alt: {
      en: "Through the mouth of an ice cave with glowing crystals one sees a frozen valley at sunrise and a crystal castle far away",
      tr: "Parlayan kristallerle dolu bir buz mağarasının ağzından gün doğumunda donmuş bir vadi ve uzakta kristal bir kale görünüyor",
    },
    colors: { sky: "#a9c3dc", shade: "rgb(255 246 250 / 0.42)", title: "#17404f", text: "#1f4657" },
  },
};

export const builtInScenes = Object.keys(builtIn);

const isId = (value: unknown): value is string => typeof value === "string" && /^[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}$/.test(value);
const fileOf = (id: string) => `/api/site/hero?id=${id}`;

function sceneOf(saved: SavedScene, language: Language): Scene | null {
  const own = Object.hasOwn(builtIn, saved.id) ? builtIn[saved.id] : null;

  if (own) {
    const files = (size: "wide" | "tall") => `/landing/hero/${saved.id}-${size}`;

    return {
      id: saved.id,
      alt: own.alt[language],
      focus: 50,
      colors: own.colors,
      wide: { still: `${files("wide")}.webp`, videos: [{ src: `${files("wide")}.av1.mp4`, type: 'video/mp4; codecs="av01.0.12M.10"' }, { src: `${files("wide")}.mp4`, type: "video/mp4" }] },
      tall: { still: `${files("tall")}.webp`, videos: [{ src: `${files("tall")}.mp4`, type: "video/mp4" }] },
    };
  }

  // The server only keeps scenes that are whole, this one goes into the page as it is, so it is looked at once more
  if (!isId(saved.id) || !isId(saved.wide) || !isId(saved.wideStill) || !/^#[0-9a-f]{6}$/.test(saved.sky ?? "")) {
    return null;
  }

  return {
    id: saved.id,
    alt: saved.alt?.[language] || saved.alt?.en || saved.alt?.tr || "",
    focus: Math.min(100, Math.max(0, Math.round(Number(saved.focus ?? 50)) || 0)),
    colors: { sky: saved.sky as string, ...(saved.words === "dark" ? dark : light) },
    wide: { still: fileOf(saved.wideStill), videos: [{ src: fileOf(saved.wide) }] },
    tall: isId(saved.tall) && isId(saved.tallStill) ? { still: fileOf(saved.tallStill), videos: [{ src: fileOf(saved.tall) }] } : null,
  };
}

// Every scene the admin can pick from. One that came with an update is at the end, and hidden once the admin made a choice of its own
export function savedScenes(hero: SavedHero | undefined): SavedScene[] {
  const saved = hero?.scenes ?? [];
  const known = saved.filter((scene) => !/^[a-z]+$/.test(scene.id) || Object.hasOwn(builtIn, scene.id));

  return [...known, ...builtInScenes.filter((id) => !known.some((scene) => scene.id === id)).map((id) => ({ id, shown: saved.length === 0 }))];
}

// The scenes a visitor sees. There is always one, a site that names only scenes this version doesn't have shows the first of its own
export function heroScenes(hero: SavedHero | undefined, language: Language): Scene[] {
  const shown = savedScenes(hero)
    .filter((scene) => scene.shown)
    .map((scene) => sceneOf(scene, language))
    .filter((scene) => scene !== null);

  return shown.length > 0 ? shown : [sceneOf({ id: builtInScenes[0], shown: true }, language) as Scene];
}

export function sceneToShow(saved: SavedScene, language: Language): Scene | null {
  return sceneOf(saved, language);
}

// Which scene is on is an attribute of the section, these are the rules that go with it. The first one is on for who has no scripts
export function heroStyle(scenes: Scene[]): string {
  return scenes
    .map(({ id, focus, colors }, index) => {
      const on = [`[data-hero="${id}"]`, ...(index === 0 ? ["[data-scenes]:not([data-hero])"] : [])];

      return (
        `${on.join(",")}{--hero-sky:${colors.sky};--hero-shade:${colors.shade};--hero-title:${colors.title};--hero-text:${colors.text};--hero-focus:${focus}%}` +
        `${on.map((name) => `${name} [data-scene="${id}"]`).join(",")}{display:block}`
      );
    })
    .join("");
}

// Runs in the section it stands in before anything of it is drawn, and asks for its picture right away: the others are never loaded. A visit after another
// shows the next scene, or any but the last one. No cookie is kept for it, only the name of the last one in this tab
export function heroPick(scenes: Scene[], order: HeroOrder): string {
  const list = JSON.stringify(scenes.map(({ id, wide, tall }) => [id, wide.still, tall?.still ?? wide.still])).replace(/</g, "\\u003c");
  const next = order === "random" ? `(l.length>1&&at>=0?(at+1+Math.floor(Math.random()*(l.length-1)))%l.length:Math.floor(Math.random()*l.length))` : `(at+1)%l.length`;

  return `(function(){var l=${list},last=null;try{last=sessionStorage.getItem("hero")}catch(e){}var at=l.findIndex(function(s){return s[0]===last}),s=l[${next}];try{sessionStorage.setItem("hero",s[0])}catch(e){}document.currentScript.parentElement.dataset.hero=s[0];var k=document.createElement("link");k.rel="preload";k.as="image";k.fetchPriority="high";k.href=matchMedia("${heroTall}").matches?s[2]:s[1];document.head.append(k)})()`;
}
