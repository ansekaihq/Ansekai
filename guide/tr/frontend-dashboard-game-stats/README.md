# frontend-dashboard-game-stats

## Bu modül nedir
Ansekai oyun backend platformudur. Web paneli ("dashboard"), `Ansekai/frontend` içindeki bir Next.js uygulamasıdır. Geliştirici bir oyununu açınca yan menüde sekmeler görür. Bu modül "Stats" sekmesinin sayfasıdır: `/dashboard/games/<gameId>/stats`.

Modül tek dosyadır: `page.tsx`. Oyunu yükler, bir başlık ve alt başlık yazar ve ekrana tek bir bileşen koyar: `ActivityPanel`. `ActivityPanel` bu modülün parçası değildir. `../activity-panel.tsx` içindedir, bir client component'tir ve oyuncu aktivitesi grafiklerini çizer.

## Sistemde nerede durur
```
browser -> Next.js (frontend, sunucu tarafı)
             -> StatsPage / Stats  (bu modül)
                  -> getGame() src/lib/auth.ts içinde -> GET {backendUrl}/api/game?id=...  (main backend)
                  -> <ActivityPanel>  (tarayıcı) -> GET /api/game/metrics?id=&range=
```
- Onu kim çağırır: URL eşleşince Next.js yönlendirmesi. Buraya giden tek bağlantı `game-menu.tsx` içindeki `Stats` girdisidir.
- O kimi çağırır: `getGame` (kullanıcının cookie başlıklarıyla backend isteği, `cache: "no-store"`), `next/navigation` içinden `redirect`, `ActivityPanel` ve ortak CSS modülü `../game.module.css`.
- Admin panelinin ayrı bir sayfası vardır: `/[admin]/stats`. O başka bir modüldür.

## Dosyalar
| dosya | ne içerir | bölümde nerede |
|---|---|---|
| `page.tsx` | `metadata` sabiti | [part-1](part-1.md#metadata-dışa-aktarılan-sabit) |
| `page.tsx` | `Stats`, oyunu yükleyip çizen async sunucu bileşeni | [part-1](part-1.md#stats-params--özel-async-sunucu-bileşeni) |
| `page.tsx` | `StatsPage`, varsayılan dışa aktarım, `Stats`'i `Suspense` ile sarar | [part-1](part-1.md#statspage-params--varsayılan-dışa-aktarım) |

Bu modülde CSS dosyası ve test dosyası yoktur.

## Ana kavramlar
- Dashboard: oyun geliştiricilerinin Next.js web paneli.
- Server component: sunucuda çalışıp HTML gönderen React kodu. `Stats` bir tanesidir.
- Dynamic segment: `[gameId]` klasörü. URL'de o yerdeki parça oyun kimliği olur. Bu Next.js sürümünde `params` bir Promise'tir.
- `redirect()`: Next.js'in HTTP yönlendirmesine çevirdiği özel bir exception fırlatır. Asla yakalama.
- `Suspense`: Next.js'in önce iskeleti, veri hazır olunca içeriği göndermesini sağlar. Burada fallback `null`, yani boş.
- `getGame`: oyunu döner; 404/401 için `null`; 503 için `/dashboard/games/<id>/down` sayfasına yönlendirir; diğer hatalarda hata fırlatır.

## Okuma sırası
1. Bu README.
2. [part-1](part-1.md), tam anlatım (sayfa kısa).
3. `page.tsx` yanındaki `ARCHITECTURE.tr.md` (akışlar, hatalar, güvenlik, nasıl değiştirilir).
4. Sayfanın dayandığı iki şey: `frontend/src/lib/auth.ts` içinde `getGame` ve `../activity-panel.tsx`.

English version: [../../en/frontend-dashboard-game-stats/README.md](../../en/frontend-dashboard-game-stats/README.md)
