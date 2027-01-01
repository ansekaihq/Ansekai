# backend-db — bölüm 1: PostgreSQL bağlantısı, transaction'lar ve migration'lar

## Bu bölüm nedir

Ansekai bir oyun backend'idir. Hesapları, oyunları, odaları, eklentileri (plugin) ve benzerlerini PostgreSQL'de saklar. Bu modül o veritabanına açılan tek kapıdır. Dört dosyası vardır: iki başlık dosyası (`database.hpp`, `migrations.hpp`) ve iki kaynak dosyası (`database.cpp`, `migrations.cpp`).

Dört şey sağlar:

1. `Database`: PostgreSQL'e tek bir bağlantı. `query()` fonksiyonunu SQL ve değerlerle çağırırsınız, satırlar string olarak geri gelir.
2. `Transaction`: bir kapsam koruyucusu (scope guard). Oluşturulması ile `commit()` arasındaki her şey tek seferde olur. `commit()` çağrılmadan kapsamdan çıkılırsa yapılan iş geri alınır. İç içe olanlar savepoint'e dönüşür.
3. Thread başına bağlantılar: `configure()`, `thread_connection()` ve `wait_for_database()`. Her thread'in kendi bağlantısı vardır, ilk gerektiğinde oluşturulur.
4. `run_migrations()`: `migrations` klasöründeki henüz çalışmamış `.sql` dosyalarını çalıştırır.

Burada kullanılan kelimeler. **main** = Ansekai ana sunucu süreci (veritabanına sahip olan; node'lar bu veritabanıyla bu kod üzerinden konuşmayan diğer sunuculardır, (belirsiz: burada kontrol edilmedi)). **Tsunagi** = io_uring tabanlı ağ motoru; veritabanı kodu bloklar (PostgreSQL'i bekler), bu yüzden hiçbir zaman bir Tsunagi ağ thread'inde çalışmamalıdır. Başlık dosyası bunu söyler: "it blocks so it never runs on a network thread". **libpq** = resmi PostgreSQL C istemci kütüphanesi. **SQLSTATE** = PostgreSQL'in her hatayla birlikte gönderdiği 5 karakterlik hata kodu; örneğin `23505` "benzersizlik kısıtı ihlal edildi" demektir.

## Baştan sona nasıl çalışır

Sunucu başlangıcı (`src/main.cpp`):

```
configure(url, timeout)          store URL + default timeout in globals
wait_for_database(wait_seconds)  loop: thread_connection() until it works or time is up
run_migrations(thread_connection(), ANSEKAI_SOURCE_DIR "/migrations")
```

Normal istek kodu, bir worker thread üzerinde:

```
Database &db = thread_connection();      // this thread's own connection (made lazily)
Rows rows = db.query("SELECT ... $1", {value});
{
    Transaction tx(db);                  // BEGIN (or SAVEPOINT if nested)
    db.query("UPDATE ...", {...});
    tx.commit();                         // COMMIT (or RELEASE SAVEPOINT)
}                                        // no commit() -> ROLLBACK
```

`query()` içinde:

```
check broken_ / "away" flag  ->  PQsendQueryParams (non-blocking send)
  -> results(): flush output, poll() for input, collect every PGresult until the deadline
  -> check() each result (throw DatabaseError on error status)
  -> turn the LAST result into Rows of optional<string>
```

Bağlantı bloklamayan (non-blocking) moddadır ve her bekleme, bir son tarihi (deadline) olan bir `poll()` çağrısıdır. Zaman aşımı bu şekilde çalışır. PostgreSQL'de aynı sınır biraz daha erkendir (`statement_timeout`, bağlantı kurulurken ayarlanır); yalnızca yavaş olan bir ifade orada biter ve bağlantı devam eder. Son tarih yine de geçerse PostgreSQL hiç cevap vermiyordur: bağlantı `broken_` olarak işaretlenir ve tüm süreç kısa bir "away" (uzakta) durumuna girer (aşağıya bakın).

## Dosyalar

### `include/ansekai/db/database.hpp` — veritabanının genel API'si

Hata sınıfını, değer tiplerini, `Database`'i, `Transaction`'ı ve serbest fonksiyonları bildirir. libpq başlıkları bu dosyanın dışında kalsın diye `pg_conn` ve `pg_result` için ileri bildirim (forward declaration) yapar (include politikası: başlıklar yalnızca ihtiyaç duyduklarını include eder). Tüm isimler `ansekai::db` namespace'indedir.

#### `class DatabaseError : public std::runtime_error`
Başarısız bir sorgu. `what()` PostgreSQL mesajıdır. SQLSTATE'i de saklar. Bu modüldeki her fonksiyon, herhangi bir hatada bunu fırlatır. Kodun her yerindeki çağıranlar bunu yakalar; önemli olanlar `unique_violation()` (birçok yerde: `games/games.cpp`, `auth/accounts.cpp`, `auth/routes.cpp`, `loops/loops.cpp`, `players/players.cpp`, `rooms/routes.cpp`, `plugins/routes.cpp`, `site/docs.cpp`, `site/pre_registrations.cpp`) ve `unavailable()` (`http/router.cpp` ve bazı yazma işlemlerini yeniden deneyen `main.cpp`) kontrolünü yapar.

- Yapıcı `DatabaseError(const std::string &message, std::string state)`: mesajı temel sınıfta, state'i `state_` içinde saklar.
- `state()`: SQLSTATE string'ini döndürür. Boş olabilir (libpq bir SQLSTATE alanı vermediğinde).
- `unique_violation()`: state tam olarak `23505` ise (sabit `kUniqueViolation`) true döner. "Bu isim zaten var" durumunu 500 yerine normal bir yanıta çevirmek için kullanılır.
- `unavailable()`: state `08` ile başlıyorsa true döner (PostgreSQL sınıfı "connection exception", yani bağlantı istisnası). Böylece "veritabanı kapalı ya da cevap vermiyor" durumu, "ifadeniz yanlış" durumundan ayrılır. Router, veritabanı uzaktayken farklı yanıt vermek için bunu kullanır.
- `too_slow()`: state `57014` (`query_canceled`) ya da `55P03` (`lock_not_available`) ise true döner: ifade, transaction'ının `Limits` değerlerini ya da herhangi bir ifadenin süresini aşmıştır. Bağlantı sağlam kalır, transaction yalnızca geri alınabilir.
- `deadlock()`: state `40P01` ise true döner: iki transaction birbirini beklediği için PostgreSQL bunu bitirmiştir. Aynı iş yeniden çalışınca geçer.
- `out_of_time()`: yalnızca `57014` için true döner: ifadenin kendisi çok uzun sürdü ve yolunda kimse yoktu, aynısı hiç hızlanmayabilir.
- `passes()`: aynı iş biraz sonra geçebilecekse true döner: yukarıdaki üçü, `40001` ve `53` (yer yok), `57P` (PostgreSQL duruyor ya da başlıyor) ve `58` (dosyaları) sınıfları. Router bunun için 503 verir, bir odanın yolculuğu yeniden gelir. Geri kalan her şey kalıcı olarak yanlıştır.

#### `using Value = std::optional<std::string>`
Tek bir hücre. `std::nullopt` SQL NULL demektir. Her şey metindir: sayılar string olarak gelir ve dönüştürmeyi siz yaparsınız. Parametre olarak `nullopt` NULL şeklinde gönderilir.

#### `using Row = std::vector<Value>`, `class Rows : std::vector<Row>`
Bir satır (row), sütun sırasına göre hücrelerin vektörüdür. Rows ise satırların vektörüdür. Örnek: `rows[0][1]`, ilk satırın ikinci sütunudur. Hiç satır olmaması normal bir cevapsa önce `rows.empty()` kontrol edin. Satırı olmayan bir `Rows`'un `front()`'u `02000` durumlu bir `DatabaseError` fırlatır: bir hesap ya da oyun iki ifade arasında silinebilir ve düz bir vektör olmayan bir belleği okurdu.

#### `class Database`
Tek bir canlı bağlantı. Beklerken bloklar, bu yüzden hiçbir zaman bir ağ thread'inde kullanılmamalıdır. Kopyalanamaz. Thread-safe değildir: bir thread bir `Database` kullanır (bağlantıların thread başına olmasının nedeni budur).

- `explicit Database(const std::string &url)`: bağlanır. Başarısızlıkta `DatabaseError` fırlatır.
- `~Database()`: bağlantıyı kapatır.
- `Rows query(sql, values = {}, timeout = {})`: `$1`, `$2`, ... parametreleriyle tek bir ifade çalıştırır. Değerler SQL'den ayrı taşınır, bu yüzden SQL'i değiştiremezler (SQL injection yok). `timeout` sıfır ise "`configure()` ile verilen varsayılanı kullan" demektir. Son sonucun satırlarını döndürür.
- `void execute(sql, timeout = {})`: bir ya da birçok ifadeyi, parametresiz çalıştırır, hiçbir şey döndürmez.
- `bool alive()`: bağlantı hâlâ sağlam mı.
- `int transaction_depth = 0`: bu bağlantıdaki açık `Transaction` sayısının herkese açık sayacı. Başka kod okur: `data/leases.cpp`, bir transaction içinde olup olmadığına karar vermek için `transaction_depth > 0` kontrolü yapar (o durumda işleri farklı geri alır).
- `void connect_again()`: bağlantı koptuktan sonra yeniden bağlanır. Nesne aynı nesne kalır; ona referans tutan herkes yeni bağlantıyla devam eder.
- private `connect()`, `transaction_failed()` ve `results(timeout)`, `url_`, `connection_` (`pg_conn *`), `broken_` (bağlantının ölü olduğu anlaşılınca ayarlanır). `Transaction` arkadaş (friend) sınıftır, bunları okur ve ayarlar.

#### `struct Limits`
Bir transaction'ın ifadelerinin ne kadar sürebileceği (`statement`) ve başkasının tuttuğu bir satırı ne kadar bekleyebileceği (`lock`), milisaniye olarak. PostgreSQL daha uzun süren ifadeyi ve onunla transaction'ı bitirir, bağlantı sağlam kalır. Sıfır, bağlantının limitini, yani herhangi bir ifadenin süresini olduğu gibi bırakır.

#### `class Transaction`
RAII koruyucusu (temizliği yıkıcısında (destructor) nesnenin kendisi yapar). Kopyalanamaz. Üyeleri: `Database &`, `depth_` (oluşturulduğu andaki derinlik) ve `finished_`. `src/` içinde birçok yerde kullanılır (yaklaşık 57 satırda `Transaction ` geçer).

- `explicit Transaction(Database &, Limits limits = {})`: ifadelerinin limitleriyle başlatır. İç içe olanın limitleri dıştakininkilerdir.
- `~Transaction()`: `commit()` çalışmadıysa geri alır.
- `commit()`: yapılan işi kalıcı kılar.

#### `std::string id(std::string_view text)`
Bir kimlik sütunuyla karşılaştırmak için kimlik metni, veritabanının yazdığı gibi küçük harflerle; böylece sonuçla devam eden kod aynı kimliği bir map'te ya da lease'te bulur. Kimlik olmayan bir metin, hiçbir satırda olmayan boş kimliğe (hepsi sıfır) dönüşür: hiçbir şey bulmaz, oysa metnin kendisi ifadeyi hatayla durdururdu. `id::text` ile değil sütunun kendisiyle karşılaştırmak, satırı kimlik indeksinin bulmasını sağlar.

#### `again_on_deadlock(work)`
Kendi başına bir transaction olan bir işi çalıştırır; `deadlock()` onun başka biriyle ters sırada karşılaştığını söylerse en çok iki kez daha.

#### `void line_up(Database &database, const std::string &name)`
Açık transaction bitene kadar bir ad altında sıraya girer. Sayıp sonra ekleyen iş bunu tek başına yapar, böylece aynı anda gelen iki istek son yeri birlikte alamaz.

#### `void configure(std::string url, std::chrono::milliseconds timeout)`
Genel URL'yi ve varsayılan sorgu zaman aşımını ayarlar. Başlangıçta, herhangi bir `thread_connection()` çağrısından önce bir kez çağrılır.

#### `Database &thread_connection()`
Bu thread'in bağlantısını döndürür; öldüyse yeniden bağlanır. Bir transaction içindeyse bunun yerine fırlatır.

#### `void wait_for_database(std::chrono::seconds at_most)`
Sunucu başlangıcında PostgreSQL bağlantı kabul edene kadar bekler.

### `src/db/database.cpp` — gerçekleştirim

libpq'nun asenkron, bloklamayan çağrılarını ve `poll()` kullanır; böylece her beklemenin bir son tarihi olur. Ayrıca her sorguyu grafikler için `ansekai::metrics::query` fonksiyonuna bildirir.

En üstte takma adlar (`Database`, `DatabaseError`, `Transaction`, `Rows`, `Value`) tanımlar; böylece üye tanımları kısa yazılabilir.

#### Sabitler
- `kUniqueViolation = "23505"`: benzersizlik ihlalinin SQLSTATE'i.
- `kStatementTimeout = "57014"`, `kLockTimeout = "55P03"`: `query_canceled` ve `lock_not_available` için SQLSTATE; bir ifade transaction'ının limitlerini ya da herhangi bir ifadenin süresini aşınca PostgreSQL bunları söyler.
- `kDeadlock = "40P01"`: `deadlock_detected` için SQLSTATE.
- `kLeastMargin = 200 ms`, `kMostMargin = 3 sn`: PostgreSQL bir ifadeyi, sunucu bağlantıdan vazgeçmeden bu kadar önce bitirir; ikisinin arasında zaman aşımının onda biri.
- `kUnavailable = "08006"`: SQLSTATE `connection_failure`. Modül, bağlantı koptuğunda, zaman aşımına uğradığında ya da "away" olduğunda kendi ürettiği her hata için bunu kullanır.
- `kAwayFor = 1 second`: bir başarısızlıktan sonra tüm thread'lerin ne kadar süre hızlıca hata vereceği (bkz. `went_away`).

#### Anonim namespace içindeki global değişkenler
- `g_url`: `configure()` ile ayarlanan bağlantı string'i. Düz string, kilit yok: başlangıçta bir kez yazılır.
- `g_timeout`: varsayılan sorgu zaman aşımı, 30000 ms ile başlar, `configure()` tarafından değiştirilir.
- `g_away_until`: `std::atomic<int64_t>`, veritabanının uzakta sayılacağı süreye kadar olan steady-clock nanosaniyesi. Tüm thread'ler tarafından paylaşılır.
- `t_connection`: `thread_local std::unique_ptr<Database>`, bu thread'in bağlantısı.

#### `now_nanos()`
Private yardımcı. Şu anki steady-clock zamanını nanosaniye olarak verir. "Away" bayrağı için kullanılır.

#### `went_away()`
Private yardımcı. `g_away_until` değerini şimdi + `kAwayFor` olarak ayarlar. Bağlantı kurma başarısız olduğunda, gönderme başarısız olduğunda ya da bir bekleme zaman aşımına uğradığında veya koptuğunda çağrılır. Neden: PostgreSQL takılırsa, bu olmadan her thread kendi tam zaman aşımını ayrı ayrı bekler. Bununla, diğer thread'ler bir saniye boyunca hemen hata alır.

#### `connection_broke()`
Bir ifadenin altındaki bağlantı koptu. PostgreSQL bağlantıları tek tek de bitirir, bu yüzden önce en çok 2 saniyede yeni bir tane açar: `went_away()` yalnızca bu başarısız olursa çağrılır. Orada olan ama dolu bir PostgreSQL de (`is_full`, state `53300`) giden bir veritabanı değildir, burada da bir thread bağlanırken de: ötekiler devam eder. Aynı anda kopan birçok bağlantı için tek bakış yeter, sonraki 200 ms (`kLookedFor`) ona güvenir. Bağlantıdaki ifade, onu gönderen için başarısız olur ve burada kimse onu yeniden göndermez, çalışmış olabilir.

#### `throw_if_away()`
Private yardımcı. Şu an `g_away_until` değerinden önceyse `DatabaseError("the database is unavailable", "08006")` fırlatır. `query()` ve `execute()` başında ve `thread_connection()` içinde yeni bağlantı kurulmadan önce çağrılır.

#### `check(PGresult *result, PGconn *connection)`
Private yardımcı. Durum `PGRES_TUPLES_OK` ya da `PGRES_COMMAND_OK` ise geçer. Başka her durumda `PQerrorMessage(connection)` mesajı ve sonuçtan alınan SQLSTATE ile (yoksa boş string) `DatabaseError` fırlatır. Not: mesaj sonuçtan değil, bağlantıdan gelir.

#### `DatabaseError::DatabaseError`, `state()`, `unique_violation()`, `unavailable()`, `too_slow()`, `deadlock()`, `passes()`
Başlık dosyası bölümünde anlatıldığı gibi. `unavailable()` `starts_with("08")` kullanır, `too_slow()` iki sabitle, `deadlock()` `kDeadlock` ile karşılaştırır. `Database::failure()`, en dıştaki transaction başladığından beri en son düşen ifadeyi verir: `query` ve `execute` onu fırlatmadan önce saklar, hatayı bir metne çeviren bir kodu çalıştıran için.

#### `Database::Database(const std::string &url)`
URL'yi saklar ve private `connect()`'i çağırır; o, `PQconnectdbParams` ile bağlanır. İki anahtar geçirir: `connect_timeout` (saniye, `g_timeout` değerinden hesaplanır, en az 2) ve `dbname` (URL; libpq bunu bağlantı string'i olarak kabul eder). Son argüman olan `1`, "`dbname` değerini bağlantı string'i olarak genişlet" anlamına gelir ve `connect_timeout` önce listelendiği için URL içindeki `connect_timeout` kazanır. Bağlandıktan sonra bağlantıyı `PQsetnonblocking` ile bloklamayan moda geçirir ve `statement_timeout` değerini `g_timeout` eksi pay olarak ayarlar. Herhangi bir başarısızlıkta mesajı kopyalar, bağlantıyı kapatır (`PQfinish`), `broken_` diye işaretler, `went_away()` çağırır ve `DatabaseError(message, "08006")` fırlatır. Not: bağlanma işlemi (`PQconnectdbParams`) bloklayan bir çağrıdır; zaman aşımı libpq'nun `connect_timeout` değeridir.

#### `Database::~Database()`
`PQfinish`. Bağlantıyı serbest bırakır.

#### `void Database::connect_again()`
Eski bağlantıyı kapatır, `transaction_depth` 0 ile baştan başlar ve bağlanır. `thread_connection()` çağırır, asla bir transaction içinde değil.

#### `bool Database::transaction_failed() const` (özel)
Açık transaction'ın bir ifadesi başarısız olduysa true (libpq'nun `PQTRANS_INERROR` durumu). PostgreSQL bundan sonra diğer her ifadeyi reddeder ve bir `COMMIT`'e geri alarak cevap verir.

#### `bool Database::alive()`
`thread_connection()` tarafından, bağlantıyı vermeden önce çağrılır. `broken_` ayarlıysa ya da libpq durumun OK olmadığını söylüyorsa false döndürür. Aksi hâlde okunabilir veri için sıfır süreli bir `poll()` yapar. Boşta bir bağlantıda okunacak bir şey olmamalıdır; varsa `PQconsumeInput` onu okur ve başka bir şey kalmayana kadar yeniden bakılır: duran bir PostgreSQL önce bunu söyler, sonra kapatır; sonu ancak okumaya devam etmek bulur. Bu başarısız olursa `broken_` ayarlanır ve false döner. Neden: sunucu tarafından boşta kapatılmış bir bağlantı, gerçek bir ifade onun üzerinde başarısız olmadan ve veritabanını her thread için uzakta göstermeden önce burada bulunur.

#### `std::vector<PGresult *> Database::results(std::chrono::milliseconds timeout)`
Private. Zaman aşımının kalbi. `query()` ve `execute()` bir ifade gönderdikten sonra çağırır. Tüm `PGresult` nesnelerini döndürür; sahipliği çağıran alır ve `PQclear` ile temizlemesi gerekir.

Adımlar:
1. Son tarih = şimdi + `timeout` (argüman sıfır ya da daha azsa `g_timeout`).
2. Küçük bir yerel struct olan `Owner`, bir şey istisna fırlatırsa o ana kadar toplanan sonuçları serbest bırakır (istisna güvenliği). Başarıda vektör `done` ile takas edilip döndürülür, böylece `Owner` hiçbir şey serbest bırakmaz.
3. Lambda `lost(why)`: `broken_` ayarlar, bunun ötekileri ilgilendirip ilgilendirmediğini söyler (orada olup hiçbir şey söylemeyen bir bağlantı, takılmış bir veritabanıdır: `went_away()`; kopan bir bağlantı tek olabilir: `connection_broke()`), PostgreSQL transaction'ı bitirip satırlarını hemen bıraksın diye soketi kapatır, bir `DatabaseError` döndürür (bağlantı OK değilse mesaj libpq'nun mesajıdır, değilse `why`; state `08006`).
4. Lambda `wait(events)`: kalan zamanı hesaplar; kalmadıysa ya da `poll()` 0 döndürürse `lost("the database didn't answer in time")` fırlatır.
5. Boşaltma (flush) döngüsü: `PQflush`, veri hâlâ gönderilmemişse 1 döndürür. Okuma ya da yazma için bekler ve her seferinde `PQconsumeInput` çağırır. Flush'tan `-1` gelirse "the connection to the database broke" fırlatır.
6. Okuma döngüsü: `PQconsumeInput`, ardından `PQisBusy` olmadığı sürece `PQgetResult` alınır. Null sonuç "başka sonuç yok" demektir: bağlantı OK değilse fırlatır, değilse her şeyi döndürür. Hâlâ meşgulse `wait(POLLIN)` yapılıp tekrarlanır.

Sınır durumları: buradan herhangi bir fırlatmadan sonra bağlantı `broken_` olur ve yeniden kullanılamaz. Thread'in bir sonraki `thread_connection()` çağrısı `alive()` değerinin false olduğunu görür ve yeniden bağlanır. Burada zaman aşımına uğrayan bir sorguyu PostgreSQL hâlâ işliyor olabilir; kapanan bağlantıyı ifade bitince fark eder, iptal gönderilmez. Yalnızca yavaş olan bir ifade ondan önce `statement_timeout` ile biter.

#### `Rows Database::query(sql, values, timeout)`
Parametreli tek bir ifade çalıştırır.

1. Yerel bir struct olan `Timed` başlangıç zamanını kaydeder. Yıkıcısı `ansekai::metrics::query(microseconds, failed)` çağırır. `failed` değerini, `std::uncaught_exceptions()` sayısını başlangıçtaki sayıyla karşılaştırarak belirler; böylece istisna fırlatan bir sorgu başarısız sayılır.
2. `broken_` ise "the connection to the database broke" (08006) fırlatır. Sonra `throw_if_away()`.
3. Değerlerden `const char *` dizisini oluşturur (NULL için `nullptr`).
4. Metin parametreleri ve metin sonuçlarla `PQsendQueryParams`. 0 döndürürse bağlantıyı broken işaretler, `connection_broke()` çağırır ve fırlatır.
5. `results(timeout)`, sonuçları `PQclear` ile `unique_ptr` içine sarar; böylece `check()` fırlatsa bile serbest bırakılırlar.
6. Her sonuçta `check()`. Sonuç yoksa boş rows döndürür.
7. Son sonucu okur: her tuple ve sütun için NULL ise `nullopt`, değilse metin değeri.

Not: `PQsendQueryParams` yalnızca tek ifadeye izin verir, yani çağrı başına bir SQL komutu. Örnek: `db.query("SELECT name FROM games WHERE id = $1", {id})` ile `rows[0][0]` opsiyonel bir string olur.

#### `void Database::execute(sql, timeout)`
`query` ile aynı ön kontrolleri yapar, ancak `PQsendQuery` (basit protokol) kullanır; bu, bir string içinde birçok ifadeye izin verir ama parametre kabul etmez. Her sonucu kontrol eder, hiçbir şey döndürmez. Metriklere sayılmaz (`Timed` yok). `BEGIN`, `COMMIT`, savepoint'ler ve migration dosyaları için kullanılır.

#### `void ansekai::db::configure(std::string url, std::chrono::milliseconds timeout)`
URL'yi `g_url` içine taşır, `g_timeout` değerini ayarlar. Kilit yok: diğer thread'ler başlamadan önce çağrılmalıdır. `src/main.cpp` içinde `config.database_url` ve `config.database_timeout_seconds` ile bir kez çağrılır.

#### `Transaction::Transaction(Database &database, Limits limits)`
Mevcut derinliği hatırlar. Derinlik 0 ise `BEGIN` çalıştırır, limit varsa tek seferde `BEGIN; SET LOCAL statement_timeout = ...; SET LOCAL lock_timeout = ...`, yalnızca verilenlerle (sıfır, PostgreSQL'de limiti kapatırdı): `SET LOCAL` transaction ile biter, bu bağlantıdaki bir sonrakinde hiçbiri kalmaz. Daha derinse `SAVEPOINT ansekai_<depth>`. Sonra `transaction_depth` değerini artırır. `execute` fırlatırsa sayaç artırılmaz (artırma sonradan gelir).

#### `Transaction::~Transaction()`
`commit()` zaten çalıştıysa hiçbir şey yapmaz. Aksi hâlde `transaction_depth` değerini azaltır ve `ROLLBACK` (derinlik 0) ya da `ROLLBACK TO SAVEPOINT ansekai_<depth>` çalıştırır. Geri alma sırasındaki `DatabaseError` yutulur ve bağlantı `broken_` diye işaretlenir: kaybolan bir bağlantı işi zaten kendiliğinden geri alır; hâlâ duran ama veritabanı bir an uzakta olduğu için haberi olmayan birinde ise transaction açık kalmıştır. Onun üzerindeki bir sonraki transaction bu işi de kendisiyle birlikte saklardı. `ROLLBACK TO SAVEPOINT` savepoint'i PostgreSQL'de canlı bırakır, ancak aynı isim yalnızca aynı derinlikteki yeni bir transaction tarafından yeniden kullanılır, bu sorun değildir.

#### `void Transaction::commit()`
Transaction'ın bir ifadesi daha önce başarısız olduysa, kod o hatayla ne yapmış olursa olsun `25P02` durumlu bir `DatabaseError` fırlatır: PostgreSQL `COMMIT`'e hatasız cevap verir ve hiçbir şey saklamazdı. Aksi hâlde `COMMIT` (derinlik 0) ya da `RELEASE SAVEPOINT ansekai_<depth>` çalıştırır, derinliği azaltır, `finished_` değerini ayarlar. Fırlatırsa `finished_` false kalır; bu yüzden yıkıcı geri almayı dener ve derinliği azaltır.

#### `std::string ansekai::db::id(std::string_view text)`
8, 13, 18 ve 23. yerlerinde tire, kalan her yerinde hex rakamı olan 36 karakterlik bir metin olduğu gibi, geri kalan her şey `00000000-0000-0000-0000-000000000000` olarak döner. Kimliğin dışarıdan ya da koddan geldiği yerde kullanılır: `auth`, `billing`, `data/leases.cpp`, `mcp`, `metrics`, `plugins/vm.cpp`, `rooms/network.cpp` ve `site/users.cpp`. Veritabanından gelen kimlikler onsuz karşılaştırılır.

#### `void ansekai::db::line_up(Database &database, const std::string &name)`
`SELECT pg_advisory_xact_lock(hashtextextended($1, 0))`: adın hash'i üzerinde bir kilit; bağlantının en dıştaki transaction'ı bitene kadar (ya da alındığı savepoint'e geri dönülene kadar) tutulur. Açık bir `Transaction` ister ve yavaş iş ondan önce gelir, çünkü aynı ad altındaki herkes bekler; sorgu zaman aşımından uzun bekleyen, her yavaş sorgu gibi hata alır. Bu yüzden kısa panel istekleri içindir, bir plugin'in kendi transaction'ı içinde çağırdığı kod için değil (odaları `take_place` sayar). Kullanılan adlar: oyun kimliğiyle birlikte `deploy_keys:`, `plugins:`, `loops:`, `templates:` ve `folders:`. Çağıranlar: `auth/deploy_keys.cpp`, `plugins/routes.cpp`, `loops/loops.cpp`, `rooms/routes.cpp`, `storage/storage.cpp`.

#### `void ansekai::db::wait_for_database(std::chrono::seconds at_most)`
Başlangıçta `main.cpp` içinde çağrılır. `thread_connection()` çağırarak döner. `DatabaseError` olursa: son tarih geçtiyse yeniden fırlatır; geçmediyse en fazla 10 saniyede bir stderr'e "waiting for the database: ..." yazar ve `kAwayFor` (1 sn) kadar uyur; bu, tam olarak "away" bayrağının bittiği andır. Yan etki: çağıran thread (ana thread), `t_connection` içinde saklanan canlı bir bağlantıyla sonlanır.

#### `Database &ansekai::db::thread_connection()`
Bu thread'in bağlantısı yoksa `throw_if_away()` çağırır, sonra `Database(g_url)` oluşturur. `alive()` olmayan bir bağlantısı varsa: bir transaction içinde `DatabaseError` (`08006`) fırlatır, çünkü bağlantı kopmadan önce yapılanlar gitmiştir ve ondan sonraki hiçbir şey saklanmamalıdır; dışında ise `throw_if_away()` ve `connect_again()` çağırır. Referansı döndürür. Referans thread yaşadıkça geçerlidir, nesne asla değiştirilmez. `src/` içinde yaklaşık 41 dosya bunu kullanır.

### `include/ansekai/db/migrations.hpp` — migration giriş noktası

`database.hpp`, `<chrono>` ve `<string>` dosyalarını include eder. İki fonksiyon bildirir.

#### `void run_migrations(Database &database, const std::string &folder, std::chrono::seconds wait_at_most)`
"Klasördeki henüz çalışmamış `.sql` dosyalarını, isimlerinin sırasına göre çalıştır; kalmadıysa hiçbir şeye dokunmaz ve hiçbir şeyi beklemez."

#### `bool migrate(const std::string &folder, std::chrono::seconds wait_at_most)`
Aynısı, `ansekai --migrate` için ayrı bir adım olarak: bir sürüm, çalışan sunucunun yerini almadan önce veritabanını kendi build'ine getirir. Klasördeki her dosya çalıştıysa true.

### `src/db/migrations.cpp` — migration çalıştırıcısı

Migration, veritabanı yapısını değiştiren bir `.sql` dosyasıdır (tablo oluşturmak, sütun eklemek). Repodaki klasör `Ansekai/backend/migrations` olup dosyalar `001_accounts.sql`, `002_games.sql` gibidir. Main başlangıçta `ANSEKAI_SOURCE_DIR "/migrations"` geçirir, `--migrate` kendi klasörünü.

#### `kCreateTable`
SQL: `CREATE TABLE IF NOT EXISTS schema_migrations (name TEXT PRIMARY KEY, applied_at TIMESTAMPTZ NOT NULL DEFAULT now())`. Bu tablo, çalışmış dosya adlarını kaydeder.

#### `kLock`, `kUnlock`
`SELECT pg_try_advisory_lock(7262341)` ve `pg_advisory_unlock(7262341)`. PostgreSQL advisory lock, sizin seçtiğiniz bir sayı üzerindeki, bağlantı başına tutulan bir kilittir. İki sunucunun aynı dosyaları aynı anda çalıştırmasını engeller. İkincisi 2 saniyede bir yeniden sorar, sonra dosyaların zaten kayıtlı olduğunu görüp atlar.

#### `kStayWithUs`, `kBegin`
`kStayWithUs`, `client_connection_check_interval` değerini 5 sn yapar: PostgreSQL uzun bir ifade sırasında sunucusunun durdurulduğunu fark eder ve tek başına devam etmek yerine tuttuğu her şeyi bırakır. `kBegin`, bir dosyanın transaction'ını `statement_timeout` olmadan ve `lock_timeout = '3s'` ile başlatır: bir tabloyu bekleyen ifade, kendisinden sonra gelen herkesi de bekletir; bu yüzden 3 saniye sonra vazgeçer, onlara yol verir ve yeniden dener.

#### `kMigrationTimeout`, `kTryAgain`, `kTellEvery`
24 saat: bir migration büyük bir tabloyu yeniden yazabilir, bu yüzden bir isteğin zaman aşımını kullanmaz. İki deneme arasında 2 saniye. Her 30 saniyede bir satır, neyin beklendiğini söyler.

#### `class Patience`
Bir çalıştırmanın bütün beklemeleri için tek bir son an. `wait(why)`, `kTryAgain` kadar uyur ve arada bir `why` metnini yazar, süre dolduysa false döner. `left()` kalan süredir.

#### `waiting_files(database, folder)`, `text_of(path)`, `follow_with_the_log(database, name)`, `run_file(database, name, sql, log_aside)`
`waiting_files`: klasördeki, `schema_migrations` içinde olmayan `.sql` dosyaları, ada göre sıralı (bu tablosu olmayan bir veritabanında hepsi çalışacaktır); yalnızca okur. `text_of`: bir dosyanın metni; okunamayan ya da boş olan hata fırlatır, yoksa yapılmış sayılırdı. `follow_with_the_log`: sütunları değişen tablolar için [değişiklik kaydının](../backend-office/README.md) trigger'larını bir savepoint içinde yeniden kurar, hata yalnızca yazdırılır. `run_file`: `kBegin`, `log_aside` ile sütun adı söyleyen trigger'lar yoldan çekilir, dosya, `follow_with_the_log`, `schema_migrations` içindeki satırı, `COMMIT`; herhangi bir istisnada `ROLLBACK`; onun kendi hatası yok sayılır, böylece söylenen hata ilk hatadır.

#### `void ansekai::db::run_migrations(...)`
1. `waiting_files`: hiç yoksa döner. Kilit alınmaz; böylece çalıştıracak bir şeyi olmayan sunucu, bir başkası daha yeni bir sürümün dosyalarını çalıştırırken de açılır.
2. `kStayWithUs` ayarlanır (PostgreSQL'in bunu yapamadığı bir sistemde onsuz devam eder), kilit alınır; sabır sürdükçe bekler.
3. `schema_migrations` yoksa oluşturulur ve liste yeniden okunur: diğer sunucu onları çalıştırmış olabilir.
4. Her dosya `run_file` ile çalıştırılır. PostgreSQL'in `kDependents` ya da `kNotSupported` ile reddettiği dosya `log_aside` ile bir kez daha çalışır: kaydın bir trigger'ı, onun sildiği bir sütunun adını söylüyor olabilir. Başkasının tuttuğu bir tablo (`too_slow`) ya da bir deadlock beklenir ve yeniden denenir; süre dolduğunda ya da başka bir hatada dosyanın adını yazar ve fırlatır. Ardından `migration applied: <name>` yazdırır.
5. Kilit bırakılır.

Bir dosya ya bütün olarak çalışır ya da hiç çalışmaz (PostgreSQL DDL'i transaction'lıdır). Kendi `COMMIT` ya da `BEGIN` komutunu içeren bir migration dosyası bunu bozar. Çağıranlar: `src/main.cpp` (24 saat; migration'ları olmayan bir başlangıç, başlangıç değildir) ve `migrate`.

#### `bool ansekai::db::migrate(...)`
`run_migrations` fonksiyonunu bu thread'in bağlantısında çağırır. PostgreSQL ortada giderse (`unavailable`) yeniden bağlanır ve süre dolana kadar devam eder; bir dosyanın yaptığı, bağlantısıyla birlikte geri alınmıştır. Başka her hata yazdırılır ve false döner.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kUniqueViolation` | `"23505"` | `unique_violation()` tarafından kontrol edilen SQLSTATE |
| `kUnavailable` | `"08006"` | Bu modülün kendi bağlantı hataları için kullandığı SQLSTATE |
| `kStatementTimeout` / `kLockTimeout` | `"57014"` / `"55P03"` | `too_slow()` tarafından kontrol edilen SQLSTATE'ler |
| `kDeadlock` | `"40P01"` | `deadlock()` tarafından kontrol edilen SQLSTATE |
| `kLeastMargin` / `kMostMargin` | 200 ms / 3 sn | PostgreSQL'in bir ifadeyi `g_timeout`'tan ne kadar önce bitirdiği, arada onda biri |
| `kAwayFor` | 1 sn | bir başarısızlıktan sonra tüm thread'lerin ne kadar hızlıca hata vereceği; ayrıca `wait_for_database` içindeki yeniden deneme uykusu |
| `g_timeout` | varsayılan 30000 ms | varsayılan sorgu zaman aşımı; `config.database_timeout_seconds` değerinden `configure()` ile ayarlanır |
| connect timeout | `max(2, g_timeout saniye)` | libpq `connect_timeout` (URL içindeki değer kazanır) |
| `kCreateTable` | SQL | `schema_migrations` tablosunu oluşturur |
| advisory lock key | `7262341` | migration kilit numarası |
| `kMigrationTimeout` | 24 sa | kilit, migration dosyası ve onun COMMIT'i için zaman aşımı |
| savepoint name | `ansekai_<depth>` | iç içe transaction savepoint'leri |
| print interval | 10 sn | `wait_for_database` bekleme mesajını ne sıklıkla yazar |
| `config.database_url`, `database_timeout_seconds`, `database_wait_seconds` | config'den | `main.cpp` tarafından verilen ayarlar (bu modülün dışında tanımlı) |

## Dikkat edilmesi gerekenler

- `Database` hiçbir zaman bir Tsunagi ağ thread'inde kullanılmamalıdır. Bloklar.
- Thread başına bir bağlantı (`thread_local`). Bir `Database &` referansını thread'ler arasında asla paylaşmayın. Referansı uzun süre saklamayın: ölü bulunursa sıfırlanabilir.
- `configure()`, ilk `thread_connection()` çağrısından önce çalışmalıdır ve global değişkenlerde kilit yoktur.
- `query()` yalnızca tek ifade alır. Birçok ifade için parametre almayan `execute()` kullanın.
- Tüm değerler string'dir. `nullopt` olan bir `Value` NULL demektir; NULL üzerinde `*value` tanımsız davranıştır (undefined behavior), önce kontrol edin.
- Çok yavaş bir ifade `too_slow()` verir ve başka kimseye zarar vermez. Hiç cevap vermeyen bir veritabanı ya da kaybolan bağlantı, bağlantıyı broken işaretler ve tüm thread'ler için 1 saniyelik bir "away" tetikler: diğer thread'ler, kendi bağlantıları sağlam olsa bile `unavailable()` hataları alır. `unavailable()` durumunu "daha sonra tekrar dene" olarak ele alın.
- `Transaction` yıkıcısı geri alır; `commit()` unutulursa iş sessizce kaybolur. İç içe `Transaction`, yalnızca kendi kısmını savepoint ile geri alır; iç `commit()`, dış commit olana kadar hiçbir şeyi kalıcı yapmaz.
- `commit()` fırlatırsa yıkıcı yine de geri alır.
- `transaction_depth` bağlantı başınadır. Kopan bir bağlantı ancak en dıştaki `Transaction` bittikten sonra yeniden bağlanır ve 0'dan başlar.
- Bir transaction'ın ortasında `DatabaseError` yakalayan kod, hiçbir şey olmamış gibi devam edemez: ondan sonra `thread_connection()` ya da `commit()` fırlatır. Başarısız olabilecek bir şeyi denemek için etrafına kendi `Transaction`'ını koyun, savepoint'i yalnız o bölümü geri alır.
- Migration'lar yalnızca eklenir (append-only, proje kuralı): çalışmış olabilecek bir dosyayı asla düzenlemeyin; bir sonraki numarayı ekleyin. Çalıştırıcı yalnızca dosya adını kontrol eder, içeriği asla.
- Migration dosya adları metin olarak sıralanır: üç haneli sıfır dolgusunu koruyun.
- Başarısız bir migration başlangıcı durdurur; advisory lock bağlantısıyla birlikte gider.
- `execute()` metriklere sayılmaz, `query()` sayılır.

## Nasıl değiştirilir

- **Yeni bir tablo ya da sütun eklemek:** `Ansekai/backend/migrations/` içinde bir sonraki numarayla yeni bir dosya oluşturun (örneğin en yüksek `NNN_name.sql` dosyasından sonraki numara). Eski dosyaları değiştirmeyin. İçine `BEGIN`/`COMMIT` koymayın. Bir sonraki başlangıçta ya da bir sürüm devralmadan önce `run_migrations` ile çalışır: önceki sunucu değişen tablolarla hizmet vermeyi sürdürür ve geri de gelebilir, bu yüzden bir dosya yalnızca ekler. Kaldırılacak olan, daha sonraki bir sürümle gider.
- **Kodu atomik çalıştırmak:** `auto &db = ansekai::db::thread_connection(); ansekai::db::Transaction tx(db); db.query(...); db.query(...); tx.commit();`
- **İstekler aynı anda geldiğinde bir limiti tutmak:** bir `Transaction` açın, `line_up(db, "things:" + game)` çağırın, sayın, ekleyin, commit edin.
- **"İsim alınmış" durumunu ele almak:** `INSERT` ifadesini `try { ... } catch (const ansekai::db::DatabaseError &error) { if (!error.unique_violation()) throw; ... }` içine alın, `src/auth/accounts.cpp` içindeki gibi.
- **Varsayılan zaman aşımını ya da beklemeyi değiştirmek:** bunlar `src/main.cpp` içinde okunan config'den gelir (`database_timeout_seconds`, `database_wait_seconds`); çağrı başına zaman aşımı `query()` fonksiyonunun üçüncü, `execute()` fonksiyonunun ikinci argümanıdır.
- **Yeni bir hata kontrol yardımcısı eklemek:** `database.hpp` içindeki `DatabaseError` sınıfına bir metot ekleyin, `database.cpp` içinde `unavailable()` yanında tanımlayın ve `state_` değerini SQLSTATE ile karşılaştırın (liste: PostgreSQL belgeleri, "Error Codes").
