# 4. Repo ve klasör haritası

Aşağıdaki her şey gerçek klasörlerden (`ls`) ve her birinin `.git` klasörlerinden ve `origin` adreslerinden listelendi. Yollar proje kökünden, `GameBackend/`, başlar.

## Önce: kaç repo var?

Proje **birkaç git reposudur**, bazıları başkalarının içinde. Bir "repo", kendi değişiklik geçmişi olan (içinde bir `.git` klasörü bulunan) tek bir klasördür.

```
GameBackend/
|-- Ansekai/            repo  github.com/ansekaihq/Ansekai        sunucu, panel, deploy, CLI, docs planları
|   |-- SDKs/
|   |   |-- native/     repo  github.com/ansekaihq/Ansekai-Native   C API'li C++ SDK
|   |   |-- web/        repo  github.com/ansekaihq/Ansekai-Web      tarayıcı ve Node SDK'sı
|   |   |-- godot/      repo  github.com/ansekaihq/Ansekai-Godot    Godot eklentisi
|   |   |-- unity/      repo  github.com/ansekaihq/Ansekai-Unity     Unity paketi
|   |   `-- cli/        (Ansekai reposunun bir klasörü, kendi reposu DEĞİL)
|-- Tsunagi/            repo  github.com/ansekaihq/Tsunagi         ağ ve dosya motoru
|-- Kura/               repo  github.com/ansekaihq/Kura            nesne deposu
|-- Docs/               repo  github.com/ansekaihq/Ansekai-Docs    docs web sitesi
|-- Sasayaki/           repo  (origin: git@github.com:wyrexdev/Sasayaki.git)   yapay zeka modeli
|-- Inkpop/             repo  (.git klasörü var, origin adresi yok)   örnek oyun
`-- build/              bir derleme klasörü (aşağıya bak), kaynak değil
```

İç içe repo (`SDKs/native` gibi), başka bir klasörün içinde duran ayrı bir projedir. Ansekai README'si der ki: "The SDKs have repositories of their own... The end to end tests play them from `SDKs/native`, `SDKs/web` and `SDKs/godot` when they are cloned there."

`Tsunagi` ve `Kura` "bu reponun yanında olmalı, ya da `TSUNAGI_DIR` ve `KURA_DIR` onlara işaret etmeli" (Ansekai README'si).

## Ayrıntılı rehberleri nerede bulursun

Her modül için iki tür rehber dosyası vardır:

- `ARCHITECTURE.md` (ve `ARCHITECTURE.tr.md`): kodun yanında. Parçalar nasıl konuşur, veri akışları, thread'ler, hata durumları, güvenlik, nasıl değiştirilir.
- `guide/tr/<modül>/README.md` ve `part-N.md` (ve `guide/en` altında aynıları): modülün düz kelimelerle ne olduğu ve her dosya ile fonksiyon için bir not.

## Repo 1: Ansekai (`Ansekai/`)

| Klasör | İçinde ne var |
| --- | --- |
| `README.md`, `CHANGELOG.md`, `CONTRIBUTING.md`, `CLA.md`, `SECURITY.md`, `LICENSE` | Ön sayfa, sürüm başına değişiklik listesi, katkıcılar için kurallar, lisans kâğıtları |
| `backend/` | C++ sunucusu (aşağıdaki tabloya bak) |
| `frontend/` | Next.js ile panel, site ve kurulum (aşağıya bak) |
| `deploy/` | Sunucuları kuran ve güncelleyen betikler. [ARCHITECTURE](../../../deploy/ARCHITECTURE.tr.md), [rehber](../deploy/README.md), [nasıl çalıştırılır](../../../deploy/README.md) |
| `SDKs/` | SDK'lar (kendi repoları) ve CLI |
| `docs/` | Markdown planlar: [cluster.md](../../../docs/cluster.md), [physics.md](../../../docs/physics.md), [rooms.md](../../../docs/rooms.md), [worlds.md](../../../docs/worlds.md). [rehber](../docs-folder/README.md) |
| `guide/` | Bu rehber: `en/` ve `tr/` |
| `.github/` | GitHub'da kodu denetleyen robotlar: iş akışları ve `scripts/backend-ci.sh` ([rehber](../docs-folder/README.md)) |

### `backend/` üst seviye ([rehber](../backend-root/README.md), [ARCHITECTURE](../../../backend/ARCHITECTURE.tr.md))

| Klasör ya da dosya | Ne |
| --- | --- |
| `CMakeLists.txt`, `cmake/` | Derleme tarifi. `ansekai_core` ve `ansekai` çalıştırılabilir dosyasını derler. `cmake/luau-saturate.cmake` ve `cmake/luau-time.cmake` Luau'yu, `cmake/box2d-pairs.cmake` ve `cmake/box2d-hits.cmake` Box2D'yi, `cmake/jolt-trees.cmake` Jolt'u indirildikten sonra yamalar |
| `src/` ve `include/ansekai/` | Kaynak (`.cpp`) ve başlıklar (`.hpp`), modül başına bir klasör |
| `migrations/` | PostgreSQL tablolarını oluşturan ve değiştiren numaralı SQL dosyaları (yazıldığı sırada 227 dosya, sonuncusu `227_log_docs.sql`). [rehber](../backend-migrations/README.md) |
| `cql/` | ScyllaDB için dört CQL dosyası: `001_usage`, `002_logs`, `003_compute`, `004_signed` |
| `tests/` | Birim testler, Python'da uçtan uca testler ve fuzzer'lar. [rehber](../backend-tests/README.md) |
| `certs/`, `mail/`, `storage/`, `cache/` | Yerel geliştirme dosyaları: test sertifikaları, mail logosu ve Kura'nın dosyaları ile disk cache'ini tuttuğu varsayılan klasörler |
| `build/`, `build-asan/`, `build-tsan/`, `build-fuzz/` | Bir geliştirici makinesindeki derleme çıktıları (kaynak değil). `asan`, `tsan` denetim araçlı derlemelerdir, bkz. 6. dosya |

### `backend/src/` modülleri

Her satır: modül, tek satırda ne yaptığı, sonra rehberi ve mimari dosyası.

| Modül | Ne yapar | Rehber | Mimari |
| --- | --- | --- | --- |
| `main.cpp` | Her şeyi başlatır, thread'lerin ve durdurma sırasının sahibidir | [backend-root](../backend-root/README.md) | [dosya](../../../backend/ARCHITECTURE.tr.md) |
| `core` | Taban katman: ortam değişkenlerinden ayar, bir thread havuzu, bir watchdog, disk yardımcıları, JSON okuyucusu, id denetimi | [backend-core](../backend-core/README.md) | [dosya](../../../backend/src/core/ARCHITECTURE.tr.md) |
| `http` | Tsunagi üstünde HTTP/1.1 ve WebSocket sunucusu, router ve kapı | [backend-http](../backend-http/README.md) | [dosya](../../../backend/src/http/ARCHITECTURE.tr.md) |
| `tls` | Sunucu için TLS (HTTPS'in şifrelemesi) | [backend-tls](../backend-tls/README.md) | [dosya](../../../backend/src/tls/ARCHITECTURE.tr.md) |
| `webtransport` | Tarayıcılar ve sunucular arası çağrılar için QUIC ve HTTP/3 sunucusu | [backend-webtransport](../backend-webtransport/README.md) | [dosya](../../../backend/src/webtransport/ARCHITECTURE.tr.md) |
| `link` | TCP ve UDP üstünde Self protokolü: oturumlar, mühürlü paketler | [backend-link](../backend-link/README.md) | [dosya](../../../backend/src/link/ARCHITECTURE.tr.md) |
| `wire` | Odaların istemcilerle kullandığı sıkıştırılmış ikili biçim | [backend-wire](../backend-wire/README.md) | [dosya](../../../backend/src/wire/ARCHITECTURE.tr.md) |
| `db` | PostgreSQL ile konuşan tek kod | [backend-db](../backend-db/README.md) | [dosya](../../../backend/src/db/ARCHITECTURE.tr.md) |
| `scylla` | ScyllaDB tarafı: tüm sunucuların paylaştığı kullanım ve loglar | [backend-scylla](../backend-scylla/README.md) | [dosya](../../../backend/src/scylla/ARCHITECTURE.tr.md) |
| `auth` | Panel hesapları için "kim soruyor?": kayıt, giriş, oturumlar | [backend-auth](../backend-auth/README.md) | [dosya](../../../backend/src/auth/ARCHITECTURE.tr.md) |
| `oauth` | Programlar bir sahip adına davranabilsin diye genel OAuth 2.1. MCP sunucusu ilk istemcisi | [backend-oauth](../backend-oauth/README.md) | [dosya](../../../backend/src/oauth/ARCHITECTURE.tr.md) |
| `mcp` | Yapay zeka asistanları için `/mcp` adresinde uzak MCP ucu, hesapsız dokümanlar için de `/mcp/docs` | [backend-mcp](../backend-mcp/README.md) | [dosya](../../../backend/src/mcp/ARCHITECTURE.tr.md) |
| `players` | Bir oyunun oyuncuları: kayıt, giriş, misafir, Google, token'lar, maille gelen kodlar, oyun çağrıları için kapı | [backend-players](../backend-players/README.md) | [dosya](../../../backend/src/players/ARCHITECTURE.tr.md) |
| `games` | Bir geliştiricinin oyunları: oluştur, modüller, plan limitleri, temizlik | [backend-games](../backend-games/README.md) | [dosya](../../../backend/src/games/ARCHITECTURE.tr.md) |
| `limits` | Küçük kapı: "bu istemci şimdi girebilir mi?" (hız sınırları ve kurallar) | [backend-limits](../backend-limits/README.md) | [dosya](../../../backend/src/limits/ARCHITECTURE.tr.md) |
| `data` | Player Data, bulut kayıtları | [backend-data](../backend-data/README.md) | [dosya](../../../backend/src/data/ARCHITECTURE.tr.md) |
| `realtime` | Realtime Database ve değişikliklerin canlı itilmesi | [backend-realtime](../backend-realtime/README.md) | [dosya](../../../backend/src/realtime/ARCHITECTURE.tr.md) |
| `storage` | Bir oyunun dosyaları: satırlar PostgreSQL'de, baytlar Kura'da | [backend-storage](../backend-storage/README.md) | [dosya](../../../backend/src/storage/ARCHITECTURE.tr.md) |
| `cache` | Hibrit önbellek, bellek artı bir disk katmanı | [backend-cache](../backend-cache/README.md) | [dosya](../../../backend/src/cache/ARCHITECTURE.tr.md) |
| `content` | Birçok dilde metinler ve uzaktan ayar | [backend-content](../backend-content/README.md) | [dosya](../../../backend/src/content/ARCHITECTURE.tr.md) |
| `plugins` | Luau makinesi: eklentiler, kancalar, işler, fizik, replica, history | [backend-plugins](../backend-plugins/README.md) | [dosya](../../../backend/src/plugins/ARCHITECTURE.tr.md) |
| `loops` | Zamanlayıcıyla tick atan ve hayatta kalan Luau betikleri | [backend-loops](../backend-loops/README.md) | [dosya](../../../backend/src/loops/ARCHITECTURE.tr.md) |
| `rooms` | Canlı maçlar, eşleştirme, başka sunucudaki odalar, sync | [backend-rooms](../backend-rooms/README.md) | [dosya](../../../backend/src/rooms/ARCHITECTURE.tr.md) |
| `worlds` | Fizik kontrolleri ve sync için seviye dosyaları (`AWLD`) | [backend-worlds](../backend-worlds/README.md) | [dosya](../../../backend/src/worlds/ARCHITECTURE.tr.md) |
| `jams` | Bu sunucunun desteklediği game jam'ler: katılımcılara yüksek limitli bir oyun daha | [backend-jams](../backend-jams/README.md) | [dosya](../../../backend/src/jams/ARCHITECTURE.tr.md) |
| `kumi` | Görsel betik grafiklerini kontrol eder ve geri okur; Luau'yu panel üretir | [backend-kumi](../backend-kumi/README.md) | [dosya](../../../backend/src/kumi/ARCHITECTURE.tr.md) |
| `network` | Çok sunucu: katılma, gossip, home'lar, imzalı üye çağrıları, sürümler | [backend-network](../backend-network/README.md) | [dosya](../../../backend/src/network/ARCHITECTURE.tr.md) |
| `office` | Main hangi makine, kopyadan geri gelen bir main ve bir hatayı geri almak için değişiklik kaydı | [backend-office](../backend-office/README.md) | [dosya](../../../backend/src/office/ARCHITECTURE.tr.md) |
| `site` | Site ayarları, kurulum, admin tarafı verisi, uyarılar | [backend-site](../backend-site/README.md) | [dosya](../../../backend/src/site/ARCHITECTURE.tr.md) |
| `billing` | Ödemeler, planlar, hesapları doğru planda tutmak | [backend-billing](../backend-billing/README.md) | [dosya](../../../backend/src/billing/ARCHITECTURE.tr.md) |
| `usage` | Her oyunun ne kullandığını sayıp fiyatlamak | [backend-usage](../backend-usage/README.md) | [dosya](../../../backend/src/usage/ARCHITECTURE.tr.md) |
| `logs` | Eklentilerin, döngülerin ve odaların bastığı satırlar, geliştirici okusun diye | [backend-logs](../backend-logs/README.md) | [dosya](../../../backend/src/logs/ARCHITECTURE.tr.md) |
| `metrics` | Admin grafikleri için sunucu hakkında sayılar | [backend-metrics](../backend-metrics/README.md) | [dosya](../../../backend/src/metrics/ARCHITECTURE.tr.md) |
| `mail` | Platformun e-postalarını yollar | [backend-mail](../backend-mail/README.md) | [dosya](../../../backend/src/mail/ARCHITECTURE.tr.md) |
| `game_mail` | Oyunların oyuncularına mailleri, geliştiricilerin mail hesapları üzerinden ya da Amazon SES ile bizim bir adresimizden | [backend-game-mail](../backend-game-mail/README.md) | [dosya](../../../backend/src/game_mail/ARCHITECTURE.tr.md) |
| `migrations` (klasör `backend/migrations`) | Tabloların SQL geçmişi | [backend-migrations](../backend-migrations/README.md) | [dosya](../../../backend/migrations/ARCHITECTURE.tr.md) |
| `tests` (klasör `backend/tests`) | Birim, uçtan uca ve fuzz testleri | [backend-tests](../backend-tests/README.md) | [dosya](../../../backend/tests/ARCHITECTURE.tr.md) |

### `frontend/` ([ARCHITECTURE](../../../frontend/ARCHITECTURE.tr.md), [rehber](../frontend-root/README.md))

| Klasör ya da dosya | Ne | Rehber |
| --- | --- | --- |
| `server.mjs` | Next.js'i barındıran ve her isteğe ziyaretçinin gerçek adresini ve `ANSEKAI_FRONTEND_SECRET` sırrını damgalayan bir Node sunucusu, böylece backend adrese inanabilir | [frontend-root](../frontend-root/README.md) |
| `src/proxy.ts` | Sayfalardan önceki kapı: kurulmamışsa 404 (ya da bu makine için kurulum sayfası), node ise 404 | [frontend-root](../frontend-root/README.md) |
| `next.config.ts`, `package.json` | Next.js ayarları; betikler `dev`, `build`, `start`, `lint`, `test` | [frontend-root](../frontend-root/README.md) |
| `src/app/` | Her URL için bir klasör. `page.tsx` bir sayfa çizer. Üstte: açılış, `login`, `setup`, `connect` (OAuth onayı), `engines`, `compare` ve `guides` (aramanın götürdüğü sayfalar), `privacy`, `terms`, `refunds`, `llms.txt`, `share-image`, `sitemap.xml`, `sitemaps` | [frontend-app-root](../frontend-app-root/README.md), [login](../frontend-app-login/README.md), [setup](../frontend-app-setup/README.md), [küçükler](../frontend-app-small/README.md) |
| `src/app/[admin]/` | Admin tarafı: ağ, uyarılar, operasyonlar, docs editörü, açılış sayfası editörü, kullanıcılar, olaylar, plan istekleri, ön kayıtlar ve daha fazlası | [frontend-app-admin](../frontend-app-admin/README.md) |
| `src/app/dashboard/` | Panel: oyun listesi, planlar, bakiye, maliyetler, hesap | [kök](../frontend-dashboard-root/README.md), [hesap](../frontend-dashboard-account/README.md), [bakiye](../frontend-dashboard-balance/README.md), [maliyetler](../frontend-dashboard-costs/README.md), [game jam'ler](../frontend-jams/README.md), [planlar](../frontend-dashboard-plans/README.md) |
| `src/app/dashboard/games/[gameId]/` | Bir oyunun her özelliği için bir sayfa | [oyun kökü](../frontend-dashboard-game-root/README.md), [auth](../frontend-dashboard-game-auth/README.md), [cache](../frontend-dashboard-game-cache/README.md), [content](../frontend-dashboard-game-content/README.md), [data](../frontend-dashboard-game-data/README.md), [down](../frontend-dashboard-game-down/README.md), [loops](../frontend-dashboard-game-loops/README.md), [mail](../frontend-dashboard-game-mail/README.md), [plugins](../frontend-dashboard-game-plugins/README.md), [realtime](../frontend-dashboard-game-realtime/README.md), [rooms](../frontend-dashboard-game-rooms/README.md), [sdk](../frontend-dashboard-game-sdk/README.md), [settings](../frontend-dashboard-game-settings/README.md), [stats](../frontend-dashboard-game-stats/README.md), [storage](../frontend-dashboard-game-storage/README.md), [worlds](../frontend-dashboard-game-worlds/README.md) |
| `src/components/` | Yeniden kullanılan parçalar: `site` (açılış sayfası parçaları), `notifications`, `billing`, `legal`, `motion`, `pages` (motor sayfalarının, karşılaştırmaların ve rehberlerin şablonu), `ui`, `world`... | [site](../frontend-components-site/README.md), [notifications](../frontend-components-notifications/README.md), [küçükler](../frontend-components-small/README.md) |
| `src/lib/` | Yardımcılar: auth, billing, i18n, site verisi, motor sayfalarının, karşılaştırmaların ve rehberlerin içeriği (`pages/`) ve daha fazlası | [frontend-lib](../frontend-lib/README.md) |
| `src/lib/kumi/` | Kumi'nin motoru: grafikleri Luau'ya çeviren düz TypeScript. Kendi testleri var (`npm test`) | [frontend-kumi](../frontend-kumi/README.md) |
| `public/` | Statik dosyalar: logo, 3B modeller, karakterler, açılış sayfası medyası (`landing/`), motor sayfalarının, karşılaştırmaların ve rehberlerin resimleri (`worlds/`) |  |

### `deploy/` ([rehber](../deploy/README.md))

| Dosya ya da klasör | Ne |
| --- | --- |
| `install.sh`, `uninstall.sh` | Bir sunucuyu kurar (ya da kaldırır), sunucuda çalışır |
| `push.sh` | Bilgisayarında çalışır: kodu SSH ile kopyalar ve `install.sh` çalıştırır |
| `release.sh`, `release-keys.sh`, `ship.sh` | Bir ağ için sürüm derler, imzalar ve dağıtır; onları imzalayan anahtarlar |
| `ses.sh` | Oyunların adreslerinin bir AWS hesabında istediği her şeyi oluşturur, AWS CloudShell'de çalışır |
| `Caddyfile.template`, `Caddyfile.docs.template`, `ansekai.env.template` | Sunucuya yazılan şablonlar |
| `systemd/` | Servisler ve zamanlayıcılar (backend, panel, docs, güvenlik duvarı, sertifikalar, yedek, OS kontrolü, sürüm kontrolü...) |
| `restore.sh` | Yedek anahtarları ve kilitli kopyalar, bir sunucuyu geri getirmek ve taşımak, sahibin bilgisayarında |
| `scripts/` | `backup.sh`, `copies.py`, `restore-here.sh`, `firewall.sh`, `os-check.sh`, `sync-certs.sh` |
| `guard/` | Bir güvenlik duvarı şablonu ve çekirdek ayarları |
| `errors/` | Statik hata sayfaları |
| `watch/` | Sunucuları dışarıdan kontrol eden ve seni uyaran bir Cloudflare Worker'ı |
| `test/` | `run.sh`, Docker'da Debian 13 üzerinde kurulumun gerçek bir testi |

### `SDKs/cli/` ([rehber](../cli/README.md), [ARCHITECTURE](../../../SDKs/cli/ARCHITECTURE.tr.md))

npm'de `ansekai` (Node.js 20 ya da yenisi, bağımlılığı yok). `ansekai init`, `ansekai push`. `ansekai.json` dosyasını okur ve eklentilerin, oda şablonlarının ve döngülerin Luau'sunu bir **deploy key** ile bir oyuna koyar. Testler: `npm test`.

## Repo 2: SDK'lar

Dördü de [SDKs/native/PROTOCOL.md](https://github.com/ansekaihq/Ansekai-Native/blob/main/PROTOCOL.md) içindeki tek protokolü konuşur.

| SDK | Dil | Ne | Rehber | Mimari |
| --- | --- | --- | --- | --- |
| `SDKs/native` | C++20, C API | Motor SDK'larının çekirdeği. Windows, macOS, Linux, Android, iOS. `include/ansekai/ansekai.h`, `src/`, `examples/`, `tests/`, `third_party/` (Mozilla kök sertifikaları) içerir | [native-core](https://github.com/ansekaihq/Ansekai-Native/blob/main/guide/tr/native-core/README.md), [native-tests](https://github.com/ansekaihq/Ansekai-Native/blob/main/guide/tr/native-tests/README.md) | [src](https://github.com/ansekaihq/Ansekai-Native/blob/main/src/ARCHITECTURE.tr.md), [tests](https://github.com/ansekaihq/Ansekai-Native/blob/main/tests/ARCHITECTURE.tr.md) |
| `SDKs/web` | TypeScript | Tarayıcı ve Node, bağımlılığı yok. `src/`, `test/`, `examples/` (basic-site, open-world, fps) | [web-src](https://github.com/ansekaihq/Ansekai-Web/blob/main/guide/tr/web-src/README.md), [web-tests](https://github.com/ansekaihq/Ansekai-Web/blob/main/guide/tr/web-tests/README.md) | [src](https://github.com/ansekaihq/Ansekai-Web/blob/main/src/ARCHITECTURE.tr.md) |
| `SDKs/godot` | C++ (GDExtension) | Native SDK'nın içine kurulu olduğu Godot eklentisi. `src/`, `demo/` | [godot-src](https://github.com/ansekaihq/Ansekai-Godot/blob/main/guide/tr/godot-src/README.md), [godot-demo](https://github.com/ansekaihq/Ansekai-Godot/blob/main/guide/tr/godot-demo/README.md) | [demo](https://github.com/ansekaihq/Ansekai-Godot/blob/main/demo/ARCHITECTURE.tr.md) |
| `SDKs/unity` | C# | Unity paketi (Unity 2021.3 ve yenisi). `Runtime/`, `Editor/`, `Tests~/`, `WebGL~/`. `Runtime/Core` `UnityEngine`'e başvurmaz, bu yüzden editörün dışında test edilir | `SDKs/unity/Documentation~/guide` içinde (`unity-runtime`, `unity-editor`, `unity-tests-webgl`) | |

## Repo 3: Tsunagi (`Tsunagi/`)

Ağ ve dosya motoru. Linux, C++23, io_uring ([README](https://github.com/ansekaihq/Tsunagi/blob/main/README.md)).

| Klasör | Ne |
| --- | --- |
| `include/tsunagi/` | Herkese açık başlıklar: `core/` (Loop, Timer, tamponlar, operasyonlar), `net/` (TCP, UDP, adresler), `fs/` (dosyalar) ve tek include olan `tsunagi.hpp` |
| `src/` | Gerçekleme. [ARCHITECTURE](https://github.com/ansekaihq/Tsunagi/blob/main/src/ARCHITECTURE.tr.md) |
| `tests/` | Her test için bir program. [ARCHITECTURE](https://github.com/ansekaihq/Tsunagi/blob/main/tests/ARCHITECTURE.tr.md) |
| `examples/` | `hello_http`, `multithread_http`, `udp_echo`, `udp_sockperf` |
| `guide/` | [tsunagi-core](https://github.com/ansekaihq/Tsunagi/blob/main/guide/tr/tsunagi-core/README.md), [tsunagi-tests](https://github.com/ansekaihq/Tsunagi/blob/main/guide/tr/tsunagi-tests/README.md) |
| `me/` | `STYLE.MD` ve `COMMIT.MD`, yazarın yazım stili ve commit kuralları |
| `automation/` | Yazarın yerel yardımcı betikleri |
| `build/` | Derleme çıktısı (kaynak değil) |

## Repo 4: Kura (`Kura/`)

Nesne deposu ([README](https://github.com/ansekaihq/Kura/blob/master/README.md)). `include/kura/` (`store.hpp` herkese açık yüzü), `src/` (`engine.cpp` büyük olanı; `io.cpp`, `open.cpp`, `store.cpp`, `checksum.cpp`), `tests/`, `benchmarks/` (`store_bench`), `guide/` ([kura-core](https://github.com/ansekaihq/Kura/blob/master/guide/tr/kura-core/README.md), [kura-tests](https://github.com/ansekaihq/Kura/blob/master/guide/tr/kura-tests/README.md)), `me/` (stil ve commit kuralları), birkaç `build-*` klasörü. [ARCHITECTURE](https://github.com/ansekaihq/Kura/blob/master/src/ARCHITECTURE.tr.md).

## Repo 5: Docs (`Docs/`)

Dokümantasyon web sitesi ([README](https://github.com/ansekaihq/Ansekai-Docs/blob/master/README.md)). 3001 portunda Next.js, kendi içeriği yok: sayfaları Ansekai'nin `/api/docs` adresinden okur. `src/`, `public/`, `server.mjs`, `guide/` ([docs-site](https://github.com/ansekaihq/Ansekai-Docs/blob/master/guide/tr/docs-site/README.md)), [ARCHITECTURE](https://github.com/ansekaihq/Ansekai-Docs/blob/master/src/ARCHITECTURE.tr.md).

## Repo 6: Sasayaki (`Sasayaki/`)

Luau kod tamamlama modeli ([README](https://github.com/wyrexdev/Sasayaki/blob/main/README.md)). En üstte Python betikleri: `collect.py`, `tokenizer.py`, `prepare.py`, `train.py`, `evaluate.py`, `sample.py`, `export.py`, `common.py`. Klasörler: `config/` (model ayarları), `sources/` (hangi repolar toplanacak), `corpus/`, `data/`, `tokenizer/`, `runs/`, `dist/` (betikler üretir), `guide/` ([sasayaki](https://github.com/wyrexdev/Sasayaki/blob/main/guide/tr/sasayaki/README.md)), [ARCHITECTURE](https://github.com/wyrexdev/Sasayaki/blob/main/ARCHITECTURE.tr.md). Ansekai kodunda onu çağıran bir yer yok (arama bir kullanım bulmadı), yani şimdilik ayrı bir proje.

## Repo 7: Inkpop (`Inkpop/`)

Örnek oyun (`Inkpop/README.md`). Godot 4.7 projesi: `scripts/` (her ekran ve görünüm), `addons/ansekai` (Godot eklentisi), `server/` (`sketch.luau` oda, `lobby.luau` eklenti), `ansekai.json` (CLI'nin yolladığı), `design/mockup.html`, `fonts/`, `export_presets.cfg`, `guide/` (inkpop (`Inkpop/guide/tr/inkpop/README.md`)). scripts ARCHITECTURE (`Inkpop/scripts/ARCHITECTURE.tr.md`).

## `GameBackend/build/` klasörü

Kökte bir CMake derleme klasörü (`CMakeCache.txt`, `build.ninja`, `tests/`, `examples/` var). Derleme çıktısıdır, kaynak değil. Yok say.

## Şunu görmek istersem hangi klasörü açarım

| Şunu görmek istiyorum | Aç |
| --- | --- |
| bir istek nasıl ayrıştırılıyor | `backend/src/http/request.cpp`, sonra `router.cpp` |
| bir oyuncunun girişi nasıl çalışıyor | `backend/src/players/routes.cpp`, `tokens.cpp` |
| bir oda nasıl çalışıyor | `backend/src/rooms/rooms.cpp` |
| Luau nasıl çalıştırılıyor | `backend/src/plugins/vm.cpp` |
| baytlar sürece nasıl ulaşıyor | `Tsunagi/src/core/loop.cpp` |
| bir dosya nasıl kaydediliyor | `backend/src/storage`, sonra `Kura/src/engine.cpp` |
| sunucular birbirini nasıl buluyor | `backend/src/network`, [docs/cluster.md](../../../docs/cluster.md) |
| bir sunucu nasıl kuruluyor | `deploy/install.sh` |
| panel bir sayfayı nasıl çiziyor | `frontend/src/app/dashboard` |
| bir oyun sunucuyu nasıl çağırıyor | `SDKs/native/src/client.cpp` ya da `SDKs/web/src/client.ts` |
