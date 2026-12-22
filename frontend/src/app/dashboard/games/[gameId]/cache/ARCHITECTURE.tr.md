# Oyun Cache sayfasının mimarisi

Ansekai bir oyun backend platformudur; bu klasör, bir oyunun cache'ini gösteren ve yöneten panel sayfasıdır. Fonksiyon ayrıntıları: `guide/tr/frontend-dashboard-game-cache/part-1.md`. İndeks: `guide/tr/frontend-dashboard-game-cache/README.md`.

## Parçalar ve nasıl konuşurlar

```
Next yönlendirici -> CachePage (page.tsx, sunucu)
                 |-- Suspense (fallback null)
                 '-- Cache: getGame(gameId) -> oyun yoksa redirect("/dashboard")
                       |-- ModuleSettings (../module-settings)
                       '-- CachePanel (cache-panel.tsx, istemci)
                             |-- ConfirmDialog (boşaltma onayı)
                             '-- fetch -> /api/game/cache*  -> backend/src/cache/routes.cpp
```

`next.config.ts`, `/api/:path*` isteklerini backend'e yönlendirir. Yani tarayıcı backend ile aynı origin üzerinden konuşur.

## Ana veri akışları

Yoklama:
```
mount / gameId veya version değişir
  -> load() hemen, sonra her refreshMs (5000 ms)
  -> GET /api/game/cache?id=<gameId>  -> setUsage, failed=false
  -> temizlik: clearInterval + AbortController.abort()
```

Sınırı kaydetme:
```
kaydırıcı/sayı kutusu -> setLimit(MB) -> "Save" -> POST /api/game/cache/settings {gameId, maxDisk}
  ok  -> saved="saved", limit=null, version+1 (effect yeniden çalışır, yeniden yükler)
  ok değil / ağ hatası -> saved="failed"
```

Boşaltma:
```
düğme -> ConfirmDialog -> clear() -> POST /api/game/cache/clear {gameId}
  ok -> usage yerelde güncellenir: memory 0, disk 0, keys 0, accountDisk -= eski disk (en az 0)
  ok değil -> failed=true
  finally -> clearing=false, diyalog kapanır
```

## State ve nerede yaşar

- Sadece tarayıcı belleğinde (`CachePanel` içindeki React state'i): `usage`, `failed`, `asking`, `clearing`, `limit`, `saving`, `saved`, `version`.
- Gerçek veri (anahtarlar, oyun başına disk sınırı) backend'de yaşar. Veritabanı/dosya tarafı `backend/src/cache/` içindedir ve burada anlatılmaz (unclear: depolamanın tam ayrıntıları).
- Bu klasörde localStorage veya cookie yok.

## Thread'ler ve kilitler

Tarayıcı tek thread'dir. Tek eşzamanlılık, üst üste binen async isteklerdir: bir kaydetme ya da boşaltma sürerken yoklama zamanlayıcısı çalışmaya devam eder. Kaydırıcı, yoklamanın yenilemesinden korunur, çünkü `limit` sunucu değerinden önce gelir. `AbortController`, temizlikte yoldaki yoklamayı iptal eder.

## Hata ve toparlanma

- İlk yükleme başarısız: "Couldn't load the cache. Try again." yazısı çıkar, yeniden dene düğmesi yoktur; sonraki yoklama kendiliğinden dener.
- Sonraki yoklama başarısız: eski sayılar kalır; `failed` true olur ama hata yazısı yalnız `usage` null iken görünür.
- Oyun yok ya da erişim yok: `page.tsx`, `/dashboard`'a yönlendirir.
- Kaydetme başarısız: "Couldn't save that. Try again." çıkar, kaydırıcı seçilen değeri korur.
- `clear()` içindeki ağ istisnası yakalanmaz (sadece `finally` çalışır); yakalanmamış reddedilme olabilir (unclear: başka bir yerin bunu yakalayıp yakalamadığı).

## Güvenlik sınırları

- Sayfa, oyunu kimin görebileceğine karar vermesi için `getGame`'e (`@/lib/auth`) güvenir.
- İstemci `gameId` ve `maxDisk` gönderir; güvenlik için hiçbir şeyi doğrulamaz. Backend route'ları oturumu ve sahipliği kontrol etmelidir (bu klasörün kapsamında değil).
- Sayı kutusu yalnızca arayüzde 0..plan MB aralığına sıkıştırılır; backend de bunu zorlamalıdır.

## Performans sınırları

Açık her sayfa için 5 saniyede bir küçük bir GET. Cevaplar çok küçüktür. Çok sayıda anahtar sadece sayıları değiştirir, liste çizilmez.

## Testler

Frontend'de bu klasörü kapsayan bir test dosyası yok. Cache route'larına dokunan backend e2e dosyaları: `backend/tests/e2e/harness.py`, `faults.py`, `soak.py`, `latency.py`, `billing.py` (unclear: hangilerinin panel route'larını özellikle denediği).

## Nasıl eklenir / değiştirilir

- Karta yeni sayı: alanı `CacheUsage`'a ekle, `backend/src/cache/routes.cpp` içindeki `panel_usage`'dan döndür, `<dl className={styles.traffic}>` içine bir `<div><dt>..</dt><dd>..</dd></div>` ekle.
- Yenileme hızı: `refreshMs`'i değiştir.
- Yeni ayar: disk kaydırıcısı gibi state ve input ekle, `/api/game/cache/settings` POST gövdesini genişlet, `panel_settings` içinde işle.
- Daha küçük sınırdan önce onay: `saveLimit`'ten önce ikinci bir `ConfirmDialog` açmak için `dropping` kullan.
- Sayfa metni ya da başlık: `page.tsx` içinde `metadata` ve `Cache`'i düzenle.
- `version`'ı effect bağımlılıklarında tut, yoksa kaydetme yeniden yüklemez.
