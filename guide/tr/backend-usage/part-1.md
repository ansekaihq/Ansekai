# backend-usage — bölüm 1: kullanım ölçümü, harcama limitleri, bulut kayıt limitleri ve CPU hesabı

## Bu bölüm ne anlatıyor

Ansekai bir oyun backend'idir. Geliştiriciler oyunlarını buraya koyar, oyuncular da bu oyunları oynar. Her oyun bazı kaynaklar kullanır: veritabanı okuma ve yazmaları, plugin çalıştırmaları (plugin, sunucuda çalışan bir Luau betiğidir), loop'lar (loop, bir zamanlayıcıyla tekrar tekrar çalışan bir betiktir, her adımına "tick" denir), odalar (canlı oyun oturumları), dosyalar, cache (önbellek) ve bizim adreslerimizden giden mailler (`isim@ansekai.games`, bkz. [backend-game-mail](../backend-game-mail/README.md)). `usage` modülü bunların hepsini sayar, dolara çevirir ve limitleri uygular.

Dört iş yapar.

1. **Ölçüm (Meter).** Bir `Meter`, her oyunun ne kullandığını bellekte sayar ve sayıları birkaç saniyede bir PostgreSQL'e yazar. Bellekte saymak ucuzdur. Her istekte veritabanına yazmak çok yavaş olurdu.
2. **Harcama kuralları ve limitler.** Ana sunucu ("main", faturalamayı ve postayı elinde tutan merkezi Ansekai sunucusudur; "node" ağdaki ek bir sunucudur; "home" bir oyunun yaşadığı sunucudur) her hesabın harcama kurallarını tüm sunuculara bildirir. Bu modül ayın kullanımını bu kurallarla karşılaştırır. Limitini aşan oyun "blocked" (engellenmiş) kümesine konur. Loop'ları ve odaları durdurulabilir.
3. **Sunucular arası bulut kayıt limitleri.** Her planın, hesabın saklayabileceği bir bayt miktarı vardır ("cloud saves", bulut kayıtları). Bir hesabın birkaç sunucuda oyunu olabilir, bu yüzden sunucular ne kadar sakladıklarını ScyllaDB (ağın paylaştığı, çoğaltılan bir veritabanı) üzerinden, onsuz bir ağda ise main üzerinden birbirine bildirir. Böylece bir sunucu ne kadar yer kaldığını bilir.
4. **CPU hesabı.** `cpu.hpp`/`cpu.cpp`, bir iş parçacığının (thread) bir oyun için kullandığı gerçek CPU süresini ölçer ve her oyuna bir "CPU yüzdesi" verir.

Ayrıca iki HTTP route'u vardır. `GET /api/costs`, Costs sayfasına bir hesabın her oyununun gün gün ve hizmet hizmet ne tuttuğunu verir. `GET /api/game/usage`, panele (geliştiricinin yönetim web arayüzü) bir oyunun kullanımı, faturası ve tahmini hakkında her şeyi verir.

## Baştan sona nasıl çalışır

```
request / loop tick / plugin run / room tick / file transfer / mail from an address of ours
        |  add_read / add_write / add_run / add_tick / add_files / add_mail / add_loop_memory
        v
   Meter (memory, per game)            cpu::Scope  --> windows (per game, 1 second)
        |  flush() every few seconds (main.cpp tick "usage")
        v
 PostgreSQL: realtime_usage, plugin_usage, loop_usage, storage_usage, mail_usage (per game, per month), usage_days (per game, per day)
        |
        |  share() thread, every 2 s:
        |     tell()        -> ScyllaDB signed_usage, kind "saves" (bytes per account per node), signed by this server
        |     learn()       -> reads the signed rows of all nodes into `elsewhere`
        |     tell_months() -> ScyllaDB signed_usage, kind "2026-12" (every 30 s)
        |     (account_usage, monthly_usage, monthly_compute: the same unsigned, for members from before format 3)
        |     without ScyllaDB, every 5 s: the same rows with POST /api/network/usage to the main, which keeps them in usage_told
        |     check_limits() every spend_every seconds
        v
 month_spend() = local rows + meter.pending + signed rows of other nodes
        |
        +--> check_limits(): blocked set, stopped set, loops::stop_game, overage mail
        +--> over_limit(game): asked by player routes and plugin/loop routes
        +--> game_usage route: JSON for the panel
```

Saklanan veriyi büyüten yazmalar, "bu hâlâ plana sığıyor mu?" diye sormak için `fits_plan` fonksiyonunu çağırır (o da `saves_fit` ve `account_limit` fonksiyonlarını çağırır).

## Dosyalar

### `Ansekai/backend/include/ansekai/usage/cpu.hpp` — CPU süresi sayacının başlık dosyası

`ansekai::usage::cpu` namespace'ini bildirir: bir sınıf ve üç fonksiyon. Yalnızca `<string>` include eder.

#### `class Scope`
Bir RAII nesnesidir (oluşturulduğunda ve yok edildiğinde işini yapar). Yaşadığı sürece, mevcut iş parçacığının kullandığı CPU süresi bir oyun için sayılır. Kopyalama silinmiştir. Alanlar: `outer_` (bu scope iş parçacığındaki en dış scope ise true) ve `start_` (başlangıçtaki iş parçacığı CPU mikrosaniyesi).

- Yapıcı `explicit Scope(const std::string &game = {})`: oyun daha sonra `charge()` ile öğrenilecekse boş olabilir. `players/routes.cpp`, `storage/routes.cpp`, `plugins/routes.cpp`, `loops/loops.cpp`, `rooms/rooms.cpp`, `rooms/network.cpp` içinde kullanılır.
- Yıkıcı `~Scope()`: saymayı durdurur ve süreyi oyuna verir.
- Başka bir scope'un içindeki scope hiçbir şey saymaz, çünkü o süreyi zaten dıştaki sayıyor. Dıştakinin oyunu yoksa içteki yine de oyunu adlandırabilir.

Küçük örnek: bir request handler oyun vermeden `Scope cpu;` oluşturur. Oyunu token'dan okuduktan sonra `charge(game_id)` çağırır. Handler bittiğinde yıkıcı CPU süresini o oyuna ekler.

#### `long long thread_micros()`
Bu iş parçacığının başladığından beri kullandığı gerçek CPU süresi, mikrosaniye olarak. Plugin VM'i (`plugins/vm.cpp`) bir çalıştırmanın CPU süresini bitiş eksi başlangıç olarak ölçmek için kullanır.

#### `void charge(const std::string &game)`
Oyununu geç öğrenen işler için, bu iş parçacığında çalışan scope'un oyununu adlandırır. `players/players.cpp` içinde kullanılır.

#### `double percent(const std::string &game)`
Bir oyunun son tam saniyedeki CPU süresi, yüzde olarak. 100, tam bir çekirdek demektir. Birçok iş parçacığı birlikte 100'ü geçebilir. `game_usage` tarafından kullanılır (`cpuPercent`).

### `Ansekai/backend/include/ansekai/usage/spend.hpp` — harcama kuralları ve limitlerin başlık dosyası

`ansekai/db/database.hpp`, `<cstdint>`, `<map>`, `<set>`, `<string>` dosyalarını include eder.

#### `struct SpendRules`
Ana sunucunun bir hesabın harcaması hakkında tüm sunuculara söylediği şey. Alanlar:
- `enforced` (varsayılan false): ödemeler yokken ve sınırsız planda kapalıdır.
- `credit` (sent): ayın kimsenin ödemediği kullanımı: planın içerdiği, artı `free`. Plan, hesabın bu ay sahip olduğu en iyi plandır, bunu main bulur.
- `free` (sent): hesabın bu ay ödemeler kapalıyken kullandığı.
- `waiting` (sunucudan sente map): ödemeler çalışmadan önce saydığını henüz söylememiş sunucular. Aydan çıkarılırlar, yerlerine bu sentler konur.
- `account` (sent): hesabın krediden fazla ne kadar izin verdiği. 0, hiçbir şeyin ücretlendirilemeyeceği anlamına gelir.
- `games` (oyun id'sinden sente map): aynısı oyun bazında. Listede olmayan oyuna hiçbir şey için izin verilmez.
- `hard` (varsayılan -1): krediden fazla sent cinsinden, çalışan loop'ların ve odaların da durduğu eşik. Bunun altında limit yalnızca yeni şeyleri durdurur. -1, "account ile aynı" demektir (pratikte parser bunu en az `account` yapar).
- `runs` (varsayılan -1): ayın kaç plugin çalıştırmasının bir şey tutmadığı. Ay içinde biten daha iyi bir plan burada hâlâ sayılır, bu sunucu ise yalnızca şimdiki planı bilir. -1, daha eski bir main'in kuralları demektir; o zaman şimdiki planın çalıştırmaları sayılır.
- `multiplier` (varsayılan 1): ücretsiz olanların üstündeki bölgelerdeki kullanımın kaç kat sayılacağı. 1'in üstü yalnızca Solo planda olur.
- `extra_regions`: her bölgede oda açan oyun id'lerinin kümesi. Bunun parasını Solo öder.

#### `double region_multiplier(int regions)`
Burada bildirilir, `spend.cpp` içinde tanımlanır.

#### `SpendRules rules_of(db::Database &, const std::string &user_id)`
Bir hesabın kurallarını okur.

#### `struct Standing`
Bir hesabın bu ayki durumu, sent cinsinden: `used`, `credit`, `free` (kredinin ödemeler kapalıyken oluşan kısmı), `overage`, `reached`.

#### `Standing standing_of(db::Database &, const std::string &user_id)`
Burada bildirilir.

#### `bool over_limit(const std::string &game_id)`
Oyun, aşım (overage) limitlerinin izin verdiğinin üstünde mi? Evetse, maliyeti olan her şey ay bitene ya da bir limit yükselene kadar durur. Giriş (Sign in) ve Player Data devam eder, çünkü bunların parasını plan öder. Bizim adreslerimizden giden maillerden sadece kodlar devam eder.

#### `void check_limits(db::Database &)`
Bu sunucudaki oyunların kullanımını limitleriyle karşılaştırır ve blocked kümesini günceller. `share` iş parçacığı bunu çağırır.

### `Ansekai/backend/include/ansekai/usage/usage.hpp` — meter, fiyatlar, bulut kayıt limitleri ve route'un başlık dosyası

Veritabanını, HTTP router'ı ve standart başlıkları (`<chrono>`, `<mutex>`, `<stop_token>`, `<unordered_map>` ve diğerleri) include eder.

#### Fiyat sabitleri (inline constexpr double)
- `kDollarsPerMegabyteMinute = 0.00005`: bir loop'un belleği (ve bir plugin çalıştırmasının, çalıştığı süre boyunca). Bilerek yüksek fiyatlandırılmıştır, çünkü bir loop boştayken bile bellek tutar ve bu oyun sayısıyla birlikte toplanır.
- `kDollarsPerCpuSecond = 0.00002`: loop'lar ve plugin'ler gerçekten çalışan CPU süresi için öder. Veritabanını beklemek ücretsizdir.
- `kDollarsPerMillionTicks = 0.05`: bir loop'un her adımı; daha hızlı tick hızı daha pahalıdır.
- `kFileDownloadDollarsPerGb = 0.08`: dosyalar sunucudan çıkan veriye göre ücretlendirilir. Saklamak plana dahildir.
- `kReadDollarsPerGb = 0.10`, `kWriteDollarsPerGb = 0.20`: Realtime Database, Cache ve Content trafiği.
- `kDollarsPerMillionRuns = 0.20`: sadece planın içerdiğinin üstündeki çalıştırmalar.
- `kDollarsPerThousandMails = 0.20`: bizim adreslerimizden giden mailler. Geliştiricinin kendi mail sunucusundan giden bir mail hiçbir şey tutmaz. Oyunun ayarları da aynı sayıyı gösterir (`game_mail` içinde `post::overview`).

#### `struct Traffic`
Bir oyun için henüz veritabanında olmayan sayılar. Hepsi `int64_t`, varsayılan 0: `read`, `write`, `runs`, `errors`, `micros` (plugin kodunun içinde geçen süre), `cpu_micros` (plugin CPU'su), `run_byte_seconds` (zamana yayılmış plugin belleği), `ticks`, `tick_errors`, `tick_micros`, `tick_cpu_micros`, `loop_byte_seconds`, `file_downloads` (oyun istemcilerine giden bayt), `file_uploads`, `mails` (sadece bizim adreslerimizden gidenler).

`room_ticks`, `room_cpu_micros` ve `room_byte_seconds`, üç loop sayısının odalara ait kısmıdır. Fatura ikisini ayırmaz, Costs sayfası ayırır.

#### `class Meter`
Bellekte sayar. Tek bir değişiklik birçok dinleyiciye ulaşabilir, bu yüzden her biri bir veritabanı yazmasına mal olamaz. Üyeler: `mutex_` (`games_`'i korur), `flush_mutex_` (`mutex_`'ten önce alınır), `games_` (oyun id'sinden `Traffic`'e map). Metotlar aşağıda `usage.cpp` altında anlatılır.
- `add_read`, `add_write`, `add_run`, `add_tick`, `add_ticks`, `add_files`, `add_mail`, `add_loop_memory`, `pending`, `flush`, `hold_flush`.

#### `Meter &meter()`
Bu sürecin tek meter'ı.

#### `struct MonthSpend`
`total` (dolar: her sunucudaki her oyun, silinmiş olanlar da dahil) ve `games` (bu sunucudaki oyunların, planın içerdiği çalıştırmalar hariç, her birinin kullandığı miktarın map'i; aşımı bununla paylaştırmak için kullanılır).

#### `struct Use`, `struct Told`, `struct Measured`
`Use`, kullanılanın fiyattan önceki sayılarıdır (bayt, çalıştırma, CPU süresi, tick ve benzeri); `+`, `above` (sıfırın altına inmez), `most` ve `any` sayı sayı çalışır, `use_json` ve `use_from` onu sunucuların kullandığı adlarla yazar ve okur. `Told`, bir `Use` ve sunucusunun onu ne zaman söylediğidir. `Measured`, bunun hesap ve sunucuya göre halidir, bu sunucu kendi adıyla ve üyeliğinin başladığı anla durur; ScyllaDB cevap vermezken `whole` false olur. `dollars_of(use)`, bir `Use`'un plan olmadan tek başına ne tuttuğudur.

#### `measure(...)`, `told_until()`, `price_of(...)`
Burada bildirilir, billing kullanır.

#### `month_spend(...)`
Burada bildirilir. Ay `2026-11` gibi görünür.

#### `bool fits_plan(db::Database &, const std::string &game_id, int64_t old_bytes, int64_t new_bytes)`
Bir yazma plana sığıyor mu? Yazmadan sonra, onun transaction'ı içinde çalışır. Şeyleri küçülten bir yazma her zaman sığar.

#### `struct AccountBytes`
`storage` (Player Data, Realtime Database ve diskteki cache), `files` (Storage dosyaları). `total()` metodu `storage + files` döndürür. Bulut kayıtları hepsini birlikte tutar. Not: üyelerin varsayılan başlatıcısı yoktur, bu yüzden her zaman `{0, 0}` yazın.

#### `int64_t account_limit(db::Database &, const std::string &user_id, std::string_view plan)`
Bir hesabın bu sunucuda saklayabileceği bulut kayıtları: planı eksi diğer sunucularda sakladığı. ScyllaDB ya da main cevap vermeyi bıraktığında, kalanın yalnızca eşit bir parçası. Limit yumuşaktır: aynı anda birçok sunucuda yapılan yazmalar, birbirlerini görmeden önce yazdıkları kadar limiti aşabilir.

#### `bool saves_fit(db::Database &, const std::string &user_id, std::string_view plan, int64_t saves)`
Bir hesabın kayıtları sığıyor mu? Kayıtlar, PostgreSQL'in burada saydığı şeylerdir: Player Data, Realtime Database ve dosyalar. Kayıtlar cache'ten önce gelir; cache'in diskteki en eski anahtarları onlara yer açar.

#### `AccountBytes account_totals(db::Database &, const std::string &user_id)`
Bir hesabın burada ve diğer her sunucuda sakladığı.

#### `struct OverPlan`, `over_plan(db::Database &)`
Bütün sunucularda birlikte planının verdiğinden fazlasını saklayan hesaplar, en çok aşan önce, ilk yüzü için her sunucuda ne kadar durduğuyla. Adminin Network sayfası için (`billing/use_page.cpp`).

#### `void share(std::stop_token stop, std::chrono::seconds spend_every)`
Paylaşım iş parçacığının döngüsü. Durdurma istenene kadar mevcut iş parçacığında çalışır.

#### `int64_t last_shared()`
Bir paylaşım turunun en son ne zaman başarıyla bittiği, 1970'ten beri milisaniye olarak. Henüz hiçbiri bitmediyse 0.

#### `void add_routes(http::Router &)`
`/api/game/usage` route'unu ekler.

### `Ansekai/backend/src/usage/cpu.cpp` — CPU süresi sayacının gerçeklemesi

Tek bir thread-local `Running` kaydı (bu iş parçacığında bir scope aktif mi ve hangi oyun için) ve bir mutex ile korunan, oyun başına bir saniyelik `Window`'lardan oluşan tek bir global map tutar.

#### `constexpr kWindow` (1 saniye)
Pencere uzunluğu.

#### `struct Running` (anonim namespace)
`active` ve `game`. `running` değişkeni `thread_local`'dır, yani her iş parçacığının kendisine ait olanı vardır.

#### `struct Window`
`start` (bu saniyenin ne zaman başladığı), `micros` (bu saniyede şimdiye kadarki CPU mikrosaniyesi), `last` (bir önceki saniyenin mikrosaniyesi).

#### `void roll(Window &)`
`start`'tan beri tam bir saniye geçtiyse `micros`'u `last`'a taşır ve yeni bir pencere başlatır. İki saniyeden fazla geçtiyse `last` 0 olur (aradaki sessiz bir saniye, sessiz demektir). Çağıran `mutex`'i tutmalıdır.

#### `void add(const std::string &game, long long micros)`
`mutex`'i kilitler, oyunun penceresini bulur veya oluşturur, onu roll eder, mikrosaniyeyi ekler.

#### `thread_micros()`
`clock_gettime(CLOCK_THREAD_CPUTIME_ID, ...)` çağırır. Bu yalnızca iş parçacığının gerçekten çalıştığı süreyi sayar, veritabanını veya diski beklediği süreyi saymaz.

#### `Scope::Scope(const std::string &game)`
İş parçacığında hiçbir scope aktif değilse `outer_` true olur. Bu bir iç scope ise yalnızca `charge(game)` çağırır ve döner. Dış ise iş parçacığını aktif olarak işaretler, oyunu ve başlangıç zamanını saklar.

#### `Scope::~Scope()`
İç scope'lar hiçbir şey yapmaz. Dış olan, `thread_micros() - start_` değerini oyununa ekler (yalnızca bir oyun adı ayarlıysa, yani oyununu hiç öğrenmemiş bir scope'a hiçbir maliyeti olmaz) ve durumu temizler.

#### `charge(game)`
Oyunu yalnızca bir scope aktifse ve henüz oyunu yoksa ayarlar. Asla üzerine yazmaz.

#### `percent(game)`
Kilitler, pencereyi bulur (oyun bilinmiyorsa 0), roll eder ve kayan bir saniye hesaplar: önceki saniyenin hâlâ pencerenin içinde kalan kısmı artı bu saniyenin şimdiye kadarki kısmı. 10000'e böler, böylece saniyede 1.000.000 mikrosaniye 100 verir.

### `Ansekai/backend/src/usage/spend.cpp` — kural parser'ı, durum ve limit denetleyicisi

Anonim namespace durumu: `blocked_mutex` (shared mutex), `blocked` (limitini aşan oyunlar; her istemci isteğinde kontrol edilir), `stopped` (sert limiti aşan oyunlar; loop'ları ve odaları durduruldu).

#### `int64_t cents_of(double dollars)`
Dolar çarpı 100'ü tam sente yuvarlar.

#### `SpendRules parse_rules(const std::string &text)`
`users.spend_rules` içindeki JSON metnini ayrıştırır. Geçersiz veya nesne olmayan JSON varsayılan kuralları verir (uygulanmaz). `enforced`, `credit`, `free`, `waiting`, `account`, `hard` (en az `account` yapılır, yani eksik bir `hard` olan -1, `account` olur), `runs`, `multiplier` (en az 1), `extraRegions` (string dizisi), `games` (tam sayı sentlerden oluşan nesne; tam sayı olmayanlar atlanır) alanlarını okur. Bozuk JSON'da asla exception fırlatmaz.

#### `std::string this_month(Database &)`
PostgreSQL'e mevcut UTC ayını `YYYY-MM` olarak sorar.

#### `void tell_once(Database &, user_id, game_id, month)`
"Aşım limiti" postasını hesap, oyun ve ay başına bir kez gönderir. Bir node hiçbir şey yapmaz, yani yalnızca main posta gönderir. `ON CONFLICT DO NOTHING RETURNING` ile `overage_notices` tablosuna ekleme yapar; hiç satır dönmediyse posta zaten gönderilmiştir. Oyun adı aranır (hesap düzeyindeki bir bildirim için boş). `mail::send_to_user` ve `kOverageLimit` şablonuyla gönderir.

#### `void check_limits(Database &)`
Limit uygulamasının çekirdeği. Tek bir hesabın işi (3. adımdan 7.'ye) `compare` içindedir ve `unless_gone` üzerinden çağrılır: tam o anda silinen hesap atlanır, sıra diğerlerine gelir. Başka her hata turu bitirir. Adımlar:
1. Bu sunucunun adını ve ayı oku.
2. Silinmemiş bir oyunu olan, oyununun home'u boş veya bu sunucu olan ve `spend_rules` değerinde `enforced: true` bulunan sahipleri seç.
3. Her sahip için: kuralları ayrıştır ve ayın ne tuttuğunu `used_under`'a sor: `month_spend`'i kuralların ücretsiz çalıştırmaları ve çarpanıyla, `waiting` içindeki sunucular olmadan çağırır, toplamı sente çevirir ve o sunucuların yerine duran sentleri ekler. Sonra `overage = max(used - credit, 0)`. Aşım yoksa atla.
4. `account_reached = overage >= rules.account`; `account_stopped = overage >= rules.hard`.
5. `spend.games` içindeki oyun başına ağırlıkları topla. Sahibin bu sunucudaki her canlı oyunu için aşım ağırlığa göre paylaştırılır: `share = overage * (game dollars / weights)`. Hiçbir şey kullanmayan oyunun payı yoktur.
6. Hesap limite ulaştıysa veya payı kendi limitine eşit ya da fazlaysa (listede yoksa 0) oyun blocked olur. Hesap durdurulduysa veya pay, limiti artı `hard - account` değerine eşit ya da fazlaysa oyun stopped olur.
7. Hesap limite ulaştıysa, boş bir oyun id'siyle `tell_once` çağır.
8. Bir unique lock altında, `set_difference` ile yeni engellenen (`started`) ve yeni durdurulan (`ended`) kümeleri hesapla, sonra kümeleri değiştir.
9. Kilidin dışında: her `ended` oyun için `loops::stop_game(game_id, "the overage limit is reached")` çağır ve her `started` oyun için sahibine, yine `unless_gone` üzerinden, `tell_once` gönder.

Sınır durumlar: yalnızca blocked olan oyunların engeli, sonraki bir kontrol onları artık listelemediğinde kalkar (kümeler her seferinde sıfırdan yeniden kurulur). Durdurulan loop'lar otomatik olarak yeniden başlatılmaz; geliştirici başlatır. Veritabanı hatalarında exception fırlatır; çağıran yakalar.

#### `double region_multiplier(int regions)`
`min(2.0 + 0.1 * max(regions - 2, 0), 3.0)`. İki bölge 2 verir, sonraki her bölge onda bir ekler, en fazla üç. `billing/billing.cpp` içinde kullanılır.

#### `SpendRules rules_of(Database &, user_id)`
Kullanıcının `spend_rules` değerini okur. Satır yoksa varsayılan kuralları verir. Billing ve `rooms/rooms.cpp` (`extra_regions` kontrol eder) tarafından kullanılır.

#### `Standing standing_of(Database &, user_id)`
Kuralları okur, mevcut ay için `used_under`'a sorar, `used`, `credit` ve `free` alanlarını doldurur. `overage` ve `reached` yalnızca `enforced` iken doldurulur. `reached` için aşımın 0'ın üstünde ve en az `account` olması gerekir. Bilinmeyen kullanıcı boş bir standing verir. Billing tarafından kullanılır.

#### `bool over_limit(const std::string &game_id)`
Shared lock alır ve oyunun `blocked` içinde olup olmadığını döndürür. `players/routes.cpp` (`auth` ve `data` dışındaki her modül için), `plugins/routes.cpp`, `loops/loops.cpp`, bizim adreslerimizden giden mailler için de `game_mail` (`routes.cpp`, `order.cpp`, `sender.cpp`) tarafından çağrılır.

### `Ansekai/backend/src/usage/accounts.cpp` — sunucular arası bulut kayıt paylaşımı

Anonim namespace durumu: `mutex`, `elsewhere` (hesaptan `Elsewhere`'e map), `shared_at` (son başarılı turun atomic ms değeri).

#### Sabitler
`kSharePeriod` 2 s, `kMainPeriod` 5 s (ScyllaDB yoksa onun yerine), `kStaleAfter` 15 s, `kRewritePeriod` 60 s, `kMonthPeriod` 30 s, `kAccountsPerQuery` 100, `kMostBytes` 1e15 (`bytes_of` sayıları orada keser).

#### `struct Elsewhere`
`others` (hesabın diğer sunucularda sakladığı), `here` (getirildiği anda burada sakladığı), `servers` (satırı olan sunucu sayısı, bu dahil, varsayılan 1), `fetched` (zaman).

#### `AccountBytes local_bytes(Database &, user_id)`
`users.storage_bytes` ve `file_bytes` değerlerini okur; disk cache'i bulut kayıtlarının parçası olduğu için `cache::disk_bytes(user_id)` değerini storage'a ekler. Satır yoksa sıfır verir.

#### `tell(Database &, self, written, everything)`
Burada bir oyunu olan her hesap için (home boş veya bu sunucu) güncel baytları hesaplar. `everything` true değilse, baytları `written` içindekinden değişmeyen hesapları atlar. Aksi hâlde `shared::tell` ile imzalı `saves` satırını (`storage`, `files`) söyler ve aynısını, imzalı satırlardan önceki üyelerin okuduğu `account_usage (account, node, storage_bytes, file_bytes, updated_at)` tablosuna ekler; yalnızca ikisi de başarılı olduysa `written` içine kaydeder (böylece başarısız bir ekleme yeniden denenir). Bu hesapların hepsinin güncel baytlarını (`here`) döndürür. Her seferinde fark değil, tüm sayı yazılır. ScyllaDB yoksa ikinci tablo da yoktur ve `shared::tell` satırı bir sonraki tur için tutar.

#### `has_others(Database &, self)`
Ağda başka bir sunucu var mı. Yalnız bir sunucu kimseye bir şey söylemez ve ötekiler hakkında bildiği (`elsewhere`) gider, böylece limiti yeniden plandır.

#### `bool learn(Database &, self, here)`
Tüm farklı `games.owner_id` değerlerini yüzer yüzer okur ve imzalı `saves` satırlarını `shared::heard` ile, `account_usage` tablosunu bir `IN (...)` listesiyle sorar. Biri başarısız olursa (sonuç olarak satır dönmezse) `answered` false olur ve o parti atlanır. Cevaplanan her hesap için `servers` sayılır ve diğer üyelerin imzalı baytları `others` içine toplanır. İmzasız bir satır yalnızca imzalı satırlardan önceki ve onu kendisi yazmış bir üye için (`shared::from_before`), aynı üyenin en son yazdığı imzalı satırın yerine sayılır; kendi satırı ise yalnızca bir sunucu olarak. Sonuçlar mutex altında `elsewhere` içine, `servers` en az 1 olacak şekilde saklanır. Her şeyin cevaplanıp cevaplanmadığını döndürür.

#### `void tell_months(Database &, self)`
Bu sunucunun aylık toplamlarını, mevcut ay ve geçen ay için bildirir; aşağıdaki iki imzasız tablo yalnız ScyllaDB ile vardır (böylece bir süre ortada olmayan sunucu geri geldiğinde ayını bildirir). Bir PostgreSQL sorgusu `plugin_usage`, `realtime_usage`, `storage_usage`, `loop_usage` tablolarını birleştirir (union) ve sahip ile aya göre gruplar (çalıştırmalar, okuma/yazma/indirme/yükleme baytları, loop byte-seconds); ikincisi aynısını loop'ların ve plugin'lerin tick'leri ve CPU/belleği için yapar. İkinci sorgunun satırları önce `monthly_compute` tablosuna, sonra birinci sorgunun satırları `monthly_usage` tablosuna gider. Sonuçlar `monthly_compute` ve `monthly_usage` tablolarına eklenir (burada ekleme hataları yok sayılır). Üçüncü bir sorgu `mail_usage` içindeki `mails` sayısını ekler; bu yalnızca imzalı satırdadır, eski tablolarda onun için sütun yoktur. Sonra bir hesabın ve ayın bütün sayıları birlikte `shared::tell` ile tek bir imzalı satır olarak gider; diğer sunuculardaki `remote` fonksiyonunu bu satır, ondan önceki üyelerinkini ise iki tablo besler. Her satır yazıldıysa bir tane daha, bu sunucunun her şeyi ne zamana kadar söylediğini yazar (`kEverybody` kimliği altında `kTold`): satırı olmayan bir hesap o zamana kadar burada hiçbir şey kullanmamıştır.

#### `int64_t account_limit(Database &, user_id, plan_id)`
Planı arar (sonucu kontrol etmeden dereference eder, bu yüzden plan id'si geçerli olmalıdır). Hesap hakkında hiçbir şey duyulmamışsa planın `storage_bytes` değerini döndürür (yumuşak). Sayılar tazeyse (15 s'den az) `max(plan - others.total(), 0)` döndürür. Eskiyse (diğerlerinden kopmuşsa) burada saklananı artı kalanın eşit bir payını döndürür: `here + left / servers`. `saves_fit`, `data/leases.cpp`, `storage/routes.cpp`, `cache/routes.cpp` tarafından kullanılır.

#### `bool saves_fit(Database &, user_id, plan, saves)`
`over = saves + cache disk bytes - limit`. `over <= 0` ise veya `saves <= limit` ve `cache::make_room(user_id, over)` yeterince yer açabiliyorsa sığar. Yani kayıtlar cache'i dışarı itebilir ama cache kayıtları itemez. `fits_plan` ve `storage/storage.cpp` tarafından kullanılır.

#### `AccountBytes account_totals(Database &, user_id)`
Yerel baytlar artı diğer sunucuların baytları. Bu sunucu hesabı takip etmiyorsa (cache girdisi yok) satırları `learn` gibi hemen okur. `games/games.cpp`, `data/leases.cpp` ve usage route'u tarafından kullanılır.

#### `int64_t last_shared()`
`shared_at` değerini döndürür. `site/observe.cpp` içinde kullanılır (`lastShared` olarak).

#### `void share(std::stop_token, std::chrono::seconds spend_every)`
Döngü. Her tur (durdurmada uyanan bir condition variable beklemesiyle her 2 s):
1. Ötekilere bir yol varsa (`shared::ready`) ve node'un bir adı varsa: `tell` (her 60 s'de her şey), `learn`, öğrenildiyse `shared_at` ayarla ve her 30 s'de `tell_months`. ScyllaDB yoksa `tell_months`, satırları birlikte gitsin diye `member_store::round`'dan önce gelir ve `learn` yalnız tur başarılı olunca çalışır. Başka ad alan bir sunucu her şeyi yeniden söyler.
2. Herhangi bir exception yazdırılır ve döngü devam eder.
3. Her `spend_every` saniyede `check_limits` çağır (bu, bir ağın dışındaki sunucuda da, yalnızca kendi saydığını kullanarak çalışır). Exception'lar yazdırılır.
`main.cpp` içinde `config.spend_check_seconds` ile bir `std::jthread` olarak başlatılır. `db::thread_connection()` kullanır, yani bu iş parçacığı için bir veritabanı bağlantısı.

### `Ansekai/backend/src/usage/shared.cpp` ve `shared.hpp` — sunucular arası imzalı satırlar

Namespace `ansekai::usage::shared`. Her sunucu kendi satırlarını yazar ve üye anahtarıyla imzalar: ScyllaDB'deki `signed_usage` tablosuna (`cql/004_signed.cql`) ya da `member_store.cpp` üzerinden main'e. Onları okuyan hiçbir şey farkı bilmez. Fatura ve limitler başka sunucuların yazdığına dayanır, bu yüzden her satır onu kimin yazdığını kanıtlar: bir üyenin olmayan ya da onun imzalamadığı bir satır hiçbir şey söylemez.

#### Sabitler
`kSaves` = `"saves"` (bir hesabın sakladığının türü; diğer her tür `2026-12` gibi bir aydır), `kKeysFor` 10 s, `kAccountsPerQuery` 100, `kMaxChecked` ve `kMaxNewest` 200000, `kSignedFormat` 3, `kClockAhead` 5 dakika.

#### `struct Members` ve `members()`
Kimin bir şey söyleyebileceği: her üyenin `network_members` içindeki sertifikasından gelen açık anahtarı `keys` içindedir. `gone`, adminin çıkardığı (`network_removed.member_key`) ya da unuttuğu (`network_forgotten`) üyelerin anahtarlarını ada göre tutar, bir adın birden fazlası olmuş olabilir: her biri, üyesinin çıktığı aya kadarki aylar için sayılır (`Gone::month`), böylece orada kullanılan faturada kalır ve sonrasına bir şey eklenmez; `saves` için asla, çünkü çıkmış bir sunucunun sakladığına kimse ulaşamaz. `before`, gossip'teki en yeni biçimi 3'ün altında olan üyeleri tutar. 10 saniye sonra yeniden okunur. Anahtarı şimdiki bir üyenin olan bir ad `gone`'a girmez: o sunucunun artık başka bir adı vardır ve aylarını onunla söyler.

#### `over_main()`, `shares()`, `ready()`
Bu sunucu main üzerinden mi, herhangi bir şey üzerinden mi paylaşıyor ve ötekilerin satırları şimdi okunabilir mi. Main üzerinden her zaman okunur: bir node elindekilerle sürer.

#### `signed_text(network, account, kind, node, body)` (`member_store.cpp` içinde)
Bir satırın imzalandığı metin: `usage`, ağ, hesap, tür, sunucu ve gövde. Böylece bir satır başka bir hesaba, aya ya da sunucuya taşınamaz.

#### `read_row(...)`
Bir satırın sayıları; sunucusu bilinmiyorsa, imza anahtarlarından hiçbirine uymuyorsa, gövde `at` içeren bir JSON nesnesi değilse ya da `at` 5 dakikadan fazla ilerideyse (`kClockAhead`) hiçbir şey: yanlış bir saatten gelen bir satır sonraki her satırı gizlerdi. Denetlenen imzalar hatırlanır (`checked`, bir SHA-256 ile), aynı satırlar birkaç saniyede bir gelir. `newest`, bir hesap ve tür için her sunucunun en son satırını tutar: yerine geri konan daha eski bir satır, yenisinin sayılarını verir.

#### `bool tell(account, kind, numbers)`
Zamanı ms olarak `at` adıyla ekler, gövdeyi üye anahtarıyla imzalar ve satırı yazar. Her seferinde bütün sayılar. Adı ya da üye anahtarı olmayan bir sunucuda yazmadan true; ScyllaDB cevap vermediyse false. Çağıranlar: `accounts.cpp` içindeki `tell` ve `tell_months`.

#### `heard(accounts, kind, for_bill = false)` -> `optional<map<account, map<server, numbers>>>`
Diğer sunucuların bu hesaplar hakkında söyledikleri, sorgu başına yüz hesap. Bu sunucunun kendi satırları atlanır. ScyllaDB cevap vermediyse hiçbir şey. Çağıranlar: `learn`, `account_totals`, `remote_month`. Main üzerinden bir satırın zamanı, main'in onu aldığı andan geç olamaz; fatura (`for_bill`), limitlerin henüz saymadığı sunucuları da okur.

Her biri bir `Row`'dur: sayılar, bitmiş bir üyeliğe ait olup olmadıkları (`ended`) ve şimdiki üyeliğin ne zaman başladığı (`joined`).

#### `bool from_before(member)`, `bool from_before(member, at)`
Bu üye imzalı satırlardan önceki bir sürüm mü çalıştırıyor. İmzasız tablolardaki satırları yalnızca o zaman, imzalılarının yerine sayılır. Bir anla birlikte: o anın satırını kendisi mi yazdı, yoksa adını ondan önce taşıyan mı.

#### `known_builds()`
Bu sunucu başladığından beri gossip'in sürümünü söylediği üyeler. Ondan önce kimse birinin imzasız satırlarının sayılıp sayılmadığını bilmez, `Told::sure` bunu sayana söyler.

#### `number(numbers, name)` ve `number(column)`
İmzalı bir satırın ya da bir metin sütununun bir sayısı. Sıfırın altında hiçbir şey yoktur, sayı olmayan 0'dır.

### `Ansekai/backend/src/usage/member_store.cpp` ve `member_store.hpp` — main üzerinden satırlar

Namespace `ansekai::usage::member_store`. ScyllaDB'si olmayan bir ağda imzalı satırların yolu. İki yarı tek dosyadadır: her sunucunun kendi satırlarıyla yaptığı ve main'in ötekilerinkilerle yaptığı.

#### Sabitler
`kRowsPerCall` 500, `kRowsPerAnswer` 1000, `kMaxRowsHeard` 200000, bir satırın sayıları için `kMaxBody` 1 KB, `kClockAhead` 1 dakika, `kReach` 30 s, `kMostSaves` 1 TB, `kCallsPerMinute` 240, `kCallTime` 10 s, `kRoundTime` 20 s, `kHearAll` 10 dakika, `kOldMain` 1 dakika, `kLookAfter` 30 s, `kProblemsInDay` 5, `kUntilOld` 1 saat.

#### `configure(dollars_an_hour)`, `used()`
Frenin hızı (`ANSEKAI_USAGE_DOLLARS_AN_HOUR`). `used`, ScyllaDB'si olmayan bir ağda true'dur.

#### `tell(account, kind, numbers)`
Bu sunucunun sayılarını bir sonraki tur için tutar ve bir kez imzalar. Son seferkiyle aynı sayılar hiçbir şey yapmaz. `told` türü bütün öteki satırların arkasında bekler (`whole_until`): ondan önceki her şeyin orada olduğunu söyler. Bu sunucunun başka bir adı ya da anahtarı, önceden imzalananı düşürür.

#### `round(database)` -> `Outcome`
Node'da `talk_to(main)`: kendine ait hiçbir şey beklemeyene ve ötekilerin her şeyi duyulana kadar `POST /api/network/usage` çağırır, en çok 20 saniye. Main cevap vermediyse `Silent`. 404'ten bir dakika sonra yeniden sorulur; sürümü de daha eskiyse (`protocol::is_older`) önceden verdikleri bırakılır ve tur `Alone` olur: her sunucu her hesaba bütün planını verir. Main'de `write_own` kendi satırlarını `usage_told`'a koyar.

#### `keep_heard(...)`, `remember(database)`
Main'in bir node'a verdikleri bellekte ve o node'un `usage_told` tablosunda durur, yalnız değişen yazılır. `remember` onu bir başlatmadan sonra, limitlere bakılmadan önce bir kez okur: main o sırada uzakta olabilir. Bir satırı okuyan yine imzasına bakar.

#### Ne gider, ne gelir
`{rows: [[account, kind, body, signature]], last, since, after, regions}` ve `{now, rows: [[account, kind, server, body, signature, most?]], after, later, again, regions?}`.
- `most`, satır şimdi daha azını söylüyorsa, main'in bir aydan aldığı en büyük sayılardır (`more_than_told`). Limitler fatura gibi onları sayar: daha azını söyleyen bir sunucu kimseye yer açmaz. Onları hiçbir sunucu imzalamaz, main söyler; hesapların kurallarını da o yazar.
- `since`, önceki cevabın `now`'ıdır, main 30 saniye daha geriye uzanır: o sırada yazılan bir satırın zamanı daha erkendir. 0 her şeyi ister; her 10 dakikada ve bir başlatmadan sonra.
- `after`, sığmayan bir listeyi sürdürür.
- `later`, main'in şimdi alamadığı satırlardır: onun saatine göre başlamamış bir ayın ya da elindekinden eski zamanlı olanlar. Yeniden imzalanıp sonraki bir turda gelirler.
- `last`, main'in her şeyin onda olduğunu söylediği andır. Daha azını biliyorsa `again` der ve bütün satırlar bir kez daha gider, en çok dakikada bir.
- `regions`, orada yaşayan ve değişmiş oyunların `room_regions`'ıdır. Her şey istendiğinde main kendinde olanları söyler; böylece yeniden başlayan bir node arada değişeni bulur. Silinen bir oyun kendininkini korur, son ayının faturası ona bakar.

#### `Turn`
Bir üyenin aynı anda tek çağrısı ve dakikada 240, yoksa 429. Böylece bir üye main'in bir thread'inden fazlasını hiç almaz.

#### `read_row(...)`, `take_rows(...)`
İlki biçime, imzaya ve zamana veritabanı olmadan bakar. İkincisi her satır hakkında, üye sıradayken (`db::line_up`) karar verir: o sunucuda oyunu olmayan bir hesaba (`games_on`) bir şey yazılmaz ve `tell_strangers` adminlere günde bir kez söyler. Bir ay `brake::look`'tan geçer, bir hesabın sakladığının bir büyüklüğü vardır. Fazlası `usage_apart`'a gider ve admin karar verene ya da sunucu geri alana kadar, zaman geçse de orada kalır. Sunucunun kendi hakkındaki satırı (`told`), son bir saate ait ve öncekinden geri olmayan bir an söylemelidir (`is_until`), fren ona bakar. Adı önce taşımış bir sunucunun satırları ilk olarak `usage_left`'e gider (`put_aside`).

#### `rows_for(...)`
Arayanda oyunu olan hesaplar için öteki sunucuların satırları: sakladıkları ve bu ay. Ödemeler çalışırken bir sunucunun ayları ancak kullanımı sayılmaya başlayınca (`billing_servers.counts_from`) verilir; böylece hesapların kuralları, bunun ne kadarının ücretsiz olduğunu kimse duymadan önce bilir.

#### `look_after(database)`
Main'de her 30 saniyede, ScyllaDB varken de: o ayarlanmadan önceden bekleyen satırlar kalmış olabilir. Ayrılan sunucuların ayları `usage_left`'e gider, artık kimsenin ücretlendirmediği aylar silinir, ayrılan bir sunucudan bekleyen gider ve adminler bekleyeni duyar; her sunucu için tek sorun, günde en çok beş kez.

#### `apart(...)`, `decide(...)`
Bekleyen ve adminin onun hakkında söylediği. `Apart::heard`, sunucunun ilk bekleyen satırdan önce her şeyi ne zamana kadar söylediğidir: `counted::had_price` kullanımın fiyatı olup olmadığını ondan bilir. Geçirilirse o hesabın oradaki hızı ay sonuna kadar iki katına çıkar. Bir ayın sayıları iki durumda da `usage_told`'a gelir: atılırsa `counted::write_off` onları fiyatsız alır, `Thrown` da onları ve önceki iyi sayıları tutar. Oradan saymaya devam eden bir sunucu o sayılardan sürer. Daha azını söyleyen onları geri almıştır: fren, limitler ve fatura için yeniden iyi sayılar geçerlidir (`Row::at_most`).

### `Ansekai/backend/src/usage/brake.cpp` ve `brake.hpp` — bir sunucunun ne kadar kullanım bildirebileceği

#### `look(before, told, times, dollars_an_hour)` -> `Verdict`
Yeni sayıların dolar olarak ne eklediği ve bunun zamana sığıp sığmadığı. `Mark`, satırın yanında tutulur: şimdiye kadarki en büyük sayılar (`most`) ve eklenenin hızı hangi ana kadar doldurduğu (`used_until`). Hızın bir saati bir kerede gelebilir. Son zamanlarda az şey yapmış bir hesabın bir günü, uzakta kalmış bir sunucunun ise duyulduğundan beri geçen bütün süresi vardır. Bitmiş bir aya yalnız bir saat eklenir. Öncekinden az olan hiçbir şey eklemez, geri çıkış da.

### `Ansekai/backend/src/usage/usage.cpp` — meter, fatura hesabı ve usage route'u

#### Sabitler
`kGigabyte` ve `kBytesInMegabyte` (ondalık, 1000 tabanlı), `kSecondsInMinute`, `kSecondsInDay`. Fiyatlar `usage.hpp` içindedir, Costs sayfası da onları kullanır.

#### `struct Month` (anonim)
Bir oyunun veya hesabın bir ayda kullandığı, double olarak: `read`, `write`, `downloads`, `runs`, `plugin_cpu_micros`, `plugin_byte_seconds`, `ticks`, `loop_cpu_micros`, `loop_byte_seconds`, `mails`. `operator+` alan alan toplar.

#### `struct Costs`
Dolar: `traffic`, `downloads`, `runs`, `plugin_cpu`, `plugin_memory`, `loop_memory`, `loop_cpu`, `ticks`, `mails`. Metotlar `plugins()` (runs + cpu + memory), `loops()` (memory + cpu + ticks), `total()`.

#### `struct Running`
Bu sunucunun loop'larının şu an yaptığı: `bytes`, saniyedeki `ticks`, saniyedeki kod `micros`'u. Ayın geri kalanını tahmin etmek için kullanılır.

#### `megabyte_minutes(byte_seconds)`
Byte-seconds değerini megabayt-dakikaya çevirir.

#### `Costs costs_of(const Month &, int64_t included_runs)`
Koddaki fiyat listesi. Trafik: GB başına okuma çarpı 0.10 artı GB başına yazma çarpı 0.20. İndirmeler `kFileDownloadDollarsPerGb` ile. Çalıştırmalar: yalnızca `included_runs`'ın üstü, milyon başına. Plugin CPU saniyeleri, plugin belleği, loop belleği, loop CPU saniyeleri, milyon başına tick'ler ve bin başına mailler, başlıktaki sabitlerle.

#### `ANSEKAI_MONTH_COLUMNS`, `ANSEKAI_MONTH_JOINS`, `ANSEKAI_CLOSED_MONTH_JOINS` makroları
SQL metin parçaları. `ANSEKAI_MONTH_COLUMNS` on `COALESCE` sütununu sıralar (okuma, yazma, indirme, çalıştırmalar, plugin cpu, plugin byte-seconds, tick'ler, loop cpu, loop byte-seconds, mailler). `ANSEKAI_MONTH_JOINS`, beş usage tablosunu (`realtime_usage` t olarak, `plugin_usage` p olarak, `loop_usage` l olarak, `storage_usage` f olarak, `mail_usage` m olarak) çalışmakta olan UTC ayı için left join yapar. `ANSEKAI_CLOSED_MONTH_JOINS` bunu `$2::date` olarak verilen bir ay için yapar. Sütun sırası `month_from` ile eşleşmelidir.

#### `Month month_from(const Row &, size_t first, const Traffic &pending)`
`first` sütunundan başlayarak on sayı okur ve meter'ın pending sayılarını ekler, yani sonuç henüz flush edilmemiş kullanımı da içerir.

#### `Month local_month(Database &, account, Running &)`
Hesabın bu sunucudaki her oyunu için (silinmiş olanlar da, çünkü kullanımları faturada kalır) pending ile birlikte `month_from` değerlerini toplar ve her oyunun `loops::live` belleğini, tick'lerini ve mikrosaniyelerini `running` içine ekler.

#### `Measured remote(accounts, month_name, for_bill = false)`, `Month remote_month(account, month_name)`
`remote`, diğer sunucuların hesaplar için bir ayda söylediklerini okur; sunucu sunucu ve ne zaman söyledikleriyle: imzalı satırlar (`shared::heard`), `monthly_usage` ve `monthly_compute` ise yalnızca imzalı satırlardan önceki üyeler varken (`shared::any_before`). Bu sunucunun adı yoksa veya ScyllaDB bağlı değilse boştur; bir cevap eksikse `whole` false olur, main üzerinden hiçbir şey eksik olmaz. `remote_month` bunu tek hesap için toplar.

#### `paid_servers(database, account, month)`
Bir hesabın ücretsiz bölgelerinin dışındaki sunucular: bu sunucunun kendi bölgesi, her oyunun ilk `room_regions` girdisi ve home'unun bölgesi ücretsizdir. Canlı bir oyun sayılır; silinmiş bir oyun da, bu ayda ya da daha sonra silindiyse ve en az 7 gün yaşadıysa sayılır.

#### `Response game_usage(const Request &)`
`GET /api/game/usage?id=<game id>` için handler.
- `auth::request_user` başarısız olursa 401 `not_signed_in`; id bir UUID değilse veya `games::find_game` bu kullanıcının bir oyununu bulamazsa 404 `game_not_found`.
- Veritabanı satırını ve `pending` değerini okurken `meter().hold_flush()` alır, böylece arada bir flush, bir sayının ikisinde de görünmemesine ya da ikisinde birden görünmesine yol açamaz. Sonra kilidi bırakır.
- Oyunun `Month` ve `Costs` değerlerini, hesap baytlarını, cache kullanımını, canlı loop durumunu hesaplar.
- Hesap faturasını ve ay sonu tahminini hesaplar: kalan süre şimdiye kadarki hızla devam eder (ilk gün tam bir gün sayılır, böylece sessiz bir başlangıç tahmini patlatmaz). Bu sunucunun loop'ları şimdiki hızlarını korur; diğer sunucuların loop sayıları için hız kullanılır.
- `storage`, `live`, `bill`, `prices`, `realtime`, `plugins`, `loops`, `files`, `mails` (`count` ve `dollars`) bölümleriyle JSON döndürür. `cpuPercent`, `cpu::percent` fonksiyonundan gelir; `budgetPercent`, saniyedeki loop mikrosaniyesinin planın `loop_budget_ms` değerine oranıdır.
- Planı, plan id'sinin geçerli olduğunu varsayan bir dereference ile okur.

#### `Meter::add_read(game_id, bytes)` / `Meter::add_write(game_id, bytes)`
Ayrıca `metrics::game_bytes`'a bildirir. Sonra `mutex_` altında oyunun sayılarına ekler. Çağıranlar: realtime, cache ve content route'ları.

#### `Meter::add_run(game_id, failed, micros, cpu_micros, byte_seconds)`
`metrics::game_run`'a bildirir, bir çalıştırma sayar, failed ise bir hata sayar ve süreyi, CPU'yu ve belleği ekler. `plugins/routes.cpp` içinden çağrılır.

#### `Meter::add_tick(game_id, failed, micros, cpu_micros, counted = true, room = false)`
Bir loop adımı sayar. `counted = false` verilirse (odalar "tick" olmayan fazlar için bunu yapar) süreyi ekler ama tick eklemez.

#### `Meter::add_ticks(game_id, ticks, errors, micros, cpu_micros)`
Başka bir sunucudaki bir odanın, bu sunucuya ait bir oyun için çalıştırdığı tick'leri ekler. Hepsi birlikte gelir. `rooms/network.cpp` içinde çağrılır.

#### `Meter::add_files(game_id, downloaded, uploaded)`
Dosya baytlarını ekler. `storage/routes.cpp` içinde çağrılır.

#### `Meter::add_mail(game_id)`
Bizim adreslerimizden giden bir maili sayar, deneme maili de olsa. Oyunun home'unda `game_mail/sender.cpp` çağırır, mailin gittiği yazıldıktan sonra ve bir kez. Aşım limitini geçen oyun için sayılmaz: o durumda sadece kodlar gider, onlar da bizden.

#### `Meter::add_loop_memory(game_id, byte_seconds, room = false)`
Zamana yayılmış loop belleğini ekler. `loops/loops.cpp`, `rooms/rooms.cpp`, `rooms/network.cpp` içinde çağrılır.

`room` true ise aynı miktar `add_tick`'te olduğu gibi odaların payına da yazılır. `add_ticks` her zaman odalar içindir.

#### `Traffic Meter::pending(game_id)`
Flush edilmemiş sayıların kopyası (hiç yoksa boş).

#### `Meter::hold_flush()`
`flush_mutex_` üzerinde bir `unique_lock` döndürür. Veritabanını ve `pending()` değerini birlikte okurken tutun.

#### `void Meter::flush(Database &)`
`flush_mutex_` alır, sonra `mutex_` altında tüm map'i dışarı taşır. Her oyun için bir transaction açar ve `realtime_usage`, `plugin_usage`, `loop_usage` ve `storage_usage` tablolarına upsert yapar (`ON CONFLICT (game_id, month) DO UPDATE` ile sayıları ekler), oyun mail attıysa `mail_usage` tablosuna da. Ekleme `SELECT ... FROM games WHERE id = $1` kullanır, bu yüzden silinmiş bir oyun hiçbir şey eklemez ve diğerlerini engellemez. Herhangi bir exception'da kalan oyunlar (hata veren dahil) canlı map'e geri eklenir ve exception yeniden fırlatılır, böylece para sayıları asla kaybolmaz. `main.cpp` içinden çağrılır (bir "usage" tick'inde ve kapanışta).

#### `Meter &meter()`
Fonksiyon içi statik `Meter`.

#### `use_by_game(database, account, month)` -> `map<oyun, Use>`
Bir hesabın bu sunucudaki her oyununun bir ayda ne kullandığı, silinmişler dahil, ay sürüyorsa meter'da bekleyenle birlikte. Çağıran `hold_flush()` tutar. `month_spend` ve Costs sayfası okur.

#### `MonthSpend month_spend(Database &, account, month, included_runs, multiplier = 1, left_out = {})`
Bir hesabın bir ayda kullandığı doları hesaplar: bu sunucunun saydığı (hesabın her oyunu, silinmişler de; süren ayda meter'ın pending sayılarıyla, `hold_flush()` altında okunur) ve `remote`'un diğerleri için söylediği, `price_of` ile fiyatlanır. `left_out` içindeki sunucular toplamda yoktur. `spend.games[game]` değerini `costs_of(game, 0).total()` ile doldurur. `check_limits` ve `standing_of` çağırır.

#### `price_of(database, account, month, servers, included_runs, multiplier = 1)` -> dolar
Planın çalıştırmaları düşülür. Çarpan 1'in üstündeyse `paid_servers` kullanımı onunla sayılır.

#### `measure(database, accounts, month)` -> `Measured`
Hesapların her sunucuda kullandığı, yüzer hesap: `remote` ve bu sunucunun payı, okunduğu anla.

#### `told_until()` -> `optional<map<server, ms>>`
Diğer her sunucunun saydığı her şeyi ne zamana kadar söylediği, hiçbir zaman şimdiden geç değil. ScyllaDB cevap vermediyse boştur.

#### `bool fits_plan(Database &, game_id, old_bytes, new_bytes)`
Yazma büyümüyorsa true döndürür. Aksi hâlde sahibin `storage_bytes + file_bytes` değerini, planı ve id'yi okur ve `saves_fit` döndürür. Yorum, yazmanın trigger'ının hesabın satırını tuttuğunu, bu yüzden sayının kıpırdayamayacağını söyler. Çağıranlar: `data/data.cpp`, `realtime/realtime.cpp`, `content/content.cpp`.

#### `void add_routes(Router &)`
`GET /api/game/usage` route'unu `RouteMode::Blocking` ile kaydeder (engelleyici veritabanı işine izin verilen yerde çalışır). `main.cpp` içinde çağrılır.

### `Ansekai/backend/src/usage/costs.cpp` ve `costs.hpp` — Costs sayfası

Bir ayda her oyunun ve her hizmetin ne tuttuğu, hem de hangi gün. Sadece gösterir: fatura aylara bakar ve bunların hiçbirini okumaz.

#### `struct Parts`, `struct GameUse`
`Parts`, loop sayıları sadece loop'lara ait olan bir `Use`'dur. Yanında odaların üç sayısı ve ayrı sayılmadan önceki loop ve odalar için üç `mixed` sayısı vardır. `GameUse` bir oyunun bütün ayı ve ayın gününe göre `days` alanıdır.

#### `add_day(database, game_id, traffic)`
Meter'da bekleyeni `usage_days` içinde bugünün satırına ekler. `Meter::flush` bunu ayları yazan transaction'ın içinde çağırır, yani ya ikisi de yazılır ya hiçbiri. Günler UTC'dir. Silinip gitmiş bir oyun satır almaz, para tutan hiçbir şey kullanmamış olan da.

#### `use_of(database, account, month)` -> `map<oyun, GameUse>`
Aylar, günler ve meter'da hâlâ bekleyen, hepsi `hold_flush()` altında. Bekleyen bugüne aittir.

#### `use_json(games)`, `use_from(body)`
Sunucular birbirine böyle söyler. `use_from` hiçbir şeye güvenmez: UUID olmayan id'ler, 1 ile 31 dışındaki günler ve 12 sayıdan (`kNumbersBefore`) kısa listeler atlanır. Bir günde 13 sayı vardır (`kNumbers`), mailleri henüz bilmeyen bir sunucu 12 yollar. Sayılar 0 ile 1e18 arasında tutulur.

#### `services_json(parts, paid_runs)`
`rooms`, `plugins`, `realtime`, `files`, `mails`, `loops` ve `mixed` için dolar ve miktarlar. Hiç kullanılmayan hizmet listede yoktur.

#### `paid_runs(games, included)`
O ayın planı, ilk çalıştırmaları bütün oyunlar üzerinden öder. Bu, hesabın o aydaki en iyi planıdır ve faturadaki gibi `billing::plan_of_month`'tan gelir. Bittiği gün her oyun üstünde kalanın kendine düşen payını, sonrasında hepsini öder. 0. gün, günü bilinmeyen kullanımdır ve en başta gelir.

#### `sweep(database)`
Bu aydan önceki on iki aydan eski günleri 5000'er 5000'er siler. Eski logları silen tick çağırır.

#### `show_costs(request)`: `GET /api/costs?month=2026-12`
Ay verilmezse içinde bulunulan aydır. 401 `not_signed_in`, hesabın seçemeyeceği bir ay için 400 `invalid_month`, dakikada 60'ın üstünde 429.
- `ask_homes`, hesabın oyunu olan her sunucuya aynı anda, amacı `costs` olan bir üye biletiyle sorar. Bir sunucu sadece kendinde yaşayan oyunlar için konuşur. Cevap vermeyenin bölgesi `silent` içine girer.
- `games` her oyunu `dollars`, `undatedDollars`, `services` ve `days` (gün, sonra rooms, plugins, realtime, files, loops ve mails dolarları) ile verir. Silinmiş oyun, bir şey tuttuysa oradadır.
- İçinde bulunulan ayda: `today`, `estimatedDollars` (şimdiye kadarki hız, ilk gün tam gün sayılır), ödemeler kapalıyken `free`, değilse kredi ve kullanılanla `plan`. Bunlar Balance sayfasındaki sayılarla aynıdır.

#### `member_costs(request)`: `GET /api/network/costs?month=`
Bir node'un cevabı: biletteki hesap için `use_of`. Başka her şey 404 alır.

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
|---|---|---|
| `kDollarsPerMegabyteMinute` | 0.00005 | Loop'ların ve plugin çalıştırmalarının belleği |
| `kDollarsPerCpuSecond` | 0.00002 | Loop'ların ve plugin'lerin gerçek CPU süresi |
| `kDollarsPerMillionTicks` | 0.05 | Loop adımları |
| `kFileDownloadDollarsPerGb` | 0.08 | Sunucudan çıkan dosya verisi |
| `kReadDollarsPerGb` | 0.10 | İstemcilere realtime/cache okumaları |
| `kWriteDollarsPerGb` | 0.20 | Yazmalar |
| `kDollarsPerMillionRuns` | 0.20 | Planın `included_runs` değerinin üstündeki plugin çalıştırmaları |
| `kDollarsPerThousandMails` | 0.20 | Bizim adreslerimizden giden mailler |
| `kNumbers`, `kNumbersBefore` (costs) | 13, 12 | Sunucular arasında bir günün sayıları, şimdi ve mailler sayılmadan önce |
| `kMonths` (costs) | 13 | Bakılabilen aylar, içinde bulunulan dahil; daha eski günler silinir |
| `kLooks` (costs) | dakikada 60 | Her kullanıcı için `GET /api/costs` |
| `kTicket` (costs) | 60 sn | Node için verilen biletin geçerliliği |
| `kGigabyte` | 1e9 | Ondalık gigabayt |
| `kBytesInMegabyte` | 1e6 | Ondalık megabayt |
| `kSharePeriod` | 2 s | Bir sunucunun ne sıklıkla bildirdiği ve öğrendiği |
| `kMainPeriod` | 5 s | ScyllaDB'si olmayan bir ağda aynısı |
| `ANSEKAI_USAGE_DOLLARS_AN_HOUR` | 20 | ScyllaDB yokken bir hesabın bir sunucudaki kullanımının, admine sorulmadan önce ne hızla artabileceği |
| `kStaleAfter` | 15 s | Daha eski sayılar ScyllaDB'den ya da main'den kopulduğu anlamına gelir |
| `kRewritePeriod` | 60 s | Her hesap satırını yeniden yaz |
| `kMonthPeriod` | 30 s | Aylık toplamları ScyllaDB'ye bildir |
| `kAccountsPerQuery` | 100 | ScyllaDB okuması başına hesap |
| `kKeysFor` | 10 s | Üyelerin anahtarları bundan sonra yeniden okunur |
| `kMaxChecked`, `kMaxNewest` | 200000 | Bellekteki denetlenmiş imzalar ve en son satırlar, dolunca temizlenir |
| `kSignedFormat` | 3 | Bu biçimdeki üyeler satırlarını imzalar |
| `kClockAhead` | 5 dk | İmzalı bir satırın saatten ne kadar ileride olabileceği |
| `kWindow` (cpu) | 1 s | CPU yüzdesi penceresi |
| `spend_every` | `config.spend_check_seconds` | `check_limits`'in ne sıklıkla çalıştığı. `core/config.cpp` içinde `ANSEKAI_SPEND_CHECK_EVERY` ortam değişkeninden ayarlanır, varsayılan 30, en az 1 |
| `region_multiplier` | 2.0, 2'den sonra her bölge için +0.1, en fazla 3.0 | Ücretli bölgelerin maliyet çarpanı |

Kullanılan ScyllaDB tabloları: `signed_usage` ve ondan önceki üyeler için `account_usage`, `monthly_usage`, `monthly_compute`. PostgreSQL tabloları: ScyllaDB'si olmayan bir ağın main'inde `usage_told`, `usage_apart` ve `usage_left` (bir node'da `usage_told`, main'in ona verdiğidir); ayrıca `realtime_usage`, `plugin_usage`, `loop_usage`, `storage_usage`, `mail_usage`, `usage_days`, `overage_notices`, `users`, `games`, `game_storage`, `network_members`, `network_removed`, `network_forgotten`.

## Dikkat edilmesi gerekenler

- Meter kilit sırası: `flush_mutex_`, `mutex_`'ten önce alınır. Asla ters sırada almayın.
- Veritabanı okumasını ve `pending()` çağrısını `hold_flush()` altında yapın. Bu olmadan arada bir flush, bir sayıyı iki kez ya da hiç göstermez (bkz. `game_usage`, `month_spend`).
- `month_spend` okurken flush kilidini tutar; içeride flush etmeye çalışan bir şey çağırmayın.
- `Meter::flush`, sayıları geri koyduktan sonra yeniden fırlatır; çağıran exception'ı ele almalıdır. Kullanım asla düşürülmez.
- Silinmiş oyunlar bilerek her ay hesabında kalır.
- `account_limit` ve `game_usage`, limitleri `auth::plan_or_free`'den alır: kimsenin bilmediği bir plan id'si solo sayılır.
- `AccountBytes` varsayılan değerlere sahip değildir; `{0, 0}` kullanın.
- `blocked` ve `stopped` her kontrolde yeniden kurulur. Durdurulan loop'ları sistem yeniden başlatmaz.
- Aşım postalarını yalnızca main gönderir (`tell_once` bir node'da erken döner). `overage_notices` sayesinde posta hesap/oyun/ay başına bir kezdir.
- Limit, sunucular arasında tasarım gereği yumuşaktır: iki sunucu, kabaca bir paylaşım periyodu kadar yazmayla limiti aşabilir.
- `cpu::Scope` yalnızca bir iş parçacığındaki en dış scope için çalışır; `charge` ile geç ayarlanan oyun adı, zaten bir tane ayarlıysa yok sayılır.
- Iş parçacıkları toplandığı için `percent` 100'ün üstünde olabilir.
- `tell` fark değil tüm sayıyı yazar, bu yüzden kaybolan bir ekleme bir sonraki değişiklikte veya 60 s'lik yeniden yazmada düzelir.
- `tell_months` başarısız eklemeleri yok sayar ve her 30 s'de tekrarlamaya güvenir.
- `usage_apart` içindeki bir satır, aynı hesap, ay ve sunucunun sonraki her satırını tutar. Bunu yalnız admin ya da hiçbir şey eklemeyen sayılar bitirir.
- `usage_told.most` ve `used_until` frene aittir; `body` daha azını söylüyorsa limitler `most`'u sayar. Yalnız `body` yazan bir sorgu onları geride bırakır.
- `costs.cpp` içinde `ANSEKAI_DAY_COLUMNS`, `numbers_of` ve `parts_of` aynı sıradadır, sunucular da birbirine bu sırayla söyler. Yeni sayı sona eklenir, onu henüz yollamayan bir sunucu da sayılmaya devam eder (`kNumbersBefore`).
- Makroların sütun sırası ile `month_from`'un indeksleri eşit kalmalıdır. `game_usage` içinde ay sütunları 10. indeksten başlar.

## Nasıl değiştirilir

- **Fiyatlandırılan yeni bir kaynak ekleme (örneğin "X baytı").** Bir fiyat sabiti ekleyin (panellerin ihtiyacı varsa `usage.hpp` içine). `Traffic` ve `Month`'a, `Month::operator+` ve `Costs`'a, ve `costs_of`'a bir alan ekleyin. `Meter` üzerine bir `add_x` metodu ekleyin (ve yeni alanı `Meter::flush` içindeki "geri koy" bloğuna ve upsert'e ekleyin). Yeni bir sütun yeni bir migration gerektirir (eski birini asla düzenlemeyin). Bir tabloda saklanıyorsa makroları ve `month_from`'u güncelleyin, diğer node'ların görmesi gerekiyorsa `remote_month` ve `tell_months`'u güncelleyin ve `game_usage` JSON'una ekleyin.
- **Bir fiyatı değiştirme.** `usage.hpp` içindeki sabiti ve `frontend/src/lib/costs.ts` içinde `factsOf`'taki aynı fiyatın yazısını düzenleyin. Bir oyunun Home sayfası `prices` değerini `game_usage`'tan okur, yani onu takip eder.
- **Aşımın paylaştırılmasını veya limitlerin davranışını değiştirme.** `spend.cpp` içindeki `check_limits`'i düzenleyin (`share`, `reached` ve `stopped` koşulu). Yeni kural alanlarının ayrıştırılması `parse_rules` içine, artı `SpendRules` içine bir alan olarak gider.
- **Yeni bir iş için CPU sayma.** O işin başında `ansekai::usage::cpu::Scope cpu(game_id);` oluşturun (ya da oyunsuz oluşturup oyun bilindiğinde `charge(game_id)` çağırın). Bunu da faturalandırıyorsanız `thread_micros()` farklarını `Meter::add_run`/`add_tick` fonksiyonlarına verin.
- **Başka bir modülden yeni bir olay türü sayma.** İlgili `ansekai::usage::meter().add_*` fonksiyonunu çağırın; iş parçacığı güvenlidir (thread safe).
