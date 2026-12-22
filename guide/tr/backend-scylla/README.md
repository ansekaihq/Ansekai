# backend-scylla: modül dizini

## Bu modül nedir

Ansekai, oyun backend platformudur. Bir "main" sunucu ve birkaç "node" sunucu olarak çalışır (farklı bölgelerde daha çok node olabilir). Bazı sayıların her sunucuda aynı olması gerekir: her hesabın ne kadar kullandığı ve oyunların log satırları. Bunlar ScyllaDB'de durur; ScyllaDB, Cassandra protokolünü konuşan bir veritabanıdır.

`backend-scylla`, ScyllaDB ile konuşan küçük istemcidir. Bir header ve bir .cpp dosyasından oluşur ve DataStax C sürücüsünün (`cassandra.h`) etrafında ince bir katmandır. Dört iş yapar:

1. Arka planda bağlanır; keyspace'i (Cassandra'da "veritabanı") ve tabloları `.cql` dosyalarından kurar.
2. Kodun geri kalanına ScyllaDB'nin kullanılabilir olup olmadığını söyler (`enabled`, `connected`, `probe`).
3. Bağlanmış (bound) değerlerle tek bir CQL ifadesi çalıştırır (`query`). CQL, SQL'in Cassandra'daki karşılığıdır.
4. Dönen her sütunu metne çevirir.

Ana veritabanı değildir. Ana veritabanı Postgres'tir (bkz. `backend-db`). `.env` içinde ScyllaDB adresi yoksa modül kapalı kalır ve sunucular kullanım ile logları kendi içinde tutar.

## Sistemde nerede durur

```
main.cpp ---- start() ----> scylla ----> ScyllaDB kümesi
usage/usage.cpp, usage/accounts.cpp --- query(), connected() --->|
logs/logs.cpp ------------------------- query(), enabled() ----->|
site/alerts.cpp ----------------------- probe(), enabled(), connected()
site/observe.cpp ---------------------- enabled(), connected()
```

- Onu kim çağırır: `main.cpp` (başlangıçta bir kez), `usage` (hesap ve aylık sayılar), `logs` (oyun log satırları), `site/alerts.cpp` (sağlık kontrolü ve "scylla" alarmı), `site/observe.cpp` (admin JSON'u).
- O kimi çağırır: DataStax sürücüsü, `core/config.hpp` (`scylla_*` ayarları) ve `Ansekai/backend/cql/` içindeki dosyalar.

## Dosyalar

| Dosya | Ne içerir | Bölümde nerede |
|---|---|---|
| `Ansekai/backend/include/ansekai/scylla/scylla.hpp` | Genel API: `Uuid`, `Value`, `Row`, `Rows`, `start`, `enabled`, `connected`, `probe`, `query` | [part-1.md](part-1.md#ansekaibackendincludeansekaiscyllascyllahpp--genel-api) |
| `Ansekai/backend/src/scylla/scylla.cpp` | Gerçekleştirme: sabitler, sürücü işaretçi takma adları, durum bayrakları, `error_of`, `done`, `text_of`, `run`, `apply_schema`, `connect` ve genel fonksiyonlar | [part-1.md](part-1.md#ansekaibackendsrcscyllascyllacpp--gerçekleştirme-implementation) |
| `Ansekai/backend/cql/001_usage.cql`, `002_logs.cql`, `003_compute.cql` | Tablolar (`account_usage`, `monthly_usage`, `game_logs`, `monthly_compute`) | [Ayarlar ve sınırlar](part-1.md#ayarlar-sabitler-ve-sınırlar); tablo tasarımı `backend-usage` ve `backend-logs` içinde |
| Sabitler tablosu | zaman aşımları, yeniden deneme, tutarlılık, `.env` adları | [part-1.md](part-1.md#ayarlar-sabitler-ve-sınırlar) |
| Tuzaklar | bloklama, metin sütunları, şema kuralları | [part-1.md](part-1.md#dikkat-edilecek-noktalar) |
| Tarifler | tablo, değer türü, ayar ekleme | [part-1.md](part-1.md#nasıl-değiştirilir) |

Mimari görünümü (akışlar, thread'ler, hatalar): [ARCHITECTURE.tr.md](../../../backend/src/scylla/ARCHITECTURE.tr.md).

## Temel kavramlar

- Keyspace: Cassandra'da veritabanına verilen ad. `IF NOT EXISTS` ve `NetworkTopologyStrategy` ile oluşturulur.
- Replikasyon: her datacenter'da `ANSEKAI_SCYLLA_REPLICATION` kadar kopya (varsayılan 1, gerçek kümede 3 kullanın).
- LOCAL_QUORUM: her `query`'nin tutarlılık düzeyi; yerel datacenter'daki kopyaların çoğunluğu cevap vermelidir.
- `ready`: şema yerine oturdu. Bundan önce her `query` boş döner.
- `answering`: son ifade cevap aldı. Kesinti benzeri hatalar bunu false yapar, her başarı tekrar true yapar. `connected()` = `ready && answering`.
- Boş optional ile boş `Rows` farkı: optional yoksa başarısızlık (nedeni ne olursa olsun); boş `Rows` sıfır satırla başarı demektir (örneğin bir INSERT).
- Her şey metindir: sayılar ve zaman damgaları (milisaniye) string olarak gelir.
- Yalnızca eklenen şema: her başlangıçta bütün `cql/*.cql` dosyaları yeniden çalışır; bu yüzden ifadeler `IF NOT EXISTS` olmalı ve yeni tablo yeni numaralı bir dosyaya gitmelidir.
- `query` veya `probe` hiçbir zaman Tsunagi ağ thread'inden çağrılmamalıdır (Tsunagi, io_uring tabanlı ağ motorudur). 6 saniyeye kadar bloklanabilirler.

## Yeni başlayan için okuma sırası

1. [part-1.md](part-1.md) içinde "Bu bölüm nedir" ve "Baştan sona nasıl çalışır".
2. Header girdileri (`Uuid`, `Value`, `Row`, `Rows`, beş fonksiyon).
3. `.cpp`: önce `done`, sonra `query`, sonra `apply_schema`, `connect` ve `start`.
4. "Dikkat edilecek noktalar".
5. Sonra [ARCHITECTURE.tr.md](../../../backend/src/scylla/ARCHITECTURE.tr.md) ve `backend-usage` ile `backend-logs` içindeki çağıranlar.
