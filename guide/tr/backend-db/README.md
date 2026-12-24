# backend-db: PostgreSQL kapısı

## Bu modül nedir

Ansekai bir oyun backend'idir. Hesapları, oyunları, odaları, plugin'leri ve daha fazlasını PostgreSQL'de tutar. `backend-db`, bu veritabanıyla konuşan tek koddur. Backend'in geri kalanı veritabanına bu modül üzerinden ulaşır.

Burada geçen kelimeler:

- **Ansekai**: oyun backend ürünü.
- **Tsunagi**: io_uring ağ motoru. Thread'leri asla bloklanmamalı.
- **main**: ana Ansekai sunucu süreci.
- **libpq**: PostgreSQL'in resmi C istemci kütüphanesi.
- **SQLSTATE**: PostgreSQL'in her hatayla gönderdiği 5 karakterlik kod. `23505` benzersizlik ihlali, `08` ile başlayanlar bağlantı sorunu demek.
- **migration**: veritabanı yapısını değiştiren `.sql` dosyası (yeni tablo, yeni sütun gibi).

Modülde dört dosya var ve şunları verir:

1. `Database`: tek bir bağlantı. `query()` SQL'i değerlerle çalıştırır, satırları yazı olarak döner.
2. `Transaction`: kapsam bekçisi. `commit()` çağrılmazsa iş geri alınır. İç içe olanlar savepoint olur.
3. Thread başına bağlantı: `configure()`, `thread_connection()`, `wait_for_database()`.
4. `run_migrations()`: henüz çalışmamış `.sql` dosyalarını çalıştırır.

## Sistemde nerede durur

```
 HTTP handler'ları, loop'lar, room'lar, plugin'ler, usage, storage, site ...   (src/ içinde yaklaşık 40 çağıran)
            |  thread_connection(), query(), Transaction
            v
        backend-db  (bu modül)  --- metrics::query() ---> backend-metrics
            |  libpq (bloklamayan + poll)
            v
        PostgreSQL

 src/main.cpp (başlangıç): configure -> wait_for_database -> run_migrations
 backend/migrations/*.sql  --okur-->  run_migrations   (bkz. ../backend-migrations/README.md)
```

- Kimler çağırır: `backend/src/` altındaki neredeyse her klasör (`auth`, `games`, `rooms`, `loops`, `players`, `site`, `storage`, `usage` ...) ve `src/main.cpp`. HTTP router'ı (`http/router.cpp`) `unavailable()` hatasını 503'e çevirir.
- Ne çağırır: libpq, `poll()` ve her sorguyu bildirmek için `ansekai::metrics::query()`.

## Dosyalar

| Dosya | Ne içerir | Nerede okunur |
|---|---|---|
| `include/ansekai/db/database.hpp` | `DatabaseError`, `Value`/`Row`/`Rows`, `Database`, `Limits`, `Transaction`, `id`, `line_up`, `configure`, `thread_connection`, `wait_for_database` | [part-1](part-1.md#includeansekaidbdatabasehpp--veritabanının-genel-apisi) |
| `src/db/database.cpp` | gerçekleştirim: `poll()` ile zaman aşımı, "away" bayrağı, sonuç okuma, thread başına bağlantı | [part-1](part-1.md#srcdbdatabasecpp--gerçekleştirim) |
| `include/ansekai/db/migrations.hpp` | `run_migrations` bildirimi | [part-1](part-1.md#includeansekaidbmigrationshpp--migration-giriş-noktası) |
| `src/db/migrations.cpp` | migration çalıştırıcı, advisory lock, `schema_migrations` tablosu | [part-1](part-1.md#srcdbmigrationscpp--migration-çalıştırıcısı) |

Part-1 içinde ayrıca: [ayarlar ve sınırlar](part-1.md#ayarlar-sabitler-ve-sınırlar), [dikkat edilmesi gerekenler](part-1.md#dikkat-edilmesi-gerekenler), [nasıl değiştirilir](part-1.md#nasıl-değiştirilir).

Kaynak dosyalar: [database.hpp](../../../backend/include/ansekai/db/database.hpp), [migrations.hpp](../../../backend/include/ansekai/db/migrations.hpp), [database.cpp](../../../backend/src/db/database.cpp), [migrations.cpp](../../../backend/src/db/migrations.cpp). Tasarım: [ARCHITECTURE.tr.md](../../../backend/src/db/ARCHITECTURE.tr.md).

## Temel kavramlar

- **Thread başına bir bağlantı.** `thread_connection()` her thread'e kendi `Database`'ini verir; ilk istenince yapılır. `Database` thread güvenli değildir. Nesne thread yaşadıkça aynı kalır; kopan bir bağlantı onun içinde yeniden bağlanır, ama asla bir transaction'ın ortasında değil.
- **Bloklar.** Sorgu PostgreSQL'i bekler. Tsunagi ağ thread'inde asla kullanma.
- **Her şey yazıdır.** `Value`, `std::optional<std::string>`'dir; `nullopt` SQL NULL demektir.
- **Transaction limitleri.** Oyunların kodu `Limits` ile çalışır: PostgreSQL çok uzun süren ya da bir satırı çok uzun bekleyen ifadeyi bitirir, `too_slow()` bunu söyler.
- **Kimlikler kimlik olarak karşılaştırılır.** `db::id(text)` ile `WHERE id = $1`; indeksi kullanamayan `id::text = $1` asla.
- **Değerler SQL'den ayrı gider.** `$1`, `$2` ... sayesinde `query()` ile SQL injection olmaz.
- **Süre sınırı.** Her bekleme, süre sınırlı bir `poll()`'dur. Zaman aşımı bağlantıyı bozuk işaretler.
- **"Away" bayrağı.** Bir hatadan sonra tüm thread'ler 1 saniye hemen hata alır; her biri tam zaman aşımını beklemez. Çağıranlar `unavailable()` hatasını "sonra dene" diye ele alır.
- **Transaction RAII'dir.** `commit()` çalışmadıysa yıkıcı geri alır. Ya hepsi ya hiçbiri: ondan önce bir ifade başarısız olduysa `commit()` fırlatır.
- **`line_up`**, bir ad altında sayıp sonra ekleyen herkesi, transaction'larının geri kalanı boyunca sıraya sokar.
- **Migration'lar yalnızca eklenir.** Çalışmış olabilecek dosyayı değiştirme; sıradaki numarayı ekle.

## Yeni biri için okuma sırası

1. [part-1: Bu bölüm nedir ve Baştan sona nasıl çalışır](part-1.md#bu-bölüm-nedir).
2. `database.hpp`: genel API küçüktür.
3. `database.cpp`: önce yardımcılar (`went_away`, `throw_if_away`, `check`), sonra `results()`, sonra `query()`.
4. `Transaction` ve `thread_connection()`.
5. `migrations.cpp` (kısa).
6. [Dikkat edilmesi gerekenler](part-1.md#dikkat-edilmesi-gerekenler), sonra [ARCHITECTURE.tr.md](../../../backend/src/db/ARCHITECTURE.tr.md).

İngilizce sürüm: [../../en/backend-db/README.md](../../en/backend-db/README.md).
