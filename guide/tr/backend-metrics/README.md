# backend-metrics: modül indeksi

English: [../../en/backend-metrics/README.md](../../en/backend-metrics/README.md). Modülün mimarisi: [backend/src/metrics/ARCHITECTURE.tr.md](../../../backend/src/metrics/ARCHITECTURE.tr.md).

## Modül nedir, basitçe

Ansekai bir oyun backend'idir: oyun istemcilerinin konuştuğu bir sunucu. Tsunagi, altındaki io_uring ağ motorudur. Kura, nesne deposudur. `metrics` sunucunun "sayaç ve grafik" kısmıdır.

Diğer modüller buraya küçük fonksiyonlar çağırır ("bir istek cevaplandı", "bir sorgu çalıştı", "bir plugin çalışması patladı"). Modül bunları toplar. Her dakika sayıları dondurup tek bir **nokta** (point) yapar ve PostgreSQL'e yazar. Yönetim paneli ve oyun sahipleri bu noktaları grafik olarak okur. Aynı modül `/metrics` yolunu da sunar: ham toplamları Prometheus metin biçiminde gösterir, bunu tarayan bir Prometheus sunucusu içindir.

Kaynak: `backend/src/metrics/metrics.cpp` ve `backend/include/ansekai/metrics/metrics.hpp`. Tablo tanımları: `backend/migrations/091_metrics.sql` (`metric_server`, `metric_games`). Her şey `ansekai::metrics` isim alanında serbest fonksiyonlardır; oluşturulacak bir nesne yoktur.

Kullanılan kelimeler:

- **main**: ağı yöneten node. **node** veya **member**: ağdaki tek bir sunucu.
- **home**: bir oyunun üzerinde yaşadığı sunucu.
- **room** (oda): oyuncuların bulunduğu canlı maç. **loop**: zamanlayıcıyla çalışan plugin adımı. **plugin**: bir oyunun Luau betiği. **tick**: bir oda veya loop'un tek adımı.
- **ticket** (bilet): bir node'un diğerine gönderdiği kısa, imzalı geçiş belgesi.
- **point** (nokta): bir dakikanın (veya bir saatin) sayılarını tutan tek bir JSON nesnesi.

## Sistemin içinde nerede durur

```
çağıranlar (olayı içeri iter)                   bu modül                         okuyanlar
-----------------------------                   --------                         ---------
http/server.cpp   request()        -->
db/database.cpp   query()          -->   atomik sayaçlar, histogramlar,  GET /metrics              (Prometheus)
players/routes    game_call/error  -->   mutex'li oyun başına harita     GET /api/admin/metrics    (yönetim paneli, main bir member'a sorabilir)
usage/usage       game_run/bytes   -->        |                          GET /api/network/metrics  (main bir member'a sorar)
loops, rooms      tick()           -->        v her dakika               GET /api/game/metrics     (oyun sahibi, panel, MCP)
rooms/network     remote_*()       -->   PostgreSQL: metric_server, metric_games
main.cpp          configure, run, add_routes
```

Çağırdıkları: `realtime::hub()` (açık soketler), `rooms::counts_here()` ve `rooms::take_bytes()`, `db::thread_connection()`, `site::settings()`, `site::is_local`, `site::admin_of`, `auth::same_text`, `auth::request_user`, `games::find_game`, `network::homes::call_member`, `ticket` ve `read_ticket`.

## Dosyalar, içerikleri ve nereden okunur

| Dosya | İçeriği | Ayrıntı |
|---|---|---|
| `backend/include/ansekai/metrics/metrics.hpp` | Genel API: `request`, `query`, `game_call`, `game_error`, `game_run`, `tick`, `remote_ticks`, `remote_room_bytes`, `game_bytes`, `configure`, `run`, `add_routes` | [part-1.md, genel API](part-1.md#dosyalar) |
| `backend/src/metrics/metrics.cpp` | Sabitler, `Fold`, `kServerKeys`, `kGameKeys`, `Histogram`, `quantile`, `GameCounts`, sayaçlar, `Process`, `disk_used`, `is_uuid`, `Live`, `Last`, `server_point`, `take`, `fold`, `sum_hour`, `Range`, `series`, `may_scrape` | [part-1.md, metrics.cpp](part-1.md#dosyalar) |
| aynı dosya, route işleyicileri | `prometheus`, `admin_metrics`, `member_metrics`, `game_metrics`, genel fonksiyon tanımları, `run`, `add_routes` | [part-1.md, route'lar](part-1.md#dosyalar) |
| `backend/migrations/091_metrics.sql` | Noktalar için iki tablo ve bir indeks | [part-1.md, giriş](part-1.md#baştan-sona-nasıl-çalışır) |
| Ayarlar ve limitler | `ANSEKAI_METRICS_MINUTE`, `ANSEKAI_METRICS_TOKEN`, `storage_path`, saklama süresi, aralıklar | [part-1.md, ayarlar](part-1.md#ayarlar-sabitler-ve-limitler) |
| Tuzaklar | Sayaçlar, bucket sınırı olarak p50, anahtar listeleri, kasıtlı 404 | [part-1.md, tuzaklar](part-1.md#dikkat-edilecek-tuzaklar) |
| Tarifler | Yeni sayı, yeni aralık, yeni Prometheus metriği | [part-1.md, nasıl değiştirilir](part-1.md#nasıl-değiştirilir) |
| Bütün resim | Akışlar, kilitler, hata, güvenlik, testler | [ARCHITECTURE.tr.md](../../../backend/src/metrics/ARCHITECTURE.tr.md) |

## Temel kavramlar

- **Toplam ve nokta.** Sayaçlar süreç başladığından beri sadece büyür (Prometheus böyle ister). Nokta "şimdi eksi önceki nokta"dır; `server_point` bunu `Last` yapısıyla hesaplar.
- **Histogram bucket'ları.** Süreler 15 sabit kovaya (0.25 ms ile 10000 ms arası) ve bir taşma kovasına düşer. p50, p95, p99 kovanın üst sınırıdır, kesin süre değildir.
- **İki tür nokta.** `metric_server` satırları bu sunucuyu anlatır. `metric_games` satırları her biri tek bir oyunu anlatır.
- **İki çözünürlük.** Dakika satırları 48 saat tutulur. Her saat `sum_hour` dakikaları bir saat satırına katlar (90 gün tutulur); her anahtar için `Fold::Sum`, `Average` veya `Max` kullanılır.
- **Tam dakikaya hizalama.** `run`, duvar saatinin bir sonraki tam dakikasını bekler; böylece bütün node'ların noktaları aynı grafikte hizalanır.
- **Oyun sınırı.** Dakikada en fazla `kMaxGames` (10000) oyun sayılır; sahte oyun id'leri belleği büyütemez.
- **Sessiz 404.** `/metrics` dışarıdakilere 404 verir; var olduğunu belli etmez.
- **Aralıklar.** `1h`, `24h` (varsayılan) dakika noktası; `7d`, `30d`, `90d` saat noktası kullanır.

## Yeni gelen için okuma sırası

1. Bu README, sonra [part-1.md](part-1.md#baştan-sona-nasıl-çalışır) içindeki "Bu bölüm nedir" ve "Baştan sona nasıl çalışır" bölümleri.
2. `metrics.hpp` içindeki genel API; sonra her fonksiyonu kimin çağırdığına bak ([ARCHITECTURE.tr.md](../../../backend/src/metrics/ARCHITECTURE.tr.md) içindeki tablo).
3. `metrics.cpp` içinde `Histogram`, `quantile`, `GameCounts`, `count_game`.
4. `server_point` ve `take`, sonra `run`.
5. `fold` ve `sum_hour`.
6. Route'lar: `prometheus`, `admin_metrics`, `member_metrics`, `game_metrics`.
7. Davranışı test olarak görmek için `backend/tests/e2e/metrics.py`.
8. Bir şey değiştirmeden önce "Dikkat edilecek tuzaklar".
