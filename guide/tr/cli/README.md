# cli modülü: `ansekai` komut satırı aracı

## Nedir, basitçe

Ansekai, bu projenin oyun arka ucu (backend) platformudur. Ansekai üzerindeki bir oyun, **Luau** (küçük ve hızlı bir betik dili) ile yazılmış sunucu kodu çalıştırır. Bu kod üç türdür:

- **plugin**: bir şey olduğunda çalışan kod, örneğin bir oyuncu çağrısı.
- **room template** (bu araçta `rooms`): bir **room**'un (canlı maç alanı) kodu ve ayarları.
- **loop**: bir tick hızıyla tekrar tekrar çalışan kod, zamanlayıcı gibi.

Normalde bu kod web **panelinde** (yönetim sitesi) düzenlenir. Panel aynı mantığı **Kumi** (Ansekai'nin görsel betik sistemi) ile graf olarak da çizebilir.

`ansekai` CLI'ı (klasör `Ansekai/SDKs/cli`, npm paketi `ansekai`, sürüm 1.0.0, MIT, Node 20 veya üstü, bağımlılık yok), bir git deposundaki `.luau` dosyalarıyla oyunda saklanan kodu birbirine eşit tutar:

- `ansekai push` dosyalarınızı oyuna gönderir (`--publish` ile canlı da yapar).
- `ansekai pull` oyundaki kodu dosyalarınıza yazar.
- `ansekai status` farkları gösterir.
- `ansekai init` oyunda zaten olanlardan `ansekai.json` üretir.
- `ansekai whoami` anahtarınızın hangi oyuna ve hangi kapsamlara (scope) sahip olduğunu gösterir.

Giriş bilgisi bir **deploy key**'dir; panelde oyunun Settings sayfasında üretilen bir gizli anahtardır. **Scope**'ları (izinleri) vardır: `read`, `write`, `publish`. Yalnızca `ANSEKAI_DEPLOY_KEY` ortam değişkeniyle verilir.

## Sistemde nerede durur

```
 geliştirici / CI işi
        |  `ansekai push` çalıştırır (anahtar ANSEKAI_DEPLOY_KEY içinde)
        v
  bin/ansekai.mjs -> src/cli.mjs --(src/api.mjs, HTTPS + Bearer anahtar)--> Ansekai sitesi (main sunucu)
        ^                                                                    /api/deploy/whoami
        |                                                                    /api/game/plugins, rooms, loops ...
  git deposundaki dosyalar (ansekai.json + *.luau)
```

- Kim çağırır: terminaldeki bir kişi veya bir CI işi. Depodaki başka hiçbir şey bunu içe aktarmaz.
- Neyi çağırır: yalnızca Ansekai sitesinin HTTP API'sini (panel API'si). Node'larla veya veritabanıyla doğrudan konuşmaz.
- `SDKs/` içinde, oyun SDK'larının yanında duran bağımsız bir Node programıdır; sunucuyla ortak kodu yoktur.

## Dosyalar ve nerede okunur

| Dosya | Ne barındırır | Ayrıntı |
| --- | --- | --- |
| `bin/ansekai.mjs` | Çalıştırılabilir giriş, `main`'i çağırır ve çıkış kodunu ayarlar | [part-1](part-1.md#binansekaimjs--çalıştırılabilir-giriş-noktası) |
| `src/api.mjs` | `ApiError` ve `Api`: anahtarlı HTTP istemcisi, JSON girer çıkar | [part-1](part-1.md#srcapimjs--deploy-keyli-http-istemcisi) |
| `src/kinds.mjs` | `kinds` ve `kindNames`: plugin, rooms, loops için rota ve ayar tablosu | [part-1](part-1.md#srckindsmjs--üç-sunucu-kodu-türü-ve-rotaları) |
| `src/config.mjs` | `readConfig`, `entriesOf`, `writeConfig`, `insideRepository`: `ansekai.json` okuma ve denetleme | [part-1](part-1.md#srcconfigmjs--ansekaijson-dosyasını-okuma-ve-denetleme) |
| `src/files.mjs` | `readInside`, `writeInside`: deponun dosyaları, önce bağlantılara bakılır | [part-1](part-1.md#srcfilesmjs--deponun-içinde-okuma-ve-yazma) |
| `src/sites.mjs` | `knowsSite`, `rememberSite`: bir kişinin adını verdiği siteler | [part-1](part-1.md#srcsitesmjs--bir-kişinin-adını-verdiği-siteler) |
| `src/cli.mjs` | `parse`, sitenin denetimi (`siteFor`), komutlar ve `main` | [part-1](part-1.md#srcclimjs--ayrıştırma-güvenlik-denetimleri-ve-beş-komut) |
| `test/cli.test.mjs` | Sahte bir panel sunucusuna karşı uçtan uca testler | [part-1](part-1.md#testclitestmjs--sahte-bir-panelle-uçtan-uca-testler) |
| `package.json` | Ad, sürüm, `bin`, `files` (yalnızca `bin` ve `src` yayımlanır), `npm test` | [part-1](part-1.md#ayarlar-sabitler-ve-sınırlar) |

Modülün tamamı tek bir bölüm dosyasındadır: [part-1.md](part-1.md). "Ayarlar, sabitler ve sınırlar", "Isıran şeyler" ve "Nasıl değiştirilir" bölümleri en hızlı özettir. Mimari [ARCHITECTURE.tr.md](../../../SDKs/cli/ARCHITECTURE.tr.md) dosyasındadır.

## Temel kavramlar

- **`ansekai.json`**: depodaki ayar dosyası. Girdileri listeler: bir ad ve bir dosya (rooms ve loops için ayarlar da). `url` ve `game` de içerebilir.
- **kind (tür)**: plugins, rooms veya loops. `src/kinds.mjs`, panel API'sinin türe göre küçük farklarını gizler.
- **entry (girdi)**: `ansekai.json` içindeki bir ad; `entriesOf` onu `{kind, name, file, settings}` yapar.
- **önce plan, sonra iş**: `push` önce her şeyi okur ve denetler, ancak sonra değişiklik gönderir.
- **Kumi graf koruması**: bir öğe Kumi ile çizilmişse `push`, `--replace-graph` verilmedikçe reddeder; çünkü kod göndermek grafı siler.
- **anahtar ve site güvenliği**: anahtar yalnızca sizin şimdi ya da daha önce bir kez adını verdiğiniz bir siteye gider; depodaki dosya onu başka yere yönlendiremez. `CI` ayarlı olan CI'da ad her seferinde verilmelidir.
- **depo içinde kalma**: `ansekai.json` içindeki dosya yolları, symlink'ler üzerinden de olsa, depo içinde kalmalıdır; hiçbir yere gitmeyen bir bağlantı da reddedilir.
- **çıkış kodları**: 0 tamam, 1 sorun, 2 komut yok.

## Yeni gelen için okuma sırası

1. Bu README, sonra [part-1.md](part-1.md) dosyasının ilk iki bölümü ("Bu bölüm nedir", "Baştan sona nasıl çalışır").
2. `src/kinds.mjs` ve `src/config.mjs` (küçüktür, ayarın ne demek olduğunu gösterir).
3. `src/api.mjs`, sonra `src/cli.mjs` içindeki yardımcılar (`parse`, `siteFor`, `connect`, `needs`).
4. `status`, `push`, `pull`, `init` komutları.
5. `test/cli.test.mjs`: her davranışın gerçek örneklerini gösterir.
6. Akışlar, hatalar, güvenlik ve tarifler için [ARCHITECTURE.tr.md](../../../SDKs/cli/ARCHITECTURE.tr.md).
