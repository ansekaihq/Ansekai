# backend-core — bölüm 1: yapılandırma, disk yardımcısı, JSON, kimlikler, iş parçacığı havuzu, watchdog

## Bu bölüm nedir

Ansekai bir oyun backend'idir: oyun istemcilerinin (Godot, Unity, web, native) bağlandığı bir sunucu ve oyunları yapan kişiler için bir web paneli. Backend bir C++ programıdır. Bu modül, `backend-core`, backend'in geri kalanının üzerine kurulduğu küçük temel katmandır. Birbirinden bağımsız sekiz parçası vardır:

- **Config (yapılandırma)**: sunucunun tüm ayarlarını tutan tek bir struct (`Config`) ve onu ortam değişkenlerinden (`load_config`) ve bir `.env` dosyasından (`load_env_file`) dolduran kod.
- **Disk yardımcısı**: normal bir iş parçacığının (thread) **Kura**'yı çağırıp cevabı beklemesini sağlayan yol. Kura, projenin nesne deposudur (diskteki dosyalar ve blob'lar). Kura, io_uring tabanlı ağ/IO motoru olan **Tsunagi**'nin üzerine kuruludur ve Tsunagi callback'lerle ve bir `Loop` (olay döngüsü, event loop) ile çalışır. Normal bir thread'in döngüsü yoktur; bu bölüm her thread'e bir döngü ve callback tetiklenene kadar bekleyen bir yardımcı verir.
- **ThreadPool (iş parçacığı havuzu)**: sınırlı bir kuyruğu, "şeritleri" (lane; örneğin bir oyunun her adresi için bir şerit) ve şerit "grupları" (group; örneğin oyun başına bir grup) olan bir işçi thread havuzu. Böylece meşgul bir oyun ya da adres diğerlerini aç bırakamaz.
- **Places (yerler)**: açık bağlantıları adrese göre ve toplamda sayar. Bağlantı açılırken bir `Place` alır, giderken geri verir.
- **Allowance (pay)**: her anahtarın, örneğin bir oyunun, paylaşılan thread'lerden bir saniyede alabileceği zaman. Loop'lar ve odalar her adımdan önce ona sorar.
- **Watchdog (bekçi)**: sunucunun kendi `/api/health` adresine soru soran ve systemd'ye "yaşıyorum" diyen bir thread. Sunucu donarsa systemd onu yeniden başlatır.
- **JSON**: dışarıdan gelen her JSON metninin geçtiği okuyucu ve daha önce kaydedilmiş değerlerin okuyucusu.
- **Kimlikler**: sunucunun bir id için tek denetimi.

Burada kullanılan bazı kelimeler. **main**, bir sunucu ağının merkezi sunucusudur; **node** aynı ağdaki başka bir sunucudur. Her sunucu (main ya da node) aynı programı çalıştırır. **Room** (oda), bir sunucudaki canlı bir oyun oturumudur. **Plugin**, bir oyun geliştiricisinin yüklediği ve sunucunun çalıştırdığı bir Luau betiğidir. **Link**, bir oyun istemcisinin sunucuya bağlantısıdır (`link_*`, `tcp_port`, `udp_port` ayarları). **Member** (üye), ağdaki herhangi bir sunucudur. Bu bölüm için bunların hepsini bilmek gerekmez, ama config yorumları bu kelimeleri kullanır.

## Baştan sona nasıl çalışır

```
process start (src/main.cpp)
  |
  |-- load_env_file(<source dir>/.env)   put KEY=VALUE lines into the environment
  |        (values already in the real environment win)
  |-- load_config()                      read env -> Config, validate, throw if wrong
  |-- ... configure other modules with Config ...
  |-- std::jthread( watchdog::run(stop, config) )   starts early, so slow migrations count as "starting"
  |-- ... database, HTTP server, link server, loops ...
  |
  |   anywhere in the server:
  |     ThreadPool pool(threads, {.queue, .lane, .group, .running})
  |     pool.submit({"address", "game"}, job)  -> true (queued)  /  false (queue, lane or group full)
  |     worker thread: next lane in turn whose group has a thread left, run one job, lane goes to the back
  |
  |     Places places(of_address, total)
  |     connection.place = places.take(ip)     -> empty: close it   (given back when the connection goes)
  |
  |   storage / cache modules, on a pool or ticker thread:
  |     loop = thread_loop()                       (one Tsunagi Loop per thread)
  |     result = wait_for<T>(loop, [&](callback){ store.some_call(loop, ..., callback); })
  |     -> blocks this thread until Kura answers
  v
SIGTERM/SIGINT -> stop_token fires -> watchdog thread wakes and ends; ThreadPool destructor joins workers
```

Başlangıçta sıra önemlidir: `load_env_file`, `load_config`'ten önce çalışmalıdır, çünkü `load_config` yalnızca ortamı okur. `load_env_file` zaten ayarlı bir değişkenin üzerine asla yazmaz; bu yüzden gerçek bir ortam değişkeni (örneğin systemd'den gelen) `.env` dosyasını yener.

## Dosyalar

### `Ansekai/backend/include/ansekai/core/config.hpp` — Config struct'ı ve iki yükleyici bildirimi

Bu başlık dosyası, her ayar için bir alanı olan düz bir struct olan `ansekai::core::Config`'i tanımlar ve iki fonksiyon bildirir. Varsayılan değeri olan alanların (`= 30`) varsayılanı struct'ın içindedir. Olmayanlar (örneğin `port`, `secure_cookies`, `tls_port`) struct tarafından başlatılmaz. Hepsi her zaman `load_config` tarafından atanır; bu yüzden elle bir `Config` kurulacaksa hepsi ayarlanmalıdır (belirsiz: bu modüldeki hiçbir kod, bunların ayarsız okunmasına karşı koruma sağlamaz).

#### `struct Config`
Tüm sunucu ayarlarını tutar. `main.cpp` içinde `load_config()` ile bir kez oluşturulur, sonra birçok modüle (ağ, odalar, faturalama, mail, site, watchdog...) referansla verilir. Kodun yalnızca bu modülün dokunduğu alanları anlatılır; diğer modüllerin onlarla ne yaptığı bu bölümün dışındadır. Alan alan, onu dolduran ortam değişkeniyle birlikte (varsayılanlar için aşağıdaki `load_config` bölümüne bakın):

Veritabanı
- `database_url` (`DATABASE_URL`): PostgreSQL bağlantı dizesi. Zorunlu.
- `database_timeout_seconds` (varsayılan 30): bundan uzun süren sorgu vazgeçer; böylece takılmış bir veritabanı işçileri sonsuza kadar tutamaz.
- `database_wait_seconds` (varsayılan 60): başlangıçta, sunucuyla birlikte yeniden başlayan bir veritabanını (örneğin bir PostgreSQL güncellemesinden sonra) bu kadar bekler.

Web sunucusu ve genel adres
- `address`, `port`: HTTP sunucusunun dinlediği yer. Watchdog da `/api/health`'e sormak için bunları kullanır.
- `public_url`: sitenin genel adresi.
- `secure_cookies`: çerezlere secure bayrağı konup konmayacağı.

Google ile giriş
- `google_client_id`, `google_client_secret`: OAuth kimlik bilgileri.
- `google_token_url`: kodların değiştirildiği adres.
- `google_keys_url`: oyuncuların Google ID token'larını doğrulayan anahtarların geldiği adres.

itch.io, [game jam'ler](../backend-jams/part-1.md#itchio) için
- `itch_url`: itch.io sayfalarının adresi.

TLS ve link portları
- `tls_certificate`, `tls_key`: TLS için dosyalar. Boş olursa TLS portu kapalı kalır.
- `tls_port`: TLS portu.
- `webtransport_port`: tarayıcılardaki odalar için UDP portu (WebTransport). Ayarlanmazsa TLS portuyla aynı numara; 0 kapalı tutar.
- `link_address`: oyun "link" sunucusunun adresi.
- `tcp_port`, `udp_port`: link portları.
- `insecure_link`: TLS olmadan anahtar verir. Yalnızca geliştiricinin makinesi için.
- `address_limit`: bir adresin oyuncuların her portunda (HTTP ve TLS, TCP üzerinden link, WebTransport) aynı anda tuttuğu bağlantı. HTTP'de bu makinenin bağlantıları, örneğin Caddy'ninkiler, sayılmaz.
- `socket_quiet`: ping'e cevap vermeyen bir WebSocket'in kaç saniye sonra kapandığı. Bunun üçte biri geçince sorulur.
- `admin_second_step`: admin tarafı açılmadan önce her admin ikinci adım (TOTP) kurmalıdır; tarafı açmak ve kritik işler de kodları sorar. Varsayılan true; testler hepsini kapatır.
- `secret_key_path`: veritabanındaki sırları (`site_settings`, `network_members` içindeki node sırları, admin doğrulayıcı sırları) kilitleyen anahtarın dosyası (64 hex harf). Varsayılan `/etc/ansekai/secret.key`. Core yalnız yolu tutar; dosyayı `site::secrets::configure` okur.

Panel ve site
- `login_enabled`: false olursa panele giriş ve kayıt kapanır; zaten açık olan oturumlar çalışmaya devam eder.
- `site_limit`: tek bir adresten siteye ve panele dakikada gelebilecek istek sayısı. Oyunların limitlerini kendi geliştiricileri belirler.
- `auth_limit`: bunların içinden kaçının giriş, kayıt ya da kod gönderme isteği olabileceği; çünkü her biri ya bir parolayı hash'ler ya da mail gönderir.

Dosyalar ve önbellek
- `storage_path`: Storage modülünün dosyaları için klasör. Boşsa backend'in kendi `storage` klasörü.
- `cache_path`: disk önbelleği için klasör. Her başlangıçta boşaltılır. Boşsa backend'in `cache` klasörü.
- `cache_memory`: bu sunucudaki tüm oyunların önbelleklerinin paylaştığı bellek miktarı (bayt).

Sunucu ağı
- `network_key`: bir katılım kodu. Yeni bir sunucu, kurulum sayfasını beklemek yerine ilk başlangıcında onunla katılır.
- `node_name`: diğerlerinin bu sunucuya nasıl ulaştığı. Boşsa genel URL'nin host'u.
- `gossip_address`, `gossip_port`: üyeler birbirini burada UDP ile izler (gossip = üyelerin birbirine kimin hayatta olduğunu söylemesi). Adres boşsa link adresi kullanılır.
- `peer_port`: üyeler bu sunucuyu burada TCP ve QUIC ile çağırır. 0 onları yalnızca HTTP'de bırakır.
- `region`: bu sunucunun bulunduğu yer. Yeni bir oyun bir bölge seçer ve o bölgedeki bir sunucuda kalır.
- `insecure_network`: üyelerin düz HTTP üzerinden konuşmasına izin verir. Yalnızca geliştiricinin makinesi için.
- `frontend_secret`: bu makinedeki Caddy'nin (reverse proxy) ve panelin gönderdiği bir sır. Yalnızca bunu taşıyan bir istek ziyaretçisini adlandırabilir ya da "bu makine" sayılabilir.
- `setup_token`: ayarlıysa kurulum bunu sorar. `install.sh` üretir ve sunucuyu kurana gösterir; makinenin her kullanıcısı panelin portuna ulaşır, bunu yalnızca o kişi bilir.
- `metrics_token`: `/metrics` (Prometheus) için bir bearer token. Boşsa yalnızca bu makine girebilir.

Zamanlayıcılar (hepsi saniye cinsinden, testler bunları kısa yapar)
- `status_minute_seconds`: durum sayfasının "bir dakikası"nın ne kadar sürdüğü.
- `metrics_minute_seconds`: grafiklerin "bir dakikası"nın ne kadar sürdüğü.
- `keep_deleted_seconds`: silinen bir dosyanın baytlarının diskte ne kadar kaldığı, iki gün; böylece daha önce alınmış bir veritabanı yedeği onları hâlâ bulur.
- `file_check_seconds`: dosyaların veritabanıyla ne sıklıkta karşılaştırıldığı, günde bir.
- `guest_sweep_seconds`: boşta kalan misafir hesapların ne sıklıkla silineceği.
- `rollout_check_seconds`: main'in kendi rollout'una ne sıklıkla baktığı.
- `update_empty_seconds`: güncellenen bir sunucudaki boş bir oda bu süre sonra kapanır.

Sürümler ve güncellemeler (diskteki yollar)
- `releases_path`: bu sunucunun sahip olduğu sürüm paketleri. Üyeler bunları buradan alır.
- `release_state_path`: `release.sh`'nin buraya kurduğu şey (manifest'i ve gördüğü sıra numaraları).
- `copies_path`: `ansekai-backup`'ın, saklayan üyeler için bıraktığı, bu sunucunun kilitli kopyaları.
- `copy_token_path`: `ansekai-backup`'ın depodaki dosyaları okurken yazdığı token.
- `root_path`: root'un bu makinenin şu an sunucu olmadığını söylediği yer (`restoring`, `moved`).
- `life_check_seconds`: bu sunucunun, artık başka bir makinede yaşayıp yaşamadığını kendi adına ne sıklıkla sorduğu.
- `release_keys_path`: kök anahtarla imzalanmış sürüm anahtarları listesi.
- `root_key_path`, `office_path`, `office_check_seconds`: kök anahtarın açık yarısı, main'in parayla ne yaptığını sayan dosya ve bir main'in diğerlerine ne sıklıkta sorduğu.
- `update_path`: `release.sh` güncellemeyi buradan ister ve bu sunucu kaç odanın kaldığını buradan bildirir.
- `os_updates_path`: `ansekai-os-check`, sistemin kaç güvenlik güncellemesinin beklediğini buraya yazar.
- `members_path`: diğer üyelerin adresleri. `ansekai-firewall`, gossip'i ve üye çağrılarını yalnızca bu adreslere açar.

ScyllaDB (kullanım ve loglar için çoğaltılmış veritabanı)
- `scylla_hosts`: boşsa loglar bu sunucuda kalır ve kullanım ağın main'i üzerinden paylaşılır.
- `scylla_port`, `scylla_keyspace`, `scylla_replication` (her datacenter'da her satırın kopya sayısı, gerçek bir cluster için 3), `scylla_datacenter` (boşsa sürücü seçer).
- `scylla_user`, `scylla_password`: kümenin girişi; Ağ sayfasında yazılan ondan önce geçerlidir. Kullanıcının keyspace'i ve tablolarını yapma hakkı olmalıdır.
- `scylla_ca`: kümenin sertifikasını imzalayan sertifikanın PEM dosyası, TLS'yi açar. Bu küme için yapılmış bir CA kullanın.

Mail
- `smtp_host` (boşsa mail gönderilmez), `smtp_port`, `smtp_security` (`starttls`, `tls` ya da `none`), `smtp_username`, `smtp_password`, `mail_from`, `mail_reply_to` (boşsa cevaplar gönderene gider).
- `mail_test_server`: yalnız testler için. Oyunların maillerinin, bu makinede `.test` altındaki tek bir adla gittiği mail sunucusu. `game_mail::configure` kontrol eder (bkz. [game_mail](../backend-game-mail/part-1.md#guardhpp-ve-guardcpp-bir-bağlantı-nereye-gidebilir)).
- `ses_region`, `ses_key_id`, `ses_secret`, `ses_domain`, `ses_set`, `ses_queue`: oyunların `isim@ansekai.games` gibi bizim adreslerimizden giden mailleri için Amazon SES. Bölge, yalnızca bu alan adından mail atabilen ve kuyruğu okuyabilen bir anahtar, alan adı, configuration set ve maillere ne olduğunu söyleyen kuyruğun adresi. Bunları sadece main kullanır, node maillerini main'e verir. Ya hepsi ya hiçbiri: biri eksikse bu adresler kapalıdır. `deploy/ses.sh` AWS'deki her şeyi kurar ve satırları yazdırır (bkz. [Addresses for games](../../../deploy/README.md#addresses-for-games)).
- `ses_url`: yalnız testler için, Amazon'un yerine kendi sunucuları.

Paddle (ödeme sağlayıcısı)
- `paddle_environment`: `sandbox` ya da `production`; admin tarafında admin birini seçene kadar kullanılan ortam.
- `paddle_api_url`: boşsa ortamın gerçek API'si. Testler sahte bir tane verir.
- `paddle_sandbox`, `paddle_production`: her biri bir `PaddleAccount`.
- `billing_usage_seconds` (varsayılan 600): main'in ücretlendirilecek bir ay için ne sıklıkla baktığı.
- `billing_check_seconds` (varsayılan 3600): Paddle'a kendisinin ne sıklıkla sorduğu; hiç gelmemiş bildirimleri ve dönemi geçmiş abonelikleri bulmak için. (Başlık dosyasında `spend_check_seconds`'ın yanındaki yorum bu metni yanlışlıkla taşıyor; bkz. Dikkat edilecekler.)
- `billing_week_seconds` (varsayılan 7 gün): bir planın üzerindeki kullanımın ne sıklıkla ücretlendirildiği.
- `spend_check_seconds` (varsayılan 30): her sunucunun oyunlarının kullanımını aşım limitleriyle ne sıklıkla karşılaştırdığı.

Operasyon sayfası ve maliyetler
- `aws_access_key_id`, `aws_secret_access_key`: yalnızca maliyetleri okuyabilen bir anahtar (`ce:GetCostAndUsage`). Boşsa EC2 maliyetleri kapalı kalır.
- `operations_url`: boşsa GitHub'a, mağazalara ve AWS'ye ulaşır. Testler hepsi için tek bir sahte sunucu verir.
- `operations_seconds` (varsayılan 6 saat): main'in mağazalara ne sıklıkla baktığı.
- `costs_seconds` (varsayılan 24 saat): AWS'ye ne sıklıkla sorduğu. Her sorgu bir sent tutar.
- `store_grace_seconds` (varsayılan 24 saat): bundan uzun süre geride kalan bir mağaza uyarı verir, çünkü mağaza incelemesi biraz zaman alır.

#### `struct Config::PaddleAccount`
İç içe struct. Bir ortam için bir Paddle hesabı. Alanlar:
- `api_key`: boşsa bu ortam kapalı kalır.
- `webhook_secret`: `/api/billing/paddle`'ı çağıran bildirim hedefinin sırrı.
- `client_token`: tarayıcıdaki Paddle.js için; yalnızca ödeme (checkout) açabilir.
- `prices`: virgülle ayrılmış `plan:interval:price_id` dizesi, örneğin `studio:month:pri_01...`. Yalnız 1.25.0'dan önceki sunucular için: ilk başlangıç onu veritabanına alır (`prices::take_over`), ondan sonra hiçbir şey okumaz.
- `usage_product`: bir planın üzerindeki kullanımın altında ücretlendirildiği ürün.
İki örnek vardır: `paddle_sandbox` (denemek için) ve `paddle_production` (satmak için). Admin ikisi arasında geçiş yapar.

#### `void load_env_file(const std::string &path)` (bildirim)
KEY=VALUE satırlarını işlemin ortamına okur. Gerçek değerler kazanır. Eksik dosya sorun değildir. `config.cpp` içinde tanımlıdır.

#### `Config load_config()` (bildirim)
Ortamı bir `Config`'e okur. Zorunlu bir şey eksikse ya da geçersiz bir şey bulunursa `std::runtime_error` fırlatır. `config.cpp` içinde tanımlıdır.

### `Ansekai/backend/include/ansekai/core/disk.hpp` — thread başına Tsunagi döngüsü ve Kura çağrıları için engelleyen bekleme

`tsunagi/tsunagi.hpp` (io_uring motoru) ve `kura/store.hpp` (nesne deposu) dosyalarını içerir. Kura'nın fonksiyonları asla bloklamaz: bir callback ve bir `tsunagi::Loop` verirsiniz, çağrı hemen döner, döngü callback'i sonra çalıştırır. Normal thread'ler (havuz işçileri, ticker'lar) düz bir "çağır ve cevabı al" tarzı ister. Bu başlık dosyası onu sağlar.

#### `tsunagi::Loop &thread_loop()` (bildirim)
Çağıran thread'e ait döngüyü döndürür. `disk.cpp` içinde tanımlıdır.

#### `template <typename Value> std::expected<Value, kura::Error> wait_for(tsunagi::Loop &loop, const std::function<void(kura::Callback<Value>)> &call)`
Bir Kura çağrısı çalıştırır ve cevabı gelene kadar mevcut thread'i bloklar.

- Parametreler: `loop`, Kura çağrısının kullanacağı döngüdür (normalde `thread_loop()`). `call`, bir Kura callback'i alan ve Kura işlemini onunla başlatması gereken bir fonksiyondur. `Value`, işlemin döndürdüğü şeydir (yalnızca "bitti" diyen işlemler için `void` kullanın; o durumda çağıranlarda callback türü `kura::DoneCallback` olur).
- Dönüş: `std::expected<Value, kura::Error>`: başarıda değer, aksi halde Kura hatası.
- Nasıl: `result` adında boş bir `std::optional` oluşturur, `result`'ı dolduran küçük bir callback ile `call`'ı çağırır, her 1 milisaniyede bir tetiklenen ve hiçbir şey yapmayan bir `tsunagi::Timer` oluşturur, sonra `result` bir değer alana kadar `loop.wait()` döngüsünde bekler.
- Timer neden var: kod yorumuna göre başka bir döngüden yapılan post bir döngüyü uyanık tutmaz, ama bir timer tutar. Timer olmazsa `loop.wait()`, onu uyandıracak hiçbir şey olmadan uyuyabilir.
- Yan etkiler: thread bloklanır ve döngü çalışır. Timer, fonksiyon döndüğünde yok edilir. Beklemenin zaman aşımı yoktur: Kura hiç cevap vermezse sonsuza kadar bekler.
- Çağıranlar (grep ile kontrol edildi): `src/storage/storage.cpp` (depoyu açma, bucket oluşturma, sayma, yazma, silme, nesneleri sıkıştırma). `src/cache/cache.cpp` da `wait_for` çağırır (nesneleri silme, sayma, yazma, depoyu açma, bucket oluşturma).
- Küçük örnek:
```cpp
auto &loop = ansekai::core::thread_loop();
auto removed = ansekai::core::wait_for<void>(loop, [&](kura::DoneCallback done)
{
    store().remove(loop, kBucket, object, std::move(done));
});
if (!removed) { /* removed.error() is a kura::Error */ }
```
- Sınır durumları: `wait_for`'a verilen döngü, Kura çağrısının kullandığı döngüyle aynı olmalı ve çağıran thread'e ait olmalıdır; yoksa callback kimsenin beklemediği bir döngüde çalışabilir.

### `Ansekai/backend/include/ansekai/core/json.hpp` — JSON okumak

nlohmann her derinlikteki metni okur, ama bir değeri yazmak ve kopyalamak her seviyede kendini bir kez daha çağırır ve bir thread'in yığını bir yerde biter. Bu yüzden bir metne değer olmadan önce bakılır.

#### `kMaxJsonDepth`
64: bir metnin iç içe taşıyabileceği liste ve nesne sayısı. Bir oyunun değeri en çok 32 seviye iner (`data::storable`), kalanı isteklerin ve sunucular arası çağrıların onun etrafına yazdıkları içindir.

#### `bool too_deep(std::string_view text, int depth = kMaxJsonDepth)`, `json parse_json(std::string_view text)`, `std::size_t text_size(const json &value)`, `json stored_json(std::string_view text)` (bildirimler)
`json.cpp` içinde tanımlıdır, oraya bakın. Dışarıdan gelen her şey için `parse_json` kullanın: gövdeler, soket mesajları, diğer sunucuların cevapları, token'lar. Sunucunun daha önce kaydettiği değerler için `stored_json` kullanın.

### `Ansekai/backend/include/ansekai/core/ids.hpp` — id nedir

#### `bool is_uuid(std::string_view text)` (bildirim)
Metin, bu sunucunun yazdığı gibi küçük harfli bir id mi. `ids.cpp` içinde tanımlıdır. Her rota bir isteğin id'lerini bununla denetler.

### `Ansekai/backend/include/ansekai/core/crashes.hpp` — sunucu öldüğünde kimin kodu çalışıyordu

Oyunların kodu sunucunun içinde çalışır; bir kodun ortaya çıkardığı bir hata sunucuyu herkes için bitirir. Bir loop açılışla geri gelir ve onu yeniden ortaya çıkarırdı. Bu yüzden ölen bir süreç, ölen thread'de kimin kodunun çalıştığını yazar ve sunucunun bir gün içinde iki kez birlikte öldüğü oyunun kodu bu sunucuda bir gün, her tekrarında daha uzun dinlenir. Oyun neyi değiştirirse değiştirsin böyledir ve aynı koda sahip başka bir oyun bunun bedelini ödemez.

#### `kRests`, `struct Death`, `struct Rest`, `watch(path, build)`, `resting(game, account)`, `rests()`, `lift(game, account)` (bildirimler)
`crashes.cpp` içinde tanımlıdır, oraya bakın. `kRests`, dinlenen kodun sahibinin duyduğudur. `watch`'u açılışta `main.cpp` çağırır (`watch_deaths`). `plugins/vm.cpp`, `loops/loops.cpp` ve `worlds/routes.cpp` kod çalıştırmadan ya da bir bölüm kurmadan önce `resting`'e sorar. `network/network.cpp`, `rests`'i yöneticiye gösterir ve `lift`'i çağırır.

#### `class Running`
Yaşadığı sürece bu thread'de bir oyunun kodu çalışır. İç içe olanı hiçbir şeyi değiştirmez.

### `Ansekai/backend/include/ansekai/core/text.hpp` — bir metni kesmek

#### `std::string start_of(std::string_view text, std::size_t most)`
Bir metnin en çok ilk `most` baytı, asla yarım bir harf değil: kesilecek harfin başına kadar geri gider. JSON ve veritabanları yalnızca bütün harfleri kabul eder; başka bir sunucunun `substr` ile kesilmiş bir metni, içinde olduğu cevabın tamamını durdurabilir.

### `Ansekai/backend/include/ansekai/core/allowance.hpp` — paylaşılan thread'lerin zamanı

#### `class Allowance`
Her anahtarın paylaşılan thread'lerden bir saniyede alabileceği zaman. Anahtar, oyun kimliği gibi bir metindir. Beklemek burada çalışmak gibi sayılır: veritabanını bekleyen bir thread, başka kimsenin kullanamadığı bir thread'dir. `src/loops/loops.cpp` ve `src/rooms/rooms.cpp` kullanır, her host'ta bir `held_` vardır.
- `bool left(const std::string &key, int64_t a_second, bool waited = false, Clock::time_point now = Clock::now())`: saniyede `a_second` mikrosaniyeyle bu anahtara zaman kaldı mı. `waited`, bu adımın bir süredir sıra almadığını söyler: onun çizgisi iki katıdır, böylece bir anahtarın sakin adımı yoğun olanların yanında sırasını alır. Zaman bir argümandır, böylece bir test onu seçebilir.
- `void spend(const std::string &key, int64_t micros)`: bu anahtarın bir adımı bir thread'i bu kadar tuttu.
- Private: `struct Account` (`taken`, henüz geri ödenmemiş mikrosaniyeler, ve `at`, bunun en son ne zaman sayıldığı), bir mutex, `accounts_` ve `swept_`.

### `Ansekai/backend/include/ansekai/core/places.hpp` — bağlantıların yerleri

Kimin kaç bağlantı tutabileceğini bildirir. Oyuncuların ulaştığı portların sunucuları (`src/http/server.cpp`, `src/link/server.cpp`, `src/webtransport/server.cpp`) birer `Places` tutar.

#### `class Places`
İki sayıyla kurulur: `of_address` bir adresin, `total` hepsinin birlikte tutabileceği yer. Sayaçlar bir `std::shared_ptr<Place::Counts>` içindedir; `Places`'ten uzun yaşayan bir yer de kendini güvenle geri verir.

#### `std::optional<Place> take(std::string_view ip, bool counted = true)` (bildirim)
Bir bağlantı için yer alır, yer yoksa boş döner. `counted` false ise adrese bakılmaz, yalnızca toplama bakılır: HTTP sunucusu bu makinenin bağlantıları için böyle sorar. `.cpp` bölümüne bakın.

#### `class Places::Place`
Alınmış tek bir yer. Taşınabilir, kopyalanamaz ve yıkıcısı yeri geri verir; onu kendi nesnesinde tutan bir bağlantı geri vermeyi unutamaz. Private: `counts_` (başka yere taşınmış olanda boş) ve `address_`.

#### `std::size_t descriptors_for_connections()` (bildirim)
Bu işlemin aynı anda kaç bağlantısı olabileceği; sistemin verdiği dosya tanımlayıcılarından hesaplanır. HTTP portları ve link portu bunun yarısını alır.

### `Ansekai/backend/include/ansekai/core/thread_pool.hpp` — ThreadPool sınıfının bildirimi

Sınıfı bildirir. Üyeler: bir mutex, (bir stop token ile beklenebilsin diye) bir `std::condition_variable_any`, şerit adından grubuna ve iş kuyruğuna bir harita olan `lanes_`, her grubun bekleyen ve çalışan işlerini tutan `groups_` haritası, işi olan her şeridi bir kez listeleyen bir deque olan `turns_`, kuyruktaki tüm işlerin sayacı `queued_`, limitler ve bir `std::jthread` vektörü.

#### `struct Lane`
İşin nerede beklediği: `name` sıraya girdiği şerit (örneğin bir adres), `group` şeridin grubu (örneğin o adresin oynadığı oyun).

#### `struct PoolLimits`
Bir havuzun, bir şeridin ve bir grubun ne kadar alabileceği. `queue` (varsayılan 256): bekleyen işler. `lane`: bir şeridin bekleyen işleri. `group`: bir grubun bütün şeritlerindeki bekleyen işler. `running`: bir grubun aynı anda kullandığı thread. `lane_running`: bir şeridin aynı anda kullandığı thread. İlki dışında 0, ayrı bir limit yok demektir.

#### `class ThreadPool`
Bir ağ thread'ini bloklayacak işleri (veritabanı sorguları, disk, yavaş çağrılar) çalıştırır. İşler şeritlerde bekler, örneğin bir oyunun her adresi için bir şerit. İşçiler her şeritten sırayla bir iş alır; böylece işi taşan bir şerit diğerlerinin önünde değil, kendi işlerinin arkasında bekler. Bir grubun şeritleri, grubun kuyruktaki ve thread'lerdeki payını paylaşır: bir oyunun yavaş işleri kalan thread'leri herkese bırakır. Kullanıldığı yerler: `src/http/server.cpp` ve `src/link/server.cpp` (bloklayan route'lar), `src/loops/loops.cpp`, `src/rooms/rooms.cpp` (bir `pool_` üyesi), `src/plugins/routes.cpp` (arka plan havuzu, 4 thread, kuyruk 1024, şerit limiti 256), `src/rooms/remote_data.cpp` (bekleme havuzu, 8 thread, kuyruk 1024), `src/network/peers.cpp` ve `src/webtransport/server.cpp` (üye çağrıları).

#### `ThreadPool(unsigned threads, PoolLimits limits)` ve `ThreadPool(unsigned threads, std::size_t queue_limit, std::size_t lane_limit = 0)` (bildirimler)
Yapıcılar (constructor). İkincisi grup limiti olmayan bir havuz kurar. Ayrıntılar `.cpp` bölümünde.

#### `~ThreadPool()` (bildirim)
Yıkıcı (destructor). `.cpp` bölümüne bakın.

#### `bool submit(std::function<void()> job)`, `bool submit(const std::string &lane, job)` ve `bool submit(const Lane &lane, job)`
Bir iş ekler. Kuyruk, şerit ya da grubu doluysa false döndürür. İlk biçim işi adı `""` (boş ad) olan, grupsuz şeride koyar: böyle bir iş sunucunun kendisinindir ve kuyruğunkinden başka limiti yoktur. İkincisi şeridi kendi başına bir grup yapar.

#### `void work(std::stop_token stop)` (private)
Her işçi thread'in çalıştırdığı döngü.

#### `next_turn()` ve `let_go(const std::string &group)` (private)
`next_turn` sıradaki, hem kendinin hem grubunun boş thread hakkı olan ilk şeridi bulur. `let_go` artık işi kalmayan grubu unutur. İkisi de kilit tutulurken çağrılır.

#### Private üyeler
`mutex_` altındaki her şeyi korur. `ready_` işçileri uyandırır. `lanes_` her şerit için bir `Waiting` tutar (grubu ve işleri). `groups_` her grup için bir `Group` tutar: `queued` ve `running`. `running_` her şeridin bir thread'deki işlerini sayar, yalnızca `lane_running` limiti varken. `turns_` şerit adlarını hizmet alma sırasıyla tutar. `queued_` tüm şeritlerdeki işlerin toplamıdır. `limits_` `PoolLimits`'tir. `threads_` işçileri tutar; en son bildirilir ki ilk o yok edilsin (işçiler, kullandıkları veri yok olmadan önce durmalıdır).

### `Ansekai/backend/include/ansekai/core/watchdog.hpp` — systemd watchdog'unun bildirimi

`config.hpp` ve `<stop_token>` dosyalarını içerir. Başlıktaki yorum fikri açıklar: systemd, donan bir sunucuyu yeniden başlatır. Sunucu kendi `/api/health`'ine cevap verdiği sürece systemd'ye yaşadığını söyler. Servis dosyası `WatchdogSec` ayarlamalıdır; yoksa söylenecek kimse yoktur ve `run` hiçbir şey yapmaz.

#### `void watchdog::run(std::stop_token stop, const Config &config)` (bildirim)
`ansekai::core::watchdog` ad alanında. Durdurulana kadar sunucuya sorar ve systemd'ye bildirir, mevcut thread üzerinde (bu yüzden çağıran onu kendi thread'inde başlatır). `src/main.cpp` içinden çağrılır: `std::jthread watchdog_thread([&config](std::stop_token stop) { ansekai::core::watchdog::run(stop, config); });`.

### `Ansekai/backend/src/core/config.cpp` — ortamı Config'e okur

#### `constexpr const char *kGoogleTokenUrl` ve `kGoogleKeysUrl`
Varsayılan Google adresleri: `https://oauth2.googleapis.com/token` ve `https://www.googleapis.com/oauth2/v3/certs`. `google_token_url` ve `google_keys_url` için yedek olarak kullanılır. Testler bunları, sahte bir sunucuyu göstermek için `GOOGLE_TOKEN_URL` ve `GOOGLE_KEYS_URL` ile geçersiz kılabilir.

#### `trim(std::string_view text)` (private, anonim namespace)
Her iki uçtaki boşlukları, tab'ları ve satır başı karakterlerini (`\r`) keser. Metin yalnızca boşluksa boş bir view döndürür. Aynı belleğe bir view döndürür (kopya yok), bu yüzden özgün string yaşamaya devam etmelidir. Yalnızca `load_env_file` tarafından kullanılır. `\r` işlemesi sayesinde Windows satır sonlu dosyalar da çalışır.

#### `env_or(const char *name, const char *fallback)` (private)
`name` ortam değişkenini `std::string` olarak döndürür; değişken ayarlı değilse ya da boşsa `fallback`'i döndürür. Not: boş değer "ayarlı değil" sayılır, bu yüzden bir ayarı boş string yaparak boş olmayan bir varsayılanı geçersiz kılamazsınız. `load_config` içindeki her ayar için kullanılır.

#### `void load_env_file(const std::string &path)`
Bir `.env` dosyasını satır satır okur.
- Satır kırpılır (trim). Boş satırlar, `#` ile başlayan satırlar ve `=` içermeyen satırlar atlanır.
- Ad, ilk `=`'den önceki kırpılmış metindir; değer, ondan sonraki kırpılmış metindir.
- Değer en az 2 karakter uzunluğundaysa ve aynı tırnakla (`"` ya da `'`) başlayıp bitiyorsa tırnaklar kaldırılır. Kaçış (escape) işlemi ve `export ` öneki işlemi yoktur (`export A=1` satırı adı `export A` yapar).
- `::setenv(name, value, 0)` çağırır. `0` "üzerine yazma" demektir: ortamda zaten olan bir değişken kazanır.
- Eksik ya da okunamayan dosya sessizce sorun değildir (`ifstream` sadece hiçbir şey okumaz).
- Yan etki: işlemin ortamını değiştirir. Diğer thread'ler başlamadan önce yapın (setenv, okuyuculara karşı thread-safe değildir). `main.cpp` içinde ilk olarak, `ANSEKAI_SOURCE_DIR "/.env"` yoluyla çalışır.
- Örnek: `ANSEKAI_PORT = "4100"` satırı `ANSEKAI_PORT=4100` olur.

#### `Config load_config()`
Ortamdan bir `Config` kurar. Her ayar `env_or` ile okunur, sayılar `std::stoi`/`std::stoll` ile çevrilir ve birçoğu `std::max` ile alttan sınırlanır; böylece sıfır ya da negatif değerler bir timer'ı bozamaz. Şu durumlarda `std::runtime_error` fırlatır (aşağıdaki listeye bakın). Sayısal bir değişken sayı değilse `std::stoi` kendisi `std::invalid_argument` ya da `std::out_of_range` fırlatır; bunlar burada anlaşılır mesajlara çevrilmez (`main.cpp` içindeki çağıran bunu bir `try` içinde çalıştırır).

Her ayar için ortam değişkeni, varsayılan ve kural:

- `DATABASE_URL` -> `database_url`, varsayılan yok, zorunlu (boşsa "DATABASE_URL is not set" fırlatır).
- `ANSEKAI_DATABASE_TIMEOUT` -> `database_timeout_seconds`, 30, en az 1.
- `ANSEKAI_DATABASE_WAIT` -> `database_wait_seconds`, 60, en az 0.
- `ANSEKAI_ADDRESS` -> `address`, `127.0.0.1`.
- `ANSEKAI_PORT` -> `port`, 4000.
- `ANSEKAI_PUBLIC_URL` -> `public_url`, `http://localhost:3000`.
- `ANSEKAI_SECURE_COOKIES` -> `secure_cookies`, yalnızca metin tam olarak `true` ise true.
- `GOOGLE_CLIENT_ID`, `GOOGLE_CLIENT_SECRET`, `GOOGLE_TOKEN_URL`, `GOOGLE_KEYS_URL`.
- `ITCH_URL` -> `itch_url`, `https://itch.io`. Testler onu kendi itch.io'larına yönlendirir.
- `ANSEKAI_TLS_CERT`, `ANSEKAI_TLS_KEY` (boş), `ANSEKAI_TLS_PORT` (4443).
- `ANSEKAI_STATUS_MINUTE` 60, `ANSEKAI_METRICS_MINUTE` 60, `ANSEKAI_GUEST_SWEEP` 3600, `ANSEKAI_FILE_CHECK` 86400: hepsi en az 1. `ANSEKAI_KEEP_DELETED` 172800: 0 olursa silinen bir dosyanın baytları sonraki süpürmeyle gider.
- `ANSEKAI_RELEASES_PATH` (`/opt/ansekai/releases`), `ANSEKAI_RELEASE_STATE` (`/var/lib/ansekai-release`), `ANSEKAI_COPIES_PATH` (`/var/backups/ansekai-out`), `ANSEKAI_RELEASE_KEYS` (`/etc/ansekai/release-keys.json`), `ANSEKAI_ROOT_KEY` (`/etc/ansekai/root.pub`), `ANSEKAI_OFFICE_FILE` (`/var/lib/ansekai/office.json`), `ANSEKAI_OFFICE_CHECK` (60), `ANSEKAI_UPDATE_PATH` (`/var/lib/ansekai/update`), `ANSEKAI_OS_UPDATES` (`/var/lib/ansekai/os-updates.json`), `ANSEKAI_MEMBERS_FILE` (`/var/lib/ansekai/members`).
- `ANSEKAI_UPDATE_EMPTY` 600 (en az 1), `ANSEKAI_ROLLOUT_CHECK` 15 (en az 1).
- `ANSEKAI_METRICS_TOKEN`, `ANSEKAI_FRONTEND_SECRET`: boş.
- `ANSEKAI_SETUP_TOKEN` -> `setup_token`, boş: o zaman kurulum kod sormaz.
- `ANSEKAI_ADMIN_SECOND_STEP`: `admin_second_step` metin tam olarak `false` olmadıkça true. `ANSEKAI_SECRET_KEY_FILE` -> `secret_key_path`, `/etc/ansekai/secret.key`.
- `ANSEKAI_PEER_PORT` 4006.
- `ANSEKAI_WEBTRANSPORT_PORT`: varsayılan TLS portu numarasıdır, bu yüzden `tls_port`'tan sonra okunur. Bu sıra önemlidir.
- `ANSEKAI_LINK_ADDRESS` `127.0.0.1`, `ANSEKAI_TCP_PORT` 4001, `ANSEKAI_UDP_PORT` 4002, `ANSEKAI_INSECURE_LINK` (yalnızca `true` ise true).
- `ANSEKAI_ADDRESS_LIMIT` -> `address_limit`, 256, en az 1. `ANSEKAI_SOCKET_QUIET` -> `socket_quiet`, 90, en az 15 (sunucu 5 sn'de bir bakar, bir soket kapanmadan önce her zaman sorulur).
- `ANSEKAI_STORAGE_PATH`, `ANSEKAI_CACHE_PATH`: boş.
- `ANSEKAI_CACHE_MEMORY`: varsayılan `256`, megabayt cinsinden, `cache_memory` baytı için 1.000.000 ile çarpılır (ondalık megabayt, 1.048.576 değil). `stoll` ile okunur, alt sınır yok.
- `ANSEKAI_LOGIN`: `login_enabled`, metin tam olarak `false` olmadıkça true.
- `ANSEKAI_SITE_LIMIT` 3000 ve `ANSEKAI_AUTH_LIMIT` 30: ikisi de en az 1.
- `ANSEKAI_NETWORK_KEY`, `ANSEKAI_NODE_NAME`: boş.
- `ANSEKAI_GOSSIP_ADDRESS`: varsayılan `link_address`'tir, bu yüzden ondan sonra okunur. `ANSEKAI_GOSSIP_PORT` 4004.
- `ANSEKAI_REGION`: boş. `ANSEKAI_INSECURE_NETWORK`: yalnızca `true` ise true.
- `ANSEKAI_SCYLLA_HOSTS` boş, `ANSEKAI_SCYLLA_PORT` 9042, `ANSEKAI_SCYLLA_KEYSPACE` `ansekai`, `ANSEKAI_SCYLLA_REPLICATION` 1 (sınır yok), `ANSEKAI_SCYLLA_DATACENTER`, `ANSEKAI_SCYLLA_USER`, `ANSEKAI_SCYLLA_PASSWORD`, `ANSEKAI_SCYLLA_CA` boş.
- `ANSEKAI_SMTP_HOST` boş, `ANSEKAI_SMTP_PORT` 587, `ANSEKAI_SMTP_SECURITY` `starttls`, `ANSEKAI_SMTP_USERNAME`, `ANSEKAI_SMTP_PASSWORD`, `ANSEKAI_MAIL_FROM` (`Ansekai <no-reply@ansekai.app>`), `ANSEKAI_MAIL_REPLY_TO`. `ANSEKAI_MAIL_TEST` boş, yalnız testler ayarlar.
- `ANSEKAI_SES_REGION`, `ANSEKAI_SES_KEY_ID`, `ANSEKAI_SES_SECRET`, `ANSEKAI_SES_DOMAIN`, `ANSEKAI_SES_SET`, `ANSEKAI_SES_QUEUE`: boş. `ANSEKAI_SES_URL` boş, yalnız testler ayarlar.
- `ANSEKAI_PADDLE_ENVIRONMENT` `sandbox`, `ANSEKAI_PADDLE_API_URL` boş.
- Paddle hesapları (aşağıda).
- `ANSEKAI_BILLING_USAGE_EVERY` 600, `ANSEKAI_BILLING_CHECK_EVERY` 3600, `ANSEKAI_BILLING_WEEK` 604800, `ANSEKAI_SPEND_CHECK_EVERY` 30: hepsi en az 1.
- `ANSEKAI_USAGE_DOLLARS_AN_HOUR` 20 (`usage_dollars_an_hour`, 1 ile 1000000 arası): ScyllaDB'si olmayan bir ağda bir hesabın bir sunucudaki kullanımının, main admine sormadan önce ne hızla artabileceği.
- `ANSEKAI_AWS_ACCESS_KEY_ID`, `ANSEKAI_AWS_SECRET_ACCESS_KEY`, `ANSEKAI_OPERATIONS_URL`: boş.
- `ANSEKAI_OPERATIONS_EVERY` 21600 (en az 1), `ANSEKAI_COSTS_EVERY` 86400 (en az 1), `ANSEKAI_STORE_GRACE` 86400 (en az 0).

Paddle döngüsü: `SANDBOX` ve `PRODUCTION`'ın her biri için bir `PaddleAccount`'u beş alanla doldurur (`API_KEY`, `WEBHOOK_SECRET`, `CLIENT_TOKEN`, `PRICES`, `USAGE_PRODUCT`). Önce `ANSEKAI_PADDLE_<ENV>_<FIELD>`'ı okur. O boşsa ve bu ortam `ANSEKAI_PADDLE_ENVIRONMENT` ile adlandırılan ortamsa, öneksiz `ANSEKAI_PADDLE_<FIELD>`'a döner. Yani `ANSEKAI_PADDLE_ENVIRONMENT=production` iken `ANSEKAI_PADDLE_API_KEY` yalnızca production hesabını doldurur. `PRICES` yalnızca 1.25.0 öncesi bir sürümden gelen sunucular içindir: billing onu bir kez veritabanına alır. Döngü, döngü gövdesi içindeki `read` adlı yerel bir lambdadır.

Okuduktan sonra doğrulama (her biri `std::runtime_error` fırlatır):
1. `smtp_security`, `starttls`, `tls` ya da `none` olmalıdır.
2. `paddle_environment`, `sandbox` ya da `production` olmalıdır.
3. `database_url` boş olmamalıdır.

Çağıranlar: yalnızca `src/main.cpp`, başlangıçta bir kez.

### `Ansekai/backend/src/core/disk.cpp` — thread başına döngü

#### `tsunagi::Loop &thread_loop()`
Bu thread onu ilk çağırdığında `{.entries = 64}` (io_uring kuyruk boyutu) ile oluşturulan bir `thread_local` `tsunagi::Loop` döndürür ve o thread'den sonraki her çağrıda aynı döngüyü döndürür. Neden: havuz thread'lerinin ve ticker thread'lerinin kendi döngüsü yoktur ve Kura'nın diske ulaşmak için bir döngüye ihtiyacı vardır. Her thread kendi döngüsünü alır, yani kilit gerekmez. Döngü, thread bittiğinde yok edilir. Onu hiç çağırmayan thread bir bedel ödemez. Çağıranlar: `src/storage/storage.cpp`, `src/cache/cache.cpp`.

### `Ansekai/backend/src/core/json.cpp` — okuyucu

#### `too_deep(text, depth)`
Açık olan parantezleri, metnin üzerinden tek geçişte ve ondan bir şey oluşturmadan sayar. Bir string'in içindeki parantezler sayılmaz, ters bölüden sonraki harf de string'i asla bitirmez. `depth`'ten fazlası açık olur olmaz true döner.

#### `parse_json(text)`
Çok derin bir metin, bozuk bir metin gibi "discarded" bir değer verir; asla fırlatmaz. Çağıranlar `is_object()` denetler ve 400 `invalid_request` cevaplar, yani bir istemci için ikisi aynıdır.

#### `text_size(value)`
Bir değerin metin olarak kaç bayt tuttuğu. UTF-8 olmayan bir string, kötü harfleri değiştirilmiş olarak sayılır: bir oyunun kodu bir harfi ortasından kesebilir ve bu olmadan `dump()` fırlatırdı. Sunucular arası çağrılar da gövdelerini aynı şekilde yazar.

#### `stored_json(text)`
`parse_json` gibidir, ama okunamayan bir değer null olur. Tek bir kötü değer bütün bir listeyi ya da bir plugin çalışmasını yanında götürmez.

### `Ansekai/backend/src/core/ids.cpp` — denetim

#### `is_uuid(text)`
36 karakter; 8, 13, 18 ve 23. yerlerde tire, diğerlerinde rakamlar ve a'dan f'ye küçük harfler. PostgreSQL büyük harfleri aynı id sayar, ama bellekte yaşayanlar, örneğin loop'lar, odalar, kiralar ve önbellek key'leri, metniyle bulunur. İkinci bir yazılış onlardan ikinci bir tane olurdu. Bir id'nin başka harflerle gelebildiği yerde, örneğin Luau kodunda, `db::id` onu önce küçük yazar.

### `Ansekai/backend/src/core/crashes.cpp` — bir ölümün kaydı

Kayıt, dosyaların klasörünün yanındaki bir dosyadır (`<depolama yolu>.crashes`). İlk satırı derlemedir, ondan sonraki her satır bir ölümdür: oyunun id'si, hesabının id'si ve saniye olarak zaman için 12 rakam, aralarında birer boşluk. `--` satırı (`kKnown`), bir sürecin kaydı yazarken bildiği ölümleri bitirir, arkasındakiler yenidir.

#### Sabitler
`kNear` = 24 saat: birbirine bu kadar yakın ölümler bir oyunu suçlar, tek başına bir ölüm onun yanında bozulan başka bir şeyden olabilir. `kDeathsOfGame` = 2 ve `kDeathsOfAccount` = 3: kaç ölüm gerektiği. `kLongestRest` = 2: bir günlük dinlenme en çok iki kez ikiye katlanır, dört güne kadar. `kRemembered` = 7 gün: daha eski ölümler unutulur. `kLineSize`: bir satır hep aynı uzunluktadır, bu yüzden tek bir `write` yeter. `kSignalStack` = 64 KB: sinyal işleyicisinin yığını.

#### `struct Record` ve `record()` (özel)
Yol, derleme, ölümler ve dinlenen oyunlarla hesaplar, dinlenmelerinin bittiği zamanla, bir `shared_mutex` altında. Kimse dinlenmiyorken `any` false'tur, o zaman kodun bir çalışması hiçbir mutex istemez.

#### `write_line(signal, info, context)` (özel)
SIGSEGV, SIGABRT, SIGBUS, SIGFPE ve SIGILL'in işleyicisi. Bu thread'de kod çalışıyorsa hazır duran satıra zamanı koyar ve onu yazar: orada güvenli olan yalnızca saat, bir `write` ve yeniden sinyaldir. Birinin dışarıdan gönderdiği bir sinyal (`SI_USER`), örneğin systemd'nin watchdog'ununki, kod hakkında bir şey söylemez ve kimseye yazılmaz. Sonra sinyali kendisi yeniden yükseltir; işleyici ilk çağrısından sonra gitmiştir, bu yüzden süreç eskisi gibi, aynı çıkışla biter.

#### `give_stack()` (özel)
İşleyici için ayrı bir yığın, kod çalıştıran her thread için bir kez: kendini çok derin çağıran kod, kendi yığınında yer kalmadan ölür.

#### `write_record(kept)` (özel)
Kaydın bildiği her şeyi, sonunda `--` satırıyla, yeni bir dosyaya yazar, onu eskisinin yerine koyar ve işleyici için açar.

#### `rest_after(times, needed)`, `rests_of(deaths, who, needed)`, `find_rests(kept)` (özel)
Bu ölümleri getirenin ne zamana kadar dinlendiği, hiç dinlenmiyorsa 0. En yeni `needed` ölüm birbirine `kNear`'dan yakın olmalıdır; fazladan her ölüm dinlenmeyi ikiye katlar. `find_rests` bunu kaydın oyunları ve hesapları için yapar.

#### `watch(path, build)`
Kaydı okur. Başka bir derlemeninki boş sayılır: o derleme bozuk olanı onarmış olabilir. Bir haftadan eski ölümler unutulur, zamanı gelecekte olan bir ölüm şimdi olmuş sayılır ve öyle geri yazılır. Hangi oyunların ve hesapların dinlendiğini hesaplar, kaydı yeniden yazar ve işleyicileri kurar; sanitizer'lı bir derleme sanitizer'ınkileri tutar. Tuttuğu her ölümü verir, son `--` satırından sonrakiler `fresh`'tir: onları henüz kimse duymadı. Oyunları üç ölüm getiren bir hesap bütün oyunlarıyla dinlenir, sonradan açtığıyla da: her ölüm için yeni bir oyun kimseyi ileri götürmez.

#### `resting(game, account)`
Bu oyunun kodu burada dinleniyor mu, kendisi ya da hesabı yüzünden. Hesabı söylemeyen bir home'un odasında hesap boştur.

#### `rests()`, `lift(game, account)`
Şu an dinlenenler ve suçu olmayan birinin çıkış yolu: `lift` bu oyunun ya da bu hesabın ölümlerini unutur ve kaydı yeniden yazar, kodu o andan sonra çalışır. Dinlenmiyorsa false döner.

#### `Running::Running(game, account)`, `~Running()`
Bu thread'in satırını önceden yazar, işleyici onu hazır bulur; ve thread'in bu oyun için çalıştığını işaretler: kodu, koduyla birlikte derleyici, bölümleri ve kodun geride bıraktığı şeylerin silinmesi. Birinin içindeki bir diğeri hiçbir şeyi değiştirmez.

### `Ansekai/backend/src/core/text.cpp` — herkesin kabul ettiği metin

#### `letter_size(text, index)` (özel)
`index` konumundaki UTF-8 harfinin kaç bayt tuttuğu (1 ile 4), oradaki baytlar bir harf değilse 0. İlk baytın örüntüsünü, yeterli bayt kalıp kalmadığını, sonraki her baytın `10` bitleriyle başladığını, harfin gerekenden fazla baytla yazılmadığını (`kSmallest`), U+10FFFF'in üstünde ve bir vekil (surrogate, U+D800 ile U+DFFF) olmadığını denetler.

#### `readable(text)`
Kod her türlü baytı verir; veritabanları ve JSON yalnızca UTF-8 kabul eder, veritabanları sıfır baytı da istemez. Bu yüzden harf olmayan her bayt ve her sıfır bayt, yerine koyma işareti (`EF BF BD`) olur. Bir kötü bayt bir işaret verir: uzun bir yığın üç katına uzar, sınırı olan bir çağıran onu önce ve sonra keser. `logs::write` ve, kodun hataları ile log satırları için, `plugins/vm.cpp` kullanır.

### `Ansekai/backend/src/core/allowance.cpp` — zamanı geri ödemek

#### `kMostOwed = 3` ve `kForgetAfter = 1 dakika`
Bir anahtar en çok üç saniyelik payını borçlanır, böylece çok yavaş tek bir adım bir oyunu uzun süre durdurmaz. Bir dakika boyunca sorulmayan anahtar unutulur.

#### `Allowance::left(key, a_second, waited, now)`
Mutex altında: son sorudan beri geçen zamanın karşılığını geri öder (`passed * a_second`), `taken`'ı 0 ile `kMostOwed * a_second` arasında tutar ve `taken`'ın anahtarın bir saniyelik payının, `waited` bir adım için iki saniyeliğinin altında olup olmadığını döndürür. Yani bir anahtar bütün saniyesini bir kerede alabilir, ondan sonra bekler; bekleyen bir adımın çizginin üstünde aldığı da diğerleri gibi geri ödenir, bir anahtarın bütün adımları uzun vadede birlikte fazlasını almaz. Dakikada bir, sorulmayan anahtarları unutur.

#### `Allowance::spend(key, micros)`
Bir adımın süresini `taken`'a ekler. Hesabı yalnızca `left` açar; bu arada unutulmuş bir anahtarın borcu yoktur.

### `Ansekai/backend/src/core/places.cpp` — bağlantıları saymak

#### `kFewDescriptors = 1024` ve `kMostConnections = 500000`
İlkine kadar olan bir dosya tanımlayıcısı limiti tümüyle kullanılır; bütün bağlantılar birlikte ikincisini geçmez.

#### `struct Places::Place::Counts`
Bir `Places`'in bütün yerlerinin paylaştığı şey: bir `mutex`, `of` (adrese göre alınmış yerler) ve `taken` (hepsi). Yeri olmayan adres haritada durmaz; harita yalnızca bağlı olan adresler kadar büyür.

#### `Places::take(ip, counted)`
Adresin kime sayılacağını `limits::source_of`'a sorar (IPv6 içindeki bir IPv4 adresi o IPv4 adresidir, bir IPv6 adresi kendi /64'üdür). Mutex altında: `taken` toplama ulaştıysa yer yoktur, adres payını doldurduysa yine yoktur; değilse iki sayaç da artar ve bir `Place` döner. Sayılmayan bir adresin bağlantıları yalnızca `taken`'a eklenir.

#### `Places::Place::give_back()` (private)
İki sayacı da azaltır ve yeri kalmayan adresi unutur. Yıkıcı ve taşıma ataması çağırır; başka yere taşınmış bir yer hiçbir şey yapmaz.

#### `std::size_t descriptors_for_connections()`
`RLIMIT_NOFILE`'ı okur. Limit yoksa `kMostConnections`'tır; `kFewDescriptors`'a kadar olan limit tümüyle kullanılır (bir geliştiricinin makinesi ya da bir test); üstünde limitin %80'i, en çok `kMostConnections`: dosyalar ve veritabanı bağlantıları da tanımlayıcı ister. Servis, unit dosyasından 1048576 alır. Çağıranlar: `http::Server`'ın yapıcısı ve `link::Server::run`; her biri yarısını alır.

### `Ansekai/backend/src/core/thread_pool.cpp` — şeritli havuz

#### `ThreadPool::ThreadPool(threads, limits)` ve `ThreadPool(threads, queue_limit, lane_limit)`
`PoolLimits`'i saklar ve her biri `work` çalıştıran `threads` adet `std::jthread` başlatır. İkincisi limitleri iki sayıdan doldurur, grup limiti koymaz. Örnek: `ThreadPool pool(4, 1024, 256)` 4 işçi, en fazla 1024 bekleyen iş ve bunların en fazla 256'sı tek bir şeritte demektir; `lane_limit` 0 ise tek şerit kuyruğu doldurabilir.

#### `ThreadPool::~ThreadPool()`
`threads_.clear()` çağırır. Bir `std::jthread`'i yok etmek durdurma ister ve onu join eder; yani yıkıcı çalışan işleri bekler. Başlık dosyası "kuyruktakileri bırakır" der. `work`'ü okuyunca: bir işçi `ready_.wait(lock, stop, pred)` ile bekler. Durdurma istendiğinde wait, predicate'in değerini (bir iş daha çalıştırabilen bir şerit var mı) döndürür. Yani böyle bir iş hâlâ kuyruktayken uyanan bir işçi true alır ve o işi alır, ancak öyle bir iş kalmayınca çıkar. Bu, kuyruktaki işlerin kapanış sırasında yine de çalışabileceği anlamına gelir (belirsiz: tam davranış standart kütüphaneye bağlıdır; başlıktaki yorum onların bırakıldığını söyler). İkisine de güvenmeyin.

#### `bool ThreadPool::submit(std::function<void()> job)` ve `submit(const std::string &lane, job)`
İkisi de `Lane` alan biçimi çağırır: ilki boş ad ve grupsuz, ikincisi adı hem şerit hem grup olarak vererek.

#### `bool ThreadPool::submit(const Lane &lane, std::function<void()> job)`
Bir grubun şeridine iş ekler.
- Mutex altında: `queued_` `limits_.queue`'ya ulaştıysa, şeridin `limits_.lane` kadar bekleyen işi varsa ya da grubun `limits_.group` kadar varsa false döndür (ikincisi boş adlı şeride, sonuncusu grupsuz şeride uygulanmaz). Sayılar hiçbir şey oluşturulmadan okunur; reddedilen bir submit arkasında boş şerit bırakmaz.
- Şerit boşsa grubu hatırlanır ve adı `turns_`'e eklenir (turda bir yer alır).
- İş eklenir, grupta ve `queued_`'da sayılır.
- Kilit bırakıldıktan sonra `ready_.notify_one()` bir işçiyi uyandırır. true döndürür.
- `false` dönüşü, çağıranın aşırı yükü ele alması gerektiği anlamına gelir (örneğin bir istemciye "meşgul" cevabı vermek). İş çalıştırılmaz ve saklanmaz.
- Örnek: `pool.submit({address, game_id}, [=]{ ... })`.

#### `ThreadPool::next_turn()` (private)
`turns_`'ü baştan gezer ve şimdi çalışabilecek ilk şeridi döndürür: bir thread'deki işleri `lane_running`'den, grubununkiler `running`'den azdır (böyle bir limit yoksa, boş adlı ya da grupsuz bir şeritse her zaman geçer). Limitte olan bir şerit sıradaki yerini korur, üzerinden geçilir.

#### `ThreadPool::let_go(const std::string &group)` (private)
Bekleyen ve çalışan işi kalmayan grubu siler; `groups_` gelmiş geçmiş her adresle büyümez.

#### `void ThreadPool::work(std::stop_token stop)`
Her işçi thread'in gövdesi.
1. `next_turn` bir şerit bulana ya da durdurmaya kadar bekle. Durdurma varsa ve şerit yoksa dön.
2. O şeridi `turns_`'ten çıkar, ilk işini al ve grubunda bekleyenden çalışana geçir, `lane_running` limiti varsa `running_`'de de say. Şerit artık boşsa `lanes_`'ten sil; değilse şerit adını `turns_`'ün sonuna ekle. Bu round-robin adaleti sağlar: her şerit tur başına bir iş alır.
3. Kilidi bırak ve işi `try`/`catch (const std::exception&)` içinde çalıştır. Bir istisna `std::cerr`'e yazdırılır ("a job failed: ...") ve işçi devam eder. Yalnızca `std::exception` yakalanır: fırlatılan başka herhangi bir tür thread'den kaçar ve işlemi sonlandırır (`std::terminate`).
4. İşi yok et (`job = nullptr`); tuttuğu şeyler, yeri boşalmadan önce gider. Sonra kilidi al, grubun `running`'ini azalt, `let_go` çağır ve şeridin sayısını azalt. Bu thread hemen ardından sıradaki işe kendisi bakar; şeridinin ya da grubunun bu yerini bekleyen bir işin ayrıca uyandırılması gerekmez.
İş kilit tutulmadan çalışır, bu yüzden işler aynı havuzda `submit` çağırabilir.

### `Ansekai/backend/src/core/watchdog.cpp` — systemd watchdog'u

#### `constexpr long kAskSeconds = 10`
Tek bir sağlık sorgusunun ne kadar sürebileceği. Bundan uzun süren bir sunucu donmuş sayılır.

#### `constexpr std::chrono::minutes kStartAtMost(5)`
Başlangıçtan sonra 5 dakikaya kadar, ilk başarılı cevaptan önce, sunucu henüz cevap vermese bile systemd'ye "yaşıyor" denir; çünkü migration'lar ve ilk bağlantılar systemd'nin beklediğinden uzun sürebilir.

#### `ignore(char *, size_t size, size_t count, void *)` (private)
Cevap gövdesini atan ve bayt sayısını döndüren (böylece curl hepsinin işlendiğini sanır) bir curl yazma callback'i.

#### `bool answers(const std::string &url)` (private)
`url` üzerinde libcurl ile `kAskSeconds` zaman aşımı, `CURLOPT_NOSIGNAL` (thread'lerde gerekli) ve `ignore` callback'iyle bir GET yapar. Transfer çalıştıysa (`CURLE_OK`) true döndürür. HTTP durumu önemli değildir: veritabanı çökmüş bir sunucudan gelen 503 yine de sayılır, çünkü yeniden başlatmak yardımcı olmazdı. Yalnızca bağlantı hatası ya da zaman aşımı false'tur. Her seferinde yeni bir curl handle'ı oluşturur (`curl_easy_cleanup` ile bir `unique_ptr` tarafından serbest bırakılır). `curl_global_init`'in zaten çağrıldığını varsayar (main, watchdog thread'ini başlatmadan önce yapar). `curl_easy_init` null döndürürse setopt çağrıları null bir handle üzerinde olurdu (belirsiz: kodda kontrol yok).

#### `void notify(const std::string &socket_path, const char *message)` (private)
El yazımı bir `sd_notify`; böylece sunucunun libsystemd'ye ihtiyacı olmaz. `socket_path` için bir `sockaddr_un` kurar; yol boşsa ya da çok uzunsa sessizce döner. Yol `@` ile başlıyorsa bir NUL baytına çevrilir (Linux abstract socket). Bir `SOCK_DGRAM` unix socket açar, mesajı `sendto` ile (`MSG_NOSIGNAL`) gönderir, kapatır. Hatalar yok sayılır. Adres uzunluğu `offsetof(sun_path) + socket_path.size()`'tır, bu abstract adlar için doğrudur.

#### `void watchdog::run(std::stop_token stop, const Config &config)`
- Ortamdan `NOTIFY_SOCKET` ve `WATCHDOG_USEC`'i okur (servis dosyasında `WatchdogSec` varsa systemd bunları ayarlar). Biri eksikse ya da sayı sıfırın üzerinde değilse hemen döner: watchdog yok.
- Aralık `every` = `WATCHDOG_USEC / 3`: systemd'nin verdiği süreye üç sorgu sığar, böylece tek bir yavaş cevap yeniden başlatmaya yol açmaz.
- `http://<host>:<port>/api/health` adresini kurar. Host kuralları: boş ya da `0.0.0.0` `127.0.0.1` olur; `::` `[::1]` olur; `:` içeren ve zaten `[` ile başlamayan diğer her adres köşeli parantez içine alınır (bir IPv6 literal'i).
- `std::cerr`'e "watchdog of systemd every N s" yazdırır.
- Döngü (do/while): `answers` ile sorar. Cevap geldiyse `answered = true` olarak hatırlar ve `WATCHDOG=1` gönderir. Değilse, hiç cevap vermemişse ve başlangıçtan beri 5 dakikadan az geçmişse yine `WATCHDOG=1` gönderir. Aksi halde "the server didn't answer its own /api/health, ..." yazdırır ve hiçbir şey göndermez; böylece systemd'nin zamanlayıcısı dolar ve servisi yeniden başlatır. Sonra stop token'lı `condition_variable_any::wait_for` ile `every` kadar bekler; predicate `stop.stop_requested()`'dir, yani durdurma döngüyü hemen bitirir ve zaman aşımı tekrar sorar.
- Not: ilk cevaptan sonra, sonraki herhangi bir başarısızlık heartbeat'leri durdurur (ek süre yok).
- Sorduğu route, `/api/health`, `src/site/alerts.cpp` içinde kayıtlıdır (`router.add("GET", "/api/health", health, RouteMode::Blocking)`); o kod, systemd'ye zamanında cevap verilsin diye daha kısa bir zaman aşımı kullandığını belirtir.

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
|---|---|---|
| `kGoogleTokenUrl` | `https://oauth2.googleapis.com/token` | `google_token_url` varsayılanı |
| `kGoogleKeysUrl` | `https://www.googleapis.com/oauth2/v3/certs` | `google_keys_url` varsayılanı |
| `kAskSeconds` | 10 | Watchdog'da sağlık sorgusu zaman aşımı |
| `kStartAtMost` | 5 dakika | Henüz cevap vermemiş sunucu için ek süre |
| Watchdog aralığı | `WATCHDOG_USEC / 3` | Ne sıklıkla sorar ve bildirir |
| `thread_loop` entries | 64 | Her thread'in döngüsünün io_uring kuyruk boyutu |
| `wait_for` timer | 1 ms | Döngüyü uyanık tutar |
| `PoolLimits` | queue 256, lane 0, group 0, running 0, lane_running 0 | Varsayılanlar; 0, ayrı bir limit yok demektir |
| `kMostOwed` | 3 | Bir `Allowance` anahtarının en çok borçlandığı, payının saniyeleri |
| `kForgetAfter` | 1 dk | Sorulmayan bir `Allowance` anahtarı unutulur |
| `kFewDescriptors` | 1024 | Buna kadar olan dosya tanımlayıcısı limiti tümüyle kullanılır |
| `kMostConnections` | 500000 | İşlemin en çok bağlantısı; `kFewDescriptors` üstünde tanımlayıcıların %80'i; HTTP ve link yarısını alır |
| `cache_memory` | MB x 1.000.000 | Varsayılan 256 MB |
| Portlar için ortam varsayılanları | port 4000, tls 4443, tcp 4001, udp 4002, gossip 4004, peer 4006, scylla 9042, smtp 587 | Bkz. `load_config` |
| Alt sınırlar | çoğu zamanlayıcı en az 1 sn; `socket_quiet` en az 15 sn; `database_wait_seconds` ve `store_grace_seconds` en az 0 | Sıfır zamanlayıcıları engeller |

Tüm ortam değişkeni adları ve varsayılanlar yukarıdaki `load_config` bölümünde listelenmiştir.

## Dikkat edilecekler

- `load_env_file`, `load_config`'ten önce ve başka herhangi bir thread başlamadan önce gelmelidir (`setenv` kullanır).
- `.env` dosyası, ortamda zaten olan bir değişkeni asla geçersiz kılmaz.
- `env_or` boş bir değeri ayarsız sayar, bu yüzden boş değer boş olmayan bir varsayılanı geçersiz kılamaz (örneğin `ANSEKAI_MAIL_FROM=`).
- Boolean ayarlar tam metin eşleşmesidir: `ANSEKAI_SECURE_COOKIES`, `ANSEKAI_INSECURE_LINK` ve `ANSEKAI_INSECURE_NETWORK` yalnızca `true` için true olur; `ANSEKAI_LOGIN` yalnızca `false` için false olur. `TRUE`, `1` ve `yes` çalışmaz. `ANSEKAI_ADMIN_SECOND_STEP` yalnızca `false` için false olur.
- Sayısal bir değişkende sayı olmayan bir değer `std::stoi`'nin fırlatmasına yol açar (anlaşılır bir mesaj yok).
- `load_config` içindeki okuma sırası önemlidir: `webtransport_port` varsayılan olarak `tls_port`'u alır, `gossip_address` varsayılan olarak `link_address`'i alır ve Paddle hesapları `paddle_environment`'a bağlıdır.
- Bazı `Config` alanlarının struct'ta varsayılanı yoktur (`port`, `tls_port`, `secure_cookies`...). Bunları ayarlamadan asla elle bir `Config` kurmayın.
- `config.hpp` içinde bir yorum yanlış yerdedir: `spend_check_seconds` satırı, aslında `billing_check_seconds`'ı anlatan ikinci bir yorumla ("How often it asks Paddle itself...") biter. O satırdaki metne güvenmeyin.
- `wait_for`'un zaman aşımı yoktur ve thread'ini bloklar. Duyarlı kalması gereken bir ağ/döngü thread'inde çağırmayın; havuz ya da ticker thread'lerinde kullanın. `loop`'u, çağıran thread'in kendi döngüsü (`thread_loop()`) olmalıdır.
- `ThreadPool::submit`'in false döndürmesi yük altında normaldir; çağıranlar bunu ele almalıdır.
- `ThreadPool::work` içinde yalnızca `std::exception` yakalanır. Fırlatılan diğer türler işlemi öldürür.
- Yeterli thread yoksa bir iş, aynı havuzdaki başka bir işi beklememelidir: tüm işçiler bloklandığında hiçbir şey çalışmaz (normal bir havuz deadlock'u).
- Kuyruktaki işler için kapanış davranışı, başlık yorumunun söylediği gibi tam olarak değildir (bkz. yıkıcı bölümü).
- Watchdog, sunucu bir kez cevap verdikten sonra ilk başarısız sorguda heartbeat göndermeyi bırakır. Bu yüzden çok yavaş bir veritabanı, `/api/health` 10 saniyeden uzun sürerse yeniden başlatmaya yol açabilir.
- `watchdog::run` thread'ini durdurulana kadar bloklar; her zaman kendi `std::jthread`'inde başlatın.

## Nasıl değiştirilir

1. **Yeni bir ayar ekleme.** `include/ansekai/core/config.hpp` içinde `Config`'e bir alan ekleyin (`load_config` içinde ayarlanmıyorsa varsayılan verin). `src/core/config.cpp` içinde, `load_config`'in içine `config.my_setting = env_or("ANSEKAI_MY_SETTING", "default");` ekleyin; sayılar için `std::stoi` ve bir `std::max` sınırı kullanın, bazı değerler geçersizse sonda bir kontrol ekleyin (`std::runtime_error` fırlatın). Bir deploy'dan gelmesi gerekiyorsa değişkeni install/deploy betiklerine de ekleyin (bu modülün dışında). Alanı, zaten aldığınız `Config` referansı üzerinden koddan kullanın.
2. **Ortam başına yeni bir Paddle alanı ekleme.** Onu `Config::PaddleAccount`'a ekleyin, sonra `load_config` içindeki döngüye `account->new_field = read("NEW_FIELD");` satırını ekleyin. Ortam değişkeni adları `ANSEKAI_PADDLE_SANDBOX_NEW_FIELD`, `ANSEKAI_PADDLE_PRODUCTION_NEW_FIELD` ve öneksiz yedek olur.
3. **Yavaş iş için thread havuzu kullanma.** `ansekai::core::ThreadPool pool(threads, queue_limit, lane_limit);` oluşturun (statik bir örnek için `src/plugins/routes.cpp` içindeki `background()`'a bakın); bir oyun thread'lerin ancak bir kısmını alacaksa `PoolLimits` verin (`src/link/server.cpp`). Oyun kimliği gibi bir şeritle gönderin: `if (!pool.submit(game_id, job)) { /* answer "busy" */ }`; bir oyunu çok istemci paylaşıyorsa `Lane{address, game_id}` ile. İşleri kısa tutun ve kendi hatalarını kendileri yakalasın.
4. **Normal bir thread'den Kura çağırma.** `auto &loop = ansekai::core::thread_loop();` sonra `auto result = ansekai::core::wait_for<T>(loop, [&](kura::Callback<T> done){ store.op(loop, ..., std::move(done)); });` ve `result`'ta hata olup olmadığını kontrol edin. `src/storage/storage.cpp`'yi izleyin.
5. **Watchdog'un davranışını değiştirme.** `src/core/watchdog.cpp` dosyasını düzenleyin: ek süre `kStartAtMost`, sorgu zaman aşımı `kAskSeconds`, URL `run` içinde kurulur ve karar (bildir ya da bildirme) `do` gövdesindedir. systemd'nin yalnızca servis dosyasında `WatchdogSec` ayarlıysa ilgilendiğini unutmayın.
