# frontend-jams: modül dizini

## Bu modül nedir

Ansekai bir oyun backend'idir, web paneli `Ansekai/frontend` içindeki bir Next.js uygulamasıdır. Bu modül, bu sunucunun desteklediği **game jam**'lerden bir insanın gördüğü her şeydir: ana sayfadaki bölüm, bir jam'in sayfası, paneldeki **Game jams** sayfası, Plan sayfasında planların altındaki jam'ler ve admin'in **Game Jams** sayfası.

Game jam, insanların sınırlı bir sürede oyun yaptığı bir etkinliktir. Bunlardan birine katılan, jam bitene kadar bir oyun daha alır ve o oyunun limitleri plandan yüksektir. Sunucu tarafı [backend-jams](../backend-jams/README.md) modülüdür.

## Dosyalar

| Dosya | Ne tutar | Nerede |
|---|---|---|
| `src/components/jams/strips.tsx`, `.module.css` | yan yana duran, açılan şeritler, ana sayfa ve Plan sayfası için | [şeritler](part-1.md#şeritler) |
| `src/components/site/jam-cards.tsx`, `.module.css` | ana sayfadaki bölüm | [ana sayfa](part-1.md#ana-sayfadaki-şeritler) |
| `src/app/jam/[slug]/page.tsx`, `jam.module.css` | bir jam'in herkese açık sayfası | [sayfa](part-1.md#bir-jamin-sayfası) |
| `src/lib/jam-scenes.ts`, `public/jams/` | yirmi resim ve renkleri | [resimler](part-1.md#resimler) |
| `src/app/dashboard/jams/page.tsx`, `src/components/jams/*` | paneldeki Game Jams sayfası | [panel](part-1.md#paneldeki-game-jams) |
| `src/components/jams/jam-choice.tsx`, `src/app/dashboard/games/[gameId]/settings/game-jam.tsx` | bir oyunun hangi jam için olduğu: yeni oyun penceresinde ve oyunun ayarlarında | [seçim](part-1.md#bir-oyun-hangi-jam-için) |
| `src/app/dashboard/plans/plan-jams.tsx` | bir hesabın jam'leri, planların altında | [Plan](part-1.md#plan-sayfasındaki-jamler) |
| `src/app/[admin]/jams.tsx`, `jam-*.tsx`, `jam-tools.ts`, `copy-button.tsx` | admin'in sayfası | [admin](part-1.md#adminin-sayfası) |
| `src/lib/jams.ts` | tipler, ad ve kod biçimleri, metinler | [jams.ts](part-1.md#libjamsts) |

Tasarım: [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/jams/ARCHITECTURE.tr.md).

## Ana kavramlar

- **Şerit**: ana sayfadaki bir jam. Biri açık ve geniştir, diğerleri dardır ve adı ile verdiği ilk şeyi gösterir.
- **Sahne**: bir jam'in resmi ve üç bilgisi: yüklenene kadar `sky`, yazı için `deep`, dar bir yerin gösterdiği kısım için `middle`.
- **Shown**: admin'in bir anahtarı. Ana sayfada sadece bu jam'ler durur, en çok altı tane.
- **Yer**: jam'in verdiği şey, planın oyunlarının yanında bir oyunluk yer. Jam'in limitleri sadece oradaki oyunda geçer. Üç jam'de olanın üç yeri vardır.
- **Current plan**: jam sürerken Plan sayfası onu planların altında kendi adıyla gösterir ve "Current plan" orada yazar. Sunucunun cevabında bunların hepsinin adı `custom`'dır.
- **Sahne (stage)**: Game Jams sayfasında büyük duran jam, diğerleri altında resim olarak bekler.
- **Kod**: bir jam'i açar. Düzenleyenin jam'in sayfasına koyduğu linktedir. Burada onu sadece o linkle gelenin alanı ve admin'in sayfası gösterir.
