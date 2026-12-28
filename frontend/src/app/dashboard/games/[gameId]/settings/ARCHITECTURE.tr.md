# Mimari: oyun Settings sayfası

Klasör: `frontend/src/app/dashboard/games/[gameId]/settings`. Ayrıntılı girdiler: `guide/tr/frontend-dashboard-game-settings/part-1.md` (sayfa, oda bölgeleri, deploy key'ler) ve `part-2.md` (e-posta adresleri). Dizin: `guide/tr/frontend-dashboard-game-settings/README.md`.

## Parçalar ve birbirleriyle konuşması

```
Next.js router
   |
 page.tsx  (server component, Suspense, kendi client JS'i yok)
   |-- getGame / getBilling  (@/lib/auth, sunucuda, paralel)
   |-- sekme sırası, ?tab= bağlantıları
   |-- general: bilgiler, SpendLimit (dışarıda; yalnızca billing.enabled ise), DeleteGame (dışarıda)
   |-- regions: RoomRegions   ("use client")  --fetch--> /api/...  --rewrite--> backend
   |-- mail:    MailAccounts  ("use client")  --fetch--> /api/...  --rewrite--> backend
   |-- keys:    DeployKeys    ("use client")  --fetch--> /api/...  --rewrite--> backend
   `-- costs:   GameCosts     (sunucu) -> getCosts() -> components/costs içindeki CostsView, sadece bu oyun için
```

Yalnızca açık sekme çizilir. Kartlar birbiriyle konuşmaz, her biri `page.tsx`'ten yalnızca `gameId` alır. `MailAccounts`, sunucunun söylediklerinin metinlerini `../mail/words.ts`'ten alır; Mail sayfası da `Account` türünü buradan alır. `next.config.ts` içindeki `/api/:path*` rewrite'ı istekleri Ansekai ana sunucusuna gönderir; route'lar `backend/src/rooms/routes.cpp`, `backend/src/billing/billing.cpp`, `backend/src/auth/deploy_keys.cpp` ve `backend/src/game_mail/routes.cpp` içindedir. Home'u ağın başka bir sunucusu olan oyunun e-posta isteklerine o sunucu cevap verir, çağrıyı main iletir.

## Ana veri akışları

Sayfa yükleme:
```
GET page?tab= -> await params, searchParams -> [getGame, getBilling] -> oyun yok? redirect /dashboard
         -> açık sekmeyle HTML -> tarayıcı hydrate eder -> kartı kendi verisini yükler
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
"New key", hiç anahtar yokken "Make the first one" (components/ui içindeki Empty) -> make() -> pencere
form submit -> create() -> POST /api/deploy-keys/create {gameId,name,scopes}
            -> keys += answer.key ; secret = answer.secret -> pencere kopyalama görünümüne geçer
Done/kapat -> secret sonsuza dek kaybolur (sunucuda yalnızca hash kalır)
```

E-posta adresi bağlama ve deneme:
```
pencere -> POST /api/game/mail/save {accountId ya da "", address, senderName, host, port, username, password, perDay}
   oldu       -> sayfanın tamamı geri gelir -> setPage
   reddedildi -> saveErrors[kod]
"Send a test" -> POST /api/game/mail/test {accountId, language} -> {test: numara}
   her 700 ms GET /api/game/mail/test?test=numara -> waiting | sent | unsure | failed + aşama + üç rakam
   bitti -> satırda gösterilir, sayfa yeniden istenir
```

## State ve nerede durduğu

- Yalnızca tarayıcıdaki React state'i: `regions`, `picked`, `pings`, `paid`, `keys`, `secret`, adresler hakkındaki son cevap (`page`), açık form, denemelerin durumu, pencereler. Ref'ler: `saving` (promise zinciri) ve `saved` (geri alma noktası).
- Bir e-posta hesabının parolası yalnızca formdadır, yazılmasından pencere kapanana kadar. Sunucunun hiçbir cevabında parola yoktur.
- Açık sekme adreste durur. Başka bir sekme açmak, öncekinin kartının state'ini bırakır.
- Gerçek veri backend veritabanındadır (bölgeler, hash'lenmiş anahtarlar, parolaları kilitli e-posta hesapları, faturalama). Burada dosyaya ya da tarayıcı depolamasına bir şey yazılmaz.

## Thread'ler ve kilitler

Tarayıcı tek thread'lidir. Tek sıralama kuralı `saving` promise zinciridir; iki bölge kaydının yarışmasını önler. Ping'ler paralel çalışır ve geldikçe `pings` içine yazılır. Sunucu kilitleri backend'dedir (bu modülün dışında).

## Hata ve toparlanma

- Oyun yok: `redirect("/dashboard")`.
- Yükleme hatası: mesaj ("Couldn't load ..."); bölgelerde başka bir şey çizilmez. Kullanıcı yeniler.
- Başarısız bölge kaydı: `saved.current` değerine geri alma.
- Başarısız Solo anahtarı: hata metni (`balance_low` dolar limitini gösterir).
- Bir e-posta adresinin reddedilen kaydı: kodun metni görünür, form yazıldığı gibi kalır.
- Başarısız bir e-posta denemesi hangi aşamada durduğunu ve ne yapılacağını söyler. E-posta sunucusunun kendi metni panele gelmez, yalnızca üç rakamı gelir. Haber alınamayan bir deneme 290 sorudan sonra "It took too long" ile biter.
- Kopyalarken pano engelliyse: promise reddedilir, bir şey gösterilmez (unclear: `copy` içinde catch yok).
- Kaybolan secret geri alınamaz; anahtar silinip yenisi yapılır.

## Güvenlik sınırları

Tarayıcı, uygulatması gereken hiçbir şeye güvenmez: sunucu ad, scope, anahtar sayısı (20), bölge sayısı (planın üst sınırı), bilinmeyen bölge ve oyuna erişimi doğrular. Arayüz yalnızca yönlendirir (kapalı düğmeler, hata metinleri). Deploy key yalnızca kendi oyununa ve kendi scope'larıyla erişir. Secret, panodan başka yolla React state'inden çıkmaz. Bir e-posta parolası sunucuya bir kez gider ve orada tek bir sunucu, port ve kullanıcı adı için kilitli tutulur, bunlardan biri değişince yeniden sorulur. Form parolanın kilitli tutulduğunu söyler ve posta kutusunun parolası yerine yalnızca gönderebilen bir anahtar önerir. E-posta hesaplarının route'ları yalnızca oturum açmış sahibi kabul eder, deploy key oraya giremez. Backend'in diğer route'larda sahipliği kontrol edip etmediği backend kodundadır (unclear: bu belge için okunmadı).

## Performans sınırları

Sayfa, sunucuda paralel iki çağrıdır. Yalnızca açık sekmenin kartı istek yapar, 1-2 tane; bir e-posta denemesi sürerken 700 ms'de bir sorulur; probe'u olan her bölge için 1 ısınma ve 3 ölçülü ping yapılır. Bölge ve anahtar sayısı küçüktür (oyun başına en fazla 20 anahtar).

## Testler

(unclear: bu klasörde test dosyası yok ve frontend'de `tests` ya da `e2e` klasörü bulunmadı.) E-posta hesaplarının route'larını `backend/tests/e2e/game_mail.py` kapsar.

## Nasıl eklenir / değiştirilir

- Yeni scope: `deploy-keys.tsx` içinde `Scope` ve `scopes`; backend de kabul etmeli.
- Yeni sekme: `page.tsx`'te `tabs` içine bir girdi ve `nav`'ın altına bir satır. Kimlikleri koru, başka sayfalar `?tab=mail`'e bağlanır.
- Yeni kart: bu klasörde yeni dosya, `page.tsx`'te kendi sekmesinde import, `styles.card`, `styles.cardHead`, `styles.hint`, `styles.error` kullan.
- Yeni bölge hata metni: `room-regions.tsx` içinde `problems`'a ekle.
- E-posta adresine yeni alan: `Account`, `Form`, `empty`, pencerede bir girdi, `backend/src/game_mail/routes.cpp` içindeki `save`; onun için parola yeniden yazılmalıysa `moved` de.
- Fiyat çarpanı: `multiplierOf` sunucu kuralının kopyasıdır; ikisini birlikte değiştir.
- Ping renkleri: `src/lib/ping.ts` içinde `speedOf` ve `dashboard.module.css` içindeki `data-speed` CSS'i.
- `saving` zincirini asla paralel fetch ile değiştirme.
