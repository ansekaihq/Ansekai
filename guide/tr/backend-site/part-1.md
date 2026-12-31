# backend-site — bölüm 1: uyarılar (alerts), bildirimler (notifications), yasal metinler (legal), dokümanlar (docs), sayılar (numbers), sahneler (hero), gözlem (observe) ve site başlıkları (headers)

## Bu bölüm nedir

Bu bölüm, Ansekai arka ucunun `site` modülünün ilk yarısıdır. Ansekai oyun arka ucudur (hesaplar, oyunlar, odalar, eklentiler, depolama). `site` modülü, oyunlarla değil web sitesinin ve yönetim (admin) tarafının kendisiyle ilgili her şeydir. Bilinmesi gereken kelimeler:

- **main**: web sitesi, yönetim tarafı ve hesap veritabanı olan tek sunucu. Ağın (network) patronudur.
- **node**: ağın diğer her sunucusu. Bir node'da oyunlar ve ağ vardır ama site yoktur. Gördüklerini main'e bildirir.
- **member** (üye): bir main ya da bir node, yani ağdaki herkes (tablo `network_members`).
- **admin**: hesabında `is_admin` olan kullanıcı. Yönetim tarafı sitenin gizli bir yoludur (path).
- **gossip**: üyelerin birbirine "yaşıyorum" demesinin yolu. `network::gossip::health()` bu sunucunun duyduklarını döndürür.
- **home**: bir oyunu çalıştıran üye. Oyunun `home` sütunu üyenin adını tutar.
- **room** (oda): oyuncuların canlı bir maçı; **Kumi/Luau plugin** (eklenti) oyunun betiğidir. Burada pek kullanılmaz.
- **Tsunagi**, bütün bunların altındaki io_uring ağ motorudur; bu bölüm yalnızca onun üstünde durur (HTTP rotaları).

Bu parçada olanlar:

1. `alerts` — sunucuların sorunları (disk dolu, veritabanı kapalı, üye ölü...) e-posta, Telegram ve Discord ile admin'lere gider.
2. `notify` — tek bir geliştirici hesabının olayları (bakiye düşük, yükleme...) o geliştiriciye e-posta ve Telegram ile gider. Bir sohbeti (chat) bir hesaba bağlayan Telegram botunu içerir.
3. `legal` — birinin şartları kabul ettiğinin kaydını tutar.
4. `docs` — doküman sitesinin sayfaları; yönetim tarafında yazılır, herkes tarafından okunur.
5. `numbers` — ana sayfadaki (landing) hero bölümünün altındaki şerit: çevrimiçi oyuncular, maçlar, oyunlar, çalışma süresi (uptime).
6. `observe` — admin "gözlem" sayfası: üyelerin sağlığı, çağrılar, sayılar.
7. `hero`: ana sayfanın başlığının arkasındaki sahneler, bir adminin eklediği video ve resimlerle birlikte.
8. Başlıklar (`site.hpp`, `operations.hpp`): ortak `Settings` yapısı (struct) ve gövdeleri modülün başka dosyalarında olan fonksiyonların bildirimleri (`site.cpp`, `status.cpp`, `pre_registrations.cpp`, `plan_requests.cpp`, `users.cpp`, `operations.cpp`). Bu diğer dosyalar bölüm 2'ye aittir; burada yalnızca bildirimlerinden anlatılır.

Her şey düz C++ fonksiyonları ve `Router` üzerinde kayıtlı HTTP rotalarıdır. Rotaların çoğu `RouteMode::Blocking`'dir; yani işleyici (handler) bekleyebilir (veritabanı, curl) ve beklemeye izin verilen yerde çalışır.

## Baştan sona nasıl çalışır

Programın başlangıcı (`src/main.cpp`):

```
main():
  alerts::configure(config)      // remember disks, test env vars
  alerts::started()              // tell "started after crash" if the marker file was left
  operations::configure(config)
  router.set_gate(site::gate)
  add_doc_routes / add_numbers_routes / add_observe_routes
  alerts::add_routes / notify::add_routes / operations::add_routes
  threads:
     alerts::run            (every 5 s: send, every 30 s: look)
     notify::run_telegram   (long polling of the bot, main only)
     status thread -> run_status -> count_numbers (every minute, main)
  on shutdown: alerts::stopping()   // remove the marker
```

Uyarı akışı:

```
any code:  alerts::raise(key,title,detail) / clear(key) / tell(title,detail)
              |  put an Event in the in-memory queue `events`
              v
alerts::run loop (every 5 s)
   check()   (every check_every = 30 s) -> raise/clear for disk, os updates, backup, database,
                                           scylla, 5xx errors, slow requests, dead members
   deliver() -> on the main: take(event)      -> active map or send() for "tell"
                on a node:   POST /api/network/alert to the main (from_member -> take)
   remind()  -> on the main: send "Problem" / "Still a problem" (every 30 min) / "Resolved"
   send()    -> mail to every admin + Telegram chat + Discord webhook
```

Bir geliştirici için bildirim akışı:

```
billing code -> notify::tell(db, user, event, title, text, once)
     -> settings_of(user) says which channels: email? telegram?
     -> mail::send_to_user(... kNotice ...)    and/or   Telegram sendMessage to the linked chat

Account page -> POST /api/account/telegram/link -> a code (10 min) in telegram_codes -> a t.me link
user opens the link, bot gets "/start CODE" -> run_telegram() -> hear() -> user_telegram row
```

Doküman akışı: admin dokümanları `POST /api/admin/docs/*` ile oluşturur, kaydeder, taşır ve siler; doküman sitesi `GET /api/docs` (menü) ve `GET /api/docs/page?slug=...` ile okur. Yapay zekâ asistanları aynı sayfalara `/mcp` ve `/mcp/docs` üzerinden sorar: bir soruyu cevaplayan bölümleri `docs_search.cpp` bulur.

Sayı akışı: main her dakika `count_numbers` fonksiyonunu çağırır; bu fonksiyon yaşayan her node'a kısa ömürlü bir bilet (ticket) ile `GET /api/network/numbers` sorar, cevapları toplayıp `last_numbers` içine koyar; ana sayfa `GET /api/site/numbers` ile okur.

Ana sayfanın başlığının arkasına yeni bir videonun yolu:

```
admin side -> POST /api/admin/hero/upload?kind=picture|video   (bytes)
     -> open_upload: admin, kind, size, number of files, room on the disk
     -> Upload collects the bytes -> keep(): kind by the first bytes -> row in hero_files -> bucket "site" of the file store
     <- 201 { id }                 nobody gets the file yet
admin side -> POST /api/admin/hero { order, scenes }
     -> read() checks every field -> every file has to be there -> site_settings.hero -> load()
     -> files no scene has any more are deleted
visitor    -> GET /api/site  -> "hero": the order and the shown scenes
           -> GET /api/site/hero?id=<id>  -> the bytes, or a part of them
```

## Dosyalar

### `include/ansekai/site/alerts.hpp` — uyarı modülünün genel yüzü

`ansekai::site::alerts` isim alanını (namespace) bildirir. En üstteki yorum modülün kuralıdır: bir sorun başladığında söylenir, sürdüğü sürece yarım saatte bir yeniden söylenir ve bittiğinde bir kez söylenir; node main'e söyler, main admin'lere söyler.

#### `configure(const core::Config &config)`
Başlangıçta `main.cpp` tarafından bir kez çağrılır. Disklerin nerede olduğunu ve test ayarlarını okur. Gövdesi `alerts.cpp` içindedir.

#### `raise(key, title, detail)`
"Bu sorun şu an sürüyor." `key` sorunu bu sunucuda adlandırır; aynı key ve aynı title ile yeniden çağırmak hiçbir şey yapmaz; aynı key ile başka bir title ise sözleri değiştirir ve yeniden gönderir. Birçok yerden çağrılır; örneğin `rooms/remote_data.cpp` (key `"trips home"`), `billing/billing.cpp` (key `"paddle webhook"`), `site/operations.cpp` (geride kalan her SDK mağazası (store) için bir key) ve `alerts.cpp` içindeki `check()`.

#### `clear(key)`
"Sorun bitti." Key yükseltilmemişse (raise edilmemişse) hiçbir şey yapmaz.

#### `tell(title, detail)`
Bir kez olan bir şey (bir chargeback, bir çökme, bir admin'in ikinci faktör değişikliği). Çağıranlar: `auth/second_factor.cpp`, `data/leases.cpp`, `billing/billing.cpp`.

#### `started()` ve `stopping()`
Çökme tespiti. `started()` açılışta çağrılır; `stopping()` temiz bir kapanışta çağrılır.

#### `run(std::stop_token stop)`
Çalışan (worker) döngü. `stop` gelene kadar çağıran iş parçacığında (thread) çalışır. `main.cpp` bunu bir `std::jthread` içinde başlatır.

#### `add_routes(http::Router &router)`
`/api/health`, `/api/admin/alerts` (GET, POST), `/api/admin/alerts/test` ve `/api/network/alert` rotalarını kaydeder.

### `include/ansekai/site/legal.hpp` — şartların kabulü

#### `kTermsVersion`
`inline constexpr std::string_view` = `"2026-12-29"`. Yasal sayfaların (şartlar, gizlilik, iade) en son değiştiği gün. Sayfaların kendisi frontend'de durur; burada yalnızca kabul saklanır. Her kabul satırı, kabul edilen sürümü tutar. Kullanıcılara yeni bir metni kabul ettirmek için bu tarih değiştirilir.

#### `accepted_terms(const nlohmann::json &body)`
Yalnızca gövdede `true` olan boolean bir `acceptTerms` varsa true döndürür. Çağıranlar: `auth/routes.cpp` (kayıt olma) ve `billing/billing.cpp` (iki satın alma rotası).

#### `record_acceptance(database, user_id, email, kind, detail, ip)`
`terms_acceptances` içine bir satır yazar. Çağıranlar: kayıt olma (`kind` `"sign_up"`, detail `""`, `"google"`, `"pre-registration"` ya da bir game jam'in koduyla gelen için `"jam"`) ve satın almalar (`kind` `"purchase"`, detail `"balance:500"` ya da `"plan:interval"` gibi).

### `include/ansekai/site/notify.hpp` — geliştiriciler için bildirimler

İsim alanı `ansekai::site::notify`. Üstteki yorum: bir geliştiriciye hesabı hakkında e-posta ve kendi Telegram'ı ile ne ulaşır; her olay, geliştiricinin seçtiği kanallarda gider.

#### Olay adı sabitleri
`kBalanceLow = "balance_low"`, `kSpendFast = "spend_fast"`, `kTopup = "topup"`, `kRegionsStopped = "regions_stopped"`, `kGameStopped = "game_stopped"`. Bunlar hem kullanıcının ayar JSON'unun anahtarlarıdır hem de `tell` fonksiyonunun `event` argümanıdır. Anlamları aşağıdaki tabloda.

#### `settings_of(database, user_id)`
Kullanıcının ayar JSON'unu, varsayılanlar doldurulmuş olarak döndürür.

#### `tell(database, user_id, event, title, text, once = false)`
Bir olayı kullanıcının seçtiği kanallarda gönderir. `once = true`, `clear` çağrılana kadar aynı olayı sessiz tutar.

#### `clear(database, user_id, event)`
Olayı yeniden söylenebilir yapar.

#### `run_telegram(std::stop_token stop)`
Bot dinleyicisi, yalnızca main'de.

#### `add_routes(router)`
Hesap sayfası rotaları.

### `include/ansekai/site/operations.hpp` — Operations admin sayfası

İsim alanı `ansekai::site::operations`: `configure(config)`, `run(stop)` ve `add_routes(router)`. Yorum şöyle der: main her SDK mağazasına (SDK'ların yayımlandığı yerler) bakar ve GitHub'daki son sürümle karşılaştırır, geride kalan bir mağazayı admin'lere söyler ve AWS'ye günde bir kez EC2'nin ne kadar tuttuğunu sorar. Gövdeler bu bölümde olmayan `src/site/operations.cpp` içindedir. `main.cpp` başlangıçta `configure` ve `add_routes` çağırır, `run` fonksiyonunu bir iş parçacığında çalıştırır.

### `include/ansekai/site/site.hpp` — sunucunun ayarları ve site API'sinin geri kalanı

#### `struct Settings`
`site_settings` satırının bellekte tutulan bir kopyası; böylece bir istek bunu öğrenmek için veritabanını beklemez. Alanlar, sırasıyla (tüm varsayılanlar yapının içindedir):
- `setup_done` (false): kurulum sihirbazı (setup wizard) bitti.
- `language` ("en").
- `is_public` (false): site herkese gösterilir. `landing` (false): ana sayfa açık.
- `sign_in` (true), `sign_up` (true): kapılar (giriş ve kayıt).
- `admin_path`: yönetim tarafının gizli yolu.
- `content` ("{}"): ana sayfa içeriğinin JSON'u.
- `role` ("main"): "main" ya da "node". Bir node'da site yoktur.
- `network_id`, `network_secret`, `node_name`, `gossip_key`, `region`: bu sunucunun ağ kimliği. `network_secret` ve `gossip_key` veritabanında kilitlidir (`enc1:`).
- `ticket_public`, `ticket_private` (özel olan yalnızca main'de): imzalı biletler için anahtarlar. `ticket_private` kilitlidir (`enc1:`).
- `certificate`: main tarafından imzalanmış JSON.
- `member_secret`: yalnızca node'da; main'e kim olduğunu kanıtlar. Kilitlidir (`enc1:`).
- `member_private`, `member_public`: bu sunucunun gossip'i ve üye çağrılarını imzaladığı anahtar; açık (public) kısım sertifikasındadır. `member_private` kilitlidir (`enc1:`); yukarıdaki satırları `site::load`, `secrets::open` ile açar.
- `scylla_user`, `scylla_password` (""): Ağ sayfasında yazılan ScyllaDB girişi, bir node onu main'den alır. `.env` içindekinden önce geçerlidir. `scylla_password` kilitlidir (`enc1:`).
- `unlimited` (false): herkesin sınırsız planı var, kimse ödemez.
- `pre_registration` (false): bir kayıt admin'i bekler, bir game jam'in koduyla gelen beklemez.
- `peer_transport` ("tcp"): üyelerin birbirini nasıl çağırdığı: http, tcp ya da quic.
- `docs_url`: doküman sitesinin adresi; boşsa ana sayfadaki bağlantı gizlenir.
- `heartbeat_url`: dışarıdaki bir servis bu sunucuyu her dakika burada duyar.
- `legal` ("{}"): satıcının adı, adresi, e-postası, ülkesi JSON olarak; yasal sayfalar bunu adlandırır.
- `paddle_environment`: "sandbox" ya da "production"; boşsa env dosyasındaki değer kalır.
- `payments_enabled` (true), `payments_note`.
- `plan_requests` (false): hesaplar bir form ile admin'den plan isteyebilir.
- `alerts` ("{}"): JSON `email`, `telegramToken`, `telegramChat`, `discordWebhook`. `alerts.cpp` ve `notify.cpp` tarafından okunur. `telegramToken` ve `discordWebhook` JSON'un içinde kilitlidir (`secrets::seal_alerts`).
- `trials` ("{}"), `prices` ("{}"): denemeler (trial) ve Paddle fiyatları için JSON.

#### Burada bildirilen fonksiyonlar
- `load(database)`: ayarları veritabanından okur; başlangıçta ve her değişiklikten sonra çalışır (`alerts::admin_set` bunu çağırır). Gövdesi `site.cpp` içinde.
- `settings()`: bellekteki kopyanın bir `shared_ptr<const Settings>` değerini döndürür. Ucuzdur, her iş parçacığından güvenlidir.
- `is_local(request)`: istek bu makineden mi geldi; frontend istemci adresini yalnızca kendisinin koyabildiği bir başlığa (header) yazar. `auth/routes.cpp` ve `metrics/metrics.cpp` tarafından kullanılır.
- `admin_of(request)`: istek admin yolunu biliyorsa ve admin ise admin kullanıcıyı döndürür; bu bölümdeki her admin rotası bununla başlar ve boş geldiğinde 404 `not_found` cevaplar (gizli yol gizli kalsın diye 404). TOTP'si olmayan admin ve admin tarafını henüz açmamış bir oturum için de hiçbir şey döndürmez (`admin_before_second_step` ve `admin_before_unlock` döndürür).
- `admin_before_second_step(request)`: ikinci adımı olsun olmasın aynı admin. Yalnız ikinci adımı kuran route'lar ve `/api/admin/state` (panele bunu istemesini söyler) kullanır.
- `set_second_step_required(required)`: ikinci adım kuralını açar veya kapatır. `main.cpp` bunu `config.admin_second_step` ile çağırır (varsayılan açık); e2e testleri kapatır.
- `gate(request)`: bu sunucunun göstermediği bir isteği cevaplar; boş demek devam et demektir. `router.set_gate` ile kaydedilir; `storage/routes.cpp` içinde de çağrılır.
- `add_routes(router, config)`: `/api/site`, `/api/setup`, `/api/admin` rotaları; config router'dan uzun yaşamalıdır.
- `pre_register`, `pre_register_google`, `turned_away`, `close_request`, `pre_registration_state`, `add_pre_registration_routes`: ön kayıt (kayıt admin'i bekler). Gövdeler `pre_registrations.cpp` içinde.
- `add_plan_request_routes`: plan isteği formu ve admin kararları (`plan_requests.cpp`).
- `add_doc_routes`: `docs.cpp` içinde tanımlı, aşağıda anlatılıyor.
- `add_user_routes`: hesap listesi, askıya alma (suspend), yasaklama (ban) (`users.cpp`).
- `add_observe_routes`: `observe.cpp` içinde tanımlı.
- `run_status(stop, minute)`: main'in durum (status) iş parçacığı; her dakika cevap veren bölgeleri sayar, kesintileri (outage) açar ve kapatır, `count_numbers` fonksiyonunu çağırır, heartbeat'i atar. `minute` testlerde daha kısadır (`config.status_minute_seconds`).
- `add_status_routes`: `/api/site/status`.
- `count_numbers(database)`: `numbers.cpp` içinde tanımlı.
- `add_numbers_routes`: `numbers.cpp` içinde tanımlı.

### `src/site/legal.cpp` — yasal yardımcıların gövdeleri

İki fonksiyon, yukarıdaki başlık dosyası bölümünde anlatıldı. Ayrıntılar:

#### `accepted_terms`
Önce `body.is_object()` kontrol eder; dizi (array) ya da string olan bir gövde false döndürür. `find("acceptTerms")` kullanır, boolean ve true olmasını ister. `"true"` string'i kabul edilmez.

#### `record_acceptance`
Tek bir `INSERT INTO terms_acceptances (user_id, email, kind, version, detail, ip)`. `user_id` `$1::uuid` olarak çevrilir (cast); boş bir `user_id` NULL bir `db::Value()` olarak saklanır (bu, henüz hesabın olmadığı bir ön kayıt için kullanılır). Saklanan sürüm `kTermsVersion`'dır. Sorgu başarısız olursa bir veritabanı hatası fırlatır (throw); çağıranlar burada yakalamaz.

### `src/site/observe.cpp` — admin gözlem sayfası

Tek bir rota, `GET /api/admin/observe`; ağın sağlığını bu sunucunun gördüğü şekilde verir.

#### isimsiz isim alanındaki (anonymous-namespace) `started`
Program yüklenirken alınan bir `steady_clock` zamanı; sunucunun `uptime` değeri şimdi eksi bu değerdir.

#### `count(sql, values = {})`
İş parçacığının veritabanı bağlantısında (`db::thread_connection()`) bir sorgu çalıştırır ve ilk satırın ilk sütununu `int64_t` olarak döndürür (`std::stoll`). Sorgunun her zaman bir satır döndüreceğini varsayar (bir `count(*)`).

#### `observe(request)`
Yalnızca admin (aksi halde 404). JSON üretir:
- `members`: `network_members` her satırı için bir kayıt (role, joined_at, name sırasıyla): `name`, `role`, `region`, `self` (name bu sunucunun `node_name` değerine eşit), `gossip::health()` kaynaklı `status` ve `software` (gossip onu hiç duymadıysa `"unknown"` ve `""`), `games` (silinmemiş ve `home` değeri bu üye olan oyunlar). `homes::call_stats()` üyeyi biliyorsa ayrıca `calls`: `total`, `failed`, `averageMs`, `inFlight`, `leftAlone`, `lastFailure`.
- `server`: `name`, `role`, `region`, `software` (`network::protocol::software()`), `format` (`protocol::sending()`), saniye cinsinden `uptime`.
- `games`: `active` (state ready), `pending`, `deleted` (silinmiş ama temizlenmemiş), `purged`, `held` (`ANSEKAI_GAME_STOPPED("g","u")` makrosuyla durdurulmuş: sahibinin sınırları yüzünden durdurulan oyun), `homeNotTold` (home'una henüz durması söylenmemiş silinmiş oyunlar: `NOT home_stopped`).
- `accounts`: `total`, `suspended`, `banned` (durum (status) yalnızca `status_until` null ya da gelecekteyse active).
- `scylla`: `enabled`, `connected`, `lastShared` (`usage::last_shared()`).
Çok sayıda sayım, çağrı başına çok sorgu demektir; sayfa "birkaç saniyede bir" sorar. Üye başına bir `count` çalıştırır, yani maliyet ağın büyüklüğüyle artar.

#### `add_observe_routes(router)`
Rotayı Blocking olarak kaydeder.

### `src/site/numbers.cpp` — ana sayfanın canlı sayıları

#### `kMaxMemberNumber = 10'000'000`
Bir üyenin cevabı `[0, 10 000 000]` aralığına sıkıştırılır (clamp); böylece yalan söyleyen ya da bozuk bir üye diğerlerinden çalamaz ya da toplamı taşıramaz (overflow).

#### `struct Numbers { online, matches }`
Main'in son dakikada duyduğu şey.

#### `numbers_mutex`, `last_numbers`
Mutex ile korunan `std::optional<Numbers>`. `count_numbers` bir kez çalışana kadar boştur.

#### `count(database, sql)`
Observe'deki ile aynı yardımcı: ilk satırın ilk sütunu tamsayı olarak.

#### `own(database)`
Yalnızca bu sunucunun sayıları: `realtime::hub().open()` (şu an canlı istemciler) ve son günde oluşturulan odalar (`rooms` tablosu, `created_at > now() - 1 day`), nerede çalışmış olurlarsa olsunlar. Not: rooms sorgusu yalnızca burada barındırılan odaları değil, bu sunucunun veritabanındaki satırları sayar.

#### `member_numbers(request)`
Rota `GET /api/network/numbers`, main'in bir node'a sorması için. Yalnızca bu sunucu bir `node` ise ve istekte geçerli bir bilet (`homes::read_ticket`) varsa kabul eder; biletin `user` ve `game` değerlerinin ikisi de `"-"` olmalıdır (kullanıcısız ve oyunsuz, üyeden üyeye bir bilet). Aksi halde 404. `{online, matches}` döndürür.

#### `site_numbers(request)`
Rota `GET /api/site/numbers`, herkese açık. `online` ve `matches` (main bir kez sayana kadar null), `games` (ready olan ve silinmemiş oyunların sayısı) ve `uptime` döndürür: `status_days` satırlarının son 90 günü üzerinden `(checked - down) / checked`, hiçbir şey kontrol edilmediyse null.

#### `admin_games(request)`
Rota `GET /api/admin/games`, yalnızca admin: hazır oyunların `id`, `name` değerleri, küçük harfli ada göre sıralı, en fazla 500; böylece admin ana sayfada gösterilecek oyunları seçebilir.

#### `count_numbers(database)` (herkese açık)
Yalnızca main (`status.cpp` içinden, `run_status` tarafından çağrılır). `own` ile başlar, sonra role değeri `node` olan her `network_members` satırı için gossip'in `"alive"` demediği üyeleri atlar (böylece ölü birini asla beklemez). `homes::call_member(name, "GET", "/api/network/numbers", ..., ticket("-", "-", name, 60 s))` çağrısını yapar. Kötü bir cevap (durum 200 değil, nesne değil, alanlar eksik ya da tamsayı değil) `std::cerr`'e "didn't tell its numbers" olarak yazılır ve atlanır. İyi sayılar sıkıştırılır ve toplanır. Sonunda toplamı kilit altında `last_numbers` içine koyar. Not: node'lar kendi odalarını sayar ama rooms sayısı tüm veritabanı satırlarını içerir, dolayısıyla çakışma mümkündür (belirsiz: odalar her veritabanına çoğaltılıyor (replicate) mu).

#### `add_numbers_routes(router)`
Yukarıdaki üç rotayı kaydeder.

### `include/ansekai/site/hero.hpp` ve `src/site/hero.cpp`: ana sayfanın başlığının arkasındaki sahneler

Sahne, bir resim ve onunla başlayan bir videodur. Bazıları frontend ile gelir, bir admin kendi dosyalarıyla başkalarını ekler. Bu dosya listeyi (`site_settings`'in `hero` sütunu), dosyaların satırlarını (`hero_files` tablosu) ve baytları (dosya deposunun `site` bucket'ı; oyunların dosyalarından ayrıdır, bu yüzden onların hiçbir planı ve süpürmesi bunları saymaz) tutar. Her şey `ansekai::site::hero` isim alanındadır. Migration'ı `195_hero_scenes.sql`'dir.

#### Sabitler
`kSiteBucket` `"site"`, `kMaxVideo` 16 MiB, `kMaxPicture` 2 MiB, `kMaxScenes` 20, `kMaxAlt` 300 (harf), `kMaxFiles` 100 (henüz hiçbir sahnede olmayanlarla birlikte), `kPiece` 256 KiB (bir dosyadan bir seferde ne kadar okunduğu), `kFileFields` (`wide`, `wideStill`, `tall`, `tallStill`).

#### `struct Stored`, `struct State`, `state()`
`Stored` bir dosya hakkında bilinenlerdir: tür, boyut ve etag. `State`; `scenes` (adminin kaydettiği her şey), `shown` (ziyaretçinin aldığı) ve `files` (kaydedilmiş bir sahnenin adını verdiği dosyalar) tutar. Ayarlar gibi bir mutex altında `shared_ptr<const State>`'tir: okuyanlar işaretçiyi kopyalar ve veritabanını asla beklemez.

#### `text_field`, `files_of(scenes)`, `is_built_in(id)`, `is_color(text)`
`files_of`, sahnelerin adını verdiği bütün dosyaların id'lerini toplar. `is_built_in`, en çok 20 küçük harften oluşan bir ad için doğrudur: bu frontend'in bir sahnesidir. `is_color`, `#` ve altı küçük hex harf ister.

#### `video_type(bytes)` ve `picture_type(bytes)` (herkese açık)
Bir dosyanın ilk baytlarına göre türü; gönderenin ne iddia ettiği sayılmaz. Video, MP4 (on iki bilinen markadan biriyle `ftyp` adlı bir kutu) ya da WebM'dir; resim PNG, JPEG ya da WebP'dir. Başka her şey boş döner: QuickTime, HEIC, düz Matroska, SVG, HTML.

#### `read(body, wrong)` (herkese açık)
Adminin kaydettiğini okur ve yalnızca bildiği alanları geri verir. Boş dönerse reddedilmiştir, sözcüğü `wrong` içindedir.

- `order`, `turn` ya da `random`'dır; `scenes` en çok 20 öğeli bir listedir (`too_many_scenes`). Her sahnenin başka hiçbirinde olmayan bir `id`'si ve boolean bir `shown` değeri vardır.
- Frontend'in bir sahnesinde yalnızca `id` ve `shown` kalır, geri kalan her şeyi oradadır.
- Eklenen bir sahnenin id'si UUID'dir; ayrıca `words` (`light` ya da `dark`), `sky` (bir renk), `focus` (0 ile 100 arasında bir tam sayı), `en` ve `tr` ile `alt` (300 harfin üstünde `alt_too_long`, bayt değil harf sayılır; ikisi de boşsa `alt_missing`: videoyu göremeyen ne gösterdiğini duyar) ve dosyaları vardır. `wide` ile `wideStill` gereklidir, `tall` ile `tallStill` ya birlikte gelir ya hiç gelmez.
- En az bir sahne gösterilir (`nothing_shown`). Yanlış olan başka her şey `invalid_request`'tir.

Bu değerler sayfanın bir stiline ve bir betiğine girer; her birinin denetlenmesi ve geri kalanın atılması bu yüzdendir.

#### `load(database)` (herkese açık)
Sütunu ve sahnelerin adını verdiği dosyaların satırlarını yeni bir `State` içine okur ve yerine koyar. Etag'i olmayan satırlar alınmaz, onların baytları hiç gelmemiştir. Yüklemeler birbiri ardına çalışır, böylece bir değişiklikten önceki bakış sonrakinin yerine asla geçmez. Bunu `site::load` çağırır, yani başlangıçta ve ayarların her değişiminden sonra çalışır; `admin_save` de çağırır.

#### `shown()` (herkese açık)
Sıra ve gösterilen sahneler, admin bir şey değiştirmediyse `{}`. `site.cpp` içindeki `settings_json` bunu `/api/site` cevabına `hero` olarak koyar.

#### `admin_list(request)`
`GET /api/admin/hero`, yalnızca admin. `{hero, limits: {video, picture, scenes}}`: kaydedilen her şey, gizli sahneler de.

#### `admin_save(request)`
`POST /api/admin/hero`, yalnızca admin. Gövde `read`'den geçer (sözcüğüyle 400). Tek bir transaction içinde ve aynı anda tek bir kayıt olacak şekilde (`line_up`): her dosya var olmalı ve sahnenin onu gösterdiği şey, yani video ya da resim olmalıdır (400 `file_not_found`), sonra sütun yazılır. Commit'ten sonra durumu yükler ve bir sahnenin önceden sahip olduğu, artık hiçbirinde olmayan dosyaları ve bir günden uzun süredir sahnesiz duranları siler. Silinemeyen loglanır ve sonraki kayda kalır; ona ne olursa olsun sahneler kaydedilmiştir. `{hero}` döndürür.

#### `forget(database, ids)`
Dosyaları siler: önce baytlar, sonra satır. Baytları silinemeyen bir dosyanın satırı kalır, böylece yeniden denenir.

#### `open_upload(request, size, context)`, `class Upload`
`POST /api/admin/hero/upload?kind=video|picture`, bir akış (stream) rotası. Tek bayt okunmadan önce: admin (404), bilinen bir tür ve bir boyut (400 `invalid_request`), çok büyük değil (413 `file_too_large`), 100'den az dosya (403 `too_many_files`), diskte yer (507 `disk_full`).

`Upload` baytları bellekte toplar, bunun için yeterince azdırlar, ve bir şey saklanmadan önce bütününe bakar. `keep()` thread havuzunda çalışır: ilk baytlardan tür (400 `invalid_video` ya da `invalid_picture`), veritabanından bir id, henüz yoksa bucket, sonra etag'i boş bir satır, sonra baytlar, sonra etag. Satır önce gelir, çünkü satırsız baytlar orada kalıcı olarak dururdu, baytsız bir satır ise sonraki bir kayıtla gider. Başarısız bir yazma satırı geri alır ve 507 `disk_full` ya da 500 `storage_failed` cevaplar. Başarı 201 `{id, type, size}`'dır.

#### `open_download(request, size, context)`, `class Download`
`GET /api/site/hero?id=<id>`, gate'in geçirdiği herkes için bir akış rotası. Yalnızca kaydedilmiş bir sahnenin adını verdiği dosya bilinir, başka her şey 404 `file_not_found`'dur; yalnızca yüklenmiş bir dosya kimsenin değildir. Aynı etag'li `If-None-Match` 304 alır. `Range` başlığı 206 ile bir parça alır, sonunu aşan 416 `invalid_range`: Safari bunsuz video oynatmaz. Başlığı `http::parse_range` okur, oyunların dosyaları da onu kullanır.

Başka bir dosyanın id'si de başkadır, bu yüzden cevap bir yıl saklanabilir (`max-age=31536000, immutable`); herkese açık bir sitede `public`, değilse `private` olarak. Tür, sunucunun bulduğu türdür; yanında `X-Content-Type-Options: nosniff`, hiçbir şeye izin vermeyen bir `Content-Security-Policy` (`default-src 'none'; sandbox`) ve `Cross-Origin-Resource-Policy: same-origin` gider.

#### `add_routes(router)` (herkese açık)
Dört rotayı kaydeder. `site::add_routes` çağırır.

### `src/site/docs.cpp` — veritabanında saklanan doküman sayfaları

Sabitler: `kMaxTitle = 120`, `kMaxSection = 60`, `kMaxSlug = 80`, `kMaxBody = 120*1024` bayt, `kMaxDocs = 500`, `kStep = 10` (pozisyonlar boşluk bırakır, böylece yeni bir doküman iki dokümanın arasına girer). Makrolar: `ANSEKAI_DOC_TIME(column)` bir sütunu UTC ISO zamanı `YYYY-MM-DDTHH24:MI:SSZ` olarak yazdıran bir SQL `to_char` üretir; `ANSEKAI_DOC_COLUMNS` seçim listesidir: `id, slug, title, section, position, published, updated_at`.

#### `text_field(body, name)`
String değerini döndürür; eksikse ya da string değilse `""`.

#### `valid_slug(slug)`
Boş değil, en çok 80, `-` ile başlamıyor ya da bitmiyor, `--` yok, yalnızca `a-z`, `0-9`, `-`. Slug bir sayfanın adresidir.

#### `summary_json(row)`
Satırdan JSON: `id, slug, title, section, position (int), published (bool, "t"), updatedAt`.

#### `public_list(request)`
`GET /api/docs`. Yayımlanmış dokümanlar, önce pozisyona sonra başlığa göre sıralı, `id` ve `published` çıkarılmış olarak. Doküman sitesi menüsünü bundan kurar.

#### `public_page(request)`
`GET /api/docs/page?slug=...`. `body` ile birlikte yayımlanmış tek bir doküman; aksi halde 404 `doc_not_found` (yayımlanmamış doküman bulunamaz).

#### `admin_list(request)`
`GET /api/admin/docs`. Yayımlanmış ya da yayımlanmamış tüm dokümanlar. Yalnızca admin.

#### `admin_detail(request)`
`GET /api/admin/doc?id=...`. `body` ile tek bir doküman. uuid olmayan bir id 404 `doc_not_found` verir.

#### `read_change(request, body, needs_doc)`
Her POST'un ortak başlangıcı. JSON'u ayrıştırır (parse), admin'i kontrol eder (404), JSON içerik türünü (content type) ve nesne gövdesini kontrol eder (400 `invalid_request`), `needs_doc` ise `id` değerinin var olan bir uuid olduğunu kontrol eder (404 `doc_not_found`). İsteğe bağlı (optional) bir Response döndürür: boş demek devam et demektir. Gövdeyi admin'i kontrol etmeden önce ayrıştırdığına dikkat; zararsız bir sıra.

#### `check_fields(slug, title, section)`
Hatalar: 400 `invalid_slug`, `invalid_title` (boş ya da 120'den uzun), `invalid_section` (60'tan uzun).

#### `admin_create(request)`
`POST /api/admin/docs/create`. Doğrular, 500 dokümanda reddeder (403 `too_many_docs`), gövde `"# <title>\n\n"` ile ekler (insert), pozisyon = aynı bölümün (section) en büyük pozisyonu, yoksa tümünün en büyüğü, yoksa 0, artı 1; sonra `row_number()` kullanarak (position, created_at) üzerinden tüm dokümanları `place * 10` olarak yeniden numaralandırır; böylece yeni doküman bölümünün hemen arkasına oturur. 201 `{id}` döndürür. Yinelenen bir slug (slug üzerinde unique ihlali) 409 `slug_taken` verir; diğer veritabanı hataları yeniden fırlatılır. Ekleme ve yeniden numaralandırma iki ifadedir, bir transaction içinde değildir; bu yüzden aralarında bir çökme pozisyonları biraz düzensiz bırakır ama zararsızdır.

#### `admin_save(request)`
`POST /api/admin/docs/save`. `id`, `slug`, `title`, `section`, `body` ve boolean `published` ister. 120 KiB'ı aşan gövde 413 `body_too_large` verir; eksik ya da boolean olmayan `published` 400 verir. Satırı ve `updated_at` değerini günceller. Yinelenen slug'da 409. Bir slug'ı değiştirmek eski bağlantıları bozar (yönlendirme yok).

#### `admin_move(request)`
`POST /api/admin/docs/move`, `direction` `"up"` ya da `"down"` (aksi halde 400 `invalid_direction`). Bir `db::Transaction` içinde tüm sırayı yükler, dokümanı komşusuyla değiştirir (swap), tüm pozisyonları `(place+1)*10` olarak yeniden yazar, commit eder. Liste global olduğu için, başka bir bölümün dokümanını geçen bir doküman onunla yalnızca yer değiştirir. Kod dokümanın `section` metnini hiç değiştirmez, oysa fonksiyonun üstündeki yorum başka bir bölüme geçen dokümanın onun adını "aldığını" söyler (yorum ve kod çelişiyor; çalışan koddur). Kenarlarda hiçbir şey hareket etmez. `transaction.commit()` öncesinde bir şey fırlatırsa, `db::Transaction` yıkıcısı (destructor) tüm işi geri alır (başlığı, commit etmeden kapsamdan çıkmanın işi geri aldığını söyler).

#### `admin_delete(request)`
`POST /api/admin/docs/delete`. Satırı siler; geri alma yok.

#### `add_doc_routes(router)`
Sekiz rotayı kaydeder: `GET /api/docs`, `GET /api/docs/page`, `GET /api/admin/docs`, `GET /api/admin/doc`, `POST /api/admin/docs/create|save|move|delete`.

### `src/site/docs_search.cpp` — dokümanlarda arama

Başlığı `include/ansekai/site/docs_search.hpp`, namespace'i `ansekai::site::docs`. Yapay zekâ asistanları dokümanlara [backend-mcp](../backend-mcp/part-1.md#stdvectortool-make_docs_tools) içindeki `search_docs` ve `read_doc` araçlarıyla sorar, cevabı bu dosya bulur. Bütün sayfalara değil sayfaların bölümlerine bakar: "room tick rate" sorusu odalar hakkındaki 14 KB'a değil, tick hızlarının tablosuna götürmeli.

Dokümanlar birkaç yüz kilobayt, bu yüzden dizin bellekte durur; bunun için ne bir tablo ne de bir arama motoru var. PostgreSQL zaten elinde olan iki şeyi verir: İngilizce kelimelerin köklerini ve her satırın sürümünü.

#### `struct Page`, `struct Part`, `struct Passage`, `struct Hit`
`Page`: slug, title, section (menüdeki grubu) ve body. `Part`: bir sayfanın tek bir bölümü; `heading`'i, üstündeki `##` başlığı (`above`), `anchor`'ı, `level`'ı (2, 3 ya da sayfanın başı için 0) ve gövdede nerede başlayıp bittiği. `Passage`: bir başlığın adı, anchor'ı ve Markdown'ı. `Hit`: bir sayfa, bir bölüm ve metninden bir parça; iki işaretçi de dizinin içini gösterir, yani elinde bir hit olan dizini de tutar.

#### `parts_of(page)` (public)
Bir sayfayı `##` ve `###` başlıklarında böler. İlkinden önce duranlar başlıksız bir bölümdür. Kod bloğunun (üç ya da daha çok ters tırnak veya `~`) içindeki bir satır asla başlık sayılmaz. Anchor'lar doküman sitesinin ürettikleridir: aralarında tek tire olan küçük harfler ve rakamlar, tekrar eden bir başlık için `-1`, `-2`, sayfanın adını söyleyen ilk `#` başlığı için ise hiçbiri. Onları doküman sitesindeki `src/lib/markdown.ts` içinde duran `idOf` ile birlikte değiştir.

#### `below(page, heading)` (public)
Bir başlığın bölümü: `##` için altındaki `###`'lerle birlikte, `###` için bir sonraki başlığa kadar. Büyük küçük harf ve başındaki `## ` fark etmez, anchor'ı da onu bulur. Sayfada böyle bir başlık yoksa boştur.

#### `words_of(text)`
Bir metni küçük harfli kelimelere ayırır, her birinin yeriyle:
- Bir kod adı kendisini (`ansekai.mail.send`), sonlarını (`mail.send`) ve içindeki her kelimeyi (`ansekai`, `mail`, `send`) verir. `AnsekaiClient`; `ansekaiclient`, `ansekai` ve `client` verir.
- `player's`, `player` verir; `isn't` hiçbir şey vermez.
- 64 bayttan uzun kelimeler atlanır, onlar anahtar ve hash'tir.

#### `stems_of(words)`
`ts_lexize('english_stem', ...)` ile tek bir sorgu: "saving" ve "saves", "save" olur; "how" ve "the" gibi kelimeler boş kalır. Sözlük her PostgreSQL ile gelir.

#### `class Index`
Sayfalardan bir kez kurulur, sonra yalnızca okunur, bu yüzden bütün thread'ler onu paylaşır.
- Yapıcısı sayfaları ve kökler için bir fonksiyon (`Stems`) alır, birim testi kendisininkini verir. Her bölümdeki her kelime için bir ağırlık tutar: başlıktaysa 2.5, sayfanın adındaysa 2, üstteki `##` başlığındaysa 1, menüdeki grubundaysa 0.3 ve metin için en çok 2.2; metinde sık geçen bir kelime daha çok, uzun bir metindeki daha az sayılır (BM25). Sayfanın başında başlık yerine sayfanın adı durur. Arka arkaya gelen iki kelime kendi başına bir terimdir.
- `asked(question)`: bir sorunun terimleri ve her birinin ne kadar saydığı, kaç bölümde geçtiğine göre: `log(1 + (N - n + 0.5) / (n + 0.5))`. En az 3 harfli bir kelime, başında durduğu daha uzun kelimeleri de yarı değerle karşılar. Soruda da metinde de yan yana duran iki kelime 0.4 fazladan sayılır. "want" ya da "please" gibi kelimeler onda bir sayılır. İlk 32 kelime sayılır.
- `search(question, most)`: bunu her bölüm için toplar. Hiçbir kelime şart değildir. En iyi bölümler önce gelir, bir sayfadan en çok 3.
- `piece_of(...)`: bölümün, kelimelerin en çoğunu tutan 600 baytı; yakında bir satır başı varsa oradan başlar, iki ucunda da bütün harfler vardır.
- `find(slug)` ve `pages()`: bir sayfa ve hepsi.

#### `current()` (public)
Yayınlanmış sayfaların dizini. Yayınlanmış satırların `id` ve `xmin`'ini sorar: PostgreSQL her yazmada satıra başka bir `xmin` verir; kaydedilen, taşınan, gizlenen ya da silinen bir sayfa hemen görülür, bunu bir migration ya da `psql` kullanan biri yapmış olsa da. Hiçbir şey değişmediyse eldeki dizin döner, değiştiyse bir thread yenisini kurar (40 ms kadar) ve diğerleri onu bekler.

### `src/site/notify.cpp` — bildirimler ve Telegram botu

Sabitler: `kSendSeconds = 10` (curl zaman aşımı), `kPollSeconds = 25` (Telegram bir okumayı bu kadar tutar), `kCodeMinutes = 10` (bağlantı kodunun ömrü), `kMaxCents = 10 000 000` ($100 000, tutarlar için üst sınır), `kCurvePoints = 5` (ayın başı, çeyrekler, sonu).

#### `kDefaults`
Her olayı ve varsayılan kanallarını içeren bir JSON nesnesi. `balance_low`: email açık, telegram açık, `cents` 500. `spend_fast`: email, telegram açık, `curve` boş bir dizi (boş, "önceki ayı izle" demektir). `topup`: email kapalı, telegram açık. `regions_stopped` ve `game_stopped`: ikisi de açık.

#### `api()`
Telegram API tabanı: env `ANSEKAI_TELEGRAM_API` ya da `https://api.telegram.org` (testler bunu sahte bir sunucuya yönlendirir).

#### `collect(...)`
curl yazma geri çağrısı (write callback); veriyi bir string'e ekler.

#### `call_bot(token, method, body, seconds = kSendSeconds)`
libcurl ile `<api>/bot<token>/<method>` adresine JSON POST'lar, yalnızca http/https protokolleri, `CURLOPT_NOSIGNAL`. Cevabın `result` alanını döndürür; curl başarısız olduysa, cevap JSON değilse, `ok` true değilse ya da `result` yoksa JSON null döndürür. `seconds` kadar bekler (bloklar). Ağ hataları için asla fırlatmaz.

#### `bot_token(database)`
`site_settings` içindeki `alerts` JSON'unu okur, `secrets::open_alerts` ile açar ve `telegramToken` değerini alır; yoksa boş. Bu, admin uyarılarının kullandığı botun aynısıdır.

#### `bot_mutex`, `known_token`, `known_name`, `bot_name(token)`
Token başına bir kez `getMe` sorar ve botun `username` değerini `https://t.me/<name>` bağlantısı için bellekte tutar (mutex altında). `getMe` başarısız olursa isim boş kalır ve bir sonraki sefer yeniden sorar. Not: mutex ağ çağrısı sırasında tutulur.

#### `say(token, chat, text)`
`sendMessage` ile mesaj gönderir; başarısızlığı yok sayar.

#### `hear(database, token, message)`
Bota gönderilen tek bir mesajı ele alır. `chat` ve string `text` içeren nesne olmayan mesajları yok sayar. Sohbet id'si `chat.id` değerinin JSON dökümüdür. Durumlar:
- metin `/start ` ile başlar: gerisini kod olarak alır, tek bir SQL ifadesinde süresi dolmamışsa kodu `telegram_codes` içinden siler ve `user_telegram (user_id, chat_id, username)` için upsert yapar. "Linked..." ya da "That link is old or was used already..." cevaplar. Bir kod tek kullanımlıktır.
- metin `/stop`: bu sohbet için `user_telegram` satırını siler; bağlı olup olmadığını cevaplar.
- diğer her şey: Hesap sayfasını kullanmaya dair bir yönerge gönderir.
Kodsuz düz `/start` son duruma düşer.

#### `merged(stored)`
`kDefaults` ile başlar ve saklanan bir alanı yalnızca saklanan değer varsayılanla aynı türdeyse kopyalar (boolean için boolean, tamsayı için tamsayı, dizi için dizi). Bilinmeyen olaylar ve alanlar atılır. Saklanan ayarlar böyle temizlenir.

#### `telegram_state(request)`
`GET /api/account/telegram`. Giriş yapmış olmayı ister (401 `not_signed_in`). `available` (bir bot token'ı tanımlı), `linked`, `username`, `linkedAt` döndürür.

#### `telegram_link(request)`
`POST /api/account/telegram/link`. JSON zorunlu (400), giriş (401). Token yoksa ya da bot adı sorulamıyorsa: 503 `telegram_unavailable`. Kod olarak `auth::random_token(18)` üretir, bu kullanıcının eski kodlarını ve süresi dolmuşları siler, 10 dakika geçerli yeni bir kod ekler ve `{url: "https://t.me/<bot>?start=<code>"}` döndürür.

#### `telegram_unlink(request)`
`POST /api/account/telegram/unlink`. JSON isteği (400 `invalid_request`) ve giriş (401 `not_signed_in`) ister. Kullanıcının bağlantısını siler; bir bağlantı varsa ve bir bot varsa sohbete bir veda mesajı gönderir. `{}` döndürür.

#### `notifications(request)`
`GET /api/account/notifications`. Birleştirilmiş (merged) ayarları `notifications` altında döndürür.

#### `save_notifications(request)`
`POST /api/account/notifications`. Gövde `{notifications: {...}}`. Kontrol sırası: JSON ve şekil (400 `invalid_request`), sonra giriş (401). Var olup tamsayı olmayan `balance_low.cents` 400 `invalid_amount` verir (sessizce varsayılana dönmez). Sonra `merged` girdiyi temizler; `cents` `0..kMaxCents` içinde olmalıdır, değilse 400 `invalid_amount`. `spend_fast.curve` boş ya da tam 5 tamsayı olabilir, her biri `0..kMaxCents` aralığında ve azalmayan olmalıdır; aksi halde 400 `invalid_curve`. `users.notifications` içine jsonb olarak kaydeder ve temizlenmiş ayarları döndürür.

#### `settings_of(database, user_id)` (herkese açık)
`users.notifications::text` okur, ayrıştırır (ayrıştırma hatası `merged`'in yok saydığı bir JSON'a dönüşür) ve `merged` döndürür. Olmayan bir kullanıcı varsayılanları döndürür. Billing tarafından kullanılır (curve ve cents için).

#### `tell(...)` (herkese açık)
`once` ise önce `INSERT INTO notices_told ... ON CONFLICT DO NOTHING RETURNING` dener; hiçbir şey dönmediyse olay zaten söylenmiştir ve fonksiyon döner. Sonra kullanıcının `event` için kanallarını okur (`settings_of(...)[event]`; bilinmeyen bir olay adı null json verir ve null üzerinde `value()` çalışmaz: çağıranlar beş sabitten birini vermelidir — (arama null json verir ve nesne olmayan bir json üzerinde `wanted.value(...)` nlohmann'da fırlatır, yani çağrı hiçbir şey yapmak yerine fırlatır)). Email: `mail::send_to_user(... kNotice, {title, text})`. Telegram: sohbeti `user_telegram` içinde arar, bir bot token'ı ister, `title + "\n" + text` gönderir. `once` satırı göndermeden önce yazılır, bu yüzden başarısız bir gönderim `clear` gelene kadar yeniden denenmez.

#### `clear(database, user_id, event)` (herkese açık)
`notices_told` satırını siler. Billing, koşul bittiğinde (bakiye düzeldiğinde vb.) bunu çağırır.

#### `run_telegram(stop)` (herkese açık)
Stop gelene kadar döngü. Her turda: ayarları alır; yalnızca kurulum bitmişse ve role `main` ise bot token'ını kullanır; `offset`, 25 sn'lik bir Telegram zaman aşımı (`kPollSeconds`, curl zaman aşımı 35 sn = `kPollSeconds + kSendSeconds`) ve `allowed_updates ["message"]` ile `getUpdates` çağırır; her güncelleme için `offset` değerini `update_id + 1`'e taşır ve `hear` çağırır. İstisnalar (exception) `std::cerr`'e yazılır ("the telegram bot failed") ve döngü devam eder. Hiçbir şey duyulmadıysa 1 sn uyur (on tane 100 ms'lik adım, böylece stop hızlı tepki verir). Offset yalnızca bellektedir, bu yüzden yeniden başlatmadan sonra Telegram onaylanmamış eski güncellemeleri tekrar gönderebilir (bir `/start` kodu tek kullanımlıktır, dolayısıyla bu güvenlidir).

#### `add_routes(router)` (herkese açık)
Kaydeder: `GET /api/account/telegram`, `POST /api/account/telegram/link`, `POST /api/account/telegram/unlink`, `GET` ve `POST /api/account/notifications`.

### `src/site/alerts.cpp` — sunucuların sorunları admin'lere

Sabitler: `kSendEvery = 5 s` (döngü adımı), `kRemindEvery = 30 min`, `kDiskFull = 0.85`, `kSecurityWaits = 7 days` saniye olarak, `kBackupOld = 50 h` (iyi bir yedek olmadan iki gece), `kSendAgain = 1 min` (hiçbir kanalın almadığı bir mesaj bu kadar sonra yeniden gider), `kNoticeTries = 12`, `kDiskBroken = 0.95` (sağlık başarısız olur), `kFailedRequests = 10` (yarım dakikada 5xx), `kSlowRequests = 15`, `kSendSeconds = 10`, `kProblemsOfMember = 20` (bir node'un açık sorunları), `kNoticesOfMember = 20` (bir saatteki bildirimleri ve yeni sorunları, her biri ayrı).

Durum (hepsi tek bir `mutex` arkasında): `events` (kuyruk, en fazla 1000), `raised` (key'den title'a, bu sunucunun şu an süren key'leri, böylece aynı sorun bir kez gider), `active` (main'de: ağın her sorunu, `told_at`, `told`, `failed`, `over` ile), `telegram_api`, `check_every` (varsayılan 30 sn), `folders`, `marker`, `os_updates`, `backup`. `run` içindeki `wait_mutex` ayrıdır.

#### `struct Event { action, key, title, detail }`
`action` `raise`, `clear` ya da `tell` değerindedir.

#### `struct Active { title, detail, told_at, told, failed, over }`
Main'in bildiği bir sorun. `told_at` son denemedir, başarısız olan da sayılır; `failed`, onu hiçbir kanalın almadığını söyler.

#### `server_name()`
`node_name` ya da `"this server"`.

#### `collect(...)`
curl yazma geri çağrısı.

#### `post_json(url, body)`
libcurl ile JSON POST, 10 sn zaman aşımı. Curl çalıştıysa ve durum 2xx ise true döndürür. Burada protokol kısıtı yoktur (notify'ın `call_bot` fonksiyonunun aksine); URL doğrulanmış admin ayarlarından gelir.

#### `channels()`
`settings()->alerts` değerini bir nesneye ayrıştırır; bozuksa `{}`.

#### `send(state, title, detail)`
Tanımlı her kanala bir mesaj. Her kanalın ne cevapladığını içeren JSON döndürür. Metin `state: title\ndetail\nnodeName` şeklindedir. Email: varsayılan açık (`set.value("email", true)`), e-postası olan her admin kullanıcıya `mail::templates::kAlert` gönderir; posta bir PostgreSQL kuyruğuna gider, bu yüzden eksik bir veritabanı yakalanır ve loglanır ("the mail of an alert failed") ve `email` false olur. Telegram: `telegramToken` ve `telegramChat` ister. Discord: `discordWebhook`, gövde `{content}`. Kanal başına en fazla 10 sn bekler; yalnızca çalışan (worker) iş parçacığından ya da test rotasından çağrılır.

#### `reached(sent)`
`reached`: bir mesajı en az bir kanal aldı mı, ya da gidebileceği bir kanal hiç yok mu.

#### `take(event)`
Main'de: `tell` hemen "Notice" durumuyla gider; hiçbir kanal almadıysa false döner. `raise`, `active` içinde kayıt oluşturur ya da günceller ve `over = false` yapar; `clear` var olan bir kaydı `over` olarak işaretler. Kilidi alır.

#### `queue(event)`
1000 tane beklemiyorsa `events` içine ekler (bekliyorsa olay sessizce atılır).

#### `told()`, `main_name()`, `deliver()`
`told` ilk olayı kuyruktan çıkarır. `main_name`, main'in adıdır (`network_members` içinde role `main`, en fazla 2 sn), veritabanının onu en son söylediği hâliyle: bir node'un veritabanı yokken önceki ad sayılır, yoksa node veritabanının gittiğini hiç söyleyemezdi.
`deliver` ilk olayın bir kopyasını alır, söyler ve ancak ondan sonra kuyruktan çıkarır; böylece yolda ne ters giderse gitsin, bir istisna da olsa, hiçbir şey kaybolmaz. Main'de olay `take`'e gider; hiçbir kanalın almadığı bir bildirim sonraki turlara kalır, en fazla `kNoticeTries` tur, sonra arkasındakiler devam eder. Bir node'da `rooms::network::call` ile (5 sn) main'in `/api/network/alert` adresine POST eder; başarısızlık turu bitirir, sıra korunur ve sonraki tur yeniden dener. Main satırı yoksa bu da başarısızlıktır. 429 cevabı, main'in şimdilik bu sunucudan yeterince aldığı anlamına gelir: o olay bırakılır ve sıradaki gönderilir.

#### `remind()`
Yalnızca main'de. `active` içinde gezer: söylenmiş bir `over` sorun "Resolved" verir (hiç söylenmemiş olan sessizce silinir); henüz söylenmemiş ya da 30 dk önce söylenmiş bir sorun "Problem" ya da "Still a problem" verir. Mesajlar kilit altında toplanır ve kilit bırakıldıktan sonra gönderilir (göndermek bloklar). Bir kanal mesajı aldıysa sorun söylenmiş sayılır ve çözülmüş olan silinir; hiçbiri almadıysa `failed` işaretlenir ve aynı mesaj `kSendAgain` sonra yeniden gider.

#### `used_of(folder)`
`filesystem::space` ile bir diskin kullanılan payı; hatada 0.

#### `database_answers()`
2 sn sınırlı `SELECT 1`; herhangi bir istisnada false. Bilerek kısa: systemd `/api/health` adresini sorar ve yalnızca o kadar bekler.

#### `check_backup(self, now)`
`ansekai-backup`'ın nasıl bittiğini yazdığı `backup.json` dosyasını okur (`ok`, `good` = son iyi yedeğin zamanı, `message`). Sonuncusu başarısızsa sebebi ve son iyi yedeğin yaşıyla, ya da son iyi yedek `kBackupOld` süresinden eskiyse `backup` yükseltir; aksi halde temizler. `ansekai-backup`'ın yazdığı gibi olmayan bir dosya da yükseltilir: o zaman sonuncusunun nasıl bittiğini kimse bilmez. Dosya yoksa söylenecek bir şey de yoktur: geliştirici makinesindeki bir sunucuda bu dosya olmaz, ilkini `install.sh` yapar.

#### `check_copies(self, now)`
`ansekai-copies`'ın, bu sunucunun sakladığı başka sunuculara ait kilitli kopyaların durumunu yazdığı `copies.json` dosyasını okur (`at`, ve her biri için `server`, `newest`, `problem`). Bir şey yanlışsa ilk üç ad ve nedenleriyle, `kCopiesOld` süresince kimse sormadıysa ya da dosya okunamıyorsa `copies` yükseltir. Hiç saklamayan sunucuda dosya yoktur. Bu sunucunun kendi kilitli kopyası `backup.json` içindeki `copy` alanıdır: `check_backup`, `copy`'yi nedeniyle, `backup`'tan ayrı yükseltir, çünkü diskteki yedek yine de iyidir.

#### `check(scylla_misses)`
Her 30 sn'de. Yükseltir (raise) ya da temizler (clear): %85'te `disk <folder>`; `os_updates` konumundaki dosya (JSON `security` sayısı, `since` epoch saniye) güncellemelerin 7 gün ya da daha uzun süredir beklediğini söylüyorsa ya da okunamıyorsa `security updates`; `check_backup` ile `backup`; `database`; `scylla` (yalnızca `scylla::enabled()` iken; art arda iki kaçırma gerekir; `scylla_misses` çağıran tarafından tutulur); `errors` (`http::take_counts()` kaynaklı: en az 10 başarısız ve isteklerin en az %5'i; hiçbiri başarısız olmadığında ya da %5'in altındayken temizlenir); `slow` (bir saniyeyi aşan 15 ya da daha fazla). Bir node burada döner. Main ayrıca `gossip::health()` değerine de bakar: en az `2 * check_every` süredir `dead` olan bir üye (statik bir `dead_since` haritasında tutulur) `member <name>` yükseltir; `alive` temizler; diğer durumlar (suspect...) olduğu gibi bırakır. `take_counts` sayaçları sıfırlar, bu yüzden yalnızca bu fonksiyon çağırmalıdır.

#### `health(request)`
`GET /api/health`, herkese açık, dış izleyiciler için. 200 `{status:"ok"}` ya da 503 `{status:"failing", failing:[...]}`; listede `database`, `scylla` (etkin ama bağlı değil), `disk` (bir klasör %95'te) olabilir.

#### `admin_view()`
Admin kartının JSON'u: `email` (bool, varsayılan true), `telegram` (token tanımlı, token'ın kendisi asla gösterilmez), `telegramChat`, `discord` (webhook tanımlı), `problems` (active, over olmayan: title ve detail).

#### `admin_get(request)`
`GET /api/admin/alerts`, yalnızca admin.

#### `good_webhook(url)`
Regex kontrolü: discord.com, discordapp.com, ptb. ya da canary. discord.com üzerinde `/api/webhooks/<digits>/<token>` ile https, ya da testler için `http://127.0.0.1` / `localhost`. Bu, admin ayarlarının başka sunuculara yönelik sunucu taraflı isteklerde kullanılmasına karşı koruyucudur.

#### `admin_set(request)`
`POST /api/admin/alerts`, yalnızca admin, JSON. Gelen alanlar değeri belirler; atlananlar olduğu gibi kalır; boş string kaldırır. `email` bir boolean'dır (gönderilen boolean olmayan her değer false olur). `telegramToken` `^\d{5,15}:[A-Za-z0-9_\-]{30,60}$` ile eşleşmelidir, `telegramChat` bir sayıyla (isteğe bağlı eksi, 1 ila 20 rakam) ya da `@name` ile (@ sonrası 5 ila 32 harf, rakam ya da alt çizgi) eşleşmelidir, webhook `good_webhook` kontrolünden geçmelidir. Hatalar: 400 `invalid_telegram_token`, `invalid_telegram_chat`, `invalid_discord_webhook`. `site_settings.alerts` yazar ve `site::load` çağırır, `admin_view` döndürür. Not: başarısız bir alandan önceki alanlar kaydedilmez (hepsi geçene kadar hiçbir şey yazılmaz).

#### `admin_test(request)`
`POST /api/admin/alerts/test`, tüm kanallara "Test" gönderir, `{sent: {...}}` döndürür.

#### `may_alert(member, action, key)`
Bu node bir şey daha bildirebilir mi. `raise`, zaten açık olan bir sorun için geçer. Yeni bir sorun için node'un `kProblemsOfMember`'dan az açık sorunu ve son bir saatte `kNoticesOfMember`'dan az yeni sorunu olmalıdır, çünkü gelip giden bir sorun her seferinde bir mesajdır. `tell` için son bir saatte `kNoticesOfMember`'dan az bildirim gerekir, ayrı sayılır; `clear` her zaman geçer. Böylece bozulan tek bir node diğerlerinin uyarılarını gömmez.

#### `from_member(request)`
`POST /api/network/alert`, node'lar için. `rooms::network::caller(request)` bir üyeyi tanımlamalıdır (imzalı çağrı) ve bu sunucu bir node olmamalıdır; aksi halde 404. `action` `raise|clear|tell` olmalıdır (400). `take` fonksiyonunu `"<member> <key>"` key'i ile çağırır (böylece farklı node'lardaki eşit key'ler ayrı kalır), title 300 bayta ve detail 1000 bayta `core::start_of` ile kesilir. Title `<member> says: ` ile başlar; admin sözlerin hangi sunucudan olduğunu okur. `may_alert` hayır derse 429 `too_many_alerts`.

#### `configure(config)` (herkese açık)
`config.storage_path` (varsayılan `"storage"`) ve `config.cache_path` (varsayılan `"cache"`) değerlerini `weakly_canonical` ile toplar, tekrarları eler ve `folders` içine koyar. `marker` = `<first folder>/.running`. `os_updates` = `config.os_updates_path`, `backup` = `config.release_state_path` içindeki `backup.json`. Env `ANSEKAI_TELEGRAM_API` Telegram adresini geçersiz kılar; env `ANSEKAI_ALERTS_EVERY` (saniye, en az 1) `check_every` değerini ayarlar (testler için). İş parçacığı güvenli değildir; iş parçacıkları başlamadan önce çağrılmalıdır.

#### `raise`, `clear`, `tell` (herkese açık)
Başlık dosyasına bakın. `raise`, `raised[key] = title` kaydeder ve yalnızca yeniyse ya da title değiştiyse kuyruğa koyar. `clear` yalnızca key raise edilmişse kuyruğa koyar. `tell` her zaman kuyruğa koyar. Her iş parçacığından güvenlidir; ağ üzerinde asla beklemezler.

#### `started()` (herkese açık)
`.running` işaretçisi (marker) varsa son çalışma temiz kapanmamıştır: "<server> started again after it stopped without a shutdown" diyen bir `tell` kuyruğa koyar. Sonra işaretçiyi yazar.

#### `stopping()` (herkese açık)
İşaretçiyi kaldırır. Süreç öldürülürse işaretçi kalır ve bir sonraki başlangıç bunu söyler.

#### `run(stop)` (herkese açık)
Stop istenince biten `condition_variable_any::wait_for(lock, stop, 5 s, ...)` ile döngü. İlk `check`, başlangıçtan yaklaşık `min(check_every, 10 s)` sonra olur (böylece başlangıç oturur). Her turda: zamanı geldiyse `check`, `deliver` ve main'de `remind`. Bir istisna "alerts failed" olarak loglanır ve döngü devam eder.

#### `add_routes(router)` (herkese açık)
Beş rotayı kaydeder.
### `include/ansekai/site/secrets.hpp` ve `src/site/secrets.cpp` — sırlar veritabanında kilitli

`site_settings` sırları, main'in node'ları için tuttuğu sırlar ve adminlerin doğrulayıcı sırları veritabanında yalnızca kilitli tutulur: AES-256-GCM ile, bu sunucudaki bir dosyada duran anahtarla. Tek başına veritabanı kopyası bir şey söylemez. Her şey `ansekai::site::secrets` isim alanındadır.

Kilitli değerler: `network_secret`, `gossip_key`, `ticket_private`, `member_secret`, `member_private`, `scylla_password` (`kColumns` sütunları), `alerts` JSON'unun içindeki `telegramToken` ile `discordWebhook`, `network_members` içindeki `secret` (main'de, node başına bir tane) ve `users` içindeki `totp_secret` ile `totp_pending`. Kilitli değer `enc1:` ve ardından `auth::encrypt_text`'in yaptığı hex metindir (nonce başta gelir). Kilitten önceki düz değer olduğu gibi okunur ve bir sonraki başlangıçta kilitlenir.

#### `configure(key_path)`
Anahtar dosyasını okur: 64 hex harf. Dosya yoksa ve yol boş değilse bir tane yapar (32 rastgele bayt hex olarak, `O_CREAT | O_EXCL`, mod 0640), böylece kilitten önceki bir sunucunun ilk başlangıcı sorunsuz çalışır; yazma başarısız olursa dosya yeniden silinir. Hâlâ geçerli anahtar yoksa (yanlış uzunluk, dosyaya izin vermeyen klasör) `no secret key in <path>: ...` loglar ve sunucu sırlarını düz metin tutar. Anahtar bellekte bir mutex altında durur. `main.cpp` bunu `config.secret_key_path` ile çağırır (env `ANSEKAI_SECRET_KEY_FILE`, varsayılan `/etc/ansekai/secret.key`).

#### `seal(value)`
Boş değer, zaten `enc1:` ile başlayan değer veya hiç anahtar yoksa: değer olduğu gibi döner. Aksi halde `enc1:` artı `auth::encrypt_text(key, value)`.

#### `open(value)`
`enc1:` ile başlamayan değer olduğu gibi döner (kilitten önceki düz değer). Aksi halde `auth::decrypt_text`; başarısız olursa (anahtar dosyası kilitleyen değil veya değer değişmiş) sorunu loglar ve boş metin döndürür.

#### `derived(purpose)`
Tek bir amaç için kendine ait bir anahtar: amacın, bu sunucunun anahtarı altında hex olarak HMAC-SHA256'sı. Bu anahtarlardan birinin imzaladığı ya da gizlediği şey ötekine bir şey söylemez. Anahtar dosyası yoksa boştur, ona ihtiyacı olan o zaman işini reddetmelidir. Oyuncu kodları (`players/codes.cpp`) ve oyunların postası (`game_mail/`) için kullanılır.

#### `seal_alerts(alerts)` ve `open_alerts(alerts)`
`alerts` JSON metnini alır, `telegramToken` ve `discordWebhook` string alanlarını (`kAlertSecrets`) kilitler veya açar ve JSON'u geri verir. JSON nesnesi olmayan metin değişmeden döner.

#### `seal_stored(database)`
Önce kilitli her sütunu dener: dosyadaki anahtarın açamadığı biri hata fırlatır (`"<column> of site_settings is locked with another key ..."`), böylece başlangıç başarısız olur. Bu olmasa açılamayan bir `ticket_private` veya `member_private` boş okunur ve `network::start` üstüne yeni bir çift yapar, eski anahtar kalıcı olarak kaybolurdu. Aynısı node'ların ve adminlerin sırları için de geçerlidir: kilitli bir `network_members.secret` ve kilitli bir `users.totp_secret` dener, anahtar açamazsa hata fırlatır (`"the secrets of the nodes or the admins are locked with another key ..."`); çünkü bunları açamayan bir sunucu kendi node'larını ve kendi adminini reddederdi. Sonra anahtar yoksa durur. Anahtar varsa hâlâ düz ve boş olmayan `network_secret`, `gossip_key`, `ticket_private`, `member_secret` ve `member_private` değerlerini (`seal_column`), `enc1:` ile başlamayan boş olmayan her `network_members.secret` değerini, NULL olmayan ve `enc1:` ile başlamayan her `users.totp_secret` ve `users.totp_pending` değerini kilitler, kilitleme `alerts` içeriğini değiştirdiyse onu geri yazar. `main.cpp` bunu `configure`'dan hemen sonra, `site::load`'dan önce çağırır.

Kim neyi çağırır: `main.cpp` (`configure`, `seal_stored`), `site::load` (`open`, `open_alerts`), `alerts.cpp` (`admin_set` `seal_alerts` ile yazar), `notify.cpp` (bot token'ını `open_alerts` ile okur), `network.cpp` (ağ sırrı, gossip anahtarı, bilet anahtarı, üye anahtarı, üye sırrı ve ScyllaDB şifresinin her yazımı `seal` kullanır, `join` içinde node sırrının `network_members`'a INSERT'ü de; `/api/network/key` işleyicisi bu sırrı `proof_of`'tan önce `open` ile açar), `auth/second_factor.cpp` (`admin_start` `totp_pending`'i `seal` ile yazar, `check` sırrı `right_step`'ten önce açar; onaylama `totp_pending`'i SQL içinde `totp_secret`'a kopyalar, böylece kilitli kalır).

Yedek: başka sunucular için kilitli kopyalarda anahtar dosyası veritabanının yanındadır, onları yalnızca sahibin anahtarı açar. Düz bir yedeğin yanında tutma, anahtarıyla birlikte sızan bir yedek ikisini de verir. Başka sunucuya kopyalanan veritabanı orada aynı anahtar dosyasını ister, yoksa sırlar boş metin olarak açılır. Dosyayı `deploy/install.sh` yapar (deploy rehberine bak).

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kTermsVersion` | `"2026-12-29"` | Her kabulle birlikte saklanan yasal sayfa sürümü |
| alerts `kSendEvery` | 5 s | Uyarı döngüsünün adımı (send/deliver) |
| alerts `check_every` | 30 s (env `ANSEKAI_ALERTS_EVERY`) | Sunucuların kendilerine ne sıklıkla baktığı |
| alerts `kRemindEvery` | 30 min | Süren bir sorunun tekrarı |
| alerts `kDiskFull` | 0.85 | Disk sorunu yükseltilir |
| alerts `kDiskBroken` | 0.95 | `/api/health` başarısız olur |
| alerts `kSecurityWaits` | 7 days | Eski güvenlik güncellemeleri sorun olur |
| alerts `kBackupOld` | 50 h | Bu kadar süredir iyi bir yedek olmaması sorundur |
| alerts `kCopiesOld` | 6 sa | `ansekai-copies` her saat çalışır, onsuz bundan uzunu bir sorundur |
| alerts `kSendAgain` / `kNoticeTries` | 1 min / 12 tur | Hiçbir kanalın almadığı mesaj yeniden gider; bir bildirim en fazla bu kadar bekler |
| alerts `kFailedRequests` | 10 | `errors` yükseltmek için pencere başına 5xx (ve isteklerin %5'i) |
| alerts `kSlowRequests` | 15 | Pencere başına bir saniyeyi aşan istekler |
| alerts kuyruk boyutu | 1000 | Fazlası atılır |
| bir node'dan alerts title/detail | 300 / 1000 karakter | `from_member` içinde kesilir |
| tek bir node'un alerts'i | 20 açık sorun, bir saatte 20 yeni sorun ve 20 bildirim | `may_alert`, fazlası 429 |
| alerts `kSendSeconds` | 10 s | curl zaman aşımı; main'e çağrı 5 s |
| env `ANSEKAI_TELEGRAM_API` | `https://api.telegram.org` | Telegram adresi (alerts ve notify), testler için |
| notify `kSendSeconds` | 10 s | Bot çağrısı zaman aşımı |
| notify `kPollSeconds` | 25 s | `getUpdates` uzun yoklaması (long poll) |
| notify `kCodeMinutes` | 10 | Telegram bağlantı kodunun ömrü |
| notify `kMaxCents` | 10 000 000 | Tutarlar ve curve noktaları için üst sınır |
| notify `kCurvePoints` | 5 | Harcama eğrisinin (spend curve) noktaları |
| notify varsayılan `balance_low.cents` | 500 | $5.00 |
| olay `balance_low` | | Eklenen bir tutara düştü |
| olay `spend_fast` | | Son saat, önceki saatlerin kaç katı kadar tuttu |
| olay `topup` | | Bir yükleme (top-up) ödendi |
| olay `regions_stopped` | | Solo plan: daha fazla bölge (region) tutarlarında durdu |
| olay `game_stopped` | | Solo plan: oyun tutarında durdu |
| docs `kMaxTitle/kMaxSection/kMaxSlug` | 120 / 60 / 80 | Alan sınırları |
| docs `kMaxBody` | 120 KiB | Bir sayfanın gövdesi |
| docs `kMaxDocs` | 500 | Toplam doküman |
| docs `kStep` | 10 | Pozisyonlar arası boşluk |
| docs araması `kPieceSize` / `kPieceLead` | 600 / 120 bayt | Bir bölümün parçası ve en iyi kelimeden ne kadar önce başlayabileceği |
| docs araması `kMostOfPage` / `kMaxAsked` | 3 / 32 | Bir cevapta aynı sayfadan bölümler, bir sorunun sayılan kelimeleri |
| docs araması `kMaxWordSize` / `kMinBeginning` | 64 bayt / 3 harf | En uzun kelime ve başında durduğu kelimeleri karşılayan en kısa kelime |
| numbers `kMaxMemberNumber` | 10 000 000 | Bir üyenin cevabının sıkıştırma sınırı |
| numbers bilet ömrü | 60 s | Main'in node'lara gönderdiği bilet |
| hero `kMaxVideo` / `kMaxPicture` | 16 MiB / 2 MiB | Bir sahnenin en büyük dosyası |
| hero `kMaxScenes` / `kMaxFiles` | 20 / 100 | Listedeki sahneler, bekleyenlerle birlikte dosyalar |
| hero `kMaxAlt` | 300 harf | Bir sahnenin metni, her dil için |
| hero bekleyen dosyalar | 1 gün | Ondan sonra bir sonraki kayıt, hiçbir sahnede olmayanı siler |
| `admin_games` sınırı | 500 | Ana sayfa için listelenen oyunlar |
| `Settings` | yapıya bakın | Varsayılanlar dosya bölümünde listelidir |

## Isıran şeyler (dikkat edilecekler)

- Admin değilseniz admin rotaları 403 değil 404 cevaplar: gizli yol tahmin edilememelidir. Yeni her admin rotası için bunu koruyun (önce `admin_of`).
- `alerts::raise` key ve title'a birlikte göre tekrarı eler. Title değişen bir sayı taşırsa (disk yüzdesi gibi) her değişiklik yeni bir olay olarak gider ve her biri hemen söylenir. Bunu istemiyorsanız title'ları sabit tutun.
- `http::take_counts()` sayaçları sıfırlar; yalnızca `check()` çağırmalıdır, yoksa hata ve yavaşlık uyarıları kör kalır.
- Kuyruk 1000'den sonra olay atar; main'e uzun süre ulaşamayan bir node kalanı sessizce kaybeder.
- Bir node'da `deliver` loglamadan sonsuza kadar yeniden dener. Bir olay kuyruktan ancak söylendikten sonra çıkar.
- Bir node'daki `raise`, main'de key'in başına node'un adını koyar (`from_member`); node'dan gelen bir `clear` aynı key'i kullanmalıdır.
- `send`, kanal başına 10 sn'ye kadar bekler. Asla bir istek iş parçacığından çağırmayın; yalnızca kuyruğa koyan `raise` ya da `tell` kullanın.
- `once = true` ile `notify::tell`, olayı göndermeden önce söylenmiş olarak işaretler; başarısız bir gönderim yeniden denenmez. Koşul bittiğinde `clear` çağırmalısınız, yoksa kullanıcı bunu bir daha asla duymaz.
- `notify::tell` beş olay sabitinden birini almalıdır; bilinmeyen bir adın `settings_of(...)[event]` değeri null'dır (yukarıdaki belirsiz notuna bakın).
- `settings.alerts` JSON'u Telegram token'ını ve Discord webhook'unu taşır; veritabanında kilitlidir (`enc1:`), `site::load` açar, yani `settings()` bellekte düz metin tutar. `admin_view` bunları gizler, tam ayarları asla bir cevaba koyma. `network_secret`, `gossip_key`, `ticket_private`, `member_secret`, `member_private`, `scylla_password`, `alerts`, `network_members.secret`, `users.totp_secret` veya `users.totp_pending` yazan her yeni kod değeri önce `secrets::seal` ya da `seal_alerts` ile kilitlemelidir.
- İşaretçi dosya depolama klasöründe durur; depolama yolu değişirse bir çökme bir kez fark edilmez, yeni yolda temiz bir çalışma ise sorun değildir.
- `hero::read` bilmediği her alanı mesaj vermeden atar. Bir sahnenin yeni bir ayarı orada kendi satırını ister.
- Bir sahnenin baytları veritabanında değil dosya deposundadır: tek başına bir veritabanı kopyasında liste vardır ama dosyaları yoktur.
- İstemciden gelen `docs` id'leri PostgreSQL'e ulaşmadan önce `is_uuid` kontrolünden geçmelidir, yoksa kötü bir çevirme 500 fırlatır.
- `docs` slug değişimi herkese açık bağlantıları bozar; burada doküman sitesinin yönlendirmesi yoktur.
- `docs_search.cpp`'deki anchor'lar, doküman sitesinin yaptığının bir kopyasıdır. İkisi ayrışırsa cevaptaki adres sayfayı en başından açar.
- `count_numbers` node'ları tek tek bloklayan çağrılarla çağırır; yavaş bir yaşayan node diğerlerini ve main'in durum iş parçacığını geciktirir. Ölü bir node gossip sağlığı tarafından atlanır.
- `observe` üye başına bir `count(*)` ve ayrıca yaklaşık bir düzine başka sorgu çalıştırır; sayfayı daha sık yoklatmayın.
- `record_acceptance` veritabanı hatasında fırlatır; onu çağıran kayıt ya da satın alma da onunla birlikte başarısız olur. Bu istenen bir şeydir (kayıtsız satın alma olmaz) ama taşırken bunu aklınızda tutun.

## Nasıl değiştirilir

1. **Yeni bir uyarı ekleme (bir sunucuda yeni bir sorun türü).** `alerts.cpp` içinde, `check()` fonksiyonunda testi ekleyin ve kötüyse `alerts::raise("my key", "short stable title", "what to do")`, iyiyse `alerts::clear("my key")` çağırın. Bir node'un uyarısı main'e kendiliğinden ulaşır. Tek seferlik bir olaysa, olduğu yerden `alerts::tell(title, detail)` çağırın (`ansekai/site/alerts.hpp` dosyasını include edin). Her eşik (threshold) için `alerts.cpp` başına bir sabit ekleyin.
2. **Yeni bir uyarı kanalı ekleme (örneğin Slack).** `alerts.cpp` içinde `good_webhook` yanına bir doğrulayıcı (validator), `admin_set` içinde bir alan, `send()` içinde `post_json` ile gönderimi ve `admin_view()` içinde bayrağı ekleyin. `site_settings` içindeki `alerts` JSON'u yeni key'leri migration olmadan kabul eder (jsonb'dir), ama admin frontend'inin bir alana ihtiyacı vardır.
3. **Yeni bir geliştirici bildirim olayı ekleme.** `notify.hpp` içine `inline constexpr const char *kMyEvent = "my_event";` ekleyin. `notify.cpp` içinde varsayılanlarını `kDefaults` içine ekleyin (kanallar ve varsa sayı; `merged` yalnızca varsayılanlarda var olan ve aynı türde olan alanları tuttuğunu unutmayın). Bir sayısı varsa, aralık kontrolünü `save_notifications` içine ekleyin. Sonra billing ya da usage kodundan `notify::tell(database, user_id, notify::kMyEvent, title, text, once)` çağırın ve koşul bittiğinde `notify::clear` çağırın. Frontend panelinin yeni kutuya ihtiyacı vardır.
4. **Şartları değiştirme.** Frontend'deki yasal sayfaları düzenleyin, sonra `legal.hpp` içindeki `kTermsVersion` değerini yeni tarihe çevirin. Eski satırlar eski sürümlerini korur. (Kayıt olmanın yeni bir kabulü zorlayıp zorlamadığı bu bölümde yok: belirsiz.)
5. **Ana sayfanın bir sahnesine ayar ekleme.** Onu `hero.cpp` içindeki `hero::read`'de denetleyin ve `kept` içine koyun; yeni bir dosya için alanını `kFileFields`'a ekleyin (`Still` ile biten bir ad resimdir). Veritabanı bir şey istemez, sütun JSON'dur. Sonra frontend'de `lib/hero.ts` ve `admin-hero.tsx`, bir satır da `backend/tests/e2e/website.py` içindeki `test_hero`'ya.
6. **Sayılar şeridine yeni bir alan ekleme ya da yeni bir admin docs kuralı ekleme.** Sayılar için: değeri `Numbers` yapısına, `own()` içine, `member_numbers` ve `site_numbers` JSON'una, `count_numbers` içindeki doğrulama ve toplama ekleyin (sıkıştırmayı koruyun), hepsi `numbers.cpp` içinde. Alanı göndermeyen eski node'lar mevcut doğrulama tarafından atlanır (döngü `continue` eder), bu yüzden yeni alanı önce isteğe bağlı yapın. Docs için: sınırları `docs.cpp` başındaki sabitlere koyun ve `check_fields` ya da `admin_save` içinde kontrol edin.
