# `core` ARCHITECTURE

İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md). Okuma rehberi: [guide/tr/backend-core/README.md](../../../guide/tr/backend-core/README.md) ve [bölüm 1](../../../guide/tr/backend-core/part-1.md).

Dosyalar: `src/core/{allowance,config,disk,ids,json,places,thread_pool,watchdog}.cpp` ve `include/ansekai/core/{allowance,config,disk,ids,json,places,text,thread_pool,watchdog}.hpp`. Namespace `ansekai::core` (watchdog için `ansekai::core::watchdog`).

Kelimeler: **Ansekai** oyun backend'i. **Tsunagi** io_uring ağ motoru (`Loop` ve `Timer` onda). **Kura** Tsunagi üstüne kurulu, callback tabanlı nesne deposu. **main** merkez sunucu, **node** ağdaki başka sunucu, **room** canlı oyun oturumu, **link** bir oyun istemcisinin bağlantısı.

## 1. Parçalar ve nasıl konuşurlar

Birbirini çağırmayan sekiz parça. Onları yalnızca `main.cpp` ve diğer modüller çağırır.

```
                       +-----------------+
 main.cpp -----------> | config          | load_env_file, load_config -> Config
                       +-----------------+
 main.cpp -----------> | watchdog        | run(stop, Config)  --curl--> kendi /api/health
 main.cpp, plugins --> | crashes         | watch; Running, resting --> <depolama yolu>.crashes
                       |                 |                    --unix datagram--> systemd
                       +-----------------+
 http, link, loops,    | thread_pool     | ThreadPool: submit(lane, job)
 rooms, plugins,       +-----------------+
 network, webtransport +-----------------+
 http, link,           | places          | Places: take(ip) -> Place --> limits::source_of
 webtransport          +-----------------+
 loops, rooms -------> | allowance       | Allowance: left(key, a_second, waited), spend(key, micros)
                       +-----------------+
 storage, cache -----> | disk            | thread_loop(), wait_for<T>() --> Tsunagi Loop + Kura
                       +-----------------+
 dışarıdan okuyan      | json            | parse_json, stored_json, too_deep, text_size
 her modül ----------> | ids             | is_uuid
                       +-----------------+
```

`core`'un kendi bağımlılıkları: `watchdog`, `Config` ve libcurl kullanır; `disk.hpp`, `tsunagi/tsunagi.hpp` ve `kura/store.hpp` include eder; `places`, `limits::source_of`'u kullanır; gerisi yalnızca standart kütüphane.

Not: CMake hedefi `ansekai_core` yalnızca bu klasör değil, bütün backend kaynaklarının statik kütüphanesidir. Testler onu linkler.

## 2. Ana veri akışları

Başlangıç:

```
main.cpp
  load_env_file(ANSEKAI_SOURCE_DIR "/.env")   setenv(name, value, 0): gerçek ortam kazanır
  load_config()                                 env_or(...) -> Config; sınırla; doğrula; fırlat
  curl_global_init(...)
  jthread( watchdog::run(stop, config) )
  ... veritabanı, sunucular ...
```

Havuz:

```
submit({"1.2.3.4", "game-1"}, job)          işçi
  kilit                                       kilit; bekle(next_turn() bir lane bulur veya stop)
  dolu mu? (queued_ >= limits_.queue          lane = turns_ içinde grubu < limits_.running çalıştıran ilk lane
   veya lane.size >= limits_.lane             job = lane.front(); group.queued--, group.running++
   veya group.queued >= limits_.group) -> false  lane boşsa sil, değilse turns_.push_back(lane)
  yeni lane? turns_.push_back                 kilidi bırak; try { job() } catch (std::exception)
  işi ekle, group.queued++, queued_++         işi yok et
  kilidi bırak; notify_one                    kilit; group.running--; boş grubu unut
```

Yerler:

```
accept: place = places.take(ip)        source_of(ip): IPv4 olduğu gibi, IPv6'nın /64'ü
          taken >= total veya of[address] >= of_address -> yok: bağlantı geldiği gibi kapanır
          değilse of[address]++, taken++ -> Place, bağlantının nesnesinde durur
bağlantı gider -> ~Place -> of[address]--, taken--
```

Pay (allowance):

```
adımın sırası -> left(oyun, saniyede mikrosaniye)?   taken -= geçen zaman * a_second (0 ile 3 saniyelik pay arası)
              taken >= a_second (bir süredir sıra almamış adım için 2 * a_second) -> hayır: bu adım atlanır
              değilse adım thread'de çalışır -> spend(oyun, thread'in tutulduğu süre)
```

Disk beklemesi:

```
havuz thread'i: loop = thread_loop()   (thread_local Loop, 64 entries)
  wait_for<T>(loop, call):
     call(callback)  -> Kura işi başlatır, döner
     her 1 ms'de Timer (döngüyü uyanık tutar)
     while (!result) loop.wait()    -> callback bu döngüde çalışır, result dolar
     result döner  (değer veya kura::Error)
```

Watchdog:

```
every = WATCHDOG_USEC / 3
döngü: answers(url)?  evet -> answered = true; WATCHDOG=1 gönder
       hayır, hiç cevap almadı, başlangıçtan beri < 5 dk -> WATCHDOG=1 gönder
       hayır, diğer durum -> logla, hiçbir şey gönderme (systemd zaman aşımına uğrar, yeniden başlatır)
       every kadar bekle veya stop
```

## 3. Durum ve nerede yaşar

- Bellek: `Config` nesnesi (`main.cpp`'de yapılır, sonra referansla paylaşılır), `ThreadPool` kuyrukları (`lanes_`, `groups_`, `turns_`, `queued_`), her `Places`'in sayaçları (yerleriyle paylaşılır), her `Allowance`'ın hesapları, `thread_loop` çağıran her thread için bir `thread_local tsunagi::Loop`, watchdog'un `answered` bayrağı ve başlangıç zamanı (`run` içindeki yerel değişkenler).
- Process ortamı: `load_env_file` buraya `setenv` ile yazar.
- Dosyalar: `load_env_file` bir `.env` dosyası okur. Birçok `Config` alanı yoldur (`releases_path`, `release_state_path`, `copies_path`, `release_keys_path`, `update_path`, `os_updates_path`, `members_path`, `storage_path`, `cache_path`); core yalnızca string'i tutar, hiçbirini açmaz.
- Veritabanı: yok. `Config` yalnızca `database_url` string'ini taşır.
- Çalıştırmalar arasında hiçbir şey saklanmaz.

## 4. Thread'ler ve kilitler

- `ThreadPool`: tek bir `std::mutex mutex_`, `lanes_`, `groups_`, `turns_` ve `queued_`'u korur. `std::condition_variable_any ready_` işçileri uyandırır ve `std::stop_token` anlar. İşler kilitsiz çalışır, yani bir iş aynı havuza `submit` çağırabilir. İşçiler `std::jthread`'dir, en son tanımlıdır ki ilk yok edilsin.
- `Places`: iki sayacı için bir mutex; `take`'te ve bir yer giderken bir anlığına alınır. HTTP sunucusunun worker'ları tek bir `Places` paylaşır.
- `Allowance`: hesapları için bir mutex; adımdan önce ve sonra bir anlığına alınır. Bir anahtarın yan yana çalışan adımları, diğerleri sayılmadan önce sormuştur.
- `thread_loop`: kilit yok, thread başına bir döngü. Bir döngü yalnızca kendi thread'inde kullanılmalı.
- `crashes`: `Running` thread'e özel belleğe yazar, sinyal işleyicisi onu okur, zamanı ekler ve tek bir `write` yapar. Dinlenen oyunların ve hesapların listeleri paylaşımlı bir mutex altındadır, kimse dinlenmiyorken bir bayrak onu gereksiz kılar; bir yönetici birini çıkarabilir (`lift`). Bir ölümü bilen bir sürecin kaydı `--` ile biter, böylece sonraki açılış yalnızca yenileri söyler.
- `watchdog::run`: kendi thread'inde çalışır. Yerel bir mutex'i yalnızca condition variable beklemesi için tutar. `Config`'i salt okunur kullanır.
- `load_env_file` `setenv` kullanır; ortamı okuyan başka thread'lerin yanında güvenli değildir. Thread'ler başlamadan önce çağır (`main.cpp` böyle yapar).
- `Config` düz veridir. Başlangıçtan sonra yalnızca okunur.

## 5. Nasıl bozulur, nasıl toparlanır

- `load_config`; hatalı `ANSEKAI_SMTP_SECURITY`, hatalı `ANSEKAI_PADDLE_ENVIRONMENT` veya boş `DATABASE_URL` için `std::runtime_error` fırlatır. Sayısal değişkende sayı olmayan bir değer `std::stoi`/`std::stoll`'dan `std::invalid_argument` veya `std::out_of_range` fırlatır. `main.cpp`'deki çağıran bunu `try` içinde çalıştırır (bölüm 1'e bak).
- Olmayan `.env` yok sayılır.
- `ThreadPool::submit` doluysa `false` döner: çağıran "meşgul" demeli. `std::exception` fırlatan bir iş `std::cerr`'e yazılır ("a job failed: ...") ve işçi devam eder. Başka tür fırlatılırsa process ölür.
- Havuz kapanışı: yıkıcı `std::jthread` vektörünü temizler; bu stop ister ve join eder. İşçinin beklemesi stop'ta predicate'i döndürür, yani `next_turn` iş bulduğu sürece işçiler iş almaya devam eder, bulamayınca çıkar. Dolayısıyla kuyruktaki işler çalıştırılır; oysa header yorumu bırakıldıklarını söylüyor. Hiç bitmeyen bir iş kapanışı bloke eder.
- `wait_for`'un zaman aşımı yok: Kura hiç cevap vermezse thread sonsuza dek bekler.
- Watchdog: `NOTIFY_SOCKET` veya `WATCHDOG_USEC` yoksa hemen döner. Başarısız soru; bağlanma hatası veya 10 sn zaman aşımıdır (`kAskSeconds`); her HTTP durumu cevap sayılır. İlk cevaptan sonra tek bir başarısız soru kalp atışı göndermemek demektir; systemd de servisi yeniden başlatır (`WatchdogSec` ayarlıysa). `notify` bütün soket hatalarını yok sayar.

## 6. Güvenlik sınırları

- Core kimseyi doğrulamaz. Process ortamına ve `.env` dosyasına güvenir (ikisini de sunucuyu çalıştıran kişi yönetir).
- `Config` sır taşır (`google_client_secret`, `smtp_password`, `ses_secret`, Paddle anahtarları, `aws_secret_access_key`, `frontend_secret`, `setup_token`, `metrics_token`, `network_key`, `scylla_password`). Core bunları loglamaz; watchdog yalnızca aralığını ve sabit bir hata satırını yazar.
- `admin_second_step` (`ANSEKAI_ADMIN_SECOND_STEP`, varsayılan true, yalnız tam olarak `false` metni kapatır) admin tarafı açılmadan önce her adminin ikinci adım kurmasını ister; e2e testleri kapatır. `secret_key_path` (`ANSEKAI_SECRET_KEY_FILE`, varsayılan `/etc/ansekai/secret.key`) veritabanındaki sırları (`site_settings`, `network_members` içindeki node sırları, admin doğrulayıcı sırları) kilitleyen anahtarın dosyasını gösterir; core yalnız yolu tutar, dosyayı `site::secrets::configure` okur.
- `parse_json` en çok 64 seviyeli bir metin alır, geri kalan her şey değer olmadan atılır. Gövdeler, soket mesajları, token'lar ve diğer sunucuların cevapları ondan geçer.
- `start_of` bir metni bütün bir harfte keser. Başka sunucuların ve oyun kodunun metinleri `substr`'dan değil ondan geçer: yarım bir harf, içine girdiği JSON'u ya da satırı durdurur.
- `is_uuid` bir id'yi yalnız küçük harfle tanır; böylece bellekte id'siyle bulunan hiçbir şey iki kez durmaz.
- Core'un yaptığı kontroller: SMTP kipi ve Paddle ortamı değerleri beyaz listeyle sınırlı; `DATABASE_URL` dolu olmalı; zamanlayıcılar alt sınıra çekilir. `ANSEKAI_MAIL_TEST` burada yalnız okunur; `game_mail::configure`, `.test` altındaki bir ad ve bu makinenin bir adresi dışında hiçbir şeyi kabul etmez. `ANSEKAI_SES_` ayarları da burada yalnız okunur: hepsinin dolu olup olmadığını `game_mail::ses::configured` söyler, biri eksikse bizim adreslerimiz kapalı kalır.
- `Places`, bir adresin ve hepsinin birlikte bir portta kaç bağlantı açık tutabileceğini sınırlar; dosya tanımlayıcıları dosyalara ve veritabanına da kalır.
- Kontrol olmayanlar: portlar `std::stoi` sonucundan `static_cast<uint16_t>` ile çevrilir, yani 65535'ten büyük değer taşar (unclear: başka kodun bunu denetleyip denetlemediği). Boolean ayarlar tam metin eşleşmesidir (`true`/`false`).
- Watchdog yalnızca sunucunun kendi adresini ve portunu sorar, yerel bir HTTP isteğidir. Cevabın gövdesi atılır.
- `ANSEKAI_INSECURE_LINK` ve `ANSEKAI_INSECURE_NETWORK` geliştirici makinesi anahtarlarıdır ve `Config`'te durur; kontroller onları kullanan modüllerdedir.

## 7. Performans sınırları

- `ThreadPool`: `PoolLimits` ile sınırlı: toplamda `queue`, şerit başına `lane`, grup başına `group` bir grubun thread'leri için `running` ve bir şeridin thread'leri için `lane_running` (0, ayrı bir limit yok demek). Şeritsiz bir işin yalnızca kuyruk limiti vardır. Çağıranlarda görülen örnekler (bölüm 1'e bak): HTTP ve link bir oyuna thread'lerin yarısını ve kuyruğun çeyreğini verir; plugins arka plan havuzu 4 thread, kuyruk 1024, şerit 256; uzak veri havuzu 8 thread, kuyruk 1024. Bir işçiyi uzun bloke eden iş verimi düşürür; aynı havuzdaki başka işleri bekleyen işler kilitlenebilir.
- `wait_for`: uyanık tutma zamanlayıcısı yüzünden her 1 ms'de uyanır; yani bekleyen thread işlemci açısından bedava değil. Döngü boyutu thread başına 64 io_uring girişi.
- `submit` bütün havuz için tek bir kilit kullanır. İş başına `std::unordered_map` ve `std::deque` maliyeti küçük.
- Watchdog: soru başına bir curl handle, systemd süresi başına üç soru.
- `cache_memory` ondalık megabayt çarpı 1.000.000 olarak okunur.

## 8. Nasıl test edilir

- `backend/tests/shares_test.cpp`: `a_second_of_threads` (saniyesini alan geri ödenene kadar bekler, çok yavaş tek bir adım en çok üç saniyeye mal olur, unutulan anahtar baştan başlar).
- `backend/tests/thread_pool_test.cpp`: `lanes_take_turns` (bir şeridin seli diğerlerinin önüne geçmez: sıra `flood 1, quiet, other, flood 2, flood 3`) `lane_limit` (bir şerit payında durur, diğer şeritler yine girer, şeritsiz işler kuyruk dolana kadar girer), `group_limits` (bir grubun on şeridi dört thread'in ikisini alır ve kuyruktaki payı dolar; başka bir grup yine hemen çalışır) ve `lane_threads` (bir şerit dört thread'in ikisini alır, grubunun başka bir şeridi yine çalışır). `ANSEKAI_CHECK` kullanan düz `main()`. `ansekai_add_test(thread_pool_test thread_pool_test.cpp)` ile kayıtlı.
- `backend/tests/e2e/alerts.py` `test_watchdog`: sahte bir `NOTIFY_SOCKET` ve `WATCHDOG_USEC=3000000`; iki `WATCHDOG=1` datagramı bekler.
- `backend/tests/e2e/faults.py`: veritabanı uzak kalan bir başlangıç, `WATCHDOG_USEC` ayarlı; 20 sn'den kısa sürede "startup failed" ile çıkmalı, watchdog'a takılıp asılmamalı.
- `backend/tests/crashes_test.cpp`: bir abort, bir sinyal, dışarıdan gelen bir sinyal ve dolu bir yığınla gerçekten ölen süreçler ve sonraki açılışın onlardan bildiği.
- `backend/tests/http_test.cpp`: `parse_json`'un derinlik sınırı, string içindeki parantezler ve `stored_json`.
- `Config`, `wait_for` ve `thread_loop`: doğrudan birim testi yok (unclear: gerçek sunucu ve depolama başlatan e2e çalıştırmaları dışında başka bir test onlara dokunuyor mu). `config.hpp`'yi include eden tek birim testi `auth_test.cpp`.

## 9. Nasıl eklenir / değiştirilir

1. **Yeni ayar.** `config.hpp`'de `Config`'e bir alan ekle (`load_config` doldurmuyorsa orada varsayılan ver). `config.cpp` içinde `load_config`'e `config.x = env_or("ANSEKAI_X", "default");` ekle, sayılar için `std::stoi` ve `std::max` kullan. Gerekirse sonda doğrulama ekle. Değişkeni deploy betiklerine ekle (bu modülün dışında). Davranış önemliyse bir e2e veya birim kontrolü ekle.
2. **Yeni Paddle alanı.** `Config::PaddleAccount`'a ekle ve `load_config` içindeki döngüye `account->field = read("FIELD");` satırı ekle.
3. **Havuz kullan.** `ThreadPool pool(threads, queue_limit, lane_limit);` `if (!pool.submit(game_id, job)) { /* meşgul */ }`; bir oyunu çok istemci paylaşıyorsa `PoolLimits` ve `Lane{address, game_id}`. İşleri kısa tut, kendi hatalarını yakalasınlar.
4. **Sıradan thread'den Kura çağır.** `auto &loop = thread_loop(); auto result = wait_for<T>(loop, [&](kura::Callback<T> done){ store.op(loop, ..., std::move(done)); });` ve `result`'ı kontrol et. Bir şey döndürmeyen işlemler için `kura::DoneCallback` ve `void` kullan. Asla bir döngü thread'inde değil.
5. **Watchdog'u değiştir.** `watchdog.cpp`'yi düzenle: `kAskSeconds`, `kStartAtMost`, `run` içindeki URL kurulumu, `do` gövdesindeki bildirim kararı. Route `src/site/alerts.cpp` içinde.
6. **Yeni bir JSON metni oku.** Dışarıdan gelen için `core::parse_json(text)`, sonra `is_object()` denetimi. Veritabanındaki bir değer için `core::stored_json(text)`. İkisinde de `json::parse` çağırma.
7. **Eski yorumları düzelt.** `~ThreadPool` header yorumu (kuyruktakileri bırakır) ve `config.hpp`'de `spend_check_seconds` üzerindeki ikinci yorum (`billing_check_seconds`'ı anlatıyor) yanlış; yalnızca yorumu değiştir, sonra rehberi güncelle.
