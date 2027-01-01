# ARCHITECTURE: backend/src/db

Ansekai backend'inin PostgreSQL katmanı (Ansekai = oyun backend'i; main = ana sunucu süreci; Tsunagi = io_uring ağ motoru). Rehber: [README](../../../guide/tr/backend-db/README.md) ve [part-1](../../../guide/tr/backend-db/part-1.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

## Parçalar ve nasıl konuşurlar

```
 çağıranlar (http handler'ları, loop'lar, room'lar, usage, ...)
      |  thread_connection()  -> Database&
      v
 +-----------------------------+      +-------------------+
 | database.cpp                |----->| metrics::query()  |  (mikrosaniye, başarısız mı?)
 |  global'ler: g_url g_timeout|      +-------------------+
 |           g_away_until      |
 |  thread_local t_connection  |
 |  Database / Transaction     |----> libpq (PQsendQueryParams, PQflush, PQconsumeInput, poll)
 +-----------------------------+            |
      ^                                     v
      | Database&                      PostgreSQL
 +-----------------------------+
 | migrations.cpp              |  backend/migrations/*.sql okur, Database::query/execute kullanır
 +-----------------------------+
```

Header'lar: `include/ansekai/db/database.hpp` (libpq header'a girmesin diye `pg_conn` ve `pg_result`'ı ileri bildirir) ve `migrations.hpp`.

## Ana veri akışları

Sunucu başlangıcı (`src/main.cpp`):

```
configure(url, timeout) -> wait_for_database(saniye) -> run_migrations(thread_connection(), ANSEKAI_SOURCE_DIR "/migrations")
```

Tek sorgu:

```
query(sql, values, timeout)
  Timed bekçisi başlar (çıkışta metrics'e bildirir)
  broken_? -> 08006 fırlat       throw_if_away()? -> 08006 fırlat
  PQsendQueryParams (yazı parametre, yazı sonuç)
  results(timeout):  PQflush döngüsü (poll giriş/çıkış)  ->  PQconsumeInput / PQisBusy / PQgetResult döngüsü (poll giriş)
  her PGresult için check()  (OK olmayan durum -> DatabaseError(mesaj, SQLSTATE))
  son sonuç -> optional<string>'lerden oluşan Rows
```

Transaction iç içe geçmesi:

```
derinlik 0: BEGIN [; Limits varsa SET LOCAL statement_timeout, lock_timeout] ... COMMIT / ROLLBACK
derinlik n: SAVEPOINT ansekai_n ... RELEASE SAVEPOINT ansekai_n / ROLLBACK TO SAVEPOINT ansekai_n
```

Migration'lar:

```
schema_migrations'ta olmayan sıralı *.sql dosyaları -> hiç yok: bitti, kilit yok
pg_try_advisory_lock(7262341), 2 sn'de bir yeniden -> CREATE TABLE IF NOT EXISTS schema_migrations -> liste yeniden
 -> BEGIN; execute(dosya); yeni sütunlar için değişiklik kaydının trigger'ları; INSERT ad; COMMIT   (istisna olursa: ROLLBACK, tekrar fırlat)
 -> pg_advisory_unlock
```

## Durum ve nerede durduğu

| Durum | Nerede | Not |
|---|---|---|
| `g_url`, `g_timeout` | süreç global'leri, kilitsiz | diğer thread'ler başlamadan `configure()` bir kez yazar |
| `g_away_until` | `std::atomic<int64_t>` (steady-clock ns) | tüm thread'ler paylaşır |
| `t_connection` | `thread_local std::unique_ptr<Database>` | thread başına bir bağlantı |
| `broken_`, `transaction_depth` | her `Database`'in içinde | tek thread kullanır |
| uygulanmış migration'lar | veritabanı tablosu `schema_migrations` (`name`, `applied_at`) | çalıştırıcı yalnızca adlara bakar |
| migration SQL'i | `backend/migrations/` dosyaları | başlangıçta kaynak ağacından, ya da `ansekai --migrate` ile bir sürümden okunur |

Modül başka dosya yazmaz.

## Thread'ler ve kilitler

- Modülde mutex yok. Güvenlik, thread başına bağlantıdan ve tek bir atomic'ten gelir.
- `configure()` kilitli değildir: thread'ler başlamadan çağır.
- Çağrılar çağıran thread'i bloklar; bu yüzden Tsunagi ağ thread'inde olmamalı.
- Thread'ler arası tek sinyal `g_away_until`'dir.
- Migration'lar PostgreSQL advisory lock kullanır (anahtar `7262341`); iki sunucu aynı anda migrate etmez.
- `line_up(database, name)`, bir adın hash'i üzerinde `pg_advisory_xact_lock` alır: sayılıp sonra doldurulan limitler (bir oyunun plugin'leri, loop'ları, şablonları, deploy anahtarları, klasörleri) çok istek aynı anda geldiğinde de tutar. En dıştaki transaction bitene kadar sürer.

## Nasıl bozulur ve nasıl düzelir

- Bağlanma, gönderme, bekleme zaman aşımı veya soket kopması: `broken_` kurulur ve `08006` durumlu `DatabaseError` fırlatılır. Başarısız bir bağlanma ve zaman aşımına uğrayan bir bekleme her thread için 1 saniyelik pencere açar (`went_away()`, `kAwayFor`). Kopan bir bağlantı tek olabilir: `connection_broke()` önce yeni bir tane açar ve pencereyi yalnızca bu başarısız olursa başlatır. İfade burada hiçbir zaman yeniden gönderilmez, çalışmış olabilir.
- Bu pencerede `query()`, `execute()` ve yeni bağlantı kurma hemen `08006` fırlatır.
- Sonraki `thread_connection()` `alive()` değerini false bulur (boştayken kapanan bağlantıyı da yakalar) ve aynı `Database` içinde yeniden bağlanır (`connect_again`), böylece ona olan referanslar geçerli kalır. Bir `Transaction` açıkken bunun yerine `08006` fırlatır: kopmadan önceki iş gitmiştir, ondan sonraki hiçbir şey saklanmamalıdır.
- İfade hataları PostgreSQL'in SQLSTATE'ini korur; bağlantı kullanılabilir kalır.
- `unavailable()` (durum `08` ile başlar): şu an veritabanı yok.
- `passes()`: aynı iş biraz sonra geçebilir. Bu; `unavailable()`, `too_slow()`, `deadlock()`, `40001` ve `53` (yer yok), `57P` (PostgreSQL duruyor ya da başlıyor) ve `58` (dosyaları) sınıflarıdır. `http/router.cpp` bunun için 503 `database_unavailable` döner, `main.cpp` kapanışta son yazmayı yeniden dener, odalar ve loop'lar strike yazmaz, bir odanın yolculuğu yeniden gelir. Geri kalan her şey kalıcı olarak yanlıştır.
- `Database::failure()`, transaction başladığından beri en son düşen ifadedir: hatayı kendine saklayan bir kodu çalıştıran için.
- Yalnızca yavaş olan bir ifadeyi PostgreSQL kendisi bitirir (`statement_timeout`, sunucunun vazgeçeceği andan zaman aşımının onda biri kadar önce, 200 ms ile 3 sn arası): çağıran `too_slow()` alır, bağlantı devam eder, başka hiçbir thread bunu fark etmez. Buradaki zaman aşımına yalnızca hiç cevap vermeyen bir veritabanı takılır ve uzakta sayılır.
- `too_slow()` (`57014` ve `55P03` durumları): bir ifade transaction'ının `Limits` değerlerini ya da herhangi bir ifadenin süresini aştı. `Limits` hiçbir zaman o süreden uzun değildir: yoksa tutulan bir satır her thread'e uzaktaki bir veritabanı gibi görünürdü. Bir satırın beklenmesi, ifadenin biteceği andan yirmide bir önce biter; böylece `55P03` tutulan bir satır, `57014` kendisi yavaş olan bir ifadedir (`out_of_time()`). Yalnızca transaction bitmiştir, bir rota uzaktaki bir veritabanındaki gibi 503 cevaplar; plugin çalıştırmalarının, loop ve oda adımlarının böyle limitleri vardır (`plugins::run_limits`, `plugins::step_limits`, `plugins::write_limits`).
- `Transaction` yıkıcısı geri alır ve `DatabaseError`'ı yutar. Gönderilemeyen bir geri alma bağlantıyı `broken_` diye işaretler, açık kalan transaction bir sonrakine karışmamalıdır.
- `commit()`, transaction'ın bir ifadesi daha önce başarısız olduysa fırlatır (`25P02`), kod o hatayı yakalamış olsa bile.
- Başarısız migration dosyasını geri alır, tekrar fırlatır ve advisory lock bağlantı kapanana kadar kalır.
- Başkasının, örneğin gece yedeğinin tuttuğu bir tabloya ihtiyaç duyan migration onu 3 sn bekler (`lock_timeout`), diğerlerine yol verir ve yeniden dener; sunucu başlangıcında 24 saat, bir sürümün adımı olarak yarım saat boyunca. PostgreSQL, giden bir sunucunun ifadesini 5 sn içinde bitirir.
- [Değişiklik kaydının](../office/ARCHITECTURE.tr.md) bir trigger'ı bir sütunun adını söylerken onu silen ya da türünü değiştiren dosya (`2BP01`, `0A000`), o trigger'lar yoldan çekilmiş olarak bir kez daha çalışır. Trigger'lar aynı transaction'da yeniden kurulur. İzleyemeyen bir kayıt, migration'ı durdurmak için sebep değildir.
- Çalıştıracak bir şeyi olmayan sunucu hiçbir kilidi beklemez; böylece önceki sürüm, daha yenisi veritabanını değiştirirken ya da değiştirdikten sonra da açılır.

## Güvenlik sınırları

- Güvenir: config'teki URL'ye, `migrations` klasörünün içeriğine ve çağıranın SQL metnine (kontrol edilmez).
- Kontrol eder: `query()` içinde değerler parametre protokolüyle gider, SQL'i değiştiremez. `execute()` değer almayan ham SQL alır; ona yalnızca sabit metin verilmeli.
- Migration çalıştırıcı dosya içeriğine güvenir ve yalnızca adı kaydeder.
- PostgreSQL hata mesajları `what()` içine girer; router bunları loglar ve mesajsız 500 `internal_error` döner.

## Performans sınırları

- Bağlantı başına tek uçuştaki ifade, thread başına tek bağlantı.
- Varsayılan sorgu zaman aşımı 30000 ms (config'ten), PostgreSQL bir ifadeyi bunun 27. saniyesinde bitirir; bağlanma zaman aşımı `max(2, g_timeout saniyesi)`.
- Migration zaman aşımı 24 saat, `statement_timeout` olmadan.
- Tüm değerler yazıya kopyalanır; büyük sonuçlar `Rows` olarak bellekte durur.
- `execute()` metrics'e sayılmaz; `query()` sayılır.

## Nasıl test edilir

- `backend/tests/shares_test.cpp` içindeki `ids`, `db::id`'yi test eder; modülün geri kalanının birim testi yok. `backend/tests/e2e/server_code.py` içindeki `check_waits` bir satırı dışarıdan tutar ve bir çalıştırmanın `too_slow` ile bittiğini görür. `faults.py` içindeki `test_slow_statement` bir tabloyu dışarıdan tutar: ona ihtiyacı olan çağrıya söylenir, diğerleri devam eder.
- `tests/fuzz/machine.hpp`, olmayan bir soketle `configure()` çağırır; böylece veritabanı çağrıları erişilemeyen veritabanı gibi hata verir.
- `backend/tests/e2e` içindeki uçtan uca testler gerçek sunucu çalıştırır; o da `wait_for_database` ve `run_migrations` çalıştırır. Test rehberi: [tests rehberi](../../../guide/tr/backend-tests/README.md).

## Nasıl eklenir / değiştirilir

- **Yeni tablo veya sütun:** sıradaki numarayla `backend/migrations/NNN_ad.sql` ekle (üç hane; adlar yazı olarak sıralanır). Eski dosyayı asla değiştirme. İçine `BEGIN`/`COMMIT` koyma.
- **Atomik iş:** `Transaction tx(db); db.query(...); tx.commit();`, bir oyunun kodunu çalıştırıyorsa `Limits` ile.
- **Dışarıdan gelen kimlik:** `db::id(text)` ile `WHERE id = $1`; kimlik olmayan bir metin satır bulmaz.
- **Yeni bir adet limiti:** `Transaction`, oyuna ait bir adla `line_up`, say, ekle, commit. Yavaş iş bundan önce.
- **Başka bir transaction ile ters sırada karşılaşabilecek iş:** kendi transaction'ının etrafında `again_on_deadlock`, en çok üç kez çalışır.
- **Ad zaten alınmış:** `DatabaseError` yakala ve `unique_violation()` kontrol et.
- **Yeni hata yardımcısı:** `database.hpp`'deki `DatabaseError`'a metod ekle, `database.cpp`'de tanımla, `state_` ile karşılaştır.
- **Zaman aşımlarını değiştirme:** config değerleri `database_timeout_seconds` ve `database_wait_seconds` (`main.cpp` okur); çağrı başına `timeout` argümanını ver.
- **Away penceresini değiştirme:** `database.cpp` içinde `kAwayFor` (aynı zamanda `wait_for_database` bekleme süresi).
