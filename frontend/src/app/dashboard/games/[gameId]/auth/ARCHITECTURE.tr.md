# Mimari: panel oyun Auth modülü

Klasör: `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth`. Fonksiyon ayrıntıları: [part-1](../../../../../../../guide/tr/frontend-dashboard-game-auth/part-1.md). Dizin: [README](../../../../../../../guide/tr/frontend-dashboard-game-auth/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

Sözlük: **Ansekai** = oyun backend ürünü. **main** = paneli ve yönetim API'sini sunan merkezi sunucu. **modül** = oyunun bir özellik alanı. **misafir** = e-postasız oyuncu. **oturum** = giriş yapmış tek cihaz. **token** = oyuncunun sakladığı kimlik kanıtı.

## Parçalar ve nasıl konuşurlar

```
layout.tsx (sunucu) --> Header --> AuthSettings (istemci) --> ModuleSettings(extra: TokenSettings)
                           \--> AuthTabs (istemci, usePathname)
page.tsx (sunucu) --> SignInMethods (istemci)
                  --> GoogleClients (istemci)   google açıksa veya istemci varsa
                  --> GuestCleanup (istemci)    guest açıksa veya guestDays > 0 ise
users/page.tsx (sunucu) --> UserList (istemci) --> UserActions (istemci, menü + <dialog>)
```

Sunucu bileşenleri oyunu `getGame` ile okur ve düz prop geçirir. İstemci bileşenleri `/api/game/...` çağırır; `frontend/next.config.ts` içindeki `rewrites()` bunu backend'e yönlendirir. Rotalar `backend/src/games/routes.cpp` içindedir, hepsi `RouteMode::Blocking`.

## Ana veri akışları

Ayar kaydetme (methods, google clients, guest cleanup, tokens):
```
tıkla -> pending=true -> POST /api/game/<rota> {gameId, ...}
      -> tamam: yerel durumu güncelle, router.refresh() (sunucu bileşenleri getGame'i yeniden okur)
      -> hata: error veya status = "failed" ; pending=false
```
Token kaydı ayrıca `onSaved()` çağırır, böylece `ModuleSettings` değişti diye işaretler; HTTP 400 "invalid" verir.

Kullanıcı listesi:
```
typed --250 ms--> search, page=1 --> GET /api/game/players?id&search&page (AbortController)
       --> page {players,total,perPage,stats} --> satırlar
       --> oyuncu yok --> aramada bir satır metin, yoksa SDK sayfasına bağlantı veren Empty (components/ui)
satır menüsü --> UserActions --> POST /api/game/player/{delete|reset-sessions|reset-password|email}
       --> onChanged() --> version++ --> yeniden çek
```

Misafir önizlemesi: anahtar açık ve gün geçerliyse --300 ms--> GET `/api/game/idle-guests?id&days`; cevap yalnızca kendi `days` değeri yazılan `days` ile aynıysa kullanılır.

## Durum nerede yaşar

- Gerçek veri: backend veritabanında (oyun ayarı, oyuncular). Bu klasör diske bir şey yazmaz.
- Tarayıcı belleği: her kartta `useState`. `SignInMethods` ve `GoogleClients` prop'ları bir kez kopyalar, kayıtta kendi kopyasını günceller; `GuestCleanup` ve `TokenSettings` de öyle.
- Üretilen parola: yalnızca `UserActions` belleğinde, bir kez gösterilir.
- URL: pathname aktif sekmeyi belirler. localStorage yok.

## Thread'ler ve kilitler

Tarayıcı kodu tek thread'lidir. Yarışlar `GuestCleanup` ve `UserList` içinde `AbortController` ve `clearTimeout` ile çözülür. `pending` kayıt sırasında düğmeleri kapatır. İki sekme Google istemcilerini kaydederse birbirinin üstüne yazar (tam liste gider).

## Nasıl bozulur, nasıl toparlanır

- Oyun yoksa: layout ve `Auth` sayfası `/dashboard`'a yönlendirir. `users/page.tsx` kontrol etmez (layout eder).
- Kayıt hatası: hata metni, durum değişmez, tekrar tıklayarak yeniden denenir. Reddedilen yeni bir e-posta nedenini söyler (`email_taken`, `invalid_email`).
- Oyuncu çekme hatası: `failed` metni; eski sayfa görünür kalır. Abort yok sayılır.
- Boşta sayısı hatası: sessizce yok sayılır; kayıt yine çalışır.
- Pano hatası: kimlik bildirimde gösterilir.

## Güvenlik sınırları

- Güvendikleri: `/api/game` backend'inin geliştiriciyi yetkilendirmesine ve oyun sahibini kontrol etmesine (belirsiz: yetki kontrolü backend'de, burada okunmadı).
- Ön yüzde kontroller (yalnızca kolaylık): Google istemci deseni ve 200 uzunluk, en fazla 10, gün 30..3650, parola girdisi 8..128 (yalnızca HTML öznitelikleri), token günü 0..3650.
- Parola sıfırlama ve e-posta değiştirme misafirler için gizli. Yeni parola `crypto.getRandomValues` ile üretilir (12 bayt, base64url benzeri, 16 karakter) ve API ile gönderilir.
- Oyun sahibinin koyduğu yeni e-posta oyuncunun oturumlarını kapatır ve kanıtlanmamış sayılır. Kaybedilmiş bir posta kutusu içindir; kutusu elinde olan oyuncular e-postayı oyunun içinde, parola ve e-postayla gelen kodlarla değiştirir.
- Misafir temizliği kayıtları ve dosyaları siler; uyarı yalnızca sayı biliniyorsa ve 0'dan büyükse görünür.

## Performans sınırları

Oyuncular sayfalıdır (`perPage` backend'den gelir). Arama 250 ms, sayım 300 ms debounce. `getGame` hem layout'ta hem sayfada çalışır (belirsiz: istek başına önbelleğe alınıyor mu). Yüklenirken altı iskelet satır.

## Testler

Bu klasörde test dosyası yok; tek frontend test betiği `node --test src/lib/kumi/*.test.ts` ilgisizdir. Backend rotalarını `Ansekai/backend/tests/e2e/players.py` kapsar.

## Nasıl eklenir / değiştirilir

1. Yeni giriş yöntemi: `frontend/src/lib/modules.ts` içindeki `authMethods`'a ekle; `sign-in-methods.tsx` içinde `SignInMethodsProps` ve `active` listesini genişlet; `change_auth_method` yeni id'yi kabul etsin; ayarı varsa `page.tsx`'e kart ekle.
2. Yeni token türü: `tokenTypes` ve `ModuleToken["type"]` tipine ekle; genel anahtarı varsa `usesPublicKey`'e ekle; backend `change_tokens` kabul etsin.
3. Yeni kullanıcı işlemi: `Dialog["kind"]`, `copy`, `ask` çağıran menü düğmesi, `confirm()` içinde bir dal, hata kodları için metinler ve `routes.cpp` içinde bir rota ekle.
4. Misafir aralığı: `minDays`/`maxDays`/`suggestedDays` ve backend sınırlarını (`change_guest_cleanup`, `idle_guests`) değiştir.
5. Yeni liste sütunu: `Player`'a ekle, `player_list`'ten döndür, satırda çiz, `../../game.module.css` içinde stillendir.
Async sunucu bileşenlerinin etrafında `Suspense` tut. `<dialog>`'u `modal.current.close()` ile kapat. `Player`'ı yalnızca tip olarak içe aktar. Her değişiklik için CHANGELOG.md'de Unreleased altına bir satır ekle.
