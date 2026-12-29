# Frontend kökü: mimari

Kapsam: `Ansekai/frontend` içindeki `server.mjs`, `src/proxy.ts`, `next.config.ts`, `package.json`. Sembol ayrıntıları: [guide/tr/frontend-root/part-1.md](../guide/tr/frontend-root/part-1.md). Dizin: [README](../guide/tr/frontend-root/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

## Parçalar ve nasıl konuşurlar

- `server.mjs`: Next'i barındıran node `http` sunucusu. Başlıkları yazar.
- Next istek işleyicisi: `next.config.ts` içindeki `headers()` ve `rewrites()` kurallarını uygular.
- `src/proxy.ts`: sayfalardan önceki kapı. `src/lib/site-fetch.ts` içindeki `fetchSite`, `fetchJam` ve `adminState`'i, `src/lib/pages/index.ts` listesini ve `src/lib/listing.ts` içindeki `listed`'i kullanır.
- C++ backend (port 4000 veya `ANSEKAI_BACKEND_URL`): panelin çağırdığı tek şey.

## Ana veri akışı

```
tarayıcı/Caddy
   |
server.mjs  name(): x-ansekai-client = clientOf(request), x-ansekai-frontend = ANSEKAI_FRONTEND_SECRET
   |
Next işleyici -- beforeFiles: /oauth/*, /mcp, /mcp/docs, /.well-known/oauth-* ----> backend
   |
proxy.ts (matcher şunlar için atlar: api/, oauth/, mcp, mcp/docs, _next/, characters/, models/, landing/, worlds/, draco/ dosyaları, logo/icon)
   |-- fetchSite() ---> GET /api/site
   |     kurulmamış: yerel değilse 404 rewrite; yerelse /setup
   |     role node -> 404
   |     kurulmuşken /setup -> / yönlendirmesi
   |     public değil ve yerel değil -> 404
   |     açılış sayfası yokken "/" -> /login yönlendirmesi
   |     /engines/*, /compare/*, /guides/*: bilinen sayfa ve açılış sayfası açık -> geçer, ortak önbellekler için Cache-Control'ü next.config.ts koyar
   |       (listelenmiyorsa + X-Robots-Tag noindex, herkese açık değilse no-store), değilse 404
   |-- /jam/<ad> -> fetchJam() ---> GET /api/jam
   |     böyle bir jam yoksa ya da /jam altında başka bir şeyse -> 404
   |-- admin biçimli yol -> adminState() ---> GET /api/admin/state (+cookie, x-ansekai-admin)
   |     null -> 404
   v
sayfa   ... afterFiles: /api/:path* ----> backend
```

## Durum ve nerede yaşar

Kendi veritabanı ve dosyası yok. Bellek: yalnızca sabitler ve `process.env`. Okunan dosya: `.next/required-server-files.json` (derleme ayarı, açılışta `readBuiltConfig` ile bir kez). Ortam: `ANSEKAI_BACKEND_URL`, `PORT`, `HOSTNAME`, `ANSEKAI_TRUST_PROXY`, `ANSEKAI_FRONTEND_SECRET`, `__NEXT_PRIVATE_STANDALONE_CONFIG` (`server.mjs` yazar). Site durumu backend'dedir ve her gezinmede sorulur (`cache: "no-store"`).

## İş parçacıkları ve kilitler

Tek node süreci, tek olay döngüsü. Kilit yok, worker yok. En üstteki `await app.prepare()` dinlemeden önce biter.

## Nasıl bozulur ve toparlanır

- Backend kapalı veya cevap bozuk: `fallbackSite` (setup true, local false, public false), yani site kapalı. `adminState` `null` döner, admin yolları 404 verir.
- Derleme ayarı yok: `readBuiltConfig` `null` döner; Next `conf` olmadan yaratılır.
- Süreç çökerse: systemd `Restart=always`, `RestartSec=2` (`ansekai-panel.service`).

## Güvenlik sınırları

- Güvendiği: soket adresi; `X-Forwarded-For` yalnızca `ANSEKAI_TRUST_PROXY=true`, soket loopback ise ve o zaman yalnızca son eleman.
- Denetlediği: gelen `x-ansekai-client` ve `x-ansekai-frontend` her zaman ezilir. Backend bunları yalnızca doğru sır ve yerel soketle kabul eder (`backend/src/http/server.cpp`).
- Her yoldaki başlıklar: `X-Frame-Options: DENY` ve `frame-ancestors 'none'`, `base-uri 'self'`, `object-src 'none'` içeren bir Content-Security-Policy.
- Admin tarafı: `proxy.ts` içinde `adminState` ile kapılı; her sayfa yeniden sorar (`src/app/[admin]/admin-page.tsx`). Kilitli bir oturum proxy'den geçer ve yalnız kilit ekranını alır.
- Servis `ansekai-web` kullanıcısıyla, `ProtectSystem=strict` ile çalışır; `/etc/ansekai` gizlidir (env dosyası hariç).
- API, OAuth ve MCP proxy ile kapılanmaz; backend kapılar.

## Performans sınırları

Gezinme başına bir backend çağrısı (`/api/site`), admin yollarında ve bir jam'in sayfasında iki. Modeller, açılış sayfasının resim ve videoları, sayfaların resimleri, karakterler ve logo bir hafta önbellekte (`max-age=604800`, `stale-while-revalidate=86400`). `src/lib/pages` sayfaları derlemeden çıkan düz HTML'dir; proxy yine de sitenin açık olup olmadığını sorar, `next.config.ts` öndeki bir önbelleğin onları bir dakika tutmasına izin verir (`public, max-age=0, s-maxage=60`), 404 ise `no-store` kalır. Next yönlendiricisinin isteği (`RSC` başlığı) da `no-store` alır: cevabı aynı adres altında veri ya da yönlendirmedir. Açılış sayfası her istekte, `"use cache"` olmadan çizilir: React saklanan sonucu yine HTML'e çevirmek zorunda kalırdı. (unclear: ölçülmüş sayılar; kodda yok.)

## Testler

Bu dört dosyayı doğrudan kapsayan test dosyası yok. `npm test` yalnızca `src/lib` testlerini (planların metinleri, bir kartın gösterdiği aralık, uygulamanın kodları ve admin tarafının yardımcısının dışından istek göndermediği) ve `src/lib/kumi` testlerini çalıştırır. Asıl denetim, deploy değişikliğinden sonra `deploy/test/run.sh`.

## Nasıl eklenir veya değiştirilir

- Yeni üst düzey sayfa: ilk parçasını `src/proxy.ts` içindeki `pages` kümesine ekle.
- Aramalar için yeni sayfa (motor, karşılaştırma, rehber): burada değişiklik yok, `src/lib/ARCHITECTURE.tr.md`'ye bak. Yeni bir grup, `pageGroups` içinde bir ad, bir rota klasörü ve `next.config.ts` içindeki iki önbellek kuralında adını ister.
- Yeni admin alt sayfası: `src/app/[admin]/<name>/page.tsx` klasörünü aç ve `<name>` değerini `adminPages` kümesine ekle.
- Yeni iletilecek backend yolu: rewrite ekle (admin yakalayıcısını geçmesi gerekiyorsa `beforeFiles`, yoksa `afterFiles`) ve gerekirse `matcher` istisnasını genişlet.
- Yeni başlık veya önbellek kuralı: `next.config.ts` içindeki `headers()` dizisine ekle.
- Backend için yeni başlık: `server.mjs` içindeki `name` ile yaz, `src/lib/site-fetch.ts` içindeki `backendHeaders` ile oku, backend'de denetle.
- Asla `next start` ile başlatma: başlık yazmayı atlar. Üretimde `next()` içine `hostname` ve `port` verme (Caddy arkasında EPROTO).
