# frontend-dashboard-game-down: modül dizini

## Nedir

Ansekai bir oyun backend'idir (arka uç). Oyun, bir bölgedeki sunucuda, yani *node* üzerinde yaşar. *Main*, hesapları ve oyun listesini tutan merkezi sunucudur. *Panel*, dashboard web sitesidir (`Ansekai/frontend`, Next.js).

Bu modül panelin küçük bir sayfasıdır: `/dashboard/games/<gameId>/down`. Oyunu tutan node cevap vermeyince kullanıcı buraya düşer. Sayfa ne olduğunu anlatır ve bir "Try again" düğmesi verir. Oyuna hiç dokunmaz. Sadece main'den oyun listesini okur.

## Sistemdeki yeri

- Kim çağırır: `frontend/src/lib/auth.ts` içindeki `getGame`. Main HTTP 503 dönünce `redirect("/dashboard/games/<id>/down")` yapar. Route'u Next.js sunar.
- Neyi çağırır: `frontend/src/lib/auth.ts` içindeki `getGames` (main: `GET /api/games`, `cache: "no-store"`) ve `../game.module.css` stil dosyası.
- "Try again" nereye gider: `/dashboard/games/<id>`, yani normal oyun sayfası. O da tekrar buraya yönlendirebilir.

## Dosyalar

| Dosya | Ne içerir | Bölüm |
|---|---|---|
| `frontend/src/app/dashboard/games/[gameId]/down/page.tsx` | `metadata`, özel `Down`, varsayılan export `DownPage` | [part-1.md](part-1.md) |
| `frontend/src/app/dashboard/games/[gameId]/game.module.css` (ortak, bu klasörde değil) | `.downCard`, `.downCard b`, `.downCard p`, `.title`, `.subtitle` | [part-1.md](part-1.md) |

Mimari: [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/[gameId]/down/ARCHITECTURE.tr.md).

## Temel kavramlar

- **pending** (beklemede): oyun yeni oluşturuldu, node'u henüz kabul etmedi. Main iki dakika dener (metin böyle diyor, deneme main'de), sonra oyunu siler.
- **down** (kapalı): node eskiden çalışıyordu, cevap vermeyi bıraktı. Hiçbir şey kaybolmaz.
- Neden `getGame` değil `getGames`: liste main'de durur, node ölü olsa bile sayfa açılır. `getGame` tekrar buraya yönlendirir, sonsuz döngü olur.
- Server component'tir ve `Suspense` içine sarılıdır (fallback `null`).
- Next.js'te `params` bir Promise'tir, `await` edilmelidir.

## Okuma sırası

1. [part-1.md](part-1.md), "Baştan sona nasıl çalışır" bölümü.
2. `page.tsx` (yaklaşık 50 satır).
3. `frontend/src/lib/auth.ts` içinde `getGame` ve `getGames`.
4. [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/[gameId]/down/ARCHITECTURE.tr.md).
