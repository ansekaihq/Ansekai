# frontend-dashboard-game-cache — bölüm 1: bir oyunun Cache sayfası

## Bu bölüm nedir

Ansekai, oyun backend platformudur. Paneli ("dashboard"), `Ansekai/frontend` içindeki bir Next.js web uygulamasıdır. Panelde bir **oyun** (game) birkaç **modüle** (cache, storage, rooms gibi özellikler) sahiptir. Bu bölüm, modüllerden birinin sayfasıdır: **Cache**, adresi `/dashboard/games/<gameId>/cache`.

Cache (önbellek), oyunun hızlı erişilen ama kalıcı olması gerekmeyen değerleri tuttuğu yerdir. Sunucu yeniden başlayınca boşalır. İki katmanı (tier) vardır: bellek (memory) ve disk (disk kısmı hesabın bulut kayıtlarının (cloud saves) içinde durur). Sayfa, bir oyunun bunların her birinden ne kadar kullandığını gösterir, sahibinin cache'i boşaltmasına ve yalnızca bu oyun için daha küçük bir disk sınırı koymasına izin verir.

İki dosya vardır. `page.tsx` bir sunucu bileşenidir (server component): oyunun var olduğunu kontrol eder, başlığı ve ayarlar düğmesini çizer. `cache-panel.tsx` bir istemci bileşenidir (client component): kullanımı her 5 saniyede bir sorgular (polling) ve backend ile üç route üzerinden konuşur.

## Baştan sona nasıl çalışır

```
browser opens /dashboard/games/<id>/cache
   |
   v
page.tsx  CachePage -> Suspense -> Cache (server)
   |  getGame(gameId)  -> no game? redirect("/dashboard")
   |  draws title, ModuleSettings, subtitle
   v
CachePanel (client, "use client")
   |  GET  /api/game/cache?id=<gameId>      every 5 s  -> CacheUsage
   |  POST /api/game/cache/settings {gameId, maxDisk}  (Save / Use the whole plan)
   |  POST /api/game/cache/clear    {gameId}           (Empty the cache)
   v
backend/src/cache/routes.cpp  panel_usage, panel_settings, panel_clear
   (registered in add_routes, all RouteMode::Blocking)
```

1. Sunucu bileşeni `gameId` değerini `params` içinden okur (bu Next sürümünde bir Promise'tir), oyunu yükler ve sayfayı çizer.
2. `CachePanel` bağlanır (mount), hemen `load()` çağırır, sonra her 5 saniyede bir tekrarlar. İlk cevap gelene kadar hiçbir şey çizmez (ilk yükleme başarısız olduysa bir hata metni gösterir).
3. Veri gelince iki kart gösterir: "Now" (bellek, disk, anahtarlar, boşaltma düğmesi) ve "Disk of this game" (kaydırıcı, sayı kutusu, kaydet).
4. Başarılı bir kayıt `version` değerini artırır; bu da polling effect'ini yeniden başlatır ve kullanım hemen yeniden yüklenir.

## Dosyalar

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/cache/cache-panel.tsx` — etkileşimli cache kart çifti

Bir istemci bileşenidir (ilk satır `"use client"`). `ConfirmDialog` (geri alınamayacak bir işlemden önce soru soran modal), `bytes` (bir sayıyı "1.5 MB" gibi metne çevirir) ve üst klasördeki ortak `game.module.css` stillerini (`../game.module.css`) içe aktarır.

#### `type CacheUsage`
Backend'in `GET /api/game/cache` isteğinde döndürdüğü JSON'un şekli. Alanlar: `memory` (bu oyunun bellekte kullandığı bayt), `disk` (bu oyunun diskte kullandığı bayt), `keys` (bu oyunun anahtar sayısı), `accountDisk` (tüm hesabın diskte kullandığı bayt), `memoryLimit` (planın sahip için bellekte tuttuğu miktar), `diskLimit` (planın tüm hesabın diskteki cache'i için izin verdiği miktar), `gameDiskLimit` (bu oyunun kendine izin verdiği miktar; oyun bir şey ayarlamadıysa plan değerine eşittir), `ownDiskLimit` (oyun kendi sınırını koyduysa true). Tüm boyutlar bayt cinsindendir. Yalnızca bu dosyada kullanılır.

#### `refreshMs` (sabit = 5000)
Polling aralığı, milisaniye cinsinden.

#### `megabyte` (sabit = 1000 * 1000)
Bayt cinsinden bir megabayt. Bilerek ondalık (1.000.000) alınmıştır, 1.048.576 değil: `lib/format.ts` içindeki `bytes()` de 1e6 kullanır ve oradaki yorum, planların binlik birimlerle satıldığını söyler.

#### `CachePanel({ gameId })` — dışa aktarılan bileşen
Parametre: `gameId` string. JSX döndürür (bir fragment içinde iki `<section>` kart), ya da `null`, ya da bir hata paragrafı. Yalnızca `page.tsx` içindeki `Cache` tarafından çağrılır.

Tuttuğu state'ler:
- `usage`: sunucudan gelen son veri, ilk cevaptan önce `null`.
- `failed`: son yükleme (ya da bir boşaltma) başarısız olduysa true.
- `asking`: "Empty the cache?" diyaloğunun açık olup olmadığı.
- `clearing`: boşaltma isteği çalışırken true.
- `limit`: kaydırıcı oynatılırken megabayt değeri; `null`, "sunucu değerini izle" demektir.
- `saving`: kayıt çalışırken true.
- `saved`: `"saved"`, `"failed"` ya da `null`; küçük durum metnini belirler.
- `version`: bir sayaç. Tek görevi effect'in bağımlılığı olmaktır; değişmesi yeniden yüklemeyi zorlar.

**Effect (polling).** Bir `AbortController` oluşturur. İçteki `load()`, iptal sinyaliyle `fetch("/api/game/cache?id=...")` çağırır. Cevap ok değilse hata fırlatır; aksi halde JSON'u `usage` içine koyar ve `failed` değerini false yapar. `AbortError` adlı hatalar yok sayılır (temizlik sırasında olurlar); başka her hata `failed` değerini true yapar. `load()` bir kez çağrılır, sonra `window.setInterval(load, refreshMs)` başlatılır. Temizlik (cleanup) zamanlayıcıyı siler ve yoldaki isteği iptal eder. `gameId` ya da `version` değişince yeniden çalışır. Sınır durum: başarısız bir poll'da eski `usage` ekranda kalır ve `failed` true olur, ama hata metni yalnızca `usage` hâlâ null ise görünür.

**`saveLimit(maxDisk)`** (içteki async fonksiyon). `maxDisk` bayt cinsindendir, ya da "tüm planı kullan" için `null`. `saving` değerini ayarlar, `saved` değerini temizler, `{ gameId, maxDisk }` JSON'unu `/api/game/cache/settings` adresine POST eder. `response.ok` değerine göre `saved` değerini `"saved"` ya da `"failed"` yapar. Başarıda `limit` değerini tekrar `null` yapar (kaydırıcı yine sunucuyu izlesin diye) ve `version` değerini artırır (yeniden yükleme). Bir ağ istisnası da `"failed"` verir. Sonunda `saving` false olur. Backend'deki yan etki: daha küçük bir sınır, bu oyunun diskteki en eski anahtarlarını hemen siler (kaynak koddaki yorumda yazar). "Save the limit" ve "Use the whole plan" düğmeleri tarafından çağrılır.

**`clear()`** (içteki async fonksiyon). `clearing` değerini ayarlar, `{ gameId }` bilgisini `/api/game/cache/clear` adresine POST eder. Başarıda bir sonraki poll'u beklemeden `usage` değerini yerelde günceller: bellek, disk ve anahtarlar 0 olur, `accountDisk` eski `disk` kadar azalır (hiçbir zaman 0'ın altına inmez). Cevap ok değilse `failed` değerini ayarlar. `finally` içinde `clearing` sıfırlanır ve diyalog kapanır. Fırlatılan bir ağ hatası burada yakalanmaz (yalnızca `finally` çalışır); çağıran `void clear()` kullandığı için bu, işlenmemiş bir promise reddine (unhandled promise rejection) dönüşür (belirsiz: başka bir yerde işlenip işlenmediği).

**Çizim mantığı.**
- `usage` yoksa: `failed` ise "Couldn't load the cache. Try again." gösterilir, değilse hiçbir şey. (Yeniden dene düğmesi yoktur; 5 saniyelik poll kendiliğinden tekrar dener.)
- `planMegabytes = floor(diskLimit / megabyte)`: kaydırıcının üst ucu.
- `chosen = limit ?? round(gameDiskLimit / megabyte)`: kaydırıcı ve sayı kutusunda gösterilen değer.
- `dropping = chosen * megabyte < usage.disk`: seçilen sınır, oyunun diskte zaten kullandığından küçükse true olur. O zaman ipucu metni, kaydetmenin sığana kadar en eski anahtarları sileceği konusunda uyarır.

**"Now" kartı.** Üç bloklu bir `<dl>`: In memory ("Your plan keeps X for you" ile), On disk ("X of Y in your account" ile), Keys (`toLocaleString("en-US")` ile biçimlenir, "Of this game"). Bir ipucu şunu açıklar: plan payını aşan bellek, sunucuda yer olduğu sürece ödünç verilir; yer olmayınca ödünç verilen en eski anahtarlar önce gider; disk, bulut kayıtlarının bir parçasıdır ve Player Data'nın yer ihtiyacı olunca en eski anahtarları yer açar; her anahtarın katmanını oyun seçer. Kırmızı "Empty the cache" düğmesi diyaloğu açar; boşaltma sürerken ya da `keys === 0` iken devre dışıdır. `ConfirmDialog`, anahtar sayısını (1 için tekil "key") ve toplam baytı (bellek + disk) gösterir; metin, bu oyunun her anahtarının şimdi gideceğini ve oyunun çalıştıkça onu yeniden dolduracağını söyler.

**"Disk of this game" kartı.** Başlık, plan toplamından `chosen` MB'yi gösterir. Bir range girişi (0 ile `planMegabytes` arası, adım 1) ve bir sayı girişi aynı değeri paylaşır. Kaydırıcı iki CSS değişkeni alır: `--fill` (seçilenin plandaki payı, plan 0 ise 0) ve `--used` (oyunun disk kullanımının plandaki payı, en çok 100). Sayı girişi 0..planMegabytes aralığına sıkıştırır ve yuvarlar; sayı olmayan değer 0 olur. İkisi de `limit` değerini ayarlar ve `saved` değerini temizler. "Save the limit", kayıt sürerken ya da `limit === null` iken (hiçbir şey değişmedi) devre dışıdır ve `chosen * megabyte` gönderir. "Use the whole plan" yalnızca `ownDiskLimit` true iken görünür ve `null` gönderir. `role="status"` taşıyan bir span, "Saved." ya da "Couldn't save that. Try again." metnini gösterir.

Sınır durumlar: kullanıcı sürüklerken bir polling yenilemesi kaydırıcının üzerine yazmaz, çünkü `limit` sunucu değerinden önceliklidir. Plan sınırı 0 ise kaydırıcının aralığı yoktur.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/cache/page.tsx` — sunucu sayfası

#### `metadata`
Tarayıcı başlığını "Cache · Ansekai" yapar.

#### `Cache({ params })` (async sunucu bileşeni, özel)
`gameId` almak için `params` değerini await eder, `@/lib/auth` içinden `getGame(gameId)` çağırır. Oyun yoksa (ya da kullanıcı göremiyorsa) `redirect("/dashboard")` çağırır. Aksi halde şunları çizer: `<h1>Cache</h1>` ve `ModuleSettings` içeren bir başlık satırı (`../module-settings` içinden; prop'lar `gameId`, `module="cache"`, `config={game.modules.cache}`, `game.sdks` "web" içeriyorsa `webSdk` true), bir alt başlık ("Fast values of <game name> that don't have to last, a restart of the server empties it.") ve `<CachePanel gameId={game.id} />`.

#### `CachePage` (varsayılan dışa aktarım)
Next.js sayfası. `PageProps<"/dashboard/games/[gameId]/cache">` alır ve `Cache` bileşenini `<Suspense fallback={null}>` içine sarar; böylece oyun yüklenirken sayfa hiçbir şey göstermez. Next yönlendiricisi (router) tarafından çağrılır.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `refreshMs` | 5000 | kullanım polling aralığı (ms) |
| `megabyte` | 1,000,000 | kaydırıcı için MB başına bayt (ondalık) |
| slider min / max / step | 0 / plan MB / 1 | oyun başına disk sınırı aralığı |
| `maxDisk` | bayt ya da `null` | backend'e gönderilir; `null` = tüm planı kullan |
| `ModuleSettings module` | `"cache"` | ayarlar çekmecesinin hangi modül yapılandırmasını düzenlediği |

Kullanılan backend route'ları (`backend/src/cache/routes.cpp` içinde, `add_routes` fonksiyonu): `GET /api/game/cache` (`panel_usage`), `POST /api/game/cache/clear` (`panel_clear`), `POST /api/game/cache/settings` (`panel_settings`), hepsi `RouteMode::Blocking`. Bunların kodu bu parçanın kapsamında değildir.

## Dikkat edilecek noktalar

- Birimler: panel MB başına 1.000.000 kullanır. Backend sınırı tam sayıda MB değilse kaydırıcı yuvarlar.
- Kaydırıcı değeri `limit ?? server` şeklindedir. Kayıttan sonra `limit` değeri `null`'a dönmelidir, yoksa panel sunucuyu izlemeyi bırakır.
- `version`, effect bağımlılıklarında kalmalıdır, yoksa bir kayıt yeniden yüklemeyi tetiklemez.
- Daha küçük bir sınır kaydetmek veriyi hemen siler (oyunun diskteki en eski anahtarları). Yalnızca boşaltma düğmesi onay ister; kayıt onay istemez, yalnızca ipucu metninde uyarır.
- `clear()` sayıları yerelde günceller; sonraki poll gerçek değerleri gösterebilir.
- İlk başarısız yükleme, yeniden dene düğmesi olmayan bir hata gösterir.
- `page.tsx`, oyun yoksa 404 göstermek yerine yönlendirir.

## Nasıl değiştirilir

- **Karta yeni bir sayı eklemek (örneğin isabet sayısı, hit count):** alanı `cache-panel.tsx` içindeki `CacheUsage` türüne ekleyin, `backend/src/cache/routes.cpp` içindeki `panel_usage` ile döndürün, sonra `<dl className={styles.traffic}>` içine bir `<div><dt>..</dt><dd>..</dd></div>` ekleyin.
- **Yenileme hızını değiştirmek:** `refreshMs` değerini düzenleyin.
- **Başka bir cache ayarı eklemek (örneğin bellek sınırı):** disk kaydırıcısı gibi bir state ve giriş ekleyin, `/api/game/cache/settings` adresine yapılan POST'un gövdesini genişletin ve yeni alanı backend'deki `panel_settings` içinde işleyin.
- **Daha küçük bir sınırı kaydetmeden önce sormak:** `saveLimit` çağrılmadan önce ikinci bir `ConfirmDialog` açmak için `dropping` değerini kullanın.
- **Sayfanın başlığını ya da metnini değiştirmek:** `page.tsx` içindeki `metadata` ve `Cache` bileşenini düzenleyin.
