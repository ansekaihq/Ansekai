# Migration modülünün mimarisi

Önce sade anlatım. Ansekai (oyun backend'i) veriyi PostgreSQL ve ScyllaDB'de tutar. Bu modül, tabloları kuran ve değiştiren numaralı SQL dosyaları (`backend/migrations/*.sql`, 001 ile 196) ve CQL dosyaları (`backend/cql/*.cql`, 001 ile 004) ile bunları açılışta uygulayan iki küçük çalıştırıcıdır. Migration başına ayrıntılı notlar: [bölüm 1](../../guide/tr/backend-migrations/part-1.md) ve [bölüm 2](../../guide/tr/backend-migrations/part-2.md). İndeks: [README](../../guide/tr/backend-migrations/README.md).

## 1. Parçalar ve birbirleriyle konuşmaları

| Parça | Nerede | İşi |
| --- | --- | --- |
| PostgreSQL çalıştırıcısı | `ansekai::db::run_migrations`, `backend/src/db/migrations.cpp` içinde; bildirimi `backend/include/ansekai/db/migrations.hpp` | yeni `.sql` dosyalarını uygular |
| Scylla çalıştırıcısı | `apply_schema` (`connect` çağırır), `backend/src/scylla/scylla.cpp` | bütün `.cql` dosyalarını uygular |
| SQL dosyaları | `backend/migrations/NNN_name.sql` | şema, trigger'lar, veri düzeltmeleri, docs sayfaları |
| CQL dosyaları | `backend/cql/NNN_name.cql` | Scylla keyspace tabloları |
| Çağıran | `backend/src/main.cpp` | ikisini de açılışta çalıştırır |
| Paketleme | `deploy/release.sh` | `migrations`, `cql`, `mail` klasörlerini release'e kopyalar |

Migration türleri: (a) şema (tablo, sütun, CHECK, index), (b) trigger ve fonksiyon (`add_storage`, `leave_storage`, `start_counters`, `keep_plan_history`, `world_file_gone`...), (c) veri düzeltmesi (069, 092, 103), (d) docs metni (`*_docs.sql`, `UPDATE docs SET body = replace(...)` ya da `INSERT ... ON CONFLICT (slug) DO NOTHING`).

`migrations.cpp` içindeki sabitler: `kCreateTable` (`schema_migrations` tablosunu kurar), `kLock` / `kUnlock` (`pg_advisory_lock(7262341)`), `kMigrationTimeout` (24 saat; bir migration büyük tabloyu yeniden yazabilir ya da başka sunucunun kilidini bekleyebilir).

## 2. Ana veri akışı

PostgreSQL, sunucunun her açılışında:

```
main.cpp
  db::configure -> db::wait_for_database
  -> run_migrations(thread_connection(), ANSEKAI_SOURCE_DIR "/migrations")
       pg_advisory_lock(7262341)         (24 saate kadar bekler)
       CREATE TABLE IF NOT EXISTS schema_migrations
       *.sql listele, dosya adına göre sırala
       her dosya için:
         SELECT 1 FROM schema_migrations WHERE name=$1  -> varsa: atla
         dosyanın tamamını oku
         BEGIN
           execute(dosya metni)
           INSERT INTO schema_migrations(name)
         COMMIT            (exception -> ROLLBACK, tekrar fırlat)
         "migration applied: <name>" yazdır
       pg_advisory_unlock(7262341)
  -> site::load, network::start ... (tablolara ihtiyaçları var)
```

Scylla, yalnızca `config.scylla_hosts` doluysa:

```
scylla::start -> arka plan std::thread
   döngü: connect(...) true dönene kadar, denemeler arası kRetryPeriod uyku
   connect: CREATE KEYSPACE IF NOT EXISTS (NetworkTopologyStrategy, kopya sayısı config'den)
            -> USE keyspace -> apply_schema(folder)
   apply_schema: *.cql ada göre sıralı; "--" ile başlayan satırlar atılır;
                 ';' ile bölünür; boş olmayan her ifade çalışır
```

## 3. Durum ve nerede yaşadığı

- Veritabanı: `schema_migrations` (uygulanan dosya başına bir satır) çalıştırıcının tek durumudur. Diğer bütün tablolar dosyaların ürünüdür.
- Dosyalar: `.sql` ve `.cql` klasörleri, `ANSEKAI_SOURCE_DIR` altından okunur (kaynak ağacı ya da release'in kopyalanmış klasörleri).
- Bellek: yalnızca çalışma sırasındaki sıralı dosya listesi. Scylla'da uygulananlar listesi yok.

## 4. Thread'ler ve kilitler

- PostgreSQL migration'ları açılış thread'inde (`thread_connection()`), tek bağlantıyla çalışır.
- `7262341` advisory kilidi, aynı veritabanını paylaşan iki sunucunun sırayla migrate etmesini sağlar. İkincisi her dosyayı `schema_migrations` içinde görür ve atlar.
- Scylla şeması kendi thread'inde çalışır, işe yarayana kadar tekrar denenir. Sunucular aynı `IF NOT EXISTS` ifadelerini aynı anda çalıştırabilir.
- Not: `kUnlock` yalnızca başarıda çağrılır. Exception olursa kilidi bağlantı kapanana kadar bağlantı tutar (sunucu o noktada durur; (unclear: bağlantıyı neyin kapattığı bu dosyada yok)).

## 5. Nasıl bozulur, nasıl toparlanır

- Bir ifade hata verir: `ROLLBACK`, exception `run_migrations`'tan çıkar, sunucu açılışı bitirmez. Bozuk migration başka yerde çalıştıysa YENİ migration ile düzelt; hiç commit olmadıysa dosya düzeltilebilir (hiçbir şey kaydetmedi).
- Ortada çökme: transaction yok olur, isim eklenmedi, dosya sonraki açılışta tekrar çalışır.
- Uzun süren migration: 24 saatlik zaman aşımı kapsar.
- Scylla'ya ulaşılamıyor: sunucu çalışır, thread tekrar dener. Okunamayan cql klasörü ya da dosyası: `apply_schema` false döner ve thread tekrar dener.
- Metin bulamayan docs `replace`: hiçbir şey olmaz, hata yok (bilerek).
- Tekrar çalışabilir parçalar: trigger'lar önce silinir sonra kurulur (139, 143, 177); sütunlar `IF NOT EXISTS` kullanır (041 bu yüzden 040'ın sütununu tekrarlar).

## 6. Güvenlik sınırları

- Dosyalar güvenilen koddur: sunucunun veritabanı hesabıyla çalışır. Çalışma anında kimse onlara metin göndermez.
- İsimler `directory_iterator`'dan gelir ve sorguya parametre (`$1`) olarak gider, SQL metnine değil.
- Şema, yapabildiği yerde sırları hash olarak saklar (`sessions.token_hash`, OAuth hash'leri, `email_codes`); sunucunun yeniden okuması gereken anahtarlar sütundur. Ağınkiler (`member_private`, `ticket_private` ve diğerleri, bkz. `site/secrets.cpp`) ve oyunların mail hesaplarının parolaları (188) sunucunun anahtar dosyasıyla kilitlidir. Bir oyuncunun kodu hiç saklanmaz (189).
- `site_settings.ticket_private` ve `network_members.secret` yalnızca main'de bulunur.

## 7. Performans sınırları

- Her açılışta dosya listesi okunur ve dosya başına bir `SELECT 1` yapılır. 196 dosyayla bu küçüktür.
- Büyük tabloyu yeniden yazan migration (014, 020, 143'teki backfill'ler) çalışırken kilit tutar; diğerleri `kLock` üstünde bekler.
- Scylla: loglar için bir partition bir oyun ve bir gündür (`game_logs`), 30 gün TTL ve 1 günlük compaction penceresiyle, partition'lar küçük kalır.

## 8. Nasıl test edilir

(unclear: hiçbir birim test dosyası migration'ları anmıyor.) Olanlar:
- `backend/tests/e2e/*.py` gerçek sunucuyu bir veritabanına karşı başlatır, yani her migration orada çalışır. Hangi dosyanın neyi kapsadığı burada yazmıyor.
- `deploy/test/run.sh` (Debian 13 docker çifti) yukarıdaki klasörleri de içeren tam bir deploy çalıştırır.
- `backend/tests/` içindeki birim testler (`auth_test.cpp`, `billing_test.cpp`, `http_test.cpp`, `limits_test.cpp`, `realtime_test.cpp`, `rooms_test.cpp`, `thread_pool_test.cpp`, `tokens_test.cpp`) çalıştırıcıyı sınamaz.

## 9. Nasıl eklenir ya da değiştirilir

1. Yeni tablo ya da sütun: `backend/migrations/197_name.sql` oluştur (sıradaki boş üç haneli numara). Tek satırlık `--` nedenle başla. Ucuzsa `IF NOT EXISTS` kullan. Onu kullanan modülün C++ kodunu güncelle.
2. Yazılmış migration'ı asla düzenleme, yazım hatası için bile; dev sunucu çalıştırmış olabilir. 041 bu yüzden var.
3. Docs sayfası değişikliği: yeni `NNN_name_docs.sql`, `UPDATE docs SET body = replace(body, $old$...$old$, $new$...$new$) WHERE slug = '...'`. Eski metni birebir kopyala. Yeni sayfa: `INSERT INTO docs (slug, title, section, position, body, published) ... ON CONFLICT (slug) DO NOTHING`.
4. CHECK genişletme: yeni dosyada sil ve yeniden ekle (bkz. 006, 013, 051, 055, 079, 121).
5. Yeni depolanan baytları saymak: 143'teki gibi bir bayt sütunu ve yardımcı, 177'deki gibi ifade başına trigger'lar (satır başına bir trigger, büyük bir silmenin her satırı için aynı sayacı yeniden değiştirir), backfill ve `leave_storage()`'ı bütünüyle değiştirmek.
6. Yeni Scylla tablosu: yeni `backend/cql/00N_name.cql`, her ifade `;` ile biter ve `IF NOT EXISTS` der, yorumlar satır başında `--` ile başlar. Eski dosyayı asla değiştirme.
7. ALTER için Scylla'ya güvenme; uygulananlar listesi yok.
