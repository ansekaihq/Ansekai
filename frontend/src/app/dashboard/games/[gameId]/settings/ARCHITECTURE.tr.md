# Mimari: oyun Settings sayfası

Klasör: `frontend/src/app/dashboard/games/[gameId]/settings`. Ayrıntılı girdiler: `guide/tr/frontend-dashboard-game-settings/part-1.md`. Dizin: `guide/tr/frontend-dashboard-game-settings/README.md`.

## Parçalar ve birbirleriyle konuşması

```
Next.js router
   |
 page.tsx  (server component, Suspense, kendi client JS'i yok)
   |-- getGame / getBilling  (@/lib/auth, sunucuda, paralel)
   |-- SpendLimit   (dışarıda; yalnızca billing.enabled ise)
   |-- RoomRegions  ("use client")  --fetch--> /api/...  --rewrite--> backend
   |-- DeployKeys   ("use client")  --fetch--> /api/...  --rewrite--> backend
   `-- DeleteGame   (dışarıda)
```

Kartlar birbiriyle konuşmaz. İkisi de `page.tsx`'ten yalnızca `gameId` alır. `next.config.ts` içindeki `/api/:path*` rewrite'ı istekleri Ansekai ana sunucusuna gönderir; route'lar `backend/src/rooms/routes.cpp`, `backend/src/billing/billing.cpp` ve `backend/src/auth/deploy_keys.cpp` içindedir.

## Ana veri akışları

Sayfa yükleme:
```
GET page -> await params -> [getGame, getBilling] -> oyun yok? redirect /dashboard
         -> kartlarla HTML -> tarayıcı hydrate eder -> her kart kendi verisini yükler
```

Bölge tıklaması:
```
click -> toggle(name) -> picked = next (iyimser)
      -> saving.current = saving.current.then(POST /api/game/rooms/regions)
            ok:   saved.current = body.active, "Saved." bildirimi
            fail: picked = saved.current, hata metni
```

Deploy key oluşturma:
```
form submit -> create() -> POST /api/deploy-keys/create {gameId,name,scopes}
            -> keys += answer.key ; secret = answer.secret -> pencere kopyalama görünümüne geçer
Done/kapat -> secret sonsuza dek kaybolur (sunucuda yalnızca hash kalır)
```

## State ve nerede durduğu

- Yalnızca tarayıcıdaki React state'i: `regions`, `picked`, `pings`, `paid`, `keys`, `secret`, pencereler. Ref'ler: `saving` (promise zinciri) ve `saved` (geri alma noktası).
- Gerçek veri backend veritabanındadır (bölgeler, hash'lenmiş anahtarlar, faturalama). Burada dosyaya ya da tarayıcı depolamasına bir şey yazılmaz.

## Thread'ler ve kilitler

Tarayıcı tek thread'lidir. Tek sıralama kuralı `saving` promise zinciridir; iki bölge kaydının yarışmasını önler. Ping'ler paralel çalışır ve geldikçe `pings` içine yazılır. Sunucu kilitleri backend'dedir (bu modülün dışında).

## Hata ve toparlanma

- Oyun yok: `redirect("/dashboard")`.
- Yükleme hatası: mesaj ("Couldn't load ..."); bölgelerde başka bir şey çizilmez. Kullanıcı yeniler.
- Başarısız bölge kaydı: `saved.current` değerine geri alma.
- Başarısız Solo anahtarı: hata metni (`balance_low` dolar limitini gösterir).
- Kopyalarken pano engelliyse: promise reddedilir, bir şey gösterilmez (unclear: `copy` içinde catch yok).
- Kaybolan secret geri alınamaz; anahtar silinip yenisi yapılır.

## Güvenlik sınırları

Tarayıcı, uygulatması gereken hiçbir şeye güvenmez: sunucu ad, scope, anahtar sayısı (20), bölge sayısı (planın üst sınırı), bilinmeyen bölge ve oyuna erişimi doğrular. Arayüz yalnızca yönlendirir (kapalı düğmeler, hata metinleri). Deploy key yalnızca kendi oyununa ve kendi scope'larıyla erişir. Secret, panodan başka yolla React state'inden çıkmaz. Backend'in her route'ta sahipliği kontrol edip etmediği backend kodundadır (unclear: bu belge için okunmadı).

## Performans sınırları

Sayfa, sunucuda paralel iki çağrıdır. Her kart 1-2 istek yapar; probe'u olan her bölge için 1 ısınma ve 3 ölçülü ping yapılır. Bölge ve anahtar sayısı küçüktür (oyun başına en fazla 20 anahtar).

## Testler

(unclear: bu klasörde test dosyası yok ve frontend'de `tests` ya da `e2e` klasörü bulunmadı.)

## Nasıl eklenir / değiştirilir

- Yeni scope: `deploy-keys.tsx` içinde `Scope` ve `scopes`; backend de kabul etmeli.
- Yeni kart: bu klasörde yeni dosya, `page.tsx`'te import, `styles.card`, `styles.cardHead`, `styles.hint`, `styles.error` kullan.
- Yeni bölge hata metni: `room-regions.tsx` içinde `problems`'a ekle.
- Fiyat çarpanı: `multiplierOf` sunucu kuralının kopyasıdır; ikisini birlikte değiştir.
- Ping renkleri: `src/lib/ping.ts` içinde `speedOf` ve `dashboard.module.css` içindeki `data-speed` CSS'i.
- `saving` zincirini asla paralel fetch ile değiştirme.
