# backend-loops — bölüm 1: loop host'u ve panel route'ları

## Bu bölüm nedir

Ansekai oyun backend'idir. **Loop** (döngü), bir Luau kod parçasıdır (Luau, projenin oyun kodu için kullandığı küçük betik dilidir; "Kumi" onun görsel halidir, geliştirici metin yazmak yerine bir graf çizer). Loop sunucuda saniyede sabit sayıda kez tekrar tekrar çalışır. Bu sayıya **tick rate** (tick hızı) denir. Tek bir çalışmaya **tick** denir. Oyun geliştirici loop'ları "her saniye günlük görevleri sıfırla" ya da "her 1/20 saniyede botları hareket ettir" gibi işler için kullanır.

Bu bölüm iki dosyadan oluşur. `loops.hpp` genel yüzdür: sunucunun geri kalanının çağırdığı sekiz fonksiyon ve bir struct. `loops.cpp` geri kalan her şeyi tutar: bir **Host** (zamanı tutan ve çalışan her loop'u çalıştıran motor), çalışan her loop için bir `Instance` struct'ı, bir bütçe sistemi (bir oyun saniyede yalnızca belirli miktarda CPU milisaniyesi harcayabilir, miktarı planı belirler), log toplulaştırma (batching) ve admin panelinin kullandığı `/api/game/loops` altındaki HTTP route'ları. Loop'larla yalnızca panel konuşur. Oyun istemcileri onları doğrudan çağırmaz; etkilerini veri ve gerçek zamanlı (realtime) kanal üzerinden görürler.

Aşağıda kullanılan terimler. **main** = ana sunucu. **node** = ek bölgesel sunucu (bu bölümde kullanılmaz). **plugin** = geliştiricinin yüklediği, sandbox içinde çalışan Luau kodu; loop, aynı VM'i (`ansekai::plugins::LoopMachine`) kullanan plugin tarzı bir programdır. **plan** = oyunun sahibinin aboneliği; kaç loop çalışabileceğini, en yüksek tick hızını ve CPU bütçesini belirler. **Tsunagi** = io_uring ağ motoru (burada doğrudan kullanılmaz; thread pool ve router onun üzerinde durur). **Kura** = nesne deposu (burada kullanılmaz).

## Baştan sona nasıl çalışır

```
 panel (browser)
   |  POST /api/game/loops/create   -> row in table loops
   |  POST /api/game/loops/save     -> source text saved (not live yet)
   |  POST /api/game/loops/publish  -> compile, check, new row in loop_versions, live_version set
   |  POST /api/game/loops/start    -> running=true, launch()
   v
 launch()  -> compile_version() (cached bytecode) -> Instance -> Host::start()
                                                        |
                                    timer thread  Host::schedule()   (one jthread, a time-sorted queue)
                                                        | when a tick is due
                                                        v
                                    ThreadPool (4 threads, 2 for one game)  Host::work_in_turn() -> Host::work()
                                                        |  (the game has time left on the threads, or the tick is skipped)
                       first time: build LoopMachine, run phase "start"
                       later:      budget ok? -> phase "tick"   ;   stopping? -> phase "stop"
                                                        v
                                                  Host::step()
                    (transaction opened lazily when the code first touches data,
                     commit if Done, else roll back; meter usage; collect logs; count strikes)
```

Bir tick'in sırası: zamanlayıcı (timer) `queue_` içindeki en erken girdiyi alır, instance'ı `busy` olarak işaretler, `work_in_turn()` işini oyununun şeridinde pool'a gönderir ve instance'ı bir sonraki zaman için (`due + period`) kuyruğa geri koyar. Instance bir önceki tick'ten hâlâ `busy` ise tick atlanır ve sayılır. `work()` içinde ilk çağrı Luau makinesini kurar ve "start" fazını çalıştırır. Bundan sonra her çağrı "tick" fazını çalıştırır; ancak oyunun bütçesi o saniye için bitmişse (atlanır) ya da instance duruyorsa ("stop" fazını çalıştırır, sonra biter) bu geçerli olmaz.

`main.cpp` içindeki periyodik görevin her turunda ("memory" ve "loop logs" adımları) `meter_memory()` ve `flush_logs()` çağrılır. Başlangıçta `main.cpp` `resume()` çağırır; kapanış yollarında ise diğer modüller `stop_game`, `stop_games_of` ve `apply_plan` çağırır.

## Dosyalar

### `Ansekai/backend/include/ansekai/loops/loops.hpp` — loop'ların genel API'si

Header yalnızca `db/database.hpp` ve `http/router.hpp` dosyalarını include eder. Her şey `ansekai::loops` namespace'indedir.

#### `add_routes(http::Router &router)`
Panel route'larını kaydeder (aşağıda `loops.cpp` altındaki tabloya bakın). Sunucu kurulurken `main.cpp` içinde bir kez çağrılır. Hiçbir şey döndürmez.

#### `resume(db::Database &database)`
Yeniden başlatmadan sonra loop'ların belleği gider, ama sahibi onları açık tutmuştu (veritabanında `running = true`). Bu fonksiyon onları yeniden başlatır. Başlangıçta `main.cpp` içinden thread bağlantısıyla bir kez çağrılır. Yan etkiler: veritabanı okuması, yeni Instance'lar, zamanlayıcı girdileri.

#### `apply_plan(const std::string &owner_id)`
Bir hesabın planı ya da bir game jam'in ona ekledikleri değiştikten sonra çalıştırılır. Yeni planın izin vermediği loop'ları durdurur ve hızları düşürür. Çağıranlar: `billing/billing.cpp`, `games/routes.cpp`, `jams/jams.cpp`, `network/homes.cpp`, `site/site.cpp`.

#### `stop_game(const std::string &game_id, const std::string &reason = "the game is stopped")`
Bir oyunun çalışan her loop'unu ve ayrıca oyunun room'larını durdurur. `reason` (sebep), sahibi nedenini görsün diye `last_error` olarak kaydedilir. Çağıranlar: `games/limit.cpp`, `usage/spend.cpp` (sebep "the overage limit is reached"), `games/routes.cpp` (oyun silindi), `network/homes.cpp`.

#### `stop_games_of(const std::string &owner_id)`
Aynısı, bir hesabın her oyunu için (hesap askıya alındı ya da silindi). Çağıranlar: `network/homes.cpp`, `site/users.cpp`.

#### `struct Live`
Bir oyunun loop'larının şu anda ne yaptığı.
- `running` (int, varsayılan 0): kaç loop çalışıyor.
- `memory` (int64, bayt): çalışan loop'ların tuttuğu bellek.
- `ticks` (int64): son tam saniyedeki tüm loop'ların tick sayısı.
- `micros` (int64): son saniyede kodun içinde geçirilen süre; bir milyon, bir tam çekirdek demektir.

#### `live(const std::string &game_id)`
Bir `Live` döndürür. Çağıranlar: `usage/usage.cpp` (iki kez).

#### `meter_memory()`
Çalışan loop'ların son ücretlendirmeden beri tuttuğu belleği ücretlendirir. `main.cpp` içinde periyodik bir görevden çağrılır.

#### `flush_logs(db::Database &database)`
Bekleyen log satırlarını yazar. `main.cpp` içinden iki kez çağrılır: periyodik "loop logs" adımında ve sunucu durduğunda bekleyen sayıları ve log satırlarını yazan `write_waiting` içinde.

### `Ansekai/backend/src/loops/loops.cpp` — host, bütçe ve panel route'ları

Dosya include ve `using` satırlarıyla başlar, ardından sabitler gelir, sonra anonim bir namespace (her şey özel), sonra `ansekai::loops::...` olarak tanımlanan genel fonksiyonlar.

#### Sabitler (global, anonim namespace'ten önce)
Aşağıdaki "Ayarlar, sabitler ve limitler" tablosuna bakın. İsimler: `kMaxSourceSize`, `kMaxNameSize`, `kMaxLoopsInGame`, `kKeptVersions`, `kMaxTickRate`, `kMaxStrikes`, `kThreads`, `kQueue`, `kQueueOfGame`, `kThreadsOfGame`, `kLeastHeld`, `kMostHeld`, `kQuietTurn`, `kMaxWaitingLogs`, `kLogsInSecond`, `kMaxTickBudget`, `kStartBudget`, `kBudgetWindow`, `kStopCheck`, `kStartedMessage`.

#### `struct Instance`
Çalışan bir loop. Alanlar:
- `id`, `game_id`, `name`, `version`: kimlik. `id`, `loops` tablosundaki loop'un uuid'sidir.
- `bytecode`: `shared_ptr<const string>`, cache ile paylaşılan derlenmiş Luau.
- `rate` (atomic int): saniyedeki tick sayısı; panel bunu canlı olarak değiştirebilir.
- `budget_ms` (atomic int): planın tüm oyuna saniyede verdiği milisaniye.
- `machine`: `LoopMachine` (Luau VM). Yalnızca `busy` tutan iş ona dokunabilir.
- `busy`: bir pool işi bu instance üzerinde çalışırken true. Bu, "aynı anda tek tick" kilididir.
- `stopping`: durması istendi; sonraki iş "stop" fazını çalıştırır.
- `started`: "start" fazı denendi.
- `finished`: kalıcı olarak bitti; zamanlayıcı onu bırakır.
- `strikes`: art arda başarısızlıklar (düz int, yalnızca `busy` altında dokunulur).
- `last_tick`: son tick'in zamanı, koda verilen `seconds` (delta time, geçen süre) için kullanılır.
- Sayaçlar: `ticks`, `skipped` (önceki tick hâlâ çalıştığı ya da bütçe bittiği için yapılmayan tick), `errors`, `micros` (kod süresi toplamı), `memory` (bayt), `metered_at` (belleğin zaten ödendiği saat milisaniyesi).
- `log_window`, `log_lines`: log hız sınırı, loop başına saniyede en çok `kLogsInSecond` satır.

#### `struct Budget`
Oyun başına (loop başına değil). `window` (geçerli saniyenin başlangıcı), `micros` ve `ticks` (bu pencerede harcanan), `last_micros` ve `last_ticks` (bir önceki pencere, panelde gösterilir).

#### `using LogLine = ansekai::logs::Line`
Bir log satırı: oyun id'si, loop adı, başarısızlık bayrağı, mesaj.

#### `class Host`
Çalışan tüm loop'lar için zamanı tutar. Gerçek iş pool thread'lerinde yapılır. Üyeler: `mutex_`, `queue_` (vade zamanından instance'a bir `multimap`) ve `running_` (id'den instance'a) üyelerini korur; `wake_` zamanlayıcıyı uyandıran bir condition variable'dır; `budget_mutex_` `budgets_` üyesini korur; `log_mutex_` `logs_` üyesini korur; `pool_` (bir `core::ThreadPool`) ve `timer_` (`schedule` çalıştıran bir `std::jthread`). Kilit sırası: kod bu mutex'lerden ikisini asla aynı anda tutmaz; tek istisna `live()` fonksiyonunun `mutex_` alıp `budget_mutex_` almadan önce onu bırakmasıdır.

#### `host()`
Fonksiyon-yerel static `Host`. İlk çağrı onu oluşturur (ve zamanlayıcı thread'ini ve pool'u başlatır). Her genel fonksiyon tarafından kullanılır.

#### `turn_of(loop_id)` (özel)
Bir loop'un mutex'i, id'sinin hash'ine göre 64 taneden biri. Veritabanının bir loop için söylediği ile çalışan şey birlikte değişir, bir değişiklik diğerinden sonra: `panel_start`, `panel_stop`, `panel_delete`, `put_live`, `apply_plan` ve `give_up` onu tutar. Yoksa sahibi yayımlarken kendi kendine biten bir loop, az önce başlayan sürümün yanına hiçbir şeyin çalışmadığını yazardı.

#### `Host::Host()`
Pool'u `kThreads` thread ve `kQueue` kuyruk boyutuyla kurar; bir oyunun loop'ları `kQueueOfGame` bekleyen adımlık bir şerittir ve aynı anda `kThreadsOfGame` thread alır. Sonra `schedule` çalıştıran zamanlayıcı thread'ini başlatır.

#### `Host::start(shared_ptr<Instance>)`
Bir loop'u `running_` içine koyar ve ilk tick'ini hemen zamanlar. Aynı id'li bir loop zaten çalışıyorsa (yeni bir sürüm yayımlandı), eski instance'ın `stopping = true` olur ve "stop" fazını çalıştırması ("veda etmesi") için hemen kuyruğa alınır, yenisi `running_` içinde onun yerini alır. Zamanlayıcıyı uyandırır. `launch` tarafından çağrılır.

#### `Host::stop(const std::string &id)`
Instance'ı bırakır (`let_go`) ve `running_` içinden çıkarır. Böylece ücretlendirilmesi durur ve panel onu hemen yok olmuş görür; "stop" fazı ise hâlâ pool üzerinde çalışır. Bilinmeyen id: hiçbir şey olmaz.

#### `Host::stop_game(game_id)`, `Host::let_go(instance)` ve `Host::leave(instance)`
`stop_game`, bir oyunun burada çalışan her loop'unu bırakır, veritabanı onlar için ne derse desin. `let_go` bir instance'ı `stopping` olarak işaretler ve şimdi için kuyruğa alır. `leave`, kendi kendine biten bir instance'ı `running_` içinden çıkarır; yerinde başka bir sürüm çalışıyorsa ya da sahibi onu durdurduysa false verir.

#### `Host::set_rate(id, rate)`
Çalışan bir loop'un atomic `rate` değerini değiştirir. Yeni periyot, zamanlayıcı instance'ı yeniden kuyruğa aldığında uygulanır.

#### `clock_milliseconds()`
Steady clock'un epoch'undan bu yana milisaniye. Bellek ölçümü için kullanılır.

#### `meter_instance(Instance &)`
Belleği ücretlendirir: `memory_bytes * elapsed_ms / 1000` (bayt-saniye) değerini `usage::meter().add_loop_memory(game_id, ...)` çağrısına verir. `metered_at` değerini `exchange` ile şimdiye çevirir, böylece iki çağıran (düzenli zamanlayıcı ve loop biterkenki son ücretlendirme) aynı anı iki kez ücretlendirmez. `metered_at` 0 ise (hiç başlamadıysa) hiçbir şey ücretlendirilmez.

#### `Host::meter_memory()`
Çalışan instance'ların listesini `mutex_` altında kopyalar, sonra kilit dışında her biri için `meter_instance` çağırır. Genel sarmalayıcı: `loops::meter_memory`.

#### `Host::find(id)`
Çalışan instance'ı ya da `nullptr` döndürür. `stats_of`, `put_live`, `panel_start`, `apply_plan` tarafından kullanılır.

#### `Host::log(const Instance&, bool failed, string message)`
`kMaxWaitingLogs` dolmadıkça `logs_` içine bir `LogLine` ekler (dolduysa satır sessizce atılır). Thread-safe.

#### `Host::take_logs()`
`logs_` içini boşaltır ve satırları döndürür (`std::exchange`).

#### `Host::put_back_logs(lines)`
Başarısız bir yazmadan sonra satırları `logs_` sonuna geri ekler. Bu arada gelmiş satırların arkasına geçerler ve `kMaxWaitingLogs` altına sığmayan satırlar atılır.

#### `Host::schedule(std::stop_token)`
Zamanlayıcı thread'inin döngüsü. `mutex_` altında: kuyruk boşsa bir girdi bekler; ilk girdi gelecekteyse o zamana kadar (ya da daha erken bir girdi gelene kadar) bekler. Biri vadesi geldiğinde silinir; `finished` olan instance'lar bırakılır. Aksi halde `busy.exchange(true)`: zaten busy ise tick `skipped` içinde sayılır; değilse pool'a, oyunun şeridinde bir `work_in_turn(instance)` işi gönderilir; pool reddederse (kuyruk dolu) `busy` sıfırlanır ve `skipped` sayılır. Sonra bir sonraki vade zamanı `due + period` olarak hesaplanır (period = 1 / rate saniye), böylece hız zaman içinde doğru kalır. Sunucu geride kaldıysa (sonraki zaman zaten geçmişse) şimdiden başlar: kaçırılan tick'ler bilerek kaybedilir. `stopping` olan bir instance `kStopCheck` (5 ms) sonra yeniden kuyruğa alınır; böylece son tick'i hâlâ çalışırken boşuna dönmeden kısa sürede geri gelir.

#### `Host::has_budget(const Instance&)`
Oyunun CPU bütçesini kontrol eder. `budget_mutex_` alır, oyunun `Budget` değerini getirir. Tam bir saniye geçtiyse pencereyi kaydırır: biten pencere `last_*` olur (ama yalnızca iki saniyeden az geçtiyse, değilse sıfırlar: sessiz bir saniye), sayaçlar sıfırlanır. `micros < budget_ms * 1000` döndürür.

#### `Host::spend(const Instance&, micros, tick)`
Oyunun bütçesine süre ekler (`tick` ise bir tick de).

#### `Host::live(game_id)`
Oyunun çalışan instance'larını ve belleklerini `mutex_` altında sayar, sonra pencere tazeyse (iki saniyeden yeni) ve bir şey çalışıyorsa son saniyenin `ticks` ve `micros` değerlerini bütçeden alır. Aksi halde bunlar 0 kalır, çünkü "tick atmayı bırakan loop'lar eski sayılar bırakır".

#### `Host::give_up(instance, reason)`
Bir hatadan sonra son durdurma. "stopped: reason" satırını başarısız olarak loglar. Loop'un sırasında (`turn_of`) `running_` içinden çıkar ve yalnızca hâlâ kayıtlı olan ise veritabanında `running = false, last_error = reason` yapar; böylece yeniden başlatma onu geri getirmez (veritabanı hatası yalnızca `std::cerr`'e yazılır). Veda ederken bozulan eski bir sürüm, şu an çalışan sürümde hiçbir şeyi değiştirmez. Sonra son bellek ücretlendirmesini yapar, makineyi yok eder ve `finished` ayarlar. Çağıranlar: `step` (bellek yetersiz ya da çok fazla strike) ve `work` (kurulum hatası ya da exception).

#### `Host::rest(instance)`
Oyununun kodu bu sunucuda dinleniyor (`core::crashes`). Loop açık kalır: ilk seferde nedeni log'a ve `last_error`'a yazar, sonra her `kRestLook`'ta yeniden bakar. Durdurulmakta olan bir loop hemen biter. Dinlenme bitince ya da bir yönetici onu kaldırınca bir sonraki bakış loop'u başlatır, bu da `last_error`'u temizler.

#### `Host::step(instance, phase, seconds)`
Kodun bir fazını ("start", "tick" ya da "stop") çalıştırır. Adımlar:
1. Bir `Tick` doldurulur: faz, saniye, sayı (şimdiye kadarki tick'ler), hız. Zaman bütçesi "tick" için yarım periyottur (`0.5 / rate`) ve `kMaxTickBudget` (50 ms) ile sınırlanır; diğer fazlar için `kStartBudget` (100 ms).
2. `tick.before_data`, kod veriye ilk eriştiğinde makinenin çağırdığı bir callback'tir. Thread'in bağlantısını alır ve `plugins::step_limits(phase)` ile bir veritabanı `Transaction` (bir ifade, bir satırı beklemesi dahil en çok bir saniye, bir kez gelen "stop" içinde dört saniye sürer) ve bir `realtime::HeldChanges` (commit'e kadar tutulan realtime mesajları) açar. Veriye hiç dokunmayan bir loop transaction için ödeme yapmaz.
3. `machine->step(tick)` Luau kodunu çalıştırır.
4. Sonuç `Done` ise ve bir transaction varsa: commit edilir, sonra tutulan realtime değişiklikleri bırakılır. Commit `DatabaseError` fırlatırsa sonuç `Crashed` olur ("the database refused the changes"), veritabanı yavaş ya da uzaktaysa `waited_for_data` ile. Başka her durumda: transaction ve tutulan değişiklikler bırakılır, bu da geri alır (rollback) ve atar. Sıra önemlidir: bağlantıyı başka bir şey kullanmadan önce sıfırlanırlar.
5. `crashed` = sonuç `Done` de `Failed` de değilse (`Failed`, betiğin temiz bir `fail` çağrısıdır, çökme değil).
6. Bütçe harcanır, `usage::meter().add_tick(...)` çağrılır ve tick'ler için `metrics::tick(...)` çağrılır (zaman aşımına uğradıysa ya da bütçeyi aştıysa yavaş olarak işaretlenir).
7. Bellek saklanır; tick'ler için `ticks` ve `micros` artırılır.
8. Log hız sınırı: bir saniyelik pencere sıfırlanır; betik log satırları ve `fail: code` satırı yalnızca `log_lines < kLogsInSecond` iken geçer.
9. Çökme yoksa: `strikes = 0`, döner. Çökme varsa: `errors++`, hata (başarısız olarak) loglanır. Veritabanı yavaş ya da uzakta olduğu için, ya da veriyi başka bir çalıştırma tuttuğu için kaybolan bir adım (`waited_for_data`) burada biter: bu kodun hatası değildir, strike sayılmaz. Değilse sonuç `OutOfMemory` ise ya da `strikes` `kMaxStrikes` (5) değerine ulaşırsa `give_up` çağrılır.

#### `Host::work_in_turn(instance)`
Pool'un işi. Oyunun thread'lerde hâlâ zamanı olup olmadığını `held_`'e (bir `core::Allowance`) sorar: planın bir saniyelik kod süresinin (`budget_ms`) on katı, `kLeastHeld` (yarım saniye) ile `kMostHeld` (iki, bütün thread'leri) arasında. `kQuietTurn` boyunca sıra almamış bir loop'un (`last_turn`) çizgisi iki katıdır, böylece yoğun olanların yanında sıra alır. Veritabanı beklemeleri burada sayılır, bir thread'i çalışmak kadar tutarlar; `has_budget` yalnızca kodu sayar. Zaman kalmadıysa tick atlanır (`skipped++`). Başlayan ya da duran bir loop her zaman sırasını alır. Sonra `work` çalıştırır ve thread'in ne kadar tutulduğunu `held_`'e söyler.

#### `Host::work(instance)`
Pool thread'inde bir adım. `usage::cpu::Scope` oluşturur (bu thread'in CPU süresini oyun için sayar). Bir try bloğunda:
- İlk seferde (`!started`): oyunun `plugins` erişimini `players::find_access_by_id` ile yükler (yoksa ya da oyun bu sırada durdurulduysa çıkar ve sessizce biter, böylece yeniden başlatılabilir), oyunun kodu burada dinleniyorsa `rest` çağırır ve döner, `LoopMachine(access, name, bytecode)` kurar; `machine->error()` ayarlıysa `give_up` çağrılır ve döner. Değilse belleği kaydeder, `metered_at` ayarlar, "started" loglar, veritabanında `last_error` temizler, `step(..., "start", 0)` çalıştırır.
- `finished` ise ya da makine yoksa: `busy` temizlenir, döner.
- `stopping` ise: "stop" çalıştırılır, son bellek ücretlendirmesi yapılır, makine yok edilir, `finished` ayarlanır, "stopped" loglanır.
- Aksi halde bütçe yoksa: `skipped++`.
- Aksi halde `last_tick` üzerinden `seconds` hesaplanır, `step(..., "tick", seconds)` çalıştırılır.
- Yavaş ya da uzakta olan bir veritabanının `DatabaseError`'ı: `std::cerr`'e bir satır, loop devam eder. Henüz makinesi olmayan `started` sayılmaz, sonraki tick'inde yeniden dener.
- Başka herhangi bir `std::exception`: `give_up`. Sonunda `busy = false`.
Uç durum: hiç başlamamış bir stopping instance, durmadan önce yine de start fazını çalıştırır (çünkü `started` false'tur).

#### `text_field(const json&, const char*)`
Bir anahtarın string değerini döndürür; anahtar yoksa ya da string değilse "" döner.

#### `compiled_limit(int rate, const Plan&)`
`rate` değerini 1 .. min(planın en yüksek tick hızı, `kMaxTickRate`) aralığına sıkıştırır (clamp). Plan, bu dosyanın her yerinde olduğu gibi [`jams::plan_of`](../backend-jams/part-1.md#plan_ofdatabase-game_id)'tan gelir: sahibin planı, bu oyunun game jam'inin ekledikleriyle.

#### `compile_version(Database&, loop_id, version)`
Yayımlanmış bir sürümün bytecode'unu `plugins::compiled` üzerinden, `loop <id> <sürüm>` anahtarıyla döndürür: bütün sunucunun paylaştığı cache'ten ya da `loop_versions.source` derlenerek. Satır yoksa ya da derleme başarısızsa `nullptr` döner. Sürümler yazıldıktan sonra asla değişmez, cache'lemenin güvenli olmasının nedeni budur.

#### `launch(Database&, loop_id)`
Bir loop'u veritabanı satırından başlatır: oyunu, adı, `live_version` ve `tick_rate` değerlerini okur (yalnızca `live_version IS NOT NULL` ise), bytecode'u alır, hızı plana göre sıkıştırılmış ve `budget_ms` plandan gelen bir `Instance` kurar, `host().start` çağırır. Satır yoksa, canlı sürüm yoksa ya da derleme başarısızsa false döner. Çağıranlar: `put_live`, `panel_start`, `resume`.

#### `panel_game(const Request&, game_id)`
Her panel route'u için yetkilendirme. Giriş yapmış bir kullanıcı (`auth::request_user`), uuid biçiminde bir id ve bu kullanıcıya ait bir oyun (`games::find_game(conn, user->id, game_id)`) gerekir. Id'yi ya da `nullopt` döndürür.

#### `stats_of(id)`
Çalışan bir loop için JSON: `ticks`, `skipped`, `errors`, `averageMicros`, `memory`. Çalışmıyorsa `null`.

#### `ANSEKAI_LOOP_COLUMNS` (makro)
Bir loop satırı için SELECT sütun listesi: id, name, tick_rate, running, live_version, last_error, UTC ISO metni olarak updated_at. `loop_json` bunları konuma göre okur.

#### `loop_json(const Row&)`
Loop'un JSON'unu oluşturur: `id`, `name`, `tickRate`, `running`, `updatedAt`, `liveVersion` (ya da null), `lastError` (ya da null), `stats`.

#### `limits_json(const Plan&)`
`{maxLoops, maxTickRate, budgetMs}`.

#### `panel_list` (GET `/api/game/loops?id=<game>`)
Oyunun tüm loop'larını ada göre sıralı, son loop loglarını (`logs::recent(db, "loop", game)`, `name` alanı `loop` olarak yeniden adlandırılır), plan limitlerini ve `dollarsPerMegabyteMinute` değerini (loop belleğinin fiyatı) döndürür. Oyun kullanıcıya ait değilse 404 `game_not_found`.

#### `panel_detail` (GET `/api/game/loop?id=<game>&loopId=<loop>`)
`source`, `graph` (`kumi::graph_json` ile), `savedIsLive` (kaydedilmiş kaynak canlı sürümün kaynağına eşitse true) ve `versions` (en yeni önce: version, createdAt, `kumi` = o sürümün grafı olup olmadığı) ile tek bir loop. Hatalı id'lerde 404 `loop_not_found`.

#### `struct PanelCall`
Bir POST'un ayrıştırılmış gövdesi: `body` (json), `game`, `loop`.

#### `read_panel_call(request, PanelCall&)`
POST route'larının ortak ilk adımı. JSON'u ayrıştırır, JSON içerik türü (`auth::is_json`) ve bir nesne gerektirir (değilse 400 `invalid_request`), oyun sahipliğini `gameId` üzerinden kontrol eder (404 `game_not_found`) ve `loopId` değerinin o oyunun bir loop'una ait uuid olduğunu doğrular (404 `loop_not_found`). Her şey yolundaysa `nullopt`, değilse hata yanıtını döndürür.

#### `code_error(message)`
400 yanıtı `{"error":"code_error","message":...}`.

#### `check_code(game, name, bytecode)`
Kodun yüklendiğini ve bir tick sunduğunu (ve en üst düzeyde veriye ulaşmadığını) doğrulamak için geçici bir `LoopMachine` kurar. Bir `code_error` yanıtı ya da `nullopt` döndürür. Not: access değerini null kontrolü olmadan dereference eder.

#### `panel_create` (POST `/api/game/loops/create`)
Gövde: `gameId`, `name`, `source`, isteğe bağlı `tickRate` (varsayılan 1), isteğe bağlı graf. Kontroller sırayla: JSON, oyun, ad (en çok 64 ve `data::valid_key`) -> 400 `invalid_name`, kaynak boyutu -> 413 `source_too_large`, graf -> 400 `invalid_graph`, tick hızı 1..plan en yüksek -> 400 `invalid_tick_rate`, loop sayısı 50'nin altında -> 403 `too_many_loops`. `db::line_up("loops:" + game)` sonrasında tek bir transaction içinde sayar ve ekler, böylece limit çok istek aynı anda geldiğinde de tutar; 201 `{id}` döndürür. Benzersizlik ihlali 409 `name_taken` verir. Kaynak burada derlenmez.

#### `panel_save` (POST `/api/game/loops/save`)
`source` ve grafı kaydeder (grafsız bir kayıt eskisini korur, `CASE WHEN` ile). Derlemez ve canlı kodu değiştirmez. `{}` döndürür.

#### `put_live(database, call, name, source, optional<int> version)`
Kodu canlıya alır. Derler (başarısızlıkta 400 `code_error`), `check_code` çalıştırır. Sonra loop'un sırasında, tek bir transaction içinde: `version` verilmemişse (bir publish), sonraki numarayı alır, `loop_versions` içine bir satır ekler (loop'un grafını kopyalayarak) ve son `kKeptVersions` (30) sürümden eskilerini siler; sonra `loops.live_version` ayarlanır. Commit'ten sonra loop şu anda çalışıyorsa `launch` çağrılır, böylece yeni kod eskisinin yerini hemen alır (eski durum eski kodla birlikte kaybolur). `{liveVersion}` döndürür. Rollback için `version` mevcut olandır ve yeni satır yapılmaz.

#### `panel_publish` (POST `/api/game/loops/publish`)
Kaydedilmiş adı ve kaynağı okur, `put_live` fonksiyonunu sürüm vermeden çağırır.

#### `panel_rollback` (POST `/api/game/loops/rollback`)
Gövdede tamsayı bir `version` vardır (yoksa 400 `invalid_version`). O sürümün kaynağını bulur (404 `version_not_found`) ve onunla `put_live` çağırır. Not: yukarıda int64 olarak okunan bir değer için `version->get<int>()` kullanılır; çok büyük bir sayı önce hiçbir satırla eşleşmez, bu yüzden 404 ile biter.

#### `panel_start` (POST `/api/game/loops/start`)
Loop'un sırasında şunları kontrol eder: hâlâ var mı (404 `loop_not_found`), aşım limiti (`usage::over_limit` -> 403 `overage_limit`), yayımlanmış mı (409 `not_published`), zaten çalışıyor ve bellekte mi (`{}` döndürür), kaydedilmiş tick hızı plan üstünde mi (403 `tick_rate_over_plan`), çalışan diğer loop sayısı plan en yükseğinde mi (403 `too_many_running`). Sayım ve `running = true` (`last_error` temizlenerek) oyunun aynı sırasında tek bir transaction'dır, sonra `launch` çağrılır.

#### `panel_stop` (POST `/api/game/loops/stop`)
Loop'un sırasında `running = false` ayarlar, `Host::stop` çağırır.

#### `panel_rate` (POST `/api/game/loops/rate`)
Tamsayı `tickRate` 1..60 (400 `invalid_tick_rate`) ve en çok plan en yükseği (403 `tick_rate_over_plan`). Satırı ve çalışan instance'ı günceller.

#### `panel_delete` (POST `/api/game/loops/delete`)
Loop'un sırasında instance'ı durdurur, satırı siler (sürümler muhtemelen foreign key cascade ile onunla gider: belirsiz, şema bu bölümde değil).

#### `panel_test` (POST `/api/game/loops/test`)
Editör metnini gerçek veri üzerinde bir "start" ve bir "tick" için çalıştırır (0.016 s, hız 60, bütçe 100 ms); hiç commit edilmeyen bir transaction ve bir `HeldChanges` içinde, böylece her değişiklik geri alınır. `outcome` ("done", "failed", "timeout", "memory", "crashed"), `message`, `logs`, `micros`, `memory` döndürür. Derleme hataları 400 `code_error` verir. `Done` olmayan ilk fazda durur.

#### `add_routes`
Her şeyi kaydeder, hepsi `RouteMode::Blocking` ile (handler veritabanında bloklanabilir): GET `/api/game/loops`, GET `/api/game/loop` ve `/api/game/loops/` altında POST `create`, `save`, `publish`, `rollback`, `start`, `stop`, `rate`, `delete`, `test`.

#### `resume`
`running` olan ve `live_version` sahibi, oyunu ve kullanıcısı durdurulmamış loop'ları seçer (`games/games.hpp` içindeki `ANSEKAI_GAME_STOPPED("g","u")` makrosu) ve her birini `launch` eder.

#### `apply_plan`
Bu sunucunun bilmediği bir plan için hiçbir şey yapmaz: durdurduğu ve attığı şeyler kendiliğinden geri gelmez. Aksi hâlde sahibin her oyunu için: önce hesabın diskteki önbelleği planın izin verdiğine iner (`cache::shrink_account`). Sonra çalışan loop'ları en eskiden başlayarak dolaşır; `plan.max_loops` sınırını aşanlar `running = false` ve `last_error = 'the plan allows fewer loops'` ile ayarlanır ve durdurulur; diğerleri yeni `budget_ms` değerini alır. Sonra planın en yükseğinin üstündeki her loop hızı veritabanında ve çalışan instance'larda düşürülür.

#### `stop_game`
Önce `rooms::stop_game` (room'lar da kod çalıştırır), sonra oyunun çalışan tüm loop'larını sebeple birlikte `running = false` olarak işaretler ve burada çalışan her birini durdurur (`Host::stop_game`).

#### `stop_games_of`
Sahibin her oyunu için `stop_game` çağırır.

#### `live`, `meter_memory`
Host üzerindeki ince sarmalayıcılar.

#### `flush_logs`
Bekleyen satırları alır ve `logs::write(database, "loop", lines)` çağırır. Fırlatırsa satırlar geri konur ve exception yeniden fırlatılır. false dönerse (ScyllaDB ulaşılamıyor), satırlar geri konur ve sonraki flush'ı bekler.

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
|---|---|---|
| `kMaxSourceSize` | 64 KiB | En büyük kaynak metni |
| `kMaxNameSize` | 64 | En uzun loop adı |
| `kMaxLoopsInGame` | 50 | Bir oyundaki loop'lar (her durumda) |
| `kKeptVersions` | 30 | Tutulan yayımlanmış sürümler |
| `kMaxTickRate` | 60 | Tick hızının kesin üst sınırı (plan daha düşük olabilir) |
| `kMaxStrikes` | 5 | Loop durdurulmadan önce art arda çökmeler |
| `kThreads` | 4 | Loop'lar için pool thread'leri (API'den ayrı) |
| `kQueue` | 1024 | Pool kuyruk boyutu |
| `kQueueOfGame` | 128 | Bir oyunun orada bekleyen adımları |
| `kThreadsOfGame` | 2 | Bir oyunun loop'larının aynı anda aldığı thread |
| `kQuietTurn` | 1 sn | Bu kadar sıra almayan bir loop'un çizgisi iki katıdır |
| `kLeastHeld` / `kMostHeld` | 0,5 sn / 2 sn | Bir oyunun loop'larının bir saniyede tuttuğu thread süresi, beklemeler dahil; arada planın kod süresinin on katı |
| `kMaxWaitingLogs` | 2000 | Flush bekleyen log satırları |
| `kLogsInSecond` | 20 | Loop başına saniyede log satırı |
| `kMaxTickBudget` | 50 ms | Tek bir tick süresinin üst sınırı |
| `kStartBudget` | 100 ms | "start", "stop" ve testler için süre |
| `kRestLook` | 10 sn | Kodu dinlenen bir loop'un, dinlenmenin bitip bitmediğine ne sıklıkta baktığı |
| `kBudgetWindow` | 1 s | Oyun başına bütçenin penceresi |
| `kStopCheck` | 5 ms | Duran bir loop'un yeniden kontrol gecikmesi |
| `kStartedMessage` | "started" | İlk log satırı |
| plan: `max_loops`, `max_tick_rate`, `loop_budget_ms` | `auth::Plan`, `jams::plan_of`'tan | Oyun başına çalışan loop'lar, hız ve saniyedeki ms; bir game jam ilk ikisini yükseltebilir |

## Dikkat edilecek tuzaklar

- `busy`, `machine` etrafındaki tek kilittir. `busy` almış bir iş dışında `machine`'e asla dokunmayın. `give_up` onu işin içinde çalışan `step` içinden sıfırlar, bu yüzden izinlidir.
- Bütçe oyun başınadır, o oyunun tüm loop'ları arasında paylaşılır. Bütçeyi aşan tick'ler ertelenmez, atlanır. Onun yanında oyunun thread'lerde bir zamanı vardır (`held_`), orada veritabanı beklemeleri de sayılır.
- Kaçırılan tick'ler asla telafi edilmez.
- `stopping` instance'lar `schedule` içinden yeniden geçer; stop fazı pool üzerinde çalışır, bu yüzden durdurulmuş bir loop, panel çağrısı döndükten biraz sonra "stopped" loglayabilir.
- `Host::stop` id'yi önce `running_` içinden çıkarır, bu yüzden `stats_of` hemen null bildirir; ama hemen ardından gelen bir `launch`, eskisi stop fazını bitirmeden ikinci bir instance başlatabilir. `Host::start` aynı id durumunu yalnızca eski instance hâlâ `running_` içindeyse ele alır.
- `publish` kaynaklı derleme ya da kod hataları 400'dür, ama daha sonra bulunan hatalar (start fazı) loop'u `last_error` ayarlı olarak durdurur.
- Başarısız bir commit çökme sayılır (bir strike). Adımın limitlerini aşan bir ifade adımı kaybettirir ama strike değildir.
- 2000'den fazla log beklerse sessizce kaybolur, loop başına saniyede 20 satırı aşanlar atılır.
- `panel_create` ve `panel_save` derlemez; yalnızca `publish` ve `test` derler.
- `compile_version` (loop, sürüm) ile cache'ler; mevcut bir sürüm satırını asla değiştirmeyin.
- `check_code` ve `panel_test`, optional değerleri kontrol etmeden dereference eder.
- `ANSEKAI_LOOP_COLUMNS` sırasına `loop_json` ve `panel_detail` içinde indeksle güvenilir (source indeks 7, graph indeks 8).

## Nasıl değiştirilir

1. **Yeni bir panel route'u ekleme** (örneğin "loop'u çoğalt"): `loops.cpp` dosyasının anonim namespace'inde `Response panel_duplicate(const Request&)` yazın, `read_panel_call` ile başlayın ve `add_routes` içinde `add("/api/game/loops/duplicate", panel_duplicate)` ile kaydedin. Route'u panel frontend'inde belgeleyin (bu bölümün dışında).
2. **Bir limiti değiştirme** (en çok loop, tick hızı üst sınırı, tutulan sürümler): `loops.cpp` başındaki ilgili `k...` sabitini düzenleyin. Plana bağlı limitler burada değil, `auth/plans` içinde (`Plan` alanları) durur. Onları `jams::plan_of` ile okuyun, tek başına `find_plan` game jam'leri bilmez.
3. **Loop JSON'una yeni bir alan ekleme**: sütunu `ANSEKAI_LOOP_COLUMNS` SONUNA ekleyin (bu yüzden `panel_detail` içindeki 7 ve 8 indeksleri kaydırılmalıdır) ve `loop_json` içinde okuyun; canlı bir sayaçsa `stats_of` içine ekleyin (önce `Instance` içine bir atomic ekleyin).
4. **Kod için yeni bir faz ya da tick girdisi ekleme**: `plugins::Tick` yapısını genişletin (plugins modülünde), `Host::step` içinde doldurun ve `Host::work` içinden `step` fonksiyonunu yeni faz adıyla çağırın.
5. **Loop'ları yeni bir durumda durdurma** (örneğin yeni bir hesap durumu): bunu tespit eden yerden `ansekai::loops::stop_game(game_id, "reason")` ya da `stop_games_of(owner)` çağırın; Host'a doğrudan dokunmayın.
