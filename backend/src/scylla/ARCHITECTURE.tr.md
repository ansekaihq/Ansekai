# ARCHITECTURE: scylla

Sembol sembol ayrıntılar: [part-1.md](../../../guide/tr/backend-scylla/part-1.md). Dizin: [README.md](../../../guide/tr/backend-scylla/README.md).

## Amaç

ScyllaDB (Cassandra uyumlu) için ince bir istemci. Ansekai sunucuları ("main" ve "node") kullanım sayılarını ve oyun loglarını paylaşmak için kullanır. Küme isterse giriş yapar ve TLS konuşur. Bir .cpp (`scylla.cpp`), bir header (`include/ansekai/scylla/scylla.hpp`) ve `Ansekai/backend/cql/` içinde şema dosyaları.

## Parçalar ve nasıl konuşurlar

```
 main.cpp --start()--> [ start ] --başlatır--> [ keep_connected thread'i ] <--login_changed()-- network.cpp
                                                |  connect(login())
                                                v
                        [ connect ] -> [ run ] -> [ apply_schema ] (cql/*.cql)
                                          |             |
                                          +-----> [ done ] <------ [ query ] <-- usage, logs, probe
                                                   |  (`answering` değerini yazar)
                                                   v
                                           DataStax sürücüsü -> ScyllaDB
```

- `start`: `Config` okur, `.env` girişini saklar, ayrık (detached) `keep_connected` thread'ini başlatır.
- `keep_connected`: geçerli girişle bağlanır, her yeni girişten sonra yeniden; yenisi hazır olana kadar eski bağlantı çalışır.
- `login`: admin tarafındaki giriş (`site::settings`), yoksa `.env` içindeki.
- `connect`: giriş, TLS (`use_tls`) ve zaman aşımlarıyla yeni bir `Connection`, oturumu açar, `CREATE KEYSPACE IF NOT EXISTS` ve `USE` çalıştırır, sonra `apply_schema`.
- `apply_schema`: `*.cql` dosyalarını listeler, ada göre sıralar, `--` satırlarını atar, `;` ile böler, her parçayı `run` ile çalıştırır.
- `run`: bağlanmış değeri ve sonucu olmayan ifade.
- `query`: bağlanmış değerli ve sonucu metin olarak dönen genel ifade yolu.
- `done`: bir future'ı bekleyen, hatayı loglayan ve `answering` değerini güncelleyen tek yer.
- `text_of`: sütunu metne çevirir.
- `enabled`, `connected`, `probe`, `problem`: çağıranlar için durum.

## Ana veri akışları

Başlangıç:

```
start -> hosts boş mu? -> return (enabled() false)
      -> configured=true, .env girişi saklanır
      -> thread: çalışana kadar 5 sn'de bir connect(login());  ready=true; "scylla ready, keyspace X"
                 sonra login_changed()'e kadar uyku; başka bir giriş -> yeniden bağlan, bağlantıyı değiştir
```

Bir sorgu:

```
çağıran thread -> query(cql, values)
   2 sn'den kısa süre önce sessiz kaldıysa ya da bağlantı yoksa -> nullopt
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

Bütün durum `scylla.cpp` içinde bellektedir (anonim namespace): `current` (cluster ve session'ıyla paylaşılan bir `Connection`), `last_problem`, `login_problem`, `env_login`, atomik `configured`, `ready`, `answering` (true ile başlar), `away_until`. Admin tarafındaki giriş `site_settings` içindedir (`scylla_user`, kilitli `scylla_password`), main onu node'larına verir. Verinin kendisi ScyllaDB'dedir (`cql/001_usage.cql`, `002_logs.cql`, `003_compute.cql`, `004_signed.cql` tabloları). Okunan tek dosyalar başlangıçta `.cql` dosyalarıdır. Ayarlar `.env` içinden `core/config` ile gelir: `ANSEKAI_SCYLLA_HOSTS`, `_PORT` (9042), `_KEYSPACE` (`ansekai`), `_REPLICATION` (1), `_DATACENTER` (boş), `_USER`, `_PASSWORD`, `_CA` (boş).

## Thread'ler ve kilitler

- `mutex`; `current`, `last_problem`, `login_problem` ve `look_again`'i korur; `query` kümeye sorarken onu hiç tutmaz. Bayraklar `std::atomic`.
- Süreç boyunca yaşayan bir ayrık thread var, `keep_connected`; onu `login_wakes` condition variable'ı uyandırır. Hiç join edilmez.
- `query` ve `probe` çağıranın thread'inde çalışır ve bloklar (sürücünün kendi I/O thread'leri ayrıdır). Çağıranlar Tsunagi ağ thread'i olmamalıdır.
- Bir `Connection` işaretçiyle paylaşılır: bir ifade başladığı bağlantıyı tutar, bu yüzden yeni bir giriş kullanılan bir session'ı asla serbest bırakmaz. `start` bir kez çağrılmalıdır. (unclear: sürücünün belgelerine göre eşzamanlı `query` çağrıları güvenlidir; bu kod kendi kilidini eklemez.)

## Nasıl bozulur ve nasıl toparlanır

- Host yok: özellik kapalı, çağıranlar yerel depolamaya döner (örneğin `logs`).
- Açılışta ScyllaDB kapalı: sunucu yine açılır, thread her 5 sn'de (`kRetryPeriod`) dener; bir bağlantı olana kadar `query` nullopt döner. `problem()` nedenini söyler, örneğin yanlış bir şifre; Ağ sayfası onu her sunucu için gösterir.
- Eski bağlantı çalışırken yeni bir giriş kabul edilmez: sunucular öncekiyle devam eder, `problem()` bunu "bağlı" yazısının yanında söyler ve her 5 sn'de yeniden denenir. Denemeler `answering`'e dokunmaz.
- Bağlıyken hata: zaman aşımı, "no hosts", unavailable, read/write timeout veya overloaded `answering=false` yapar ve `probe` dışında kimse 2 saniye sormaz (`kRestAfterSilence`); sonraki başarı true yapar, yani `connected()` yeniden başlatma olmadan toparlanır. Sürücü kendi kendine yeniden bağlanır.
- Diğer hatalar (yanlış ifade) stderr'e yazılır ama `answering` değişmez.
- Şema klasörü okunamaz ya da dosya açılamazsa: `apply_schema` false döner, deneme tekrarlanır, çökme olmaz.
- Başarısız bir şema adımı bağlantıyı serbest bırakır, sonraki deneme yenisini oluşturur.

## Güvenlik sınırları

- Değerler her zaman bağlanır (`?`), CQL'e yapıştırılmaz. Değerler yoluyla enjeksiyon mümkün değildir.
- CQL'e yapıştırılan istisnalar: `scylla_keyspace` ve `scylla_replication` (`.env`'den, güvenilir) ve `.cql` dosyaları (kaynak ağacından). Hata olursa ifade metninin ilk 60 karakteri loglanır, bu yüzden CQL'e gizli bilgi konmaz.
- `Uuid` değeri `cass_uuid_from_string` ile denetlenir; bozuk metinde `query` hiçbir şey göndermeden nullopt döner.
- Girişi olan bir küme, Ağ sayfasındaki ya da `.env` içindeki kullanıcı ve şifreyi alır. `ANSEKAI_SCYLLA_CA` TLS'yi açar ve kümenin sertifikası onunla imzalanmış olmalıdır: bu küme için yapılmış bir CA kullanın. Kullanıcının keyspace'i ve tablolarını yapma hakkı olmalıdır. Şifre asla loglanmaz ve panele geri gönderilmez.
- Sunucuların kullanım hakkında söyledikleri satır satır imzalıdır (`usage/shared.cpp`); bu yüzden ScyllaDB'ye yazabilmek bir sunucu adına konuşmaya yetmez. ScyllaDB'si olmayan bir ağda aynı satırlar main üzerinden gider (`usage/member_store.cpp`), o zaman buraya hiçbir şey sorulmaz.

## Performans sınırları

- Sürücü bağlantı zaman aşımı 3000 ms, istek zaman aşımı 5000 ms, `done` 6 sn bekler.
- Bütün sorgular LOCAL_QUORUM ile.
- Her `query`, cevap gelene kadar thread'ini bloklar; sonuçlar string olarak `Rows` içine tamamen kopyalanır (burada sayfalama kodu yok).
- Log taşmasın diye sürücü log seviyesi ERROR.

## Nasıl test edilir

Bu modülün C++ birim test dosyası yok (`backend/tests/*_test.cpp` dosyaları adını anmaz). `backend/tests/e2e` içindeki uçtan uca takım kapsar: `__main__.py` sunucuları `ANSEKAI_SCYLLA_*` ayarlarıyla bir hata proxy'sine (`SCYLLA_PROXY_PORT`) ve `ansekai_test` keyspace'ine bağlı başlatır; `harness.py` içinde `cql` ve `scylla_rows` yardımcıları var; `faults.py` içinde `test_scylla_outage` var; `network.py` içinde `test_databases` (Ağ sayfasındaki giriş), `test_scylla_login` (giriş isteyen bir kümeye karşı, yalnızca `E2E_SCYLLA_LOGIN` ile) ve `test_quotas` içinde kimsenin imzalamadığı satırlar var. CI (`.github/workflows/backend.yml`, `.github/scripts/backend-ci.sh`) bunlar için bir `scylladb/scylla` konteyneri başlatır. ScyllaDB'siz çalıştırmak için `E2E_NO_SCYLLA` verin.

## Nasıl eklenir / değiştirilir

- Yeni tablo: `Ansekai/backend/cql/` içinde yeni numaralı dosya (örneğin `005_x.cql`), `CREATE TABLE IF NOT EXISTS ...;`, yorumlar satır başında `--` ile başlar, string içinde `;` olmaz. Eski dosyaları asla düzenlemeyin.
- Kullanmak: ağ thread'i olmayan bir yerden `ansekai::scylla::query("... ?", {value})`; `.has_value()` kontrol edin; sütunları metinden çözün.
- Yeni bağlanan tür: `scylla.hpp` içindeki `Value`'yu ve `query` içindeki bağlama zincirini genişletin.
- Yeni sütun türü: `text_of` içine bir `case` ekleyin.
- Yeni ayar: `core/config.hpp` içine alan, `core/config.cpp` içinde `env_or`, `connect` içinde kullanım.
- Test eklemek: `backend/tests/e2e/__main__.py` içindeki adımları genişletin.
