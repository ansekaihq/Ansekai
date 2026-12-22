# ARCHITECTURE: scylla

Sembol sembol ayrıntılar: [part-1.md](../../../guide/tr/backend-scylla/part-1.md). Dizin: [README.md](../../../guide/tr/backend-scylla/README.md).

## Amaç

ScyllaDB (Cassandra uyumlu) için ince bir istemci. Ansekai sunucuları ("main" ve "node") kullanım sayılarını ve oyun loglarını paylaşmak için kullanır. Bir .cpp (`scylla.cpp`), bir header (`include/ansekai/scylla/scylla.hpp`) ve `Ansekai/backend/cql/` içinde şema dosyaları.

## Parçalar ve nasıl konuşurlar

```
 main.cpp --start()--> [ start ] --başlatır--> [ yeniden deneme thread'i ]
                                                |  connect()
                                                v
                        [ connect ] -> [ run ] -> [ apply_schema ] (cql/*.cql)
                                          |             |
                                          +-----> [ done ] <------ [ query ] <-- usage, logs, probe
                                                   |  (`answering` değerini yazar)
                                                   v
                                           DataStax sürücüsü -> ScyllaDB
```

- `start`: `Config` okur, `cluster` ve `session` nesnelerini kurar, ayrık (detached) yeniden deneme thread'ini başlatır.
- `connect`: oturumu açar, `CREATE KEYSPACE IF NOT EXISTS` ve `USE` çalıştırır, sonra `apply_schema`.
- `apply_schema`: `*.cql` dosyalarını listeler, ada göre sıralar, `--` satırlarını atar, `;` ile böler, her parçayı `run` ile çalıştırır.
- `run`: bağlanmış değeri ve sonucu olmayan ifade.
- `query`: bağlanmış değerli ve sonucu metin olarak dönen genel ifade yolu.
- `done`: bir future'ı bekleyen, hatayı loglayan ve `answering` değerini güncelleyen tek yer.
- `text_of`: sütunu metne çevirir.
- `enabled`, `connected`, `probe`: çağıranlar için durum.

## Ana veri akışları

Başlangıç:

```
start -> hosts boş mu? -> return (enabled() false)
      -> configured=true, cluster/session, zaman aşımları, isteğe bağlı DC-aware dengeleme
      -> thread: while(!connect()) 5 sn uyu;  ready=true; "scylla ready, keyspace X"
```

Bir sorgu:

```
çağıran thread -> query(cql, values)
   ready değil -> nullopt
   statement + LOCAL_QUORUM + bağlama (string/int64/bool/Uuid; bozuk uuid -> nullopt)
   execute -> done(): en çok 6 sn bekler
        zaman aşımı/hata -> nullopt (answering false olabilir)
        tamam -> her satır, her sütun -> text_of -> Row
   -> Rows (boş olabilir = başarı)
```

Sağlık:

```
alerts.cpp check -> probe() = query("SELECT now() FROM system.local")
   arka arkaya iki ıskalama -> "scylla" alarmı; ilk başarıda -> temizlenir
```

## Durum ve nerede durur

Bütün durum `scylla.cpp` içinde bellektedir (anonim namespace): `cluster`, `session` (ham sürücü nesneleri, hiç serbest bırakılmaz), atomik `configured`, `ready`, `answering` (true ile başlar). Verinin kendisi ScyllaDB'dedir (`cql/001_usage.cql`, `002_logs.cql`, `003_compute.cql` tabloları). Okunan tek dosyalar başlangıçta `.cql` dosyalarıdır. Ayarlar `.env` içinden `core/config` ile gelir: `ANSEKAI_SCYLLA_HOSTS`, `_PORT` (9042), `_KEYSPACE` (`ansekai`), `_REPLICATION` (1), `_DATACENTER` (boş).

## Thread'ler ve kilitler

- Mutex yok. Bayraklar `std::atomic<bool>`.
- Bir ayrık yeniden deneme thread'i var; ilk başarılı bağlantıya kadar yaşar. Hiç join edilmez.
- `query` ve `probe` çağıranın thread'inde çalışır ve bloklar (sürücünün kendi I/O thread'leri ayrıdır). Çağıranlar Tsunagi ağ thread'i olmamalıdır.
- `cluster` ve `session`, thread başlamadan önce `start` içinde yazılan ve sonra değişmeyen düz işaretçilerdir. `start` bir kez çağrılmalıdır. (unclear: sürücünün belgelerine göre eşzamanlı `query` çağrıları güvenlidir; bu kod kendi kilidini eklemez.)

## Nasıl bozulur ve nasıl toparlanır

- Host yok: özellik kapalı, çağıranlar yerel depolamaya döner (örneğin `logs`).
- Açılışta ScyllaDB kapalı: sunucu yine açılır, thread her 5 sn'de (`kRetryPeriod`) dener; `ready` olana kadar `query` nullopt döner.
- Bağlıyken hata: zaman aşımı, "no hosts", unavailable, read/write timeout veya overloaded `answering=false` yapar; sonraki başarı true yapar, yani `connected()` yeniden başlatma olmadan toparlanır. Sürücü kendi kendine yeniden bağlanır.
- Diğer hatalar (yanlış ifade) stderr'e yazılır ama `answering` değişmez.
- Şema klasörü okunamaz ya da dosya açılamazsa: `apply_schema` false döner, deneme tekrarlanır, çökme olmaz.
- Şema adımı başarısız olduktan sonra yeniden bağlanma aynı oturumda `cass_session_connect`'i tekrar çağırır. (unclear: sürücünün tepkisi kodda korunmuyor.)

## Güvenlik sınırları

- Değerler her zaman bağlanır (`?`), CQL'e yapıştırılmaz. Değerler yoluyla enjeksiyon mümkün değildir.
- CQL'e yapıştırılan istisnalar: `scylla_keyspace` ve `scylla_replication` (`.env`'den, güvenilir) ve `.cql` dosyaları (kaynak ağacından). Hata olursa ifade metninin ilk 60 karakteri loglanır, bu yüzden CQL'e gizli bilgi konmaz.
- `Uuid` değeri `cass_uuid_from_string` ile denetlenir; bozuk metinde `query` hiçbir şey göndermeden nullopt döner.
- Bu dosyada TLS veya kimlik doğrulama ayarlanmaz. (unclear: kodda kimlik bilgisi veya SSL ayarlayıcısı yok.)

## Performans sınırları

- Sürücü bağlantı zaman aşımı 3000 ms, istek zaman aşımı 5000 ms, `done` 6 sn bekler.
- Bütün sorgular LOCAL_QUORUM ile.
- Her `query`, cevap gelene kadar thread'ini bloklar; sonuçlar string olarak `Rows` içine tamamen kopyalanır (burada sayfalama kodu yok).
- Log taşmasın diye sürücü log seviyesi ERROR.

## Nasıl test edilir

Bu modülün C++ birim test dosyası yok (`backend/tests/*_test.cpp` dosyaları adını anmaz). `backend/tests/e2e` içindeki uçtan uca takım kapsar: `__main__.py` sunucuları `ANSEKAI_SCYLLA_*` ayarlarıyla bir hata proxy'sine (`SCYLLA_PROXY_PORT`) ve `ansekai_test` keyspace'ine bağlı başlatır; `harness.py` içinde `cql` ve `scylla_rows` yardımcıları var; `faults.py` içinde `test_scylla_outage` var. CI (`.github/workflows/backend.yml`, `.github/scripts/backend-ci.sh`) bunlar için bir `scylladb/scylla` konteyneri başlatır. ScyllaDB'siz çalıştırmak için `E2E_NO_SCYLLA` verin.

## Nasıl eklenir / değiştirilir

- Yeni tablo: `Ansekai/backend/cql/` içinde yeni numaralı dosya (örneğin `004_x.cql`), `CREATE TABLE IF NOT EXISTS ...;`, yorumlar satır başında `--` ile başlar, string içinde `;` olmaz. Eski dosyaları asla düzenlemeyin.
- Kullanmak: ağ thread'i olmayan bir yerden `ansekai::scylla::query("... ?", {value})`; `.has_value()` kontrol edin; sütunları metinden çözün.
- Yeni bağlanan tür: `scylla.hpp` içindeki `Value`'yu ve `query` içindeki bağlama zincirini genişletin.
- Yeni sütun türü: `text_of` içine bir `case` ekleyin.
- Yeni ayar: `core/config.hpp` içine alan, `core/config.cpp` içinde `env_or`, `start` veya `connect` içinde kullanım.
- Test eklemek: `backend/tests/e2e/__main__.py` içindeki adımları genişletin.
