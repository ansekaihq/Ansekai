# frontend-root — bölüm 1: node sunucusu, proxy ve yapılandırma

## Bu bölüm nedir

Ansekai bir oyun backend'idir. C++ ile yazılmış bir backend'i ("backend", varsayılan olarak 4000 portunu dinler) ve Next.js ile yazılmış bir web paneli ("frontend") vardır. Bu bölüm frontend'in kökündeki dört dosyayı anlatır: panelin nasıl başlatıldığı (`server.mjs`), her sayfadan önce çalışan kapı (`src/proxy.ts`), Next ayarları (`next.config.ts`) ve paket bildirimi (`package.json`).

Bilinmesi gereken kelimeler. **main**, paneli ve veritabanını barındıran sunucudur. **node**, yalnızca oyunları çalıştıran sunucudur; sitesi yoktur. **Yönetici tarafı (admin side)** panelin gizli bir bölümüdür: ana adresi gizli bir ilk yol parçasıdır (örneğin `/abc123`), yalnızca yolu bilen ve giriş yapmış yönetici görebilir. **Caddy**, üretimde kullanılan ters proxy'dir (reverse proxy, önde duran web sunucusu). **Local** (yerel), "istek sunucunun çalıştığı makinenin kendisinden geldi" demektir.

Tarayıcı yalnızca Next sunucusuyla konuşur. Next, `/api/...`, `/oauth/...`, `/mcp` ve `/mcp/docs` isteklerini rewrite kurallarıyla C++ backend'ine iletir. Herhangi bir sayfa çizilmeden önce `proxy.ts` backend'e "bu sitenin durumu nedir?" diye sorar ve karar verir: kurulum sayfasını göster, 404 göster, girişe yönlendir ya da isteği geçir. `server.mjs` her isteğe gerçek istemci adresini ve ortak bir sırrı damgalar; böylece backend ziyaretçinin kim olduğuna güvenebilir.

## Baştan sona nasıl çalışır

```
browser / Caddy
   |
   v
server.mjs  (node http server)
   |  name(request): overwrite x-ansekai-client and x-ansekai-frontend
   v
Next request handler
   |  headers() adds frame + cache headers
   |  rewrites beforeFiles: /oauth, /mcp, /mcp/docs, /.well-known/oauth-*  -> backend
   v
src/proxy.ts  (not run for api/, oauth/, mcp, _next/, static files)
   |  fetchSite()  -> GET backend /api/site
   |  setup? role? public? landing? jam? admin path?
   |  fetchJam()   -> GET backend /api/jam (only for /jam/<name>)
   |  adminState() -> GET backend /api/admin/state
   v
page renders   (or 404 rewrite / redirect)
   |
   |  afterFiles rewrite: /api/:path* -> backend /api/:path*
```

`server.mjs` başlangıcı: `--dev`, `PORT` (varsayılan 3000), `HOSTNAME` (varsayılan 0.0.0.0) ve `ANSEKAI_TRUST_PROXY` okunur. Üretimde, derleme yapılandırması `.next/required-server-files.json` dosyasından okunur, `__NEXT_PRIVATE_STANDALONE_CONFIG` içine konur, Next uygulaması bu yapılandırmayla oluşturulur, `await app.prepare()` çağrılır, HTTP sunucusu oluşturulur ve dinlemeye başlanır. Dev modunda ayrıca bir WebSocket upgrade işleyicisi bağlanır.

## Dosyalar

### `next.config.ts` — Next ayarları: standalone derleme, başlıklar, rewrite kuralları

Yapılandırma nesnesini tanımlar. Varsayılan dışa aktarımdır (default export) ve tipi `NextConfig`'tir.

#### `backendUrl` (sabit)
`process.env.ANSEKAI_BACKEND_URL` ya da `http://127.0.0.1:4000`. C++ backend'inin adresi. Her rewrite hedefini oluşturmak için kullanılır. Aynı varsayılan `src/lib/site-fetch.ts` içinde de (`backendUrl`) tekrarlanır; bu yüzden varsayılan değişirse ikisi birlikte değiştirilmelidir.

#### `nextConfig` (ayar nesnesi)
- `output: "standalone"`: bir sürüm (release) standalone derlemeyi alır; bu derleme sunucuyu ve yalnızca ihtiyaç duyduğu paketleri içerir. `server.mjs`'in yapılandırmayı Next'e geri vermek zorunda olmasının nedeni budur (aşağıya bakın).
- `cacheComponents: true` ve `partialPrefetching: true`: sayfaların bölümlerini önbelleğe alma ve önceden getirme (prefetch) için Next 16 özellikleri. (belirsiz: her sayfadaki tam etkisi; kod yalnızca bunları açar.)
- `poweredByHeader: false`: `X-Powered-By: Next.js` başlığını kaldırır.
- `async headers()`: üç grup döndürür.
  1. Her yol için (`/:path*`): `X-Frame-Options: DENY` ve `Content-Security-Policy: frame-ancestors 'none'; base-uri 'self'; object-src 'none'`. Neden: hiçbir başka site bu panelin bir sayfasını çerçeve (frame) içine koyamamalı; onay sayfasının (`/connect`) ya da yönetici tarafının gizli bir çerçevesi bir tıklamayı çalabilir. Diğer ikisi, bir sayfanın göreli adreslerini başka bir siteye çevirmesini ve eklenti (plugin) yüklemesini engeller.
  2. `/models/`, `/landing/`, `/worlds/` ve `/characters/` altındaki dosyalar ile `/logo.svg` için: `Cache-Control: public, max-age=604800, stale-while-revalidate=86400` (bir hafta, artı yenilenirken bir gün eski içeriği sunma). Bu dosyalar (modeller, karakterler, logo, açılış sayfasının resim ve videoları, sayfaların resimleri) nadiren değişir ve hiçbir hesaptan söz taşımaz, bu yüzden öndeki bir önbellek de onları tutabilir. Yalnızca noktalı adlar sayılır: `/models/users` bir dosya değildir, `[admin]/users` rotası onunla eşleşir ve bunu hiçbir önbellek tutmamalıdır.
  3. `/engines/...`, `/compare/...` ve `/guides/...` için, yani `lib/pages` sayfaları: `Cache-Control: public, max-age=0, s-maxage=60`; öndeki bir önbellek sayfayı bir dakika tutabilir, tarayıcı her seferinde sorar. `RSC` başlıklı bir istek bunun yerine `no-store` alır. Bu, Next'in yönlendiricisinin aynı adresten kendi verisini istemesidir ve cevap sayfa değil, bir yönlendirme ya da veridir; bunu tutan bir önbellek onu herkese verirdi. Bu kural `src/proxy.ts` içine taşınamaz: Next o başlığı proxy çalışmadan önce kaldırır ve kendi kuralı olmasa veri bir önbellekte bir yıl kalabilirdi.
- `async rewrites()`: `beforeFiles`, `afterFiles`, `fallback` döndürür.
  - `beforeFiles` (sayfalardan önce çalışır; böylece her şeyi yakalayan tek parçalı gizli yönetici yolu bunları yutamaz): `/oauth/:path*` backend'deki `/oauth/:path*`'a; `/mcp` backend'deki `/mcp`'ye; `/mcp/docs` backend'deki `/mcp/docs`'a; `/.well-known/oauth-authorization-server`; `/.well-known/oauth-protected-resource/:path*`. Üretimde Caddy bunları doğrudan backend'e gönderir; rewrite kuralları geliştirme ve Caddy'siz kurulumlar içindir. (OAuth = dış uygulamalar için giriş protokolü; MCP = yapay zekâ asistanları için araç sunucusu.)
  - `afterFiles`: `/api/:path*` backend'deki `/api/:path*`'a. Tarayıcı backend API'sine bu sayede tek adres üzerinden ulaşır.
  - `fallback`: boş.

Kim kullanır: Next bunu derleme zamanında (`next build`) ve başlangıçta okur. Üretimde derlenmiş kopyayı `server.mjs` yükler.

### `package.json` — ad, sürüm, script'ler ve bağımlılıklar

Düz bir bildirim; `frontend` adlı özel (private) paket, sürüm `1.25.0` (main deposunun sürümü; sürüm çıkarırken bununla aynı tutulmalı).

#### Script'ler
- `dev`: `node server.mjs --dev`. Geliştirmede `next dev` yerine kendi sunucumuzu çalıştırır; böylece başlık damgalama uygulanır.
- `build`: `next build`.
- `start`: `NODE_ENV=production node server.mjs`. Üretim başlatması da `server.mjs` üzerinden geçer. Bunun yerine `next start` çalıştırılırsa damgalama atlanır ve backend her isteği yabancı sayar.
- `lint`: `eslint`.
- `test`: `node --test src/lib/*.test.ts src/lib/kumi/*.test.ts`. Node test çalıştırıcısıyla, bir planın limitlerinden yazılan metinleri (`plans.test.ts`), bir kartın gösterdiği aralığı (`billing.test.ts`), uygulamanın kullanılmış bir kodu hakkında bilineni (`app-code.test.ts`), admin tarafında yardımcısının dışından geçen istekleri arayan bakışı (`admin-calls.test.ts`) ve Kumi (görsel betik) testlerini çalıştırır.

#### Bağımlılıklar (ne için oldukları)
- `@codemirror/*`, `codemirror`, `@lezer/highlight`: kod düzenleyici (panelde Luau betikleri için).
- `@xyflow/react`: düğüm grafiği tuvali (Kumi görsel düzenleyicisi).
- `box2d3-wasm`, `jolt-physics`: WebAssembly'ye derlenmiş 2B ve 3B fizik motorları (Worlds sekmesi ve sync kontrolleri).
- `lenis`: yumuşak kaydırma (smooth scrolling).
- `marked`: Markdown'dan HTML'e (docs sayfaları, motor sayfaları, karşılaştırmalar ve rehberler).
- `next` 16.4.5, `react` ve `react-dom` 19.3.0: çatı (framework). `eslint-config-next` aynı Next sürümüne sabitlenmiştir.
- `three`: 3B çizim (landing modelleri, dünya görünümü).
- `uqr`: QR kodu üretimi (örneğin TOTP kurulumu).
Geliştirme bağımlılıkları tipler, eslint ve typescript'tir. (belirsiz: her kütüphaneyi tam olarak hangi sayfanın kullandığı; bu isimlerden çıkarıldı, izi sürülmedi.)

### `server.mjs` — Next'in önündeki node sunucusu

Next'i kendi `http` sunucumuzun içinde başlatır. İki işi var: (1) backend'e her isteğin gerçekte nereden geldiğini söylemek, (2) standalone derlemeye yapılandırmasını vermek. Üst düzey `await` kullanan bir ES modülüdür.

#### `dev`, `port`, `hostname` (sabitler)
`dev`, komut satırında `--dev` varsa true olur. `port` `PORT`'tan gelir (varsayılan 3000), `hostname` `HOSTNAME`'den gelir (varsayılan `0.0.0.0`).

#### `trustProxy` (sabit)
Yalnızca `ANSEKAI_TRUST_PROXY` tam olarak `"true"` ise true olur. Aynı makinede nginx gibi bir proxy çalışırken bunu ayarlayın: o durumda her ziyaretçinin soketi `127.0.0.1` gibi görünür, bu yüzden gerçek adres `X-Forwarded-For`'dan alınmalıdır.

#### `loopback(address)`
`127.*`, `::1` ya da `::ffff:127.*` (IPv4'e eşlenmiş IPv6) için true döndürür. Yalnızca `clientOf` tarafından kullanılır. Yan etkisi yoktur.

#### `clientOf(request)`
İstemci için kullanılacak adres dizesini döndürür. Adımlar: soketin uzak adresini al (yoksa boş dize); `x-forwarded-for`'u oku. `trustProxy` açıksa, soket loopback ise (yani proxy gerçekten yerelse) ve başlık boş olmayan bir dizeyse, başlığın SON girdisini kırpılmış olarak döndür. Neden: proxy gördüğü adresi sona ekler, bu yüzden son girdiden öncesinin hepsini ziyaretçi yazmıştır ve güvenilemez. Aksi halde soket adresini döndür. Örnek: proxy güvenilirken `1.2.3.4, 9.9.9.9` başlığı `9.9.9.9` verir. Sınır durumu: proxy sona eklemiyorsa son girdi ziyaretçinin ne gönderdiyse o olur (güven, proxy'nin kendisi kadar iyidir). `trustProxy` kapalıysa başlık bilerek yok sayılır.

#### `readBuiltConfig()`
Dosyanın yanındaki `.next/required-server-files.json` dosyasını okur ve `config` alanını döndürür. Herhangi bir hata (henüz derleme yok, bozuk JSON) `null` döndürür. Bir dosya okur; başka yan etkisi yoktur.

#### `built` (sabit) ve standalone yapılandırma bloğu
`built`, dev'de `null`, aksi halde `readBuiltConfig()` sonucudur. Varsa JSON'u `process.env.__NEXT_PRIVATE_STANDALONE_CONFIG` içine konur. Neden: standalone derleme, derleme zamanında kullanılan ayarları saklar ama kaynak `next.config.ts`'i saklamaz (Next normalde onu okurdu); bu yüzden ayarlar burada verilir.

#### `app`, `handle` (sabitler)
`app = next(...)`. Dev'de: `{ dev, hostname, port }`. Üretimde: yapılandırma varsa `{ dev, conf: built }`, yoksa `{ dev }`. Yorum, üretimin neden hostname ve port vermediğini açıklar: Caddy'nin arkasında Next her isteğin Host'unu alır; hostname ve port verilirse site `127.0.0.1` sanılır ve kendi rewrite ve yönlendirmelerini oradan, farklı bir site gibi getirmeye çalışır; bu da https üzerinde `EPROTO` ile başarısız olur. `handle`, Next istek işleyicisidir. Sonra `await app.prepare()` Next'i hazırlar (dev'de env dosyalarını da yükler; bu yüzden `name`, `process.env`'i başlangıçta değil her istekte okur).

#### `name(request)`
Gelen istek başlıklarını değiştirir: `x-ansekai-client`'ı `clientOf(request)` olarak, `x-ansekai-frontend`'i `process.env.ANSEKAI_FRONTEND_SECRET` olarak ayarlar (tanımlı değilse boş dize). Her zaman üzerine yazar; böylece ziyaretçi bu başlıkları gönderip bu makine olduğunu iddia edemez. Backend, `x-ansekai-client`'a yalnızca `x-ansekai-frontend`, `install.sh`'in (`deploy/` içinde) bu makine için yazdığı sırla eşleşirse inanır. Backend sırrı `backend/src/core/config.cpp` içinde (`frontend_secret`) okur, `backend/src/main.cpp` içindeki `set_frontend_secret`'a verir (boşsa uyarır) ve `backend/src/http/server.cpp` içinde karşılaştırır (sabit zamanlı karşılaştırma, ve yalnızca soket yerelse). Her HTTP isteği ve her dev upgrade için çağrılır.

#### `server` (HTTP sunucusu)
`createServer` geri çağrısı: `name(request)` çağırır, sonra `handle(request, response)`. Ardından `hostname:port` üzerinde dinler ve `> Ready on http://...` yazar (hostname `0.0.0.0` ise `localhost` gösterir).

#### Yalnızca dev'deki upgrade işleyicisi
`dev` ise: `app.getUpgradeHandler()` alınır ve `upgrade` olaylarında önce `name`, sonra işleyici çağrılır. Neden: Next hot reload WebSocket kullanır ve API'ye giden bir WebSocket aynı rewrite'tan geçer. Üretimde hiçbir upgrade işleyicisi kurulmaz (belirsiz: üretimin Next üzerinden herhangi bir WebSocket'e ihtiyacı olup olmadığı; kod hiçbir şey kurmaz).

### `src/proxy.ts` — her sayfadan önceki kapı

Next 16 bu dosyaya `proxy` der (eskiden "middleware"). Sayfalar çizilmeden önce çalışır.

#### `missing` (sabit)
`"/_/missing"`: hiçbir sayfanın sahip olmadığı bir yol. Buraya rewrite etmek, 404 durumuyla normal 404 sayfasını verir; böylece gizli bir şey bir yazım hatasıyla aynı görünür.

#### `pages` (sabit, Set)
Kendi gerçek sayfası olan ilk yol parçaları: boş (ana sayfa), `dashboard`, `login`, `connect`, `jam`, `setup`, `pay`, `share-image`, `robots.txt`, `sitemap.xml`, `sitemaps`, `llms.txt`, `manifest.webmanifest`, `terms`, `privacy`, `refunds`. Bunların dışındaki her tek ilk parça gizli yönetici yolu sayılır.

#### `adminPages` (sabit, Set)
Yönetici ana adresinin altındaki ikinci parçalar: `setup`, `landing`, `docs`, `network`, `users`, `plans`, `pre-registrations`, `plan-requests`, `mail`, `jams`, `incidents`, `operations`, `observe`, `stats`.

#### `proxy(request)` (dışa aktarılan, async)
Parametre: bir `NextRequest`. Bir `NextResponse` döndürür. Karar sırası:
1. `@/lib/site-fetch` içinden `fetchSite(x-ansekai-client)`: backend'den `GET /api/site` ister (no-store). Herhangi bir hatada `fallbackSite` döndürür: setup true, local false, public false (kapalı bir site); böylece ölü bir backend özel bir siteyi asla açmaz.
2. Kurulmamış (`!site.setup`): yerel olmayan 404 rewrite alır; yerel `/setup` üzerinde `next()`, başka yerlerde `/setup`'a yönlendirme alır.
3. `site.role === "node"`: herkese 404 rewrite.
4. Yol `/setup` ve zaten kurulmuş: `/`'a yönlendir.
5. `!site.public && !site.local`: 404 rewrite (internete kapalı özel site).
6. Yol `/` ve landing sayfası yok: `/login`'e yönlendir.
7. Yolu parçala. İlk parça `pageGroups` içindeyse (`engines`, `compare`, `guides`) ve iki ya da daha çok parça varsa: `pagePaths` içinde olmayan bir yol ya da açılış sayfası kapalı bir site 404 rewrite alır. Bilinen bir sayfa `next.config.ts` içindeki önbellek başlığıyla geçer; `listed(site)` false ise `X-Robots-Tag: noindex, nofollow` da eklenir: bu sayfalar, sitenin bulunmak isteyip istemediği bilinmeden önce derlenir. Site herkese açık değilse, yani onu yalnızca bu makine görüyorsa, sayfa `private, no-store` alır: öndeki bir önbellek onu internete verirdi. `/guides` gibi tek parça bir sayfa değildir ve sonraki kontrole gider.
8. İlk parça `jam` ise: yalnızca temiz bir adla `/jam/<ad>` (`isSlug`) devam eder, o da `fetchJam(ad, client)` böyle bir jam olmadığını söylemezse. Geri kalan her şey 404 rewrite alır. 404 buradan gelmek zorundadır, sayfa jam'ini bilmeden yola çıkar. Bkz. [bir jam'in sayfası](../frontend-jams/part-1.md#bir-jamin-sayfası).
9. İlk parça varsa ve `pages` içinde değilse VE (tek parça ise YA DA tam iki parça ise ve ikincisi `adminPages` içindeyse): `adminState(parts[0], cookie, client)` çağrılır (`GET /api/admin/state`, `x-ansekai-admin` başlığı yola ve ziyaretçinin çerezine ayarlanır). null dönerse (yanlış yol, giriş yapılmamış, hata) 404 rewrite.
10. Aksi halde `NextResponse.next()`.
Yönlendirmeler ve rewrite'lar `new URL(..., request.url)` ile kurulur. Her istekte `fetchSite` çağrılır; yani gezinme başına bir backend çağrısı (yönetici yollarında ve bir jam'in sayfasında bir tane daha). Sınır durumu: üç ya da daha fazla parça, ya da ikinci parçası `adminPages` içinde olmayan iki parçalı bir yol burada kontrol edilmez (Next'e düşer; orada sayfalar ya da 404 devreye girer). Yeni bir yönetici alt sayfası `adminPages`'e eklenmelidir: eklenmezse sayfa yine kendisi `adminState` sorar ve bir şey göstermez, ama bir tahmin her zamanki 404 yerine yönetici tarafının başlığını taşıyan bir 200 alır.

`proxy`'nin kullandığı `@/lib/site-fetch` yardımcıları (bu dosya bu parçanın dışında, yalnızca özet): `fetchSite(client)`, backend OK olmayan bir durumla ya da geçersiz JSON ile yanıt verdiğinde de `fallbackSite` döndürür, yanıtı `fallbackSite` üzerine birleştirir ve `language` bilinen bir dil değilse onu `"en"` yapar. `backendHeaders(client)`, `x-ansekai-frontend` (sır) ve `x-ansekai-client` döndürür, ama yalnızca `client` null değilse; istemci yoksa ikisini de göndermez ve backend çağrıyı yabancı sayar. `adminState(path, cookie, client)`, OK yanıtta ayrıştırılmış JSON'u döndürür, aksi halde `null`. `fetchJam(slug, client)`, `GET /api/jam` sorar: `null` böyle bir jam yok, `undefined` şu anda söylenemiyor demektir, o zaman sayfa devam eder.

#### `config` (dışa aktarılan, Next matcher)
Şunları atlayan bir regex'li `matcher`: `api/`, `oauth/`, `mcp` ve `mcp/docs` (tam eşleşme), `.well-known/oauth-`, `_next/`, `characters/`, `models/`, `landing/`, `worlds/` ve `draco/` altındaki dosyalar, `logo.svg` ve `icon.svg`. Neden: API, OAuth ve MCP'nin backend'de kendi kapısı vardır ve herkese açık dosyalar yalnızca resim, video ya da modeldir. Dosya, noktalı bir addır: `/models/users` her yol gibi proxy'den geçer. `favicon.ico` yoktur, bu yüzden atlanmaz ve eksik bir sayfadır; atlansaydı kapalı bir sitede bile ona `[admin]` rotası cevap verirdi.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `ANSEKAI_BACKEND_URL` | varsayılan `http://127.0.0.1:4000` | rewrite'lar (`next.config.ts`) ve fetch'ler (`site-fetch.ts`) için backend adresi |
| `PORT` | varsayılan `3000` | `server.mjs` portu |
| `HOSTNAME` | varsayılan `0.0.0.0` | dinleme adresi |
| `ANSEKAI_TRUST_PROXY` | açmak için `"true"` | soket loopback iken istemci adresini `X-Forwarded-For`'dan al |
| `ANSEKAI_FRONTEND_SECRET` | `install.sh` yazar | `x-ansekai-frontend` olarak gönderilen ortak sır |
| `__NEXT_PRIVATE_STANDALONE_CONFIG` | `server.mjs` ayarlar | standalone sunucu için derleme yapılandırması |
| `--dev` | bayrak | dev modu, hot reload, upgrade işleyicisi |
| `x-ansekai-client` | başlık | gerçek istemci adresi |
| `x-ansekai-admin` | başlık (`site-fetch.ts` içinde ayarlanır) | kontrol edilen gizli yönetici yolu |
| `/models`, `/landing`, `/worlds`, `/characters` dosyalarının ve `/logo.svg` önbelleği | `max-age=604800`, `stale-while-revalidate=86400` | bir hafta artı bir gün |
| `lib/pages` sayfalarının önbelleği | `max-age=0`, `s-maxage=60` | ortak bir önbellekte bir dakika, `RSC` başlıklı istekte `no-store` |
| sayfa başlıkları | `X-Frame-Options: DENY`, `frame-ancestors 'none'; base-uri 'self'; object-src 'none'` | çerçevelemek, başka bir taban adres ve eklenti yasak |
| `missing` | `/_/missing` | 404 hedefi |

## Dikkat edilmesi gerekenler

- Her zaman `server.mjs` ile başlatın (`npm start` / `npm run dev`). `next start` başlık damgalamaz; backend yabancı görür ve panel sanki internetten gelmiş gibi davranır.
- Başlıkların üzerine bilerek yazılır. `name`'i gelen bir değeri koruyacak şekilde asla değiştirmeyin.
- `ANSEKAI_TRUST_PROXY=true` iken ve `X-Forwarded-For`'a ekleme yapmayan bir proxy ile, ziyaretçi adresi taklit edebilir. Yalnızca aynı makinede kontrol ettiğiniz bir proxy'nin arkasında açın.
- Backend kapalıysa `fallbackSite` ve kapalı site olur (yerel olmayanlara 404). Bu bilinçlidir: güvenli tarafta kapanır (fail closed).
- `pages` her gerçek üst düzey rotayı listelemelidir. Bu kümede olmayan yeni bir üst düzey sayfa olası yönetici yolu sayılır ve yönetici kontrolü geçmedikçe 404 döndürür.
- Yeni yönetici alt sayfaları `adminPages`'e eklenmelidir.
- OAuth/MCP rewrite'ları `beforeFiles` içinde durur; böylece her şeyi yakalayan yönetici parçası onları almaz. Bunları `afterFiles`'a taşımayın.
- Üretim, `next()`'e `hostname` ve `port` vermemelidir (Caddy arkasında EPROTO).
- Matcher `api/`'yi dışlar: API çağrıları proxy tarafından kapıdan geçirilmez, backend onları kendisi kontrol eder.
- Bir sayfanın önbellek kuralı `RSC` başlıklı istekleri dışarıda bırakmalıdır (`headers()` içinde `missing`), yoksa böyle tek bir istek önbelleğe herkes için bir yönlendirme koyar.
- Matcher dışlamasındaki statik klasörler (`characters/`, `models/`, `landing/`, `worlds/`, `draco/`) gerçek public klasörleriyle eşleşmelidir.

## Nasıl değiştirilir

- **Yeni bir üst düzey sayfa ekleme** (örneğin `/pricing`): sayfayı oluşturun, sonra `src/proxy.ts` içindeki `pages` kümesine `"pricing"` ekleyin. Kapı gerektirmeyen, `public/` içindeki statik bir dosyaysa bunun yerine `matcher` dışlamasına ekleyin.
- **Yeni bir yönetici alt sayfası ekleme**: `src/app/[admin]/<name>/page.tsx` oluşturun, `<name>`'i `src/proxy.ts` içindeki `adminPages`'e ekleyin.
- **İletilecek yeni bir backend rotası ekleme**: `next.config.ts` içindeki `rewrites()` içine bir rewrite ekleyin (yönetici catch-all'unu geçmesi gerekiyorsa `beforeFiles`, değilse `afterFiles`), proxy'nin çalışmaması gerekiyorsa `proxy.ts` içindeki `matcher` dışlamasına da ekleyin.
- **Yeni bir güvenlik başlığı ya da önbellek kuralı ekleme**: `next.config.ts` içindeki `headers()`'ın döndürdüğü diziye bir nesne ekleyin.
- **Backend için başka bir başlık ekleme**: `server.mjs` içindeki `name` içinde ayarlayın, `src/lib/site-fetch.ts` içindeki `backendHeaders`'ta ve backend kontrolünde okuyun.
