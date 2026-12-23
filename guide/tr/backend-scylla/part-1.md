# backend-scylla — bölüm 1: ScyllaDB istemcisi (scylla.hpp ve scylla.cpp)

## Bu bölüm nedir

Ansekai, oyun backend platformudur. Bir "main" sunucu ve birkaç "node" sunucu onu çalıştırır. Bazı veriler (hesap ve oyun başına kullanım sayıları ile oyun logları) ağdaki bütün sunucular tarafından ortak kullanılmalıdır. Bu veri ScyllaDB'de durur; ScyllaDB, Cassandra uyumlu bir veritabanıdır. Bu modül, ona bağlanan küçük istemcidir.

DataStax C sürücüsünün (`cassandra.h`) üzerinde ince bir sarmalayıcıdır (wrapper). Dört iş yapar: arka planda bağlanıp keyspace ve tabloları oluşturur, kodun geri kalanına kümenin (cluster) kullanılabilir olup olmadığını söyler, bağlanmış (bound) değerlerle tek bir CQL ifadesi çalıştırır ve dönen her sütunu metne çevirir. Postgres değildir. Postgres ana veritabanıdır (bkz. `backend-db`). Scylla yalnızca ortak kullanım ve log tabloları içindir.

Burada kullanılan terimler. "Keyspace", Cassandra'da veritabanına (tablolar için bir isim alanına) verilen addır. "CQL", SQL'e benzeyen Cassandra sorgu dilidir. "Quorum", replikaların çoğunluğunun cevap vermesi gerektiği anlamına gelir. "Datacenter" (veri merkezi), tek bir yerdeki sunucu grubudur. `.env`, sunucunun ayar dosyasıdır. Tsunagi, io_uring tabanlı ağ motorudur ve thread'leri asla bloklanmamalıdır; bu, aşağıda önem kazanır.

## Baştan sona nasıl çalışır

```
main.cpp
  scylla::start(config, ANSEKAI_SOURCE_DIR "/cql")
     |-- no hosts in .env? return (feature off, enabled() = false)
     |-- configured = true, remember the login of .env
     `-- detached thread keep_connected(): connect(login()) every 5 s until it works
              connect(): cluster + session with login and TLS -> CREATE KEYSPACE -> USE -> apply_schema(cql/*.cql)
              then it becomes the current connection, ready = true, print "scylla ready"
              sleeps until login_changed(), a new login makes a new connection

usage / logs code
  scylla::query("INSERT ... ?", {values})   -> optional<Rows>
  scylla::connected()   -> ready && answering
  scylla::probe()       -> one tiny query, refreshes `answering`
network.cpp (Network page)
  scylla::login_changed(), scylla::problem()
alerts.cpp: every check calls probe() and raises the "scylla" alert after 2 misses
observe.cpp: reports enabled/connected in the admin JSON
```

`start` hemen döner. ScyllaDB'si kapalı olan bir sunucu yine de açılır. Arka plandaki thread her 5 saniyede bir denemeye devam eder. Başarılı olana kadar `ready` false kalır ve `query` boş bir optional döndürür.

## Dosyalar

### `Ansekai/backend/include/ansekai/scylla/scylla.hpp` — genel API

Başlık dosyası yalnızca `core/config.hpp` ve standart başlıkları içerir. Sürücünün başlığı .cpp içinde kalır, böylece başka hiçbir dosyanın sürücüye ihtiyacı olmaz. Her şey `namespace ansekai::scylla` içindedir.

#### `struct Uuid`
Tek alanı olan bir sarmalayıcıdır: `text`. Var olma nedeni, düz bir `std::string` (CQL text olarak bağlanır) ile CQL uuid olarak bağlanması gereken bir string'i birbirinden ayırabilmektir. Örnek: `Uuid{user_id}` bir uuid sütununa bağlanır; `std::string` bir text sütununa bağlanır. `usage/accounts.cpp` içinde kullanılır (hesap kullanımı okuma).

#### `using Value = std::variant<std::string, int64_t, bool, Uuid>`
Bir ifadedeki tek bir `?` için bağlanan tek değer. Dört tür vardır: metin, 64 bitlik sayı, boolean, uuid. double, null ve timestamp türü yoktur. Zaman damgaları CQL'in kendisinde atanır (`now()`, `toTimestamp(now())`).

#### `using Row = std::vector<std::optional<std::string>>`
Tek bir sonuç satırı. Her sütun metindir. Boş optional, SQL tarzı null anlamına gelir (ya da kodun metne çeviremediği bir sütun).

#### `using Rows = std::vector<Row>`
Bir sonucun bütün satırları.

#### `void start(const core::Config &config, const std::string &cql_folder)`
İstemciyi başlatır (bkz. .cpp girişi). `main.cpp` içinden `ANSEKAI_SOURCE_DIR "/cql"` klasörüyle bir kez çağrılır. Bir şey döndürmez.

#### `void login_changed()`
Giriş artık başka olabilir: Ağ sayfasında yazılmış ya da main'den gelmiştir. Arka plandaki thread bakar ve değiştiyse yeniden bağlanır. Çağıranlar: `network/network.cpp` içindeki `store_join`, `node_rekey`, `refresh_key` ve `admin_scylla`.

#### `std::string problem()`
Küme hiçbir şey kabul etmezken en son ne söylediği, en fazla 200 harf. Bir bağlantı çalışırken boştur ya da son yazılan girişin kabul edilmediğini ve öncekinin hâlâ kullanıldığını söyler. Ağ sayfasında gösterilir.

#### `bool enabled()`
`.env` herhangi bir küme belirtiyorsa (hosts boş değilse) true. Küme kapalı olsa bile true kalır. Çağıranlar: `logs/logs.cpp` (Scylla mı yerel depolama mı seçilir), `site/alerts.cpp`, `site/observe.cpp`.

#### `bool connected()`
Şema yerindeyse ve son ifade cevap aldıysa true. Sürücü kendiliğinden yeniden bağlanır, bu yüzden tekrar true olabilir. Çağıranlar: `usage/usage.cpp` ve `usage/accounts.cpp` (false iken Scylla atlanır), `site/alerts.cpp` (disk ve servis kontrolü) ve `site/observe.cpp`.

#### `bool probe()`
Kümeye çok küçük bir şey sorar, böylece `connected()` güncel olur. En fazla bir ifade zaman aşımı kadar bloklar.

#### `std::optional<Rows> query(std::string_view cql, const std::vector<Value> &values = {})`
Bir ifadeyi LOCAL_QUORUM ile çalıştırır. Boş optional "cevap yok ya da hata" demektir. Bloklar, bu yüzden bir ağ thread'inden asla çağrılmamalıdır.

### `Ansekai/backend/src/scylla/scylla.cpp` — gerçekleştirme (implementation)

Dosyada önce dosya düzeyinde sabitler, sonra özel yardımcılar ve durumun bulunduğu isimsiz bir namespace, en sonda da genel fonksiyonlar vardır.

#### Using bildirimleri `Rows`, `Value`
Başlık dosyasındaki türlerin kısa adları.

#### Sabitler `kConnectTimeoutMs`, `kRequestTimeoutMs`, `kWaitMicros`, `kRetryPeriod`, `kRestAfterSilence`
Aşağıdaki sabitler tablosuna bakın.

#### İşaretçi takma adları `FuturePointer`, `StatementPointer`, `ResultPointer`, `IteratorPointer`
Silici (deleter) olarak sürücünün serbest bırakma fonksiyonunu kullanan `std::unique_ptr` türleri. Erken dönüşler dahil her yolda her sürücü nesnesinin serbest bırakılmasını sağlarlar. `ResultPointer`'ın bir `const CassResult` tuttuğuna dikkat edin.

#### `struct Connection`
Kümedeki tek bir giriş: kendi `CassCluster` ve `CassSession` nesneleri, yıkıcıda birlikte serbest bırakılır. İşaretçiyle paylaşılır: eskisinde hâlâ çalışan ifadeler onda biter.

#### Durum değişkenleri `current`, `last_problem`, `login_problem`, `look_again`, `env_login`, `configured`, `ready`, `answering`, `away_until`
- `mutex`; `current` (çalışan bağlantı), `last_problem` (kümenin neden hiçbir şey kabul etmediği), `login_problem` (öncekinin bağlantısı çalışırken şimdiki girişin neden kabul edilmediği) ve `look_again` (giriş değişmiş olabilir) değerlerini korur; `login_wakes` arka plandaki thread'i uyandırır.
- `env_login`: `.env` içindeki kullanıcı ve şifre, `start` içinde bir kez atanır.
- `configured`: atomic, `start` host bulduktan sonra true olur. `enabled()` buna dayanır.
- `ready`: atomic, şema bittiğinde arka plan thread'i tarafından true yapılır. `connected()` buna dayanır.
- `answering`: atomic, true olarak başlar. `went_away()` onu false, `done()` her başarıda true yapar. `connected()` buna dayanır.
- `away_until`: atomic zaman, o ana kadar hiçbir ifade denenmez.

#### `connection()` ve `login()`
`connection()` geçerli bağlantıyı mutex altında verir. `login()` geçerli olan kullanıcı ve şifre çiftini verir: kullanıcısı varsa site ayarlarındakini, yoksa `env_login`.

#### `went_away()`
Küme sessiz kalıyor: `answering` false olur ve `kRestAfterSilence` boyunca kimse sormaz; böylece sunucunun thread'leri hep birlikte onu beklemez.

#### `keep_problem(future)`
Başarısız bir future'ın hatasının ilk 200 harfini ya da "it didn't answer in time" metnini `problem()` için saklar.

#### `std::string error_of(CassFuture *future)`
Özel. Başarısız bir future'ın hata mesajını `std::string` içine okur. `done` ve `keep_problem` çağırır.

#### `bool done(CassFuture *future, std::string_view what, bool in_use = true)`
Özel ve merkezi. Future için en fazla `kWaitMicros` kadar bekler. `in_use` false iken yeni bir girişle yapılan bir denemedir (`connect` ve `run`): kullanılan bağlantı hakkında bir şey söylemez, bu yüzden `answering` ve `away_until` olduğu gibi kalır.
- Zaman aşımı: stderr'e `scylla: <what> timed out` yazar, `went_away()` çağırır, false döndürür.
- Hata: `scylla: <what> failed: <message>` yazar. Yalnızca "no hosts available", "request timed out", "server unavailable", "server read timeout", "server write timeout" ve "server overloaded" kodları `went_away()` çağırır. Başka her hata (örneğin bozuk bir ifade) kesinti sayılmaz, bu yüzden `answering` olduğu gibi kalır. False döndürür.
- Başarı: `answering = true`, dinlenme biter (`away_until`), true döndürür.
Çağıranlar: `run`, `connect`, `query`. `what`, `run` ve `query` için CQL'in ilk 60 karakteridir; oturum açma için `connect` kelimesidir ve logda kullanılır.
Sınır durumu: log satırları bir ifadenin başlangıcını gösterebilir, bu yüzden CQL metnine asla sır koymayın. Bağlanmış değerler kullanın.

#### `std::optional<std::string> text_of(const CassValue *value)`
Özel. Tek bir sütunu metne çevirir.
- null işaretçi ya da null değer: boş optional.
- BIGINT, COUNTER, TIMESTAMP: 64 bitlik sayının ondalık hali (zaman damgaları epoch'tan beri milisaniyedir).
- BOOLEAN: `"true"` veya `"false"`.
- INT: 32 bitlik sayının ondalık hali.
- UUID, TIMEUUID: `cass_uuid_string` ile olağan tireli metin.
- geri kalan her şey: `cass_value_get_string` denenir; başarısız olursa boş optional. Yani text ve varchar çalışır; diğer türler (double, blob, list, map) boş ya da sürücüye bağlı çıktı verir. (belirsiz: blob veya koleksiyonların ne döndürdüğü; cql dosyalarında yalnızca metin benzeri türler kullanılıyor.)
`query`, her sütun için bunu çağırır.

#### `bool run(CassSession *session, const std::string &cql)`
Özel. Bağlanmış değer ve sonuç okuma olmadan, varsayılan consistency ile bir ifade çalıştırır. `cass_statement_new` (C string) kullanır. `done`'ın sonucunu döndürür; bir başarısızlık `keep_problem`'e gider. CREATE KEYSPACE, USE ve şema ifadeleri için kullanılır. Kullanıcı verisi için kullanılmaz.

#### `bool apply_schema(CassSession *session, const std::string &folder)`
Özel. Tabloları oluşturur.
1. Klasördeki `.cql` uzantılı dosyaları error_code ile (istisna olmadan) listeler. Klasör açılamazsa (örneğin dosya tanımlayıcı kalmadıysa) `scylla schema: can't read ...` yazar ve false döndürür. Bu, başlatma denemesinin başarısız olmasına ve yeniden denenmesine yol açar, asla çökmeye değil.
2. Yolları sıralar, böylece dosyalar ad sırasıyla çalışır (`001_`, `002_`, ...).
3. Her dosya için: dosyayı açar (başarısızlık `can't open` yazar ve false döndürür, böylece tablolar sessizce eksik kalmaz), `--` ile başlayan her satırı (yorumları) atar, kalanı birleştirir, `;` üzerinden böler ve boş olmayan her parçayı `run` ile çalıştırır. Tek bir ifadenin başarısız olması her şeyi durdurur ve false döndürür.
Yorum kuralı: yalnızca 0. sütundan başlayan, tamamı `--` ile başlayan satırlar silinir. Girintili bir yorum ya da bir yorumun veya string'in içindeki noktalı virgül bölmeyi bozar. Her ifade noktalı virgülle bitmeli ve `IF NOT EXISTS` içermelidir, böylece her sunucu her başlangıçta bütün dosyaları çalıştırabilir.

#### `bool use_tls(CassCluster *cluster, const std::string &path)`
Özel. `ANSEKAI_SCYLLA_CA` içindeki PEM dosyasını okur, ona güvenir ve `CASS_SSL_VERIFY_PEER_CERT` ile TLS'yi açar: kümenin sertifikası onunla imzalanmış olmalıdır, bu yüzden bu küme için yapılmış bir CA'dır. Okunamayan bir dosya `problem()`'in sorunu olur ve false döndürür.

#### `std::shared_ptr<Connection> connect(const core::Config &config, const std::string &folder, const Login &login)`
Özel. Tek bir girişle tek bir bağlantı denemesi. Yeni bir `Connection` oluşturur; contact point'leri, portu, bağlantı ve istek zaman aşımını; girişte kullanıcı varsa kimlik bilgilerini; `scylla_datacenter` ayarlıysa uzak veri merkezlerinden 0 host alan ve yerel consistency için uzak kullanımı olmayan (`cass_false`) DC-aware yük dengelemeyi; `scylla_ca` ayarlıysa TLS'yi ayarlar. Oturumu açar (`cass_session_connect`), ardından `CREATE KEYSPACE IF NOT EXISTS <keyspace> WITH replication = {'class': 'NetworkTopologyStrategy', 'replication_factor': <n>}`, sonra `USE <keyspace>`, sonra `apply_schema` çalıştırır. İlk başarısızlıkta null döndürür ve oluşturulan her şey serbest bırakılır. Keyspace adı doğrudan string'e yazılır, bu yüzden yalnızca güvenilir `.env`'den gelmelidir.

#### `void keep_connected(const core::Config &config, const std::string &folder)`
Özel, arka plandaki thread. Geçerli giriş kullanılan giriş olmadığı sürece `connect` çağırır, çalışana kadar her `kRetryPeriod`'da bir; sonra yeni bağlantı `current`'ın yerini alır, sorunlar temizlenir, `ready` ve `answering` true olur ve `scylla ready, keyspace <name>` yazdırılır. Bağlantı varken sürücü kümeyi kendisi yeniden bulur, bu yüzden thread `login_changed`'e kadar uyur. Yeni bir giriş çalışana kadar eski bağlantı kalır ve `login_problem` yenisinin neden kabul edilmediğini söyler; eski girişi yeniden yazmak onu temizler. Eski bağlantı mutex bırakıldıktan sonra kapatılır, çünkü bu son cevaplarını bekler.

#### `void start(const core::Config &config, const std::string &cql_folder)`
Genel. `scylla_hosts` boşsa döner ve hiçbir şey yapmaz. Aksi halde `configured`'ı ayarlar, sürücü log seviyesini ERROR yapar (geliştirme makinesindeki düşük replikasyon faktörü gibi uyarılar logu doldururdu), `.env` içindeki girişi `env_login`'de saklar ve `keep_connected`'ı ayrık (detached) bir thread'de başlatır (`config` ve klasörün kopyalarını alır).
Yan etkiler: hiç join edilmeyen bir thread, ağ bağlantıları, Scylla'ya yazma (keyspace ve tablolar), stdout ve stderr satırları. `start`'ı iki kez çağırmak ikinci bir thread oluşturur (belirsiz: korunmuyor, main'den bir kez çağrılıyor).

#### `void login_changed()`
Mutex altında `look_again`'i ayarlar ve `keep_connected`'ı uyandırır.

#### `std::string problem()`
Varsa `login_problem`: eski bir girişle çalışan bir bağlantı sonraki başlangıçta biter, adminin bunu önceden bilmesi gerekir. Yoksa küme `ready` değilken ya da cevap vermezken `last_problem`, aksi halde boş.

#### `bool enabled()`
`configured` döndürür.

#### `bool connected()`
`ready && answering` döndürür.

#### `bool probe()`
`query` üzerinden `SELECT now() FROM system.local` çalıştırır ve cevap gelip gelmediğini döndürür. `query` `done` üzerinden geçtiği için bu, `answering`'i günceller. Önce bir sessizlikten sonraki dinlenmeyi bitirir (`away_until`): kümenin geri geldiğini bulan odur. Scylla etkinken `site/alerts.cpp` içindeki uyarı kontrolü ve `network/network.cpp` içindeki `databases_here` tarafından çağrılır. Bağlantı yokken ağa dokunmadan false döndürür.

#### `std::optional<Rows> query(std::string_view cql, const std::vector<Value> &values)`
Genel. Adımlar:
1. `away_until`'den önceyse ya da bağlantı yoksa boş döndür. Aksi halde geçerli bağlantıyı al ve sonuna kadar tut.
2. `cass_statement_new_n` ile (işaretçi ve boyut, yani sıfır sonlandırıcı gerekmez) ve `?` sayısı `values.size()`'a eşit olacak şekilde bir ifade oluştur.
3. Consistency'yi LOCAL_QUORUM yap (yerel veri merkezindeki kopyaların çoğunluğu).
4. Her değeri variant türüne göre bağla: string (`bind_string_n`), int64, bool, Uuid. Uuid için metin `cass_uuid_from_string` ile ayrıştırılır; ayrıştırma başarısız olursa hemen boş döner (sorgu gönderilmez ve `answering`'e dokunulmaz).
5. Çalıştır ve `done` üzerinden bekle. Başarısızlık `keep_problem`'e gider ve boş döndürür.
6. Sonucu bir iteratörle oku; her satır için her sütunda `text_of` çağır ve metinleri topla.
7. Satırları döndür. Sonuç satırı olmayan bir ifade (INSERT) boş bir `Rows` döndürür; bu hâlâ bir değerdir, bu yüzden başarı testi `has_value()`'dur.
Çağıran thread'i en fazla 6 saniye bloklar. Çağıranlar: `usage/accounts.cpp` (hesap kullanımı insert/select, aylık hesaplama ve kullanım insert'leri), `usage/usage.cpp` (aylık okumalar), `usage/shared.cpp` (imzalı satırlar), `logs/logs.cpp` (oyun logu insert ve select) ve `probe`.
Sınır durumları: `?` sayısı değerlerle eşleşmelidir, yoksa sürücü hata bildirir (loglanır, boş döner). Çağıran, zaman aşımını bozuk ifadeden ayıramaz; ikisi de boştur. `string_view`, bağlama anında sürücü tarafından kopyalanır, bu yüzden yalnızca çağrı süresince yaşaması yeterlidir.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kConnectTimeoutMs` | 3000 | Sürücü bağlantı zaman aşımı. |
| `kRequestTimeoutMs` | 5000 | Sürücü istek zaman aşımı. |
| `kWaitMicros` | 6,000,000 (6 s) | `done`'ın ne kadar bekleyeceği; istek zaman aşımından biraz yüksektir, böylece sürücü önce cevap verir. |
| `kRetryPeriod` | 5 s | Başarısız bağlantı denemeleri arasındaki bekleme. |
| `kRestAfterSilence` | 2 s | Sessiz kalmış bir kümeye ne kadar süre kimsenin sormadığı. |
| Consistency | LOCAL_QUORUM | Her `query` için. |
| Sürücü log seviyesi | ERROR | `start` içinde ayarlanır. |
| `ANSEKAI_SCYLLA_HOSTS` | "" | Contact point'lerin virgüllü listesi. Boş olması özelliği kapatır. Config alanı `scylla_hosts`. |
| `ANSEKAI_SCYLLA_PORT` | 9042 | Config alanı `scylla_port`. |
| `ANSEKAI_SCYLLA_KEYSPACE` | `ansekai` | Config alanı `scylla_keyspace`. |
| `ANSEKAI_SCYLLA_REPLICATION` | 1 | Veri merkezi başına kopya sayısı; gerçek bir kümede 3 kullanın. |
| `ANSEKAI_SCYLLA_DATACENTER` | "" | Yerel veri merkezi. Boşsa sürücü seçer. |
| `ANSEKAI_SCYLLA_USER`, `ANSEKAI_SCYLLA_PASSWORD` | "" | Kümenin girişi. Ağ sayfasındaki ondan önce geçerlidir. Config alanları `scylla_user`, `scylla_password`. |
| `ANSEKAI_SCYLLA_CA` | "" | Kümenin sertifikasını imzalayan sertifikanın PEM dosyası, TLS'yi açar. Bu küme için yapılmış bir CA kullanın. Config alanı `scylla_ca`. |
| Şema klasörü | `ANSEKAI_SOURCE_DIR "/cql"` | Yazıldığı sırada `001_usage.cql`, `002_logs.cql`, `003_compute.cql`, `004_signed.cql` dosyaları. |

## Dikkat edilecek noktalar

- `query` veya `probe`'u asla bir Tsunagi ağ thread'inden çağırmayın. En fazla 6 saniye bloklarlar.
- `query` birçok farklı başarısızlık için boş optional döndürür. Bunu "satır yok" olarak ele almayın. Boş `Rows` sıfır satırla başarı demektir.
- `ready` yalnızca bütün şema çalıştıktan sonra true olur. Bundan önce küme ayakta olsa bile her sorgu başarısız olur.
- `connected()` yeniden başlatmadan sonra tekrar true olabilir, çünkü `answering` herhangi bir başarıdan sonra true'ya döner.
- Her sütun metindir. Sayıları kendiniz ayrıştırın. Zaman damgaları metin olarak milisaniyedir.
- Şema dosyaları: her ifade `;` ile biter ve `IF NOT EXISTS` kullanır; yorum satırları satır başında `--` ile başlamalıdır; string'lerin içinde `;` olmaz. Bir dosya yazıldıktan sonra her başlangıçta çalışır, bu yüzden yeni tabloları yeni numaralı bir dosyaya ekleyin (migration'lardaki yalnızca ekleme, append-only, fikrinin aynısı).
- Keyspace adı ve replikasyon sayısı CQL'e yapıştırılır. Yalnızca güvenilir `.env`'den gelmelidirler.
- Bağlanan değerler yalnızca dört türü destekler. Yeni bir tür, hem `Value` variant'ında hem de `query` içindeki bağlama zincirinde değişiklik gerektirir.
- `start`'ın durdurma fonksiyonu yoktur. Bir bağlantı, yeni bir giriş yerini aldığında ve üzerindeki son ifade bittiğinde serbest bırakılır; geçerli olan hiç bırakılmaz.
- Girişin keyspace'i ve tablolarını oluşturma hakkı olmalıdır, `connect` şemayı onunla çalıştırır.

## Nasıl değiştirilir

1. Tablo eklemek: `Ansekai/backend/cql/` içinde bir sonraki numaralı dosyayı oluşturun (örneğin `005_x.cql`) ve içine `CREATE TABLE IF NOT EXISTS ...;` yazın. Eski dosyaları düzenlemeyin. Bir sonraki başlangıçta `apply_schema` tarafından uygulanır.
2. Kullanmak: ağ thread'i olmayan bir yerden `ansekai::scylla::query("... ?", {value, ...})` çağırın, `.has_value()` kontrol edin ve `Row` sütunlarını metin olarak `std::stoll` veya benzeriyle okuyun.
3. Bağlanan değer türü eklemek (örneğin double): `scylla.hpp` içinde `Value`'ya ekleyin, `scylla.cpp` içindeki `query`'ye `std::get_if` ile bir `else if` ve doğru `cass_statement_bind_*` çağrısını ekleyin.
4. Yeni bir sütun türünü okumak: `scylla.cpp` içindeki `text_of`'a bir `case` ekleyin.
5. Ayar eklemek: alanı `core/config.hpp` içine ekleyin, `core/config.cpp` içinde `env_or` ile okuyun ve `connect` içinde kullanın.
