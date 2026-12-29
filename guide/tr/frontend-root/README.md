# frontend-root: dizin

## Bu modül nedir

Ansekai bir oyun backend'idir. Asıl işi bir C++ programı yapar ("backend", varsayılan port 4000). Web paneli ("frontend", Next.js ile yazılmış) açılış sayfasını, girişi ve admin tarafını gösterir.

Bu modül, frontend'in kökündeki dört dosyadır. Küçüklerdir ama her istek bunlardan geçer:

- `server.mjs` Next'i kendi node `http` sunucumuzun içinde başlatır. Her isteğe gerçek ziyaretçi adresini ve ortak bir sırrı yazar.
- `src/proxy.ts` hiçbir sayfa çizilmeden önce çalışan kapıdır. Karar verir: kurulum, 404, girişe yönlendirme veya geçiş.
- `next.config.ts` Next ayarlarını tutar: standalone derleme, güvenlik ve önbellek başlıkları, `/api`, `/oauth`, `/mcp` ve `/mcp/docs` isteklerini backend'e yollayan rewrite kuralları.
- `package.json` ad, sürüm, script'ler ve bağımlılıkları tutar.

Kelimeler. **main**, paneli ve veritabanını tutan sunucudur. **node** yalnızca oyun çalıştıran, sitesi olmayan sunucudur. **admin tarafı**, gizli bir ilk yol parçasının altındaki saklı panel bölümüdür. **Caddy**, üretimde önde duran web sunucusudur. **Tsunagi**, backend'in altındaki io_uring ağ motorudur; bu modülde kullanılmaz.

## Sistemdeki yeri

```
tarayıcı / Caddy  ->  server.mjs  ->  Next (next.config.ts rewrite, src/proxy.ts)  ->  sayfalar
                                          |
                                          +-> C++ backend: /api/site, /api/admin/state, /api/*, /oauth/*, /mcp, /mcp/docs
```

- Onu kim çağırır: tarayıcı, üretimde Caddy. `deploy/systemd/ansekai-panel.service` birimi `node server.mjs` çalıştırır.
- O kimi çağırır: backend'i HTTP ile, `src/lib/site-fetch.ts` içindeki `fetchSite`, `fetchJam` ve `adminState` (bu modülün dışında) ve rewrite kuralları üzerinden. Proxy ayrıca motor sayfalarının, karşılaştırmaların ve rehberlerin listesini (`src/lib/pages/index.ts`) ve `listed`'i (`src/lib/listing.ts`) okur.

## Dosya tablosu

| Dosya | Ne tutar | Ayrıntı |
|---|---|---|
| `server.mjs` | node sunucusu, istemci adresi yazma, standalone ayarı | [part-1, server.mjs](part-1.md#servermjs--nextin-önündeki-node-sunucusu) |
| `src/proxy.ts` | `proxy`, `pages`, `adminPages`, `missing`, matcher `config` | [part-1, proxy.ts](part-1.md#srcproxyts--her-sayfadan-önceki-kapı) |
| `next.config.ts` | `backendUrl`, başlıklar, rewrite, standalone çıktı | [part-1, next.config.ts](part-1.md#nextconfigts--next-ayarları-standalone-derleme-başlıklar-rewrite-kuralları) |
| `package.json` | script'ler, bağımlılıklar, sürüm | [part-1, package.json](part-1.md#packagejson--ad-sürüm-scriptler-ve-bağımlılıklar) |

Mimari görünüm: [ARCHITECTURE.tr.md](../../../frontend/ARCHITECTURE.tr.md).

## Ana kavramlar

- **Başlık yazma.** `server.mjs`, `x-ansekai-client` ve `x-ansekai-frontend` başlıklarını her zaman ezer. Backend istemci adresine yalnızca doğru sırla inanır.
- **Kapalı kalarak hata verme.** Backend'e ulaşılamazsa `fallbackSite` siteyi kapalı tutar.
- **Gizli admin yolu.** `pages` içinde olmayan her tek ilk yol parçası olası admin yolu sayılır ve `adminState` ile denetlenir. Yanlış tahmin, yazım hatasıyla aynı 404'ü görür (`/_/missing`).
- **Derlenmiş sayfalar.** Motor sayfaları, karşılaştırmalar ve rehberler hazır HTML'dir. Gösterilip gösterilmeyeceklerine yine her istekte proxy karar verir, öndeki bir önbellek onları bir dakika tutabilir.
- **Rewrite sırası.** OAuth ve MCP kuralları `beforeFiles` içindedir, admin yakalayıcısı onları almasın diye. `/api` `afterFiles` içindedir.
- **Standalone derleme.** Sürüm `output: "standalone"` çalıştırır; `server.mjs` derleme ayarını Next'e geri verir.

## Yeni başlayan için okuma sırası

1. `package.json` (script'ler: nasıl başlar).
2. `server.mjs` (her isteğe ilk ne olur).
3. `src/proxy.ts` (kararlar).
4. `next.config.ts` (başlıklar ve rewrite).
5. [part-1.md](part-1.md) içindeki "Dikkat edilmesi gerekenler" ve "Nasıl değiştirilir" bölümleri.
