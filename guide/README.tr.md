# Ansekai rehberi

İngilizce: [README.md](README.md).

Bu, Ansekai için okuma rehberidir: oyun arka ucu sunucusu (Tsunagi ve Kura ile C++), Next.js paneli, komut satırı aracı, kurulum betikleri ve docs klasörü. SDK depoları `SDKs/` altında kendi iç içe depoları olarak durur. Her modülün bir klasörü, bir dizin sayfası (`README.md`) ve her sembolü sade sözlerle anlatan parça dosyaları vardır; İngilizce (`en/`) ve Türkçe (`tr/`). Her modülün sistem düzeyindeki görünümü kendi `ARCHITECTURE.tr.md` dosyasındadır.

## Modüller

### Server (backend, C++)

| Modül | İngilizce | Türkçe | Mimari | Ne olduğu |
|---|---|---|---|---|
| `backend-root` | [en](en/backend-root/README.md) | [tr](tr/backend-root/README.md) | [EN](../backend/ARCHITECTURE.md) / [TR](../backend/ARCHITECTURE.tr.md) | Derleme dosyaları ve sunucunun giriş noktası (main.cpp). |
| `backend-core` | [en](en/backend-core/README.md) | [tr](tr/backend-core/README.md) | [EN](../backend/src/core/ARCHITECTURE.md) / [TR](../backend/src/core/ARCHITECTURE.tr.md) | Ortak temeller: ayar, kimlik, hata, yardımcılar. |
| `backend-http` | [en](en/backend-http/README.md) | [tr](tr/backend-http/README.md) | [EN](../backend/src/http/ARCHITECTURE.md) / [TR](../backend/src/http/ARCHITECTURE.tr.md) | HTTP sunucusu, yönlendirme ve WebSocket. |
| `backend-network` | [en](en/backend-network/README.md) | [tr](tr/backend-network/README.md) | [EN](../backend/src/network/ARCHITECTURE.md) / [TR](../backend/src/network/ARCHITECTURE.tr.md) | Dinleyiciler, bağlantılar ve Tsunagi bağlantısı. |
| `backend-tls` | [en](en/backend-tls/README.md) | [tr](tr/backend-tls/README.md) | [EN](../backend/src/tls/ARCHITECTURE.md) / [TR](../backend/src/tls/ARCHITECTURE.tr.md) | Kuantum sonrası anahtar değişimli TLS. |
| `backend-webtransport` | [en](en/backend-webtransport/README.md) | [tr](tr/backend-webtransport/README.md) | [EN](../backend/src/webtransport/ARCHITECTURE.md) / [TR](../backend/src/webtransport/ARCHITECTURE.tr.md) | QUIC ve HTTP/3 üzerinde WebTransport. |
| `backend-wire` | [en](en/backend-wire/README.md) | [tr](tr/backend-wire/README.md) | [EN](../backend/src/wire/ARCHITECTURE.md) / [TR](../backend/src/wire/ARCHITECTURE.tr.md) | İkili tel biçimleri ve kodlayıcıları. |
| `backend-link` | [en](en/backend-link/README.md) | [tr](tr/backend-link/README.md) | [EN](../backend/src/link/ARCHITECTURE.md) / [TR](../backend/src/link/ARCHITECTURE.tr.md) | Mühürlü paketlerle TCP ve UDP modül bağlantıları. |
| `backend-db` | [en](en/backend-db/README.md) | [tr](tr/backend-db/README.md) | [EN](../backend/src/db/ARCHITECTURE.md) / [TR](../backend/src/db/ARCHITECTURE.tr.md) | PostgreSQL kapısı. |
| `backend-migrations` | [en](en/backend-migrations/README.md) | [tr](tr/backend-migrations/README.md) | [EN](../backend/migrations/ARCHITECTURE.md) / [TR](../backend/migrations/ARCHITECTURE.tr.md) | Sadece eklenen SQL göçleri. |
| `backend-scylla` | [en](en/backend-scylla/README.md) | [tr](tr/backend-scylla/README.md) | [EN](../backend/src/scylla/ARCHITECTURE.md) / [TR](../backend/src/scylla/ARCHITECTURE.tr.md) | Kullanım ve kayıtlar için ScyllaDB erişimi. |
| `backend-auth` | [en](en/backend-auth/README.md) | [tr](tr/backend-auth/README.md) | [EN](../backend/src/auth/ARCHITECTURE.md) / [TR](../backend/src/auth/ARCHITECTURE.tr.md) | Hesaplar, oturumlar, jetonlar ve giriş. |
| `backend-oauth` | [en](en/backend-oauth/README.md) | [tr](tr/backend-oauth/README.md) | [EN](../backend/src/oauth/ARCHITECTURE.md) / [TR](../backend/src/oauth/ARCHITECTURE.tr.md) | Genel OAuth 2.1 ve onay. |
| `backend-mcp` | [en](en/backend-mcp/README.md) | [tr](tr/backend-mcp/README.md) | [EN](../backend/src/mcp/ARCHITECTURE.md) / [TR](../backend/src/mcp/ARCHITECTURE.tr.md) | Uzak MCP uç noktası. |
| `backend-games` | [en](en/backend-games/README.md) | [tr](tr/backend-games/README.md) | [EN](../backend/src/games/ARCHITECTURE.md) / [TR](../backend/src/games/ARCHITECTURE.tr.md) | Oyunlar, anahtarları ve ayarları. |
| `backend-players` | [en](en/backend-players/README.md) | [tr](tr/backend-players/README.md) | [EN](../backend/src/players/ARCHITECTURE.md) / [TR](../backend/src/players/ARCHITECTURE.tr.md) | Bir oyunun oyuncu hesapları ve profilleri. |
| `backend-data` | [en](en/backend-data/README.md) | [tr](tr/backend-data/README.md) | [EN](../backend/src/data/ARCHITECTURE.md) / [TR](../backend/src/data/ARCHITECTURE.tr.md) | Oyuncu verisi ve bulut kayıtları. |
| `backend-realtime` | [en](en/backend-realtime/README.md) | [tr](tr/backend-realtime/README.md) | [EN](../backend/src/realtime/ARCHITECTURE.md) / [TR](../backend/src/realtime/ARCHITECTURE.tr.md) | Gerçek zamanlı veritabanı ve abonelikler. |
| `backend-rooms` | [en](en/backend-rooms/README.md) | [tr](tr/backend-rooms/README.md) | [EN](../backend/src/rooms/ARCHITECTURE.md) / [TR](../backend/src/rooms/ARCHITECTURE.tr.md) | Odalar, eşleştirme ve uzak odalar. |
| `backend-worlds` | [en](en/backend-worlds/README.md) | [tr](tr/backend-worlds/README.md) | [EN](../backend/src/worlds/ARCHITECTURE.md) / [TR](../backend/src/worlds/ARCHITECTURE.tr.md) | Dünyalar, fizik eşitleme ve hile denetimi. |
| `backend-loops` | [en](en/backend-loops/README.md) | [tr](tr/backend-loops/README.md) | [EN](../backend/src/loops/ARCHITECTURE.md) / [TR](../backend/src/loops/ARCHITECTURE.tr.md) | Luau'yu belirli aralıkla çalıştıran döngüler. |
| `backend-plugins` | [en](en/backend-plugins/README.md) | [tr](tr/backend-plugins/README.md) | [EN](../backend/src/plugins/ARCHITECTURE.md) / [TR](../backend/src/plugins/ARCHITECTURE.tr.md) | Her çalıştırmada yeni kum havuzunda Luau eklentileri. |
| `backend-jams` | [en](en/backend-jams/README.md) | [tr](tr/backend-jams/README.md) | [EN](../backend/src/jams/ARCHITECTURE.md) / [TR](../backend/src/jams/ARCHITECTURE.tr.md) | Game jam'ler: katılımcıya yüksek limitli bir oyun daha. |
| `backend-kumi` | [en](en/backend-kumi/README.md) | [tr](tr/backend-kumi/README.md) | [EN](../backend/src/kumi/ARCHITECTURE.md) / [TR](../backend/src/kumi/ARCHITECTURE.tr.md) | Kumi, görsel betik katmanı. |
| `backend-content` | [en](en/backend-content/README.md) | [tr](tr/backend-content/README.md) | [EN](../backend/src/content/ARCHITECTURE.md) / [TR](../backend/src/content/ARCHITECTURE.tr.md) | Çok dilli metinler ve uzak ayar. |
| `backend-cache` | [en](en/backend-cache/README.md) | [tr](tr/backend-cache/README.md) | [EN](../backend/src/cache/ARCHITECTURE.md) / [TR](../backend/src/cache/ARCHITECTURE.tr.md) | Bellek ve disk katmanlı karma önbellek. |
| `backend-storage` | [en](en/backend-storage/README.md) | [tr](tr/backend-storage/README.md) | [EN](../backend/src/storage/ARCHITECTURE.md) / [TR](../backend/src/storage/ARCHITECTURE.tr.md) | Dosyalar, yüklemeler, indirmeler ve çöp temizliği. |
| `backend-limits` | [en](en/backend-limits/README.md) | [tr](tr/backend-limits/README.md) | [EN](../backend/src/limits/ARCHITECTURE.md) / [TR](../backend/src/limits/ARCHITECTURE.tr.md) | Hız ve plan sınırları. |
| `backend-office` | [en](en/backend-office/README.md) | [tr](tr/backend-office/README.md) | [EN](../backend/src/office/ARCHITECTURE.md) / [TR](../backend/src/office/ARCHITECTURE.tr.md) | Main hangi makine, kopyadan geri gelen bir main ve bir hatayı geri almak için değişiklik kaydı. |
| `backend-usage` | [en](en/backend-usage/README.md) | [tr](tr/backend-usage/README.md) | [EN](../backend/src/usage/ARCHITECTURE.md) / [TR](../backend/src/usage/ARCHITECTURE.tr.md) | Düğüm ve hesap başına kullanım sayımı. |
| `backend-billing` | [en](en/backend-billing/README.md) | [tr](tr/backend-billing/README.md) | [EN](../backend/src/billing/ARCHITECTURE.md) / [TR](../backend/src/billing/ARCHITECTURE.tr.md) | Planlar, bakiye ve ödemeler. |
| `backend-logs` | [en](en/backend-logs/README.md) | [tr](tr/backend-logs/README.md) | [EN](../backend/src/logs/ARCHITECTURE.md) / [TR](../backend/src/logs/ARCHITECTURE.tr.md) | Kayıt tutucu ve saklama süresi. |
| `backend-metrics` | [en](en/backend-metrics/README.md) | [tr](tr/backend-metrics/README.md) | [EN](../backend/src/metrics/ARCHITECTURE.md) / [TR](../backend/src/metrics/ARCHITECTURE.tr.md) | Sunucu ölçümleri. |
| `backend-mail` | [en](en/backend-mail/README.md) | [tr](tr/backend-mail/README.md) | [EN](../backend/src/mail/ARCHITECTURE.md) / [TR](../backend/src/mail/ARCHITECTURE.tr.md) | E-posta gönderme ve şablonlama. |
| `backend-game-mail` | [en](en/backend-game-mail/README.md) | [tr](tr/backend-game-mail/README.md) | [EN](../backend/src/game_mail/ARCHITECTURE.md) / [TR](../backend/src/game_mail/ARCHITECTURE.tr.md) | Oyunların oyuncularına mailleri, geliştiricilerin mail hesapları üzerinden. |
| `backend-site` | [en](en/backend-site/README.md) | [tr](tr/backend-site/README.md) | [EN](../backend/src/site/ARCHITECTURE.md) / [TR](../backend/src/site/ARCHITECTURE.tr.md) | Sunucunun tuttuğu açılış sayfası, kurulum ve site ayarları. |
| `backend-tests` | [en](en/backend-tests/README.md) | [tr](tr/backend-tests/README.md) | [EN](../backend/tests/ARCHITECTURE.md) / [TR](../backend/tests/ARCHITECTURE.tr.md) | Birim, uçtan uca ve fuzz testleri. |

### Panel (frontend, Next.js)

| Modül | İngilizce | Türkçe | Mimari | Ne olduğu |
|---|---|---|---|---|
| `frontend-root` | [en](en/frontend-root/README.md) | [tr](tr/frontend-root/README.md) | [EN](../frontend/ARCHITECTURE.md) / [TR](../frontend/ARCHITECTURE.tr.md) | Panelin dizini ve kök dosyaları. |
| `frontend-lib` | [en](en/frontend-lib/README.md) | [tr](tr/frontend-lib/README.md) | [EN](../frontend/src/lib/ARCHITECTURE.md) / [TR](../frontend/src/lib/ARCHITECTURE.tr.md) | Ortak istemci kodu ve API yardımcıları. |
| `frontend-jams` | [en](en/frontend-jams/README.md) | [tr](tr/frontend-jams/README.md) | [EN](../frontend/src/app/dashboard/jams/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/jams/ARCHITECTURE.tr.md) | Ana sayfada, panelde ve admin'de game jam'ler. |
| `frontend-kumi` | [en](en/frontend-kumi/README.md) | [tr](tr/frontend-kumi/README.md) | [EN](../frontend/src/lib/kumi/ARCHITECTURE.md) / [TR](../frontend/src/lib/kumi/ARCHITECTURE.tr.md) | Paneldeki Kumi düzenleyicisi ve derleyicisi. |
| `frontend-app-root` | [en](en/frontend-app-root/README.md) | [tr](tr/frontend-app-root/README.md) | [EN](../frontend/src/app/ARCHITECTURE.md) / [TR](../frontend/src/app/ARCHITECTURE.tr.md) | Açılış sayfası ve app/ kök dosyaları. |
| `frontend-app-small` | [en](en/frontend-app-small/README.md) | [tr](tr/frontend-app-small/README.md) | [EN](../frontend/src/app/ARCHITECTURE-small.md) / [TR](../frontend/src/app/ARCHITECTURE-small.tr.md) | Web uygulamasının küçük rota klasörleri: onay sayfası, motor sayfaları, karşılaştırmalar, rehberler, yasal sayfalar, site haritası. |
| `frontend-app-login` | [en](en/frontend-app-login/README.md) | [tr](tr/frontend-app-login/README.md) | [EN](../frontend/src/app/login/ARCHITECTURE.md) / [TR](../frontend/src/app/login/ARCHITECTURE.tr.md) | Giriş sayfası. |
| `frontend-app-setup` | [en](en/frontend-app-setup/README.md) | [tr](tr/frontend-app-setup/README.md) | [EN](../frontend/src/app/setup/ARCHITECTURE.md) / [TR](../frontend/src/app/setup/ARCHITECTURE.tr.md) | Kurulum sihirbazı. |
| `frontend-app-admin` | [en](en/frontend-app-admin/README.md) | [tr](tr/frontend-app-admin/README.md) | [EN](../frontend/src/app/%5Badmin%5D/ARCHITECTURE.md) / [TR](../frontend/src/app/%5Badmin%5D/ARCHITECTURE.tr.md) | Gizli yönetici alanı. |
| `frontend-components-site` | [en](en/frontend-components-site/README.md) | [tr](tr/frontend-components-site/README.md) | [EN](../frontend/src/components/site/ARCHITECTURE.md) / [TR](../frontend/src/components/site/ARCHITECTURE.tr.md) | Açılış sitesinin ve hata sayfalarının bileşenleri. |
| `frontend-components-notifications` | [en](en/frontend-components-notifications/README.md) | [tr](tr/frontend-components-notifications/README.md) | [EN](../frontend/src/components/notifications/ARCHITECTURE.md) / [TR](../frontend/src/components/notifications/ARCHITECTURE.tr.md) | Bildirim çekmecesi. |
| `frontend-components-small` | [en](en/frontend-components-small/README.md) | [tr](tr/frontend-components-small/README.md) | [EN](../frontend/src/components/ARCHITECTURE-small.md) / [TR](../frontend/src/components/ARCHITECTURE-small.tr.md) | Küçük ortak bileşenler ve motor sayfalarının, karşılaştırmaların, rehberlerin görünüşü. |
| `frontend-dashboard-root` | [en](en/frontend-dashboard-root/README.md) | [tr](tr/frontend-dashboard-root/README.md) | [EN](../frontend/src/app/dashboard/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/ARCHITECTURE.tr.md) | Panel iskeleti ve oyun listesi. |
| `frontend-dashboard-account` | [en](en/frontend-dashboard-account/README.md) | [tr](tr/frontend-dashboard-account/README.md) | [EN](../frontend/src/app/dashboard/account/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/account/ARCHITECTURE.tr.md) | Hesap ayarları. |
| `frontend-dashboard-balance` | [en](en/frontend-dashboard-balance/README.md) | [tr](tr/frontend-dashboard-balance/README.md) | [EN](../frontend/src/app/dashboard/balance/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/balance/ARCHITECTURE.tr.md) | Bakiye ve ödeme sayfası. |
| `frontend-dashboard-costs` | [en](en/frontend-dashboard-costs/README.md) | [tr](tr/frontend-dashboard-costs/README.md) | [EN](../frontend/src/app/dashboard/costs/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/costs/ARCHITECTURE.tr.md) | Oyunların ve hizmetlerin gün gün ne tuttuğu. |
| `frontend-dashboard-plans` | [en](en/frontend-dashboard-plans/README.md) | [tr](tr/frontend-dashboard-plans/README.md) | [EN](../frontend/src/app/dashboard/plans/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/plans/ARCHITECTURE.tr.md) | Planlar sayfası. |
| `frontend-dashboard-game-root` | [en](en/frontend-dashboard-game-root/README.md) | [tr](tr/frontend-dashboard-game-root/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/ARCHITECTURE.tr.md) | Panelde bir oyunun iskeleti. |
| `frontend-dashboard-game-auth` | [en](en/frontend-dashboard-game-auth/README.md) | [tr](tr/frontend-dashboard-game-auth/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/auth/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/auth/ARCHITECTURE.tr.md) | Oyun sayfası: giriş yöntemleri. |
| `frontend-dashboard-game-cache` | [en](en/frontend-dashboard-game-cache/README.md) | [tr](tr/frontend-dashboard-game-cache/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/cache/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/cache/ARCHITECTURE.tr.md) | Oyun sayfası: önbellek. |
| `frontend-dashboard-game-content` | [en](en/frontend-dashboard-game-content/README.md) | [tr](tr/frontend-dashboard-game-content/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/content/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/content/ARCHITECTURE.tr.md) | Oyun sayfası: metinler ve uzak ayar. |
| `frontend-dashboard-game-data` | [en](en/frontend-dashboard-game-data/README.md) | [tr](tr/frontend-dashboard-game-data/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/data/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/data/ARCHITECTURE.tr.md) | Oyun sayfası: oyuncu verisi. |
| `frontend-dashboard-game-down` | [en](en/frontend-dashboard-game-down/README.md) | [tr](tr/frontend-dashboard-game-down/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/down/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/down/ARCHITECTURE.tr.md) | Oyun sayfası: durdurma durumu. |
| `frontend-dashboard-game-loops` | [en](en/frontend-dashboard-game-loops/README.md) | [tr](tr/frontend-dashboard-game-loops/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/loops/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/loops/ARCHITECTURE.tr.md) | Oyun sayfası: döngüler. |
| `frontend-dashboard-game-mail` | [en](en/frontend-dashboard-game-mail/README.md) | [tr](tr/frontend-dashboard-game-mail/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/mail/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/mail/ARCHITECTURE.tr.md) | Oyun sayfası: e-posta şablonları ve editörü. |
| `frontend-dashboard-game-plugins` | [en](en/frontend-dashboard-game-plugins/README.md) | [tr](tr/frontend-dashboard-game-plugins/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/plugins/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/plugins/ARCHITECTURE.tr.md) | Oyun sayfası: eklentiler. |
| `frontend-dashboard-game-realtime` | [en](en/frontend-dashboard-game-realtime/README.md) | [tr](tr/frontend-dashboard-game-realtime/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/realtime/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/realtime/ARCHITECTURE.tr.md) | Oyun sayfası: gerçek zamanlı veritabanı. |
| `frontend-dashboard-game-rooms` | [en](en/frontend-dashboard-game-rooms/README.md) | [tr](tr/frontend-dashboard-game-rooms/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/rooms/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/rooms/ARCHITECTURE.tr.md) | Oyun sayfası: odalar ve bölgeler. |
| `frontend-dashboard-game-sdk` | [en](en/frontend-dashboard-game-sdk/README.md) | [tr](tr/frontend-dashboard-game-sdk/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/sdk/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/sdk/ARCHITECTURE.tr.md) | Oyun sayfası: SDK anahtarları. |
| `frontend-dashboard-game-settings` | [en](en/frontend-dashboard-game-settings/README.md) | [tr](tr/frontend-dashboard-game-settings/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/settings/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/settings/ARCHITECTURE.tr.md) | Oyun sayfası: ayarlar, e-posta adresleriyle birlikte. |
| `frontend-dashboard-game-stats` | [en](en/frontend-dashboard-game-stats/README.md) | [tr](tr/frontend-dashboard-game-stats/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/stats/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/stats/ARCHITECTURE.tr.md) | Oyun sayfası: istatistikler. |
| `frontend-dashboard-game-storage` | [en](en/frontend-dashboard-game-storage/README.md) | [tr](tr/frontend-dashboard-game-storage/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/storage/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/storage/ARCHITECTURE.tr.md) | Oyun sayfası: dosyalar. |
| `frontend-dashboard-game-worlds` | [en](en/frontend-dashboard-game-worlds/README.md) | [tr](tr/frontend-dashboard-game-worlds/README.md) | [EN](../frontend/src/app/dashboard/games/%5BgameId%5D/worlds/ARCHITECTURE.md) / [TR](../frontend/src/app/dashboard/games/%5BgameId%5D/worlds/ARCHITECTURE.tr.md) | Oyun sayfası: dünyalar ve fizik eşitleme. |

### Araçlar ve işletim

| Modül | İngilizce | Türkçe | Mimari | Ne olduğu |
|---|---|---|---|---|
| `cli` | [en](en/cli/README.md) | [tr](tr/cli/README.md) | [EN](../SDKs/cli/ARCHITECTURE.md) / [TR](../SDKs/cli/ARCHITECTURE.tr.md) | `ansekai` komut satırı aracı. |
| `deploy` | [en](en/deploy/README.md) | [tr](tr/deploy/README.md) | [EN](../deploy/ARCHITECTURE.md) / [TR](../deploy/ARCHITECTURE.tr.md) | install.sh, Caddy kurulumu ve sürümler. |
| `docs-folder` | [en](en/docs-folder/README.md) | [tr](tr/docs-folder/README.md) | [EN](../docs/ARCHITECTURE.md) / [TR](../docs/ARCHITECTURE.tr.md) | `docs/` klasörü ve tasarım notları. |

## Okuma sırası

1. [00-overview, İngilizce](en/00-overview/README.md) ve [Türkçe](tr/00-overview/README.md): sistem tek resimde, önce onu oku.
2. `backend-root`, `backend-core`, `backend-http`, `backend-network`: sunucu nasıl açılır ve isteği nasıl alır.
3. `backend-db`, `backend-migrations`, `backend-auth`, `backend-games`, `backend-players`: her oyunun üstünde durduğu taban.
4. İlgilendiğin özellik modülleri (`backend-realtime`, `backend-rooms`, `backend-worlds`, `backend-plugins`, `backend-storage`...).
5. `frontend-root`, sonra özelliği gösteren panel sayfası.
6. `backend-tests`, `deploy`, `cli` ve [tehdit modeli](../THREAT_MODEL.md).

## Katkı

Bir şeyi değiştirmeden önce [CONTRIBUTING.tr.md](../CONTRIBUTING.tr.md) oku; bu rehberin nasıl güncel tutulacağını da anlatır.
