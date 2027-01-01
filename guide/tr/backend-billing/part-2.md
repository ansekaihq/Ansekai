# backend-billing — bölüm 2: billing.cpp (ödeme motorunun tamamı)

## Bu bölüm nedir

Bu bölüm tek bir dosyadır: `Ansekai/backend/src/billing/billing.cpp`. Billing modülünün en büyük dosyasıdır. Para almanın ve planları doğru tutmanın bütün gerçek işi burada durur. `billing.hpp` başlığı (genel API) ile iki yardımcı dosya, `money.cpp` (saf hesaplar) ve `paddle.cpp` (Paddle için HTTP istemcisi ve imza kontrolü), başka bölümlerde anlatılır. Bu bölüm onlardan yalnızca billing.cpp onları çağırdığı yerde söz eder.

Önce birkaç terim.

- **Ansekai** oyun backend'idir (projenin kendisi). **main**, hesapları, kullanıcı veritabanını ve faturalamayı elinde tutan tek sunucudur. **Node**, filonun yalnızca oyun çalıştıran diğer sunucularıdır. Node'lar asla faturalama yapmaz. Sadece main yapar (bkz. `run`).
- **Paddle**, kartları tutan, fatura kesen ve vergileri ödeyen ödeme şirketidir (bir "merchant of record", yani kayıtlı satıcı). Ansekai kart numaralarını hiç görmez. Paddle'ın REST API'si ile konuşur ve Paddle'ın **webhook**'larını dinler (bir şey olduğunda Paddle bizim adresimizi çağırır).
- **Environment (ortam)**: Paddle'ın iki ayrı dünyası vardır: `sandbox` (oyuncak para, testler için) ve `production` (gerçek para). Hangisinin çalışacağını admin seçer. Neredeyse her tabloda bir `environment` sütunu vardır, böylece ikisi asla karışmaz.
- **Plan**: `solo` (ücretsiz), `studio`, `live` (ücretli) ve `unlimited` (adminin elle verdiği özel plan; `ansekai::auth::kUnlimited`). Bir planın `dollars` değeri (aylık fiyat, burada planları karşılaştırmak için sıra değeri olarak kullanılır), `included_cents` değeri (dahil kullanım kredisi) ve `included_runs` değeri vardır.
- **Overage (aşım)**: Bir planın kredisini aşan kullanım. Geliştirici belirli bir sınıra (`overage_limit_cents`) kadar aşıma izin verebilir ve aşım, planın üstüne karta yazılır.
- **Balance (bakiye)**: Geliştiricinin önceden ödediği para ("top-up", yükleme). Solo'nun kartı yoktur, bu yüzden aşımını bakiyeden öder. Aboneliği olmayan ücretli bir plan için de aynısı geçerlidir: adminin verdiği ya da aboneliği ay içinde bitmiş bir plan. Aboneliği olan planlar da önce bakiyeyi, sonra kartı kullanır.
- **Rules (kurallar)** (`spend_rules`): Her hesap için, bütün oyun sunucularının okuduğu bir JSON. Bir hesabın planının üstünde ne kadar harcayabileceğini söyler. Main bunu hesaplar (`rules_for`) ve **home**'lara iter (**home**, bir oyuna sahip olan ve odalarına karar veren sunucudur).
- **Gift (hediye)**: Admin bir hesaba ödeme olmadan birkaç aylığına ücretli plan verir.
- **Tsunagi/Kura/Kumi** bu dosyada kullanılmaz.

Dosyanın kısaca yaptığı işler:

1. Panelin HTTP rotalarını (checkout, iptal, top-up, limitler, durdurma eşikleri, durum, harcama eğrisi) ve adminin rotalarını (ödeme anahtarı, fiyatlar, gelir) sunar.
2. Paddle'ın webhook'unu alır, imzasını doğrular, her olayı bir kez saklar ve hesapları planlar arasında taşır.
3. Her birkaç saniyede bir temizlik işleri yapan bir arka plan thread'i (`run`) çalıştırır: hediyeleri bitirir, "paid until" (şu tarihe kadar ödendi) dönemlerini bitirir, haftalık aşımı tahsil eder, Solo'nun ve verilen planların aşımını bakiyeden öder, bildirimler gönderir, haberini kaçırdığı abonelikleri Paddle'a sorar, başarısız webhook'ları yeniden oynatır.
4. Backend'in geri kalanına dokuz genel fonksiyon sunar: `configure`, `enabled`, `refresh_limits`, `give_plan`, `give_balance`, `cancel_plan`, `subscribed`, `add_routes` ve `run`.

## Baştan sona nasıl çalışır

```
start of server (main.cpp)
  billing::configure(config)   read env settings, make the two Account structs
  billing::add_routes(router)  register /api/billing/* and /api/admin/payments*
  jthread -> billing::run()    the background loop

buying a plan (browser + Paddle.js)
  GET  /api/billing            state(): prices, subscription, charges, balance, overage
  POST /api/billing/checkout   checkout(): make Paddle customer, answer {customerId, priceId, userId, proof, trial}
  browser opens Paddle checkout (Paddle.js) with user id and proof in custom data -> user pays
  Paddle --POST /api/billing/paddle--> webhook()
        verify signature -> insert billing_events (once)
        subscription.*     -> store_subscription (a new one shows its proof) -> settle_account -> users.plan
        transaction.completed -> take_transaction (-> keep_transaction, take_topup)
        adjustment.*       -> take_adjustment (refunds, chargebacks)
        COMMIT, then refresh_rules, look_at_trial, notices, announce

money above the plan
  limits (set_account_limit / set_game_limit) -> refresh_rules -> rules_for -> users.spend_rules -> homes
  every week:  charge_usage -> add_charge -> pay_from_balance -> send_charge -> Paddle /charge
  refused twice: unpaid_of().cents > 0 -> rules_for allows nothing above the plan -> POST /api/billing/retry -> send_charge
  no card (Solo, a given plan), every usage pass (10 min by default): charge_solo -> pay_from_balance

safety nets (run -> run_once)
  paid_until passed          -> drop paid_plan, settle_account
  period ended, no news      -> check_overdue asks Paddle
  failed webhooks            -> replay_failed
  unsure charges             -> settle_unsure
  second trial still running -> end_second_trials

payments switched (admin side, or keys in the env file and a restart)
  counted::follow ends the span that runs and begins a new one, let_everyone_go takes the limits off
  counted::measure_all measures every account once, from then on use has a price and the limits hold
  every minute it measures again: what is new counts when its server told last after the start
```

"Önce yanıtla, sonra yerleştir" deseni her yerde karşımıza çıkar: bir olayın veritabanı değişikliklerini TEK bir transaction içinde yap, commit et ve ancak ondan sonra yavaş işleri yap (Paddle çağrıları, mailler, home'lara itmeler). `take_answer`, `webhook` ve `cancel_plan` bu yüzden "transaction bloğu, ardından bir takip çağrıları listesi" gibi görünür.

## Dosyalar

### `Ansekai/backend/src/billing/billing.cpp` — Paddle planları, top-up'lar, aşım tahsilatları, webhook, admin ödeme kontrolleri ve billing thread'i

Bütün yardımcılar anonim bir namespace içinde yaşar (biri dosyanın başında, biri admin rotaları için olmak üzere iki tane), yani bu dosyaya özeldir. Genel fonksiyonlar en sonda `ansekai::billing::...` tam adlarıyla tanımlanır. Veritabanı erişimi `ansekai::db::Database` (`database.query(sql, params)` null olabilen metinlerden oluşan satırlar döndürür; `*row[0]` bir değeri okur) ve `ansekai::db::Transaction` üzerinden yapılır (RAII: yapıcıda başlar, `commit()` çağrılmadıysa yıkıcıda geri alır; iç içe olanlar SAVEPOINT olur, yani bir yardımcı daha büyük bir transaction'ın içinde kendi Transaction'ını açabilir). Her istek işleyicisi bağlantısını `ansekai::db::thread_connection()` ile alır.

Okuma ipucu: para her zaman `int64_t` cent'tir. Paddle tutarları en küçük birimde metin olarak gönderir; `amount_of` onları çevirir.

#### Usings, includes ve sabitler (dosyanın başı)

Kısa adlar: `Database`, `Transaction`, `error_response`, `Request`, `Response`, `RouteMode`, `Router`, `json` (nlohmann), `paddle` (`ansekai::billing::paddle` için namespace takma adı).

Genel sabitler (hepsi daha sonraki tabloda da var):
- `kMinimumCents` = 100. Bir doların altındaki tahsilat gönderilmez, gelecek haftayı bekler.
- `kTopups` = {1000, 2500, 5000}. Panelin sunduğu üç tutar; `balance_json` içinde `amounts` olarak panele gönderilir.
- `kMinTopup` = 500, `kMaxTopup` = 1,000,000. Tek bir top-up için izin verilen aralık.
- `kTopupsPerHour` = 10. Hesap başına saatlik top-up denemesi sınırı (rate limit).
- `kMaxChargeAttempts` = 6. Başarısız bir tahsilatın kaç kez denendiği.
- `kPausesAfter` = 2. Bir tahsilat bu kadar reddedilince plan üstü kullanım, ödenene kadar durur. Tek bir ret hiçbir şeyi değiştirmez, bir kart arada bir başarısız olur.
- `kCallsPerHour` = 20. Bir hesabın saatte checkout'a yapabildiği çağrı sayısı; müşteri sayfaları için de aynı sayı geçerlidir. Her biri Paddle'a bir çağrıdır ve Paddle'ın sınırı bütün hesaplar için ortaktır.
- `kRetriesPerHour` = 3. Bir geliştiricinin reddedilen bir tahsilatı saatte kaç kez yeniden gönderebildiği.
- `kPaymentsNoteMax` = 500. "Ödemeler kapalı" notunun uzunluğu.
- `kOffersFor` = 10 dakika. Paddle fiyatlarının ne kadar süre önbellekte (cache) tutulduğu. `kOffersAgain` = 1 dakika, Paddle cevap vermeyince beklenen süre. `kOffersWait` = 2 saniye ve `kOffersWaiting` = 2: ilk fiyatları kaç isteğin ne kadar beklediği.
- `kRunEvery` = 5 saniye. Billing thread'inin tik aralığı.

Makrolar:
- `ANSEKAI_RUNNING` = `('active', 'trialing', 'past_due')`. Planını koruyan abonelik durumlarının SQL listesi. `past_due` bilerek dahil edilmiştir: başarısız olan bir ödeme, Paddle'ın yeniden denemek için verdiği günleri alır.
- `ANSEKAI_SUBSCRIPTION_COLUMNS`. Bir aboneliği okumak için SQL sütun listesi; bütün tarihler ISO UTC metni olarak biçimlendirilir (`YYYY-MM-DDTHH:MM:SSZ`). `paid_plan` yalnızca `paid_until > now()` iken döner. Sütunların sırası `running_subscription` içindeki `Subscription` yapıcısıyla eşleşmelidir.

#### `struct Account`
Tek bir Paddle ortamının ayarları: `environment` ("sandbox" veya "production"), `client_token` (Paddle.js'in ihtiyaç duyduğu genel token), `webhook_secret` ve `usage_product` (aşım ve bakiye satırlarının altında satıldığı Paddle ürününün kimliği). Anahtarlarının orada olup olmadığını `paddle::has_keys` söyler, fiyatları [prices.cpp](part-3.md#backendsrcbillingpricescpp--planların-ne-karşılığında-satıldığı) içindedir.

#### `struct Settings`
`usage_every` (varsayılan 600 sn), `check_every` (3600 sn), `week` (7 gün) ve iki `Account` değerini tutar. `configure` tarafından doldurulur.

#### Globaller: `settings`, `refused_webhooks`, `refusals_checked_at`
`settings` tek `Settings` örneğidir (başlangıçta bir kez yazılır, bütün thread'ler okur). `refused_webhooks` art arda reddedilen webhook sayısını tutar (atomic). `refusals_checked_at`, Paddle'a başarısız bildirimlerin en son ne zaman sorulduğunu hatırlar (atomic).

#### `paddle_is_waiting(int64_t now)` -> bool
Sorar: "Paddle'ın yeniden denemeyi bekleyen bildirimleri var mı?" Neden: internetteki herkes sahte webhook POST edebilir ve bunlar reddedilir. Paddle'ın sürekli yeniden denediği bildirimler ancak gerçekten yanlış bir secret varsa kalır. Bu yüzden 5 reddedişten sonra kod Paddle'a sorar, ama en fazla her 600 saniyede bir (`kCheckEvery` yerel sabiti). `refusals_checked_at` üzerindeki compare-and-swap, çağrıyı yalnızca bir thread'in yapmasını sağlar. `GET /notifications?status=needs_retry&per_page=1` çağrısını yapar ve 200 ve boş olmayan bir dizi gelirse true döner. Yalnızca `webhook` çağırır. Yan etki: Paddle'a bir HTTP çağrısı.

#### `account()` -> `const Account &`
Şu an kullanılan ortamın `Account` değeri (`paddle::environment()` site ayarlarından okunur). Her yerde kullanılır.

#### Globaller: `offers_mutex`, `offers`, `offers_environment`, `offers_until`
Paddle fiyatlarının önbelleği: `{plan: {interval: {cents, currency, trial}}}` gibi bir JSON, okunduğu ortam ve süresinin dolacağı zaman. `offers_mutex` ile korunur.

#### `struct Subscription`
Sunucunun tuttuğu haliyle bir abonelik satırı: `id`, `status`, `plan`, `interval`, `period_ends_at`, `cancel_at`, `paid_plan` (hâlâ ödenmiş daha pahalı bir plan, yoksa boş), `paid_until`, `started_at`, `period_starts_at`, `cents` ve `currency` (ne ödediği, Paddle söyleyene kadar boş). Tarihler ISO metnidir, null ise boş.

#### `text(const json &object, const char *name)` -> string
Güvenli metin okuma: `object` bir JSON nesnesiyse ve alan bir metinse alanı verir, değilse `""`. Paddle'ın JSON'unda alanlar eksik olabildiği için her Paddle yükünde (payload) kullanılır. Asla exception fırlatmaz.

#### `value_or_empty(const db::Value &)` -> string
Null olabilen bir veritabanı değerini metne çevirir, null `""` olur.

#### `nullable(const std::string &)` -> `db::Value`
Ters yön: boş bir metin SQL NULL olur. İsteğe bağlı zaman damgalarını yazmak için kullanılır.

#### `rank(const std::string &plan)` -> pair
`auth::plan_rank`: bir planın cent olarak aylık fiyatı ve id'si, iki plandan hangisinin daha iyi olduğunu söylemek için. Bilinmeyen bir plan her planın altındadır. Bir planın ücretli olup olmadığı `auth::paid_plan`, maillerdeki ve faturalardaki adı `auth::plan_label`.

#### `price_of(plan, interval)` -> `optional<Price>` ve `intervals_json()`
Bir planın şu an satıldığı fiyat, checkout için (`read_choice`), ve hangi planların hangi aralıklarla satıldığı, site ve panel için. İkisi de `prices::sold` üzerinden gider: durdurulmuş bir plan, hangi kodları olursa olsun, içinde yoktur.

#### `offers_for(bool trial_used)` -> json
Fiyatlar, bir izleyicinin görmesi gerektiği gibi: önbellekteki teklifler; denemesi kapalı bir plan için ya da `trial_used` iken (hesabın zaten bir aboneliği olmuşsa) `trial` null yapılır. `public_offers` (false) ve `state` çağırır.

#### `had_subscription(database, user_id)` -> bool
Hesabın bu ortamda hiç aboneliği oldu mu? Olduysa ona deneme sunulmaz. `ANSEKAI_BEGAN_BEFORE`, var olan bir abonelik için diğer sorudur: hesabın başka bir aboneliği ondan önce mi başladı.

#### `running_subscriptions(database, user_id)` -> `vector<Subscription>`
Hesabın bu ortamda `ANSEKAI_RUNNING` durumlarında olan bütün abonelikleri. Bir tane olur, ama aynı anda açık iki checkout iki abonelik yapar. Listenin ilki tahsilatlar ve panel için sayılandır: önce `active` olan, sonra iptali olmayan, sonra daha pahalı plan, sonra ilk başlayan. İkisi birden iptal edilince bu sırada hiçbir şey değişmez.

#### `running_subscription(database, user_id)` -> `optional<Subscription>`
Onların ilki, yoksa hiçbir şey. Hemen her yerde kullanılır.

#### `subscription_json(const Subscription &)` -> json
Panelin gördüğü biçim: `id, status, plan, planName, interval, cents, currency, startedAt, periodStartsAt, periodEndsAt, cancelAt, paidPlan, paidPlanName, paidUntil` (boş metin null olur; `paidPlan` yoksa `paidUntil` null olur). `cents` ve `currency` bu aboneliğin ödediğidir, planı bu arada başka bir fiyata satılıyor olabilir. Paddle söyleyene kadar null'dır, panel o zaman yanlış bir fiyat yerine hiç fiyat yazmaz. Adlar da gelir, çünkü plan artık sitede olmayabilir.

#### `settle_account(database, user_id)` -> `optional<string>`
Plan mantığının kalbi. Hesabın hangi plana sahip olması gerektiğine karar verir ve `users.plan` değerini günceller. Adımlar:
1. Hiçbir şey okunmadan önce kullanıcı satırını kilitle (`FOR NO KEY UPDATE`). Aynı anda gelen bir bitiş ve bir hediye sırayla çalışır, ikincisi birincinin yaptığını görür.
2. Hesabın hiç aboneliği (herhangi bir ortamda) ve hediyesi olmadıysa hiçbir şey yapma (hediyelerden önceki planları korur).
3. `solo` ile başla. Bu ortamda çalışan durumdaki her abonelik için plan, aboneliğin planıdır; ya da `paid_plan` daha pahalıysa ve hâlâ ödenmişse o. `rank`'a göre en iyisini tut.
4. Şu an süren hediyeleri ekle. Saat `now()` değil `clock_timestamp()` ile okunur: `now()` transaction'ın başladığı andır; kilit beklenirken verilen bir hediye o ana göre henüz başlamamış olurdu.
5. Kullanıcıda `unlimited` varsa (admin her şeyi vermiştir) ya da zaten `best` varsa hiçbir şeyi değiştirme. Değilse yeni planı yaz, `account_revision` değerini artır (diğer sunucular fark etsin) ve yeni plan adını döndür.

Hiçbir şey değişmediyse hiçbir şey döndürmez. Çağıran bir Transaction içinde olmalıdır (kilit commit'e kadar yaşar). Çağıranlar: `take_answer`, `webhook`, `end_gifts`, `run_once`, `switch_payments`, `give_plan`, `cancel_plan`.

#### `announce(database, changed, by_mail = true)`
Bir plan değişikliği commit edildikten sonra: her `(user, plan)` için `games::enforce_game_limit` çalıştırır (yeni planın oyun limitini aşan oyunları kilitler ya da plan büyüdüyse kilidi açar), `loops::apply_plan` (loop'lar yeni limitleri alır), `game_mail::try_again` (bekleyen Ansekai adresi maillerine yeni planın gününde yer olabilir), `network::homes::push_user` (home sunucularına haber verir) ve `kPlanChanged` mailini gönderir. `by_mail` kapalıysa mail gitmez, kaynakla verilen hediyenin kendi maili vardır. Sıra önemlidir: oyunlar, home'lar hesaptan haberdar olmadan ÖNCE kilitlenir ve çağıran ondan önce `refresh_limits` çalıştırır; böylece home'lar planı ve kurallarını tek seferde alır. Asla transaction içinde çağırmayın (mail ve ağ işi var).

#### `checkout_proof(user_id, customer)` -> string
Çalışan ortamın webhook secret'ı ile `checkout:<kullanıcı id>:<müşteri id>` üzerinde HMAC-SHA256 (`auth::hmac_sha256_hex`). Şunu söyler: bu Paddle müşterisini bu hesaba bu sunucu verdi. `checkout` onu yanıtlar, tarayıcı Paddle'ın custom data'sına koyar, `store_subscription` karşılaştırır.

#### `left_subscription`, `strange_price` (thread_local) ve `tell_left()`
`store_subscription`, yeni bir aboneliği neden bıraktığını ve bilinen hangi aboneliğin hiçbir planda olmayan bir fiyatla çalıştığını buraya yazar. Bir transaction içinde çalıştığı için admin bunu ancak sonra duyar: `tell_left` metinleri boşaltır ve "A subscription came that belongs to nobody" ile "A subscription runs on a price no plan has" uyarılarını gönderir. `take_answer` ve `webhook`, commit'lerinden sonra çağırır.

#### `store_subscription(database, subscription)` -> `optional<string>`
Paddle'dan gelen bir abonelik nesnesini `billing_subscriptions` tablosuna kaydeder ve sahip hesabın kimliğini döndürür.
- id, status, customer, `updated_at` değerlerini okur ve fiyatı `items[].price.id` üzerinden `prices::price_with` ile, satılanlar ve daha önce satılmış olanlar arasında bulur.
- Hiçbir planda olmayan bir fiyat: bununla gelen YENİ bir abonelik bırakılır ve çalıştığı sürece admin bunu duyar. BİLİNEN bir abonelik planını ve aralığını korur, olaydaki diğer her şey alınır, bitişi de. Admin bunu her fiyat için bir kez duyar.
- `price_id`, `price_cents` ve `currency` her olayla, Paddle'ın söylediği gibi yazılır. Tutarı olmayan bir olay, fiyatla birlikte tutulan tutarı alır.
- Sahibi bulur. Zaten bilinen bir abonelik hesabında kalır. YENİ bir abonelik üç şey ister: müşterisi `billing_customers` içinde olmalı (bu sunucu onu bir hesap için oluşturmuş), `custom_data.proof` o hesap ve müşterinin, ya da soran hesap artık burada değilse ve müşterisi yeni bir hesabınsa o eski hesabın `checkout_proof` değerine eşit olmalı (`same_text` ile sabit zamanda karşılaştırılır) ve fiyatı `prices::still_sold` olmalı. Biri eksikse abonelik bırakılır: loglanır, nedeni admin için `left_subscription`'a yazılır ve kimse ondan plan almaz.
- `cancel_at` yalnızca `scheduled_change.action == "cancel"` iken ayarlanır.
- Insert bir UPSERT'tür ve `WHERE billing_subscriptions.updated_at <= EXCLUDED.updated_at` koşulu vardır: ESKİ bir kopya yeni olanın üzerine asla yazmaz (webhook'lar sırasız gelebilir). Bu durumda hiçbir şey dönmez (RETURNING boş) ve fonksiyon hiçbir şey döndürmez.
- `was_past_due` hatırlanır: yeni durum `past_due` ise ya da abonelik past due olduktan sonra iyi durumlardan çıkıyorsa true.
- Hesabın başka bir aboneliğinin yanında çalışan yeni bir abonelik saklanır, ikisi de ödenmektedir. Neden `second_subscription` içine yazılır ve admin bunu commit'ten sonra duyar.
- `canceled` veya `paused` abonelikler `paid_plan` ve `paid_until` değerlerini temizler.
Çağıranın transaction'ı içinde çalışmalıdır.

#### `rules_for(database, user_id)` (önceden bildirildi)
Daha sonra tanımlanır.

#### `rewrite_rules(database, user_id)` -> bool, `refresh_rules(database, user_id)`
`rewrite_rules`, bir transaction içinde: kullanıcı satırını kilitle, `write_rules`, commit. Bu arada silinmiş bir hesabın kuralı yoktur, false döner. `refresh_rules` onu çağırır ve kurallar değiştiyse ardından `homes::push_user` çağırır. Kurallar hesaplanırken hesap tutulduğu için bir top-up'tan önceki kurallar sonrakilerin üstüne yazılmaz. Hemen her para değişikliğinden sonra çağrılır.

#### `write_rules(database, user_id)` -> bool
`rules_for` sonucunu JSON olarak yalnızca farklıysa `users.spend_rules` içine yazar (`spend_rules <> $2::jsonb`) ve o zaman `account_revision` değerini artırır. Neden karşılaştırılır: gereksiz itme olmasın. Hesabı çağıran tutar (`rewrite_rules`).

#### `look_at_trial` (önceden bildirildi)
`look_at_trial(subscription)`, denemesinde gelen bir aboneliği billing thread'inin listesine koyar (`trials_seen`), hiçbir istek bunun için Paddle'ı beklemez. Aşağıda tanımlanır.

#### `take_answer(database, subscription)`
Paddle'ın YANITLADIĞI (webhook olmayan) bir abonelik JSON'unu kullanır: tek bir transaction içinde `store_subscription` ve `settle_account`; commit'ten sonra `tell_left`, `refresh_rules`, `announce` ve `look_at_trial`. Çağıranlar: `cancel`, `cancel_plan`, `end_second_trial`, `end_second_trials`, `check_overdue`.

#### `end_second_trial(database, subscription)`
Deneme yalnızca bir hesabın İLK aboneliği içindir (ve yalnızca admin o planın denemesini açtıysa). Bir abonelik `trialing` ise ama hesabın başka bir aboneliği ondan önce başlamışsa (ya da planın denemesi kapalıyken başlamışsa: satırındaki `trial_refused`, ilk kaydedildiğinde bir kez belirlenir), Paddle'a `POST /subscriptions/{id}/activate` denir; bu denemeyi bitirir ve hemen tahsilat yapar. İlk abonelik, yanına ne gelirse gelsin, admin bu arada planın denemesini kapatsa da denemesini korur; iptali olan bir abonelik kendiliğinden biter ve ondan bunun için hiç tahsilat yapılmaz. 2xx ve deneme olmayan bir durum gelirse yanıt `take_answer` ile saklanır. Aksi halde `GET /subscriptions/{id}` sorar; abonelik artık denemede değilse başka bir olay daha hızlı davranmıştır ve yapılacak bir şey kalmaz. Hâlâ denemedeyse ve Paddle'ın kodu `subscription_payment_declined` ise, abonelik hemen iptal edilir (`POST /subscriptions/{id}/cancel`, `effective_from: immediately`) ve yanıt saklanır: ödeyemeyen bir kart ikinci bir deneme almaz. Başka her hayır alıcının suçu değildir: admin uyarılır (`alerts::tell`), hesabın daha önce bir aboneliği varsa `end_second_trials` yeniden dener. Onu yalnızca billing thread'i, `look_at_trial`'ın topladıkları için çağırır.

#### `percent_encode(std::string_view)` -> string
URL yüzde-kodlaması (harfleri, rakamları ve `- _ . ~` karakterlerini korur). Müşteri aramasında e-posta için kullanılır.

#### `customer_of(database, user)` -> `optional<string>`
Bir hesabın Paddle müşteri kimliğini alır, ilk seferde bir tane oluşturur. `billing_customers` içine bakar (ortam başına). Yoksa e-posta, ad ve `custom_data.user_id` ile `POST /customers` yapar. 409 gelirse (Paddle e-postayı zaten biliyor) `GET /customers?email=...` yapar ve ilkini alır. Başarısızlıkta hiçbir şey döndürmez. `ON CONFLICT DO NOTHING` ile ekler, sonra geri okur; böylece iki paralel istek tek bir müşteri üzerinde anlaşır. Burada zaten başka bir hesaba ait olan bir müşteri o hesapta kalır: o zaman hiçbir şey dönmez ve admin "An account can't pay" uyarısını alır. Çağıranlar: `topup`, `checkout`.

#### `may_call(user_id, what, per_hour)` -> bool
Bir hesabın Paddle'a ulaşan çağrılarını, bellekteki tek bir `limits::Limiter` ile, türüne göre (`topup`, `checkout`, `portal`, `retry`) bir saat üzerinden sayar. Sayıya ulaşılınca false döner. Paddle'ın çağrı sınırı bütün sunucu için tektir ve haftalık tahsilatlar da ona muhtaçtır. Paddle'a sorulmadan önce sayar; böylece aynı anda gelen çok sayıda istek hep birlikte geçemez.

#### `struct Choice`
Kontrol edilmiş bir satın alma isteği: `User` ve seçilen `Price`.

#### `read_choice(const Request &)` -> `variant<Choice, Response>`
Bir checkout isteğini doğrular. Kontrol ve yanıt sırası: ödemeler kapalı -> 404 `payments_off`; gövde JSON nesnesi değil veya content type yanlış -> 400 `invalid_request`; giriş yapılmamış -> 401 `not_signed_in`; plan/interval satılmıyor -> 400 `invalid_plan`; şartlar kutusu işaretlenmemiş (`site::accepted_terms`) -> 400 `terms_required`. Ya `Choice` ya da hata `Response` verir. Çağıran: `checkout`.

#### `current_offers()` -> json
Paddle'ın fiyat listesi, en son okunduğu haliyle. Paddle'ı kendisi hiç çağırmaz. Liste `kOffersFor` süresinden eskiyse `keep_offers`'ı uyandırır ve o sırada eskisini verir. İlk bakıştan önce, bir değişiklikten hemen sonra ve başlangıçtan beri Paddle yokken, veritabanında fiyatlarla birlikte tutulandır, yani kimse beklemez. Yalnızca orada bir tutar eksikse, örneğin bir env dosyası yeni alındığında, ilk `kOffersWaiting` istek en çok `kOffersWait` kadar bekler. Hiçbir şey bilinmiyorsa null'dır, site o zaman kendi fiyatlarını gösterir. Her teklif: `{cents, currency, trial: null | {interval, frequency}}`. Çağıran: `offers_for`.

#### `read_prices(environment, sold)` -> `optional<vector<Listed>>`
Satılan her fiyatı Paddle'a sorar (`GET /prices/{id}`). Biri gelmezse hiçbir şey döndürmez. Okunamayan bir tutar 0'dır.

#### `learn_the_rest(asked)`
Env dosyasından gelen fiyatların tutarı yoktu. Satılanlar kendininkini `keep_offers`'tan alır, bu fonksiyon diğer hepsini bir kez sorar: diğer ortam, durdurulmuş planlar ve birinin hâlâ ödediği eski fiyatlar. Paddle'ın bilmediği bir kod tutarsız kalır.

#### `keep_offers(std::stop_token)`
`run` içinde kendi thread'i: fiyatları başlangıçta bir kez, sonra da biri istediğinde ve eskidiklerinde, kilit tutmadan okur. Okuduğu önbelleğe ve yeniyse veritabanında fiyatların yanına gider (`prices::learn`). Başarısızlıktan sonra eskiler kalır ve `kOffersAgain` süresince yeniden denenmez. O okurken bir plan ya da fiyat değiştiyse veya ortam taşındıysa (`offers_changed`) okunan atılır ve yeniden okunur. Takılan bir Paddle yalnızca bu thread'i tutar.

#### `public_offers(const Request &)` -> Response
Açılış sayfası için `GET /api/billing/offers` rotası. Hesap gerekmez. Ödemeler kapalıyken ya da satılan hiçbir planın fiyatı yokken `{enabled:false}`, aksi halde `{enabled:true, intervals, offers}` yanıtlar; burada `intervals` planı interval listesine eşler.

#### `link(const Request &)` -> Response
Bir ödeme bağlantısının sayfası için `GET /api/billing/link?id=txn_...` rotası; kimsenin giriş yapması gerekmez. Ödemeler kapalıyken 404 `payments_off`, yoksa çalışan ortamda `payment_link::look` ([bölüm 3](part-3.md)). Artık hiçbir şey satılmıyorken de sürer: başarısız olmuş bir yenilemenin yine de ödenmesi gerekir.

#### `struct Unpaid`
Bir hesabın planının üstünde kullanıp ödemediği: `cents` (tamamı), `taken_back` (banka üzerinden geri dönen kısmı, onu bir kart yeniden ödeyemez), `asking` (Paddle tahsilatlardan birine henüz yanıt vermedi, ödenmiş olabilir).

#### `unpaid_of(database, user_id)` -> `Unpaid`
Bunu çalışan ortamda toplar: `uncollectible` olan ya da en az `kPausesAfter` denemeyle `failed` veya `unsure` olan `overage_charges` satırları ile `billing_adjustments` içindeki geri alınmamış chargeback'ler. Yeniden gönderilen bir tahsilat, Paddle ödendiğini söyleyene kadar sayılır. `cents` 0'ın üstündeyken ve bir abonelik çalışırken `rules_for` planın üstünde hiçbir şeye izin vermez. Aboneliği olmayan bir hesap bakiyesinden öder, orada bu hiçbir şeyi durdurmaz. `overage_json` ve `rules_for` kullanır.

#### `overage_json(database, user_id)` -> json
Panelin aşım hakkında gösterdiği: `credit`, `used`, `overage`, `reached` (`usage::standing_of`'tan), `limit` (hesap limiti), `gamesLimit` (oyun limitlerinin toplamı), `chargeable` (`active` olan çalışan bir abonelik), `byBalance` (çalışan abonelik yok, yani planın üstünü bakiye öder ve limitlerin önemi yoktur), `unpaid`, `takenBack` ve `asking` (`unpaid_of`'tan) ve `games` (her canlı oyun için id, ad, limit).

#### `kMaxLimitCents` = 10,000,000
Tek bir aşım limitinin üst sınırı (yorum yüz bin dolar diyor).

#### `read_cents(const json &body, const char *name)` -> `optional<int64_t>`
Bir tam sayı alanı okur ve 0..`kMaxLimitCents` aralığında olduğunu kontrol eder. Aksi halde (ondalık sayılar veya metinler için de) hiçbir şey döndürmez.

#### `refresh_rules`, `add_charge`, `send_charge`, `last_month_cents`, `curve_of`, `keep_used` için önceden bildirimler
Yalnızca önceki fonksiyonlar sonrakileri çağırabilsin diye. (`refresh_rules` aşağıda bir kez daha bildirilir; zararsız.)

#### `set_account_limit(const Request &)` -> Response
`POST /api/billing/limit` rotası, gövde `{cents}`. Hesabın aşım limitini ayarlar. Bir transaction içinde kullanıcı satırını kilitler, oyun limitlerini toplar ve yeni limit oyunların toplamından düşükse 409 `limit_below_games` ile reddeder (`games` ile birlikte). Düşen bir limit önce `keep_used` çağırır; böylece daha yüksek limit altında kullanılan borç olarak kalır. Limiti yazar, commit eder, sonra `refresh_rules`. `{overage: ...}` yanıtlar. Hatalar: 401, 404 `payments_off`, 400 `invalid_limit` (tam sayı olmayan veya aralık dışı `cents` için de). Not: 401 ve `payments_off` kontrolleri content type kontrolünden önce gelir.

#### `set_game_limit(const Request &)` -> Response
`POST /api/billing/game-limit` rotası, gövde `{gameId, cents}`. Silinmemiş bir oyunun limitini yalnızca SAHİBİ ayarlayabilir (aksi halde 404 `game_not_found`). Hesap satırı kilitlenir; diğer oyunların limitleri artı yenisi hesap limitini aşıyorsa 409 `limit_above_account` yanıtlar (`account` ve `left` ile). Hatalar: 401, 404 `payments_off`, 400 `invalid_limit` (kötü `cents` veya 36 karakter olmayan `gameId`). Kural: oyunlar toplamda hesap limitini asla geçmez. Sonra `refresh_rules` ve `{overage}`.

#### `balance_of(database, user_id)` -> int64
Hesabın bu ortamdaki `balance_entries.cents` toplamı. Kullanım bakiyeyi aştıysa negatif olabilir. Bu dosyada görülen kayıt türleri: `topup`, `use`, `refund`, `gift`.

#### `balance_json(database, user_id)` -> json
Panel için: güncel `cents`, durdurma eşikleri (`stopRegionsCents`, `stopGameCents`), sunulan `amounts`, `minCents`, `maxCents`, son 20 ödenmiş `topups` (`at`, `cents`, `refundedCents`) ve son 20 `gifts` (`at`, `cents`). Hediyeler ayrı durur: iade top-up'lara göre yapılır.

#### `topup(const Request &)` -> Response
`POST /api/billing/topup` rotası, gövde `{cents, terms...}`. Bir top-up başlatır. Sırayla kontroller: ödemeler kapalı (404), gövde JSON (400), giriş yapılmış (401), tutar `kMinTopup..kMaxTopup` içinde (400 `invalid_amount`), şartlar kabul edilmiş (400 `terms_required`), hesabın e-postası var (409 `email_required`), `usage_product` ayarlı (503 `balance_unavailable`), son bir saatte `kTopupsPerHour`'dan az top-up; hem tabloda hem `may_call` ile sayılır (429 `too_many_topups`), sonra `customer_of` (başarısızlıkta 502). Tek bir özel satırla bir Paddle transaction oluşturur (`POST /transactions`, USD, `custom_data` `{user_id, kind:"balance"}`), bir `balance_topups` satırı ekler (`pending`), şartların kabulünü kaydeder ve `{transactionId, customerId}` yanıtlar. Tarayıcı o transaction üzerinde Paddle'ın checkout'unu açar. Para bakiyeye ancak daha sonra, webhook ödendiğini söylediğinde konur (`take_topup`).

#### `set_extra_regions(const Request &)` -> Response
`POST /api/billing/extra-regions` rotası, gövde `{gameId, on}`. Solo oyunlar için: her bölgede oda açar (ücretsiz olanların üstündeki bölgeler çarpanla sayılır). Ödemelerin açık olması, geçerli gövde, giriş yapılmış olması gerekir; oyun kullanıcıya ait olmalı (404 `game_not_found`), plan `solo` olmalı (aksi halde 409 `has_plan`) ve AÇMAK için bakiyenin `stop_regions_cents` üstünde olması gerekir (409 `balance_low`), yoksa bölgeler hemen dururdu. `games.extra_regions` yazar, `refresh_rules`, `{extraRegions}` yanıtlar.

#### `set_stops(const Request &)` -> Response
`POST /api/billing/stops` rotası, gövde `{regionsCents, gameCents}`. Kartı olmayan bir hesabın bakiye harcamayı nerede durdurduğu: önce yalnızca Solo'da olan ek bölgeler, sonra oyun. Alt sınırlar: regions >= 100, game >= 50, ikisi de <= 100000 (400 `invalid_amount`); regions >= game olmalı (400 `regions_below_game`). İkisini de `users` üzerine yazar, `refresh_rules`, `{balance}` yanıtlar. (Ödemelerin açık olduğunu kontrol etmez.)

#### `spend(const Request &)` -> Response
`GET /api/billing/spend` rotası. Harcama eğrisi grafiği için veri: `spend_samples` içinden bu ayın saatlik `samples` değerleri, `monthStart`, ayın `days` değeri, `usedCents`, `lastMonthCents`, `curve` (5 nokta) ve `drawn` (kullanıcı çizdiyse true). `usedCents`, `used_this_month` değeridir: panelin gösterdiği ve fiyatı olan. `last_month_cents` ve `curve_of` kullanır.

#### `state(const Request &)` -> Response
`GET /api/billing` rotası. Faturalama sayfasının ana verisi. Giriş yapılmamışsa 401. Ödemeler kapalıyken `{enabled:false, note}` yanıtlar. Aksi halde: `environment`, `clientToken`, `intervals`, `offers` (`trialUsed` ise deneme kaldırılmış), `trialUsed`, güncel `subscription`, `otherSubscriptions` (onun yanında çalışan başkaları), son 20 `charges` (`reason`, `months`, `refundedCents` ve `fromBalance` dahil; `fromBalance`, bakiyeden ödenip ödenmediğidir), `overage`, `balance`.

#### `checkout(const Request &)` -> Response
`POST /api/billing/checkout` rotası, gövde `{plan, interval, terms...}`. İlk abonelik akışı. `read_choice` sonrasında: bir abonelik çalışıyorsa 409 `already_subscribed`, e-posta yoksa 409 `email_required`, bir saatte `kCallsPerHour` çağrıdan sonra 429 `rate_limited` ile reddeder. Paddle müşterisini oluşturur (`customer_of`), kabulü kaydeder ve `{customerId, priceId, userId, proof, trial}` yanıtlar. Deneme uygulanmıyorsa ve varsa `priceId`, `again` fiyatıdır (denemesiz). `proof`, `checkout_proof` değeridir. Sonra tarayıcı, custom data içinde kullanıcı kimliği ve proof ile Paddle.js'i açar. Abonelik burada OLUŞTURULMAZ: webhook onu müşterisine göre ve yalnızca bu proof ile yerleştirir. Yine de bir deneme açılmışsa `end_second_trial` bunu düzeltir.

#### `retry_charges(const Request &)` -> Response
`POST /api/billing/retry` rotası, paneldeki **Try again** düğmesi: kart yeniden çalışıyor, o yüzden reddettiği tutar şimdi bir kez daha çekilir. Giriş yoksa 401, 404 `payments_off`, çalışan abonelik `active` değilse 409 `not_subscribed`, bir saatte `kRetriesPerHour` çağrıdan sonra 429 `rate_limited`. Hesabın her `failed` ve `uncollectible` tahsilatı `failed` olur ve `send_charge`'a gider. Başarısız olan en çok `kPausesAfter` denemeyi korur, böylece denemelerini geri alır; tahsil edilemeyen tam o kadarını alır, böylece Paddle ödendiğini söyleyene kadar ödenmemiş kalır. Sonra `refresh_rules`. `{overage: ...}` yanıtlar; içindeki `unpaid`, `takenBack` ve `asking`, panele sonucun ne olduğunu söyler.

#### `cancel(const Request &, bool stop)` -> Response
`POST /api/billing/cancel` (stop=true) ve `/api/billing/resume` (stop=false) rotaları. Çalışan bir abonelik gerekir (409 `not_subscribed`). Durdururken, önce planın üstünde borçlu olunanı tahsil etmeye çalışır (`add_charge`, sonra `send_charge`), çünkü bir abonelik şimdi kesinlikle bir tahsilat alır; buradaki başarısızlık iptali durdurmaz. Sonra Paddle: çalışan ve henüz iptali olmayan her abonelik için `next_billing_period` sonunda iptal, ya da devam ettirmek için yalnızca birine `scheduled_change: null` ile `PATCH`: panel gösterdiğinin adını verir (gövdede `subscriptionId`, hesabın öyle bir aboneliği yoksa 409), verilmezse ilki. Yani iki aboneliği olan bir hesap, bir iptal ve bir devamla birinden kurtulur. Biri başarısız olsa da hepsi sorulur, sonra yanıt 502 olur. Paddle'ın her yanıtı `take_answer` üzerinden geçer. Aboneliği şu anki haliyle döndürür (hemen bittiyse null).

#### `portal(const Request &)` -> Response
`POST /api/billing/portal` rotası. Faturalar ve kart değişikliği için, çalışan her aboneliği içeren bir Paddle müşteri portalı oturumu oluşturur (bağlantılar kısa süre yaşar). Hesapta müşteri yoksa 409 `not_subscribed`, bir saatte `kCallsPerHour` çağrıdan sonra 429 `rate_limited`. `{url, paymentUrl}` yanıtlar; `paymentUrl` çalışan aboneliğin ödeme yöntemini güncelleme bağlantısıdır, yoksa boş.

#### `amount_of(const json &totals, const char *name)` -> int64
Metin olarak gelen bir tutarı okur. Yalnızca rakamlar ve `-` kabul edilir, başka her şey 0 verir.

#### `refund_of(database, transaction_id)`
Bir transaction'ın tahsilatı için `overage_charges.refunded_cents` değerini yeniden hesaplar: `billing_adjustments` içinden onaylı iadelerin ve chargeback'lerin toplamı, eksi geri çevrilen chargeback'ler. `take_adjustment` her zaman, `take_transaction` ise yalnızca abonelik tahsilatı için çağırır (top-up bundan önce döner).

#### `keep_transaction(database, transaction)`
Tamamlanan her ödemeyi `billing_transactions` içine kaydeder (id, environment, müşteriye göre bulunan kullanıcı, `kind`, currency, subtotal, tax, fee, earnings) ve `ON CONFLICT DO NOTHING` kullanır. `kind`: `balance` (bilinen bir top-up), `overage` (`origin == subscription_charge`), `plan` (bir abonelik id'si var) veya `other`. Tutarlar varsa `payout_totals` içinden gelir (Paddle tek bir para biriminde öder), yoksa `totals` içinden. Boş id erken döner (not: top-up kontrolü bu kontrolden önce çalışır; zararsız). Gelir sayfası için kullanılır.

#### `paid_topups` (thread_local vector)
İşlenmekte olan olayın ödediği top-up'lar, `(user, cents)`. `take_topup` tarafından transaction içinde doldurulur; bildirim göndermek için `webhook` tarafından commit'ten sonra okunur ve temizlenir. thread_local olduğu için thread'ler karışmaz.

#### `take_topup(database, transaction)` -> bool
"Bu transaction bir top-up mıydı?" sorusunu yanıtlar. Bir `balance_topups` satırı `pending` ise `paid` olarak işaretlenir; tax, fee, earnings ve `cents = LEAST(cents, paid)` ile (paid = USD cinsinden subtotal - indirim). İndirim, istenenden daha azının ödendiği anlamına gelir; yalnızca ödenen sayılır. USD olmayan bir para birimi 0 ödenmiş verir ve güncelleme yapılmaz. Ödendiyse `source` değeri `topup:<id>` olan `kind='topup'` bir `balance_entries` satırı ekler (`ON CONFLICT (source) DO NOTHING`, yani tekrarlanan bir olay iki kez eklemez) ve `paid_topups` içine iter. Hiçbir şey güncellenmediyse ama bir top-up satırı varsa true döner (zaten alınmış; eklenecek bir şey olmadan ödendiyse loglar). Top-up olmayan için (kullanım tahsilatı) false döner.

#### `refund_topup(database, transaction_id)`
Bir iade veya chargeback sonrası: `paid` bir top-up'ın `balance_topups.refunded_cents` değerini adjustment'lardan günceller ve `refund` türünde (negatif cent, source `refund:<transaction>`) tek bir `balance_entries` satırı yazar; `ON CONFLICT (source) DO UPDATE` ile son toplamı takip eder.

#### `take_transaction(database, transaction)`
`transaction.completed` olayı için: önce `line_up_transaction` (Paddle'ın her transaction'ı için tek bir advisory lock, onu `take_adjustment` da alır: aynı anda gelen bir ödeme ve iadesi sırayla işlenir ve birbirini görür), sonra `keep_transaction`; sonra `take_topup`. Top-up ise ardından `refund_topup` çalışır ve durur: ödemesinden önce gelen bir iade şimdi düşülür. Bir abonelik tahsilatı için (abonelik id'li `origin == subscription_charge`), o aboneliğin aynı cent tutarına sahip, henüz transaction id'si olmayan ve durumu `charged` ya da `unsure` olan en eski `overage_charges` satırını bulur (`unsure` sona kalır) ve `transaction_id` değerini ayarlayıp durumu `charged` yapar (yalnızca o transaction id henüz kullanılmadıysa). Neden: Paddle tahsilatı alırken transaction id'yi vermez, bu yüzden abonelik ve tutara göre eşleştiririz. Sonra `refund_of`. 1.27.0'dan beri bir ücretin her satırı numarasını taşır (`catch_up::mark_of`), o zaman tutar değil o belirler. Buradaki ücretlerden hiçbiri olmayan bir ödemeyi önceki main göndermiştir: `catch_up::write_down` onu ödenmiş olarak yazar ([backend-office](../backend-office/part-1.md#billingcatch_upcpp-para)).

#### `take_adjustment(database, adjustment)`
`adjustment.*` olayları için (refund, credit, chargeback). Transaction'ının sırasını alır, `billing_adjustments` tablosuna upsert yapar (yalnızca daha eski değilse), sahibi abonelik ya da müşteri üzerinden bulur, sonra `refund_of` ve `refund_topup`. Bir PLAN iadesi başka bir şey yapmaz: abonelik Paddle'da iptal edilene kadar çalışır, bu da kendi olayı olarak gelir. Bir `chargeback` loglanır ve admin uyarılır (`alerts::tell`). id, transaction id ya da zaman eksikse erken döner.

#### `webhook(const Request &)` -> Response
`POST /api/billing/paddle` rotası. Adımlar:
1. Ödemeler kapalı -> 404 `not_found`.
2. `Paddle-Signature` başlığını `paddle::signed_by_paddle` ile çalışan ortamın secret'ına karşı kontrol et.
3. İmza başarısızsa: DİĞER ortam yapılandırılmışsa ve o imzalıyorsa `{ignored: env}` yanıtla (200, böylece Paddle yeniden denemeyi bırakır). Değilse logla, say; art arda 5'ten sonra ve `paddle_is_waiting` ise bir `paddle webhook` uyarısı yükselt. 401 `invalid_signature` yanıtla.
4. İyi bir imza sayacı sıfırlar ve o uyarıyı temizler. Kopyadan gelen bir main olay listesini beklerken (`catch_up::buying_rests`) burada 503 yanıtlar: şimdi alınırsa, henüz kimsenin bilmediği birinin olayı duyulmuş sayılır ve kimseye ait olmazdı.
5. `event_id`, `event_type`, `occurred_at` ve nesne `data` gerekir, yoksa 400 `invalid_event`.
6. TEK bir transaction içinde: `INSERT INTO billing_events ... ON CONFLICT DO NOTHING RETURNING` ile `fresh` belirlenir (her olay bir kez işlenir). Taze `subscription.*` -> `store_subscription` + `settle_account`; `transaction.completed` -> `take_transaction`; `adjustment.*` -> `take_adjustment`. Plan değiştiyse `plan_history` olayın anıyla ikinci bir satır alır: geç ve başka bir ayda gelen bir olay, o ayın ücretsiz kullanımını ücretli yapardı. Şimdiki satır sonuncu olarak kalır; geri yüklemeden sonra geri gelen bir hesap, parasını ödediği şeyden daha yeni olabilir. Commit.
7. Commit'ten sonra: `tell_left`; bir abonelik sahibi için `refresh_rules`; `look_at_trial` (yalnızca `subscription.*` olayları için); ödenen top-up'lar için bildirimler ("$x bakiyenize eklendi"); sonra bu transaction ile bir top-up'ı, tahsilatı ya da adjustment'ı olan her hesap için `refresh_rules`; `announce(changed)`.
8. `{}` yanıtla.
Herhangi bir şey exception fırlatırsa transaction geri alınır, hata 2xx olmayan bir yanıta dönüşür ve Paddle olayı yeniden gönderir, böylece hiçbir şey yarım kalmaz. Not: olay aynı transaction içinde görüldü olarak kaydedilir, bu yüzden geri alma onu da unutturur.

#### `on_last_day(database, subscription_id)` -> bool
Aboneliğin iptaline bir günden az kaldıysa (ya da iptal geçtiyse) true. `charge_usage` son tahsilatı o gün yapar; bu yüzden `rules_for` o andan sonra planın üstünde hiçbir şeye izin vermez.

#### `subscribed_in(database, user_id, month)` -> bool
Çalışan ortamın bir aboneliği bu ayın sonunda hâlâ çalışıyor muydu? Süren ay için soru, şu an çalışan bir abonelik olup olmadığıdır. Biten bir abonelik son değişikliğinden (`updated_at`) önceki aylar için sayılır, bittiği ay için sayılmaz. Abonelik yoksa ayın planının arkasında kart da yoktur: plan Solo'dur, adminin verdiği ücretli bir plandır ya da biten bir aboneliğin ardından gelendir.

#### `rules_for(database, user_id)` -> json
Harcama kurallarını oluşturur.
- Böyle bir kullanıcı yoksa: `{}`.
- Ödemeler kapalıysa, kullanım henüz sayılmıyorsa (`counting`), plan bilinmiyorsa veya `unlimited` ise: `{"enforced": false}`.
- Hangi planın sayıldığı (`counts`): faturada olduğu gibi, hesabın bu ay sahip olduğu en iyi plan (`plan_of_month`). Yani ay içinde biten bir plan ay bitene kadar kredisini, çalıştırmalarını ve başka bölgelerdeki odaları Solo'nun çarpanı olmadan korur. Dün karşılanan bir şey bugün planın üstünde sayılmaz.
- `credit`, o planın kredisi artı `free` değeridir; `free`, hesabın bu ay ödemeler kapalıyken kullandığıdır. Sunucular bütün ayı bununla karşılaştırır, böylece önceki kullanım hiçbir şeyi durdurmaz. `runs`, ayın kaç plugin çalıştırmasının bir şey tutmadığıdır. Sunucular yalnızca şimdiki planı bilir, bu yüzden bu sayıya ihtiyaç duyarlar. `waiting`, payını henüz söylememiş sunucuları orada sayılan sentlerle yazar; her sunucu onların gerisini dışarıda bırakır.
- **Bakiye öder**: Solo'da ve çalışan bir abonelik olmadığında her ücretli planda. Bu, adminin verdiği bir plandır; bir abonelik bittikten hemen sonra da öyledir. Bir kartın hiç ödemediği eski bir tahsilatın burada önemi yoktur: bakiye önceden ödenmiştir ve kullanım orada olandan öteye gitmez. Kurallar `{enforced, credit, free, waiting, runs, account, hard, games, multiplier, extraRegions}` olur. `taken` = bu ay için şimdiden tahsil edilen, bütün `overage_charges` satırlarının `months` JSON'undan toplanır. Kartın ay içinde daha önce ödediği de içindedir, yoksa bakiye onu bir kez daha borçlu görünürdü. `allowed` = taken + (balance - stop_game), en az 0 ek; `hard` = taken + max(balance, 0). Her canlı oyun `allowed` alır. `extraRegions`, oyunları YALNIZCA Solo'da ve bakiye bölge durdurma eşiğinin üstündeyken listeler, ücretli bir planın bölgeleri zaten vardır. `multiplier`, `multiplier_of` sonucudur.
- **Abonelik öder**: `{enforced, credit, free, waiting, runs, account, games}`. Çalışan abonelik `active` ise, `on_last_day` değilse ve `unpaid_of` bir şey bulmuyorsa hesap ve oyunlar limitlerini alır; değilse 0. Yani karttan tahsilat yapılamazken (deneme ya da past due), daha önce kullanılan bir şey ödenmemişken ve iptalden önceki son tahsilattan sonra krediyi aşan hiçbir şeye izin yoktur.

#### `refresh_everyone(database)`
Canlı bir oyunun her sahibi için `refresh_rules`. Bunu yalnızca billing thread'i yapar: başlarken, `measure_all` söyleyince ve bir ayın ilk turunda (kredi yeniden başlar, önceki ayın `free` değeri biter).

#### `let_everyone_go(database)`, `tell_homes(database)`, `wake_billing()`
Ödemelerin değişimi, bütün hesapların limitlerini tek ifadeyle kaldırır. `tell_homes`, o hesapların home'larına haber vermeyi billing thread'ine bırakır, `wake_billing` bunu hemen yaptırır.

#### `open_months(database)` -> `vector<string>`
Güncel ay ve ondan önceki iki ay, `YYYY-MM` biçiminde, en eskiden başlayarak.

#### `running_environment()`, `counting(database)`
`running_environment`, ödemelerin çalıştığı ortamdır, kapalıyken boştur. `counting`, her hesap ölçüldükten sonra onda çalışan aralıktır. O olmadan `rules_for` hiçbir şey uygulamaz.

#### `month_now`, `multiplier_of`, `cents_of`, `floor_name`
`month_now`, süren aydır. `multiplier_of` yalnızca her bölgede oda açan bir oyunu olan Solo'da 1'in üstündedir. `cents_of` doları yuvarlar. `floor_name`, `overage_floors` içindeki bir ayın adıdır; sandbox production'dan ayrıdır.

#### `plan_of_month(database, user_id, month, current)`
Bir ayın karşılaştırıldığı plan: `plan_history` içindeki planların `money::plan_of_month` sonucu.

#### `used_above(database, user_id)` -> `map<month, cents>`
Hesabın açık ay başına planının üstünde kullandığı miktar, tahsil edilenler düşülmeden önce. Her ay için: hesabın o ayda sahip olduğu planları bulur (`plan_history`) ve `money::plan_of_month` ile birini seçer (yani Live'da geçen ve sonra Solo'ya taşınan bir ay Live'ın kredisini korur); `unlimited`/bilinmeyenleri atlar; `counted::priced` içindeki o ayı `usage::price_of` ile fiyatlar; sonra `money::owed_for_month(used, included, limit, 0)`. Limit, hesabın aşım limiti ile o ayın `overage_floors` içindeki tabanından büyük olanıdır. Bakiyenin ödediği bir ay çok büyük bir limit alır (`by_balance`), kuralları onu zaten bakiyenin içinde tutar. Bunlar Solo ayları ve sonunda aboneliği olmayan aylardır (`subscribed_in`). Süren ay için bu, `rules_for` içindeki soruyla aynıdır: kuralların izin verdiği, aynı zamanda borçlu olunandır. Başka bölgelerdeki odaların çarpanı şimdiki planı izler. Ücretli bir planda her açık ay için 1'dir, Solo'da ise o ayın planınınkidir. `keep_used` ve `owed` kullanır.

### `include/ansekai/billing/counted.hpp` ve `src/billing/counted.cpp` — hangi kullanımın fiyatı var

Sunucular kullanımı ay ay sayar ve her seferinde sayının tamamını söyler (`usage`). Main, her hesap, ay ve sunucu için en son neyi ve ne zamana kadar gördüğünü saklar (`overage_use`). Bunun üstüne gelenin yalnızca ödemeler bütün o süre boyunca çalıştıysa bir fiyatı vardır. Böylece ödemelerin değişimi tek satırdır ve bunun için hiçbir hesap ölçülmez; uzakta kalan bir sunucu da payını borç oluşturmadan sonradan söyler. Saklanan sayılar sunucunun tek bir üyeliğine aittir (`joined`): aynı adla yeniden katılan sıfırdan sayar ve üstüne eklenir, eski bir sürüme dönüp yeniden gelen aynı sayıyı başka bir satırda söyler. 1.19.0'ın iki kez saydığı, ilk bakışta geri alınır (`mend`), yalnızca sayıların kesin gösterdiği yerde: şu an 1.18.0'da olan ve imzalı satırı yerinde duran ya da yeniden katılmış bir sunucu. Yalnızca daha azını söyleyen bir sunucu bir yedekten dönmüş olabilir ve ona dokunulmaz. `rest`, limitler için sunucuların okuduğunu (`seen`), bunun fiyatı olmayanını (`free`), hiçbir sunucunun artık saymadığı da eklenmiş hâlini (`with_gone`) ve henüz söylemeyenleri (`waiting`) verir. `for_moved`, limitleri değişmesi gereken hesapları dolaşır. Bir transaction içinde `rest`, ayrılmış bir sunucunun hangi satırlarının hâlâ okunduğunu ScyllaDB'ye sormaz: `rewrite_rules` bunu görür (`lacks_rows`), yazdığını geri alır, sorar (`ask_rows`) ve kuralları cevapla yazar.

#### `struct Span`
Bir ortamda çalışan ödemeler: milisaniye olarak `started` (her hesap bir kez ölçülene kadar boş, bu tutulmadan önce çalışan ödemeler için 0), `created`, `measured` (her sunucunun sayılarının en son ne zaman geldiği). `running(database)`, açık olanı `billing_spans` tablosundan okur.

#### `follow(database, environment)`
Ödemelerin çalıştığı ortamı (kapalıyken boş) açık aralıkla karşılaştırır. Farklılarsa kısa bir transaction içinde onu bitirir ve yenisini başlatır. Adminin anahtarları ve `run`'ın her turu çağırır; böylece env dosyası ve yeniden başlatmayla gelen anahtarlar da sayılır. Bunu tutan bir derlemenin ilk açılışı, çalışan ödemeleri olduğu gibi bırakır: açık ayların hepsi sayılır. Ödemeler ScyllaDB yokken durursa adminler, diğer sunuculardaki kullanımın ne zamandan beri tahsil edilmediğini duyar; ondan önce ölçülen borç olarak kalır.

#### `measure_all(database)` -> bool
Dakikada bir: `usage::told_until`, sonra yüzer hesap için `usage::measure`, değişeni `note` yazar. Bir aralığın ilk turu her sunucunun sayılarını ister. O tamamlanana kadar hiçbir şey tahsil edilmez ve durdurulmaz; 20 dakika sonra adminler ScyllaDB'nin beklendiğini duyar. Yarıda kalan bir tur yeniden yapılır. Hesapların kuralları değişecekse true: kullanımın artık fiyatı vardır ya da bir sunucu payını söylemiştir.

#### `note(...)` (özel)
Bir hesabın her sunucusu için `seen` değerinden bu yana yeni olan. Adminin attığı ve sunucunun sonradan geri aldığı (`Told::at_most`) görülmüş kullanım değildir, önce `seen`'den düşer. `money::counts_since`, sunucu en son duyulduğundan beri (`seen_at`, o zamandan beri bir şey yapmamış hesapta `billing_servers.told_at`) ödemelerin çalıştığını söylerse ortamın `counted` değerine gider, yoksa ücretsiz kalır. Bir sunucu başlangıçtan bir dakika sonrasından itibaren sayılır (`kMargin`): saatler biraz farklıdır ve kullanım birkaç saniye bellekte bekler. Hesap başına tek sıra (`db::line_up`), aralık bittiyse hiçbir şey yazılmaz. ScyllaDB varken bir sunucunun hâlâ admini bekleyen ayı dışarıda kalır (`undecided_of`), `rest` onun yerine orada fiyatı olanı sayar.

#### `waiting_of(...)`, `tell_late(...)` (özel)
Başlangıçtan beri her şeyi söylememiş üyeler. Hesaptaki payları limitlerin dışında bırakılır. Yaşayan ve 20 dakika geciken bir üyeyi adminler duyar; önceden her şeyi söyleyip artık susanı da, main üzerinden de ScyllaDB ile de. `heard_since`, bu sunucunun onları en son ne zaman duyabildiğidir: ScyllaDB'siz geçen süre onların sessizliği değildir. Ödemeler kapalıyken `look_for_late`, main'e hiçbir şey söylemeyen sunucuları arar; bir planın yeri hepsinde birlikte sayılır.

#### `measure_one(database, user_id)`
Aynısı tek bir hesap için hemen, ondan bir şey tahsil edilmeden önce.

#### `priced(...)`, `rest(...)`
`priced`, bir ortamda fiyatı olandır, sunucu sunucu. `rest` limitler içindir: her sunucuda ücretsiz olan ve bekleyen sunucular. İkisi de dolar değil sayıdır; böylece daha çok sayılan bölgeler, ücretsiz kısım için de, şimdiki halleriyle sayılır.

#### `servers_of(database)`, `rows_kept(...)`, `keep(...)` (özel)
`billing_servers`, `network_members` ve ayrılmış adlardan `steps::Servers`: bu sunucu kendi adıyla, ScyllaDB yoksa hangi sunucuların sayıldığıyla (`counts_from`). `rows_kept`, bir hesabın bir aydaki satırlarını, boş addaki satırı bu sunucununkine katılmış olarak okur; `keep` bir satırı, bu sunucu için onun yanında boş addakini de yazar. `name_rows` bunu, önceki bir sürümün yazdığı satırlar için her başlatmadan sonra bir kez yapar.

#### `start_counting(...)` (özel)
ScyllaDB yoksa: ilk tam turu ölçülen bir sunucu bundan sonra sayılır, o zamana kadar söylediği ücretsiz kalır. Ondan önce bir tur kuralların dışında tutulmuş olmalıdır. Satırları öteki sunuculara bundan sonra gider.

#### `rename(database, from, to)`
Bu sunucu başka bir ad alır (`network.cpp`, admin tarafının kurulumu): satırları aynı transaction'da oraya gider. Önce ayarları tutar; `note` onları okumak için tutar ve sayıları başka bir adla okunmuş hesabı bırakır.

#### `write_off(...)`, `had_price(database, server, since)`, `refresh_later(user_id)`
`write_off`, bir ayın sayılarını fiyatsız görülmüş sayar; adminin attığı ya da geldiğinde fiyatı olmayan kullanım için. Bunu `had_price` söyler: sunucu `since` anına kadar her şeyi söylemişti, o zaman sayılıyordu ve şimdiki ödemeler çalışıyordu. `refresh_later`, bir hesabı `for_moved` listesine koyar.

### `include/ansekai/billing/steps.hpp` ve `src/billing/steps.cpp` — bunun kuralları, veritabanı olmadan

`Servers`, `Paid`, `Kept`, `Step`: aşağıdaki fonksiyonların ağdan, ödemelerden ve saklanan bir satırdan istediği. `billing_test.cpp` onları küçük bir ağın ayları üzerinde çalıştırır.
- `step_of(servers, server, kept, told)`: sayılarda ne yeni, bir üyeliğin ilk sayıları mı, geç mi kaldılar. Bu sunucunun kendi sayıları hiçbir zaman yeniden başlamaz. Aralarında bir saniyeden az olan iki katılma anı tek üyeliktir: başka bir main'e kopyalanmıştır.
- `count(...)`: ondan sonraki satır. Yeni olanın, sunucu en son duyulduğundan beri ödemeler çalıştıysa ve sunucu sayılıyorsa fiyatı vardır.
- `unnamed(kept)`, `fold(named, unnamed, joined)`, `to_fold(...)`: bundan önceki sürümlerin okuyup yazdığı boş addaki satır. Hangi sunucunun olduğunu onun katıldığı anla söyler, başka bir main ona dokunmaz.
- `renamed(kept, before)`: başka bir ad altındaki satır, o adı önce taşıyan bir sunucunun kullandığının üstüne.

### `include/ansekai/billing/use_page.hpp` ve `src/billing/use_page.cpp` — Network sayfasında sunuculardaki kullanım

- `GET /api/admin/network/usage`: `overMain`, `payments`, `servers` (`toldAt`, `countsFrom`), `apart` (bekleyenler, `member_store::apart`), `over` ve `overCount` (`usage::over_plan`, en çok yüz).
- `POST /api/admin/network/usage/decide` `{server, account, kind, dollars, through}`, sözleri buradan gelen kritik bir eylem. `dollars`, adminin gördüğüdür: şimdi bekleyen bunun dörtte biri ve 20 dolar fazlasını geçiyorsa geçirmek 409 `use_changed` verir. Orada bir şey yoksa 404 `nothing_waits`. Atılan ya da geldiğinde fiyatı olmayan (`Apart::heard` ile `had_price`) `write_off`'tan geçer. Hesabın kuralları aynı transaction'da yazılır: limitler onu saydıkları anda ücretsiz olduğunu bilir.

#### `keep_used(database, user_id)`
`set_account_limit`, daha düşük bir limit yazılmadan önce kullanıcı satırının kilidi altında çağırır. Her açık ayın şu ana kadar planın üstünde kullandığını `overage_floors`'a yazar (`GREATEST` büyük olanı korur). Böylece daha düşük bir limit yalnızca kendisinden sonrasını tutar; öncesinde kullanılan, bir sonraki tahsilat ne zaman gelirse gelsin borç olarak kalır.

#### `owed(database, user_id)` -> `map<month, cents>`
Hesabın açık ay başına planının üstünde hâlâ borçlu olduğu miktar: `used_above` eksi daha önce tahsil edilen. Yalnızca pozitif tutarlar döndürülür. Daha önce tahsil edilen tutarlar `overage_charges` tablosunun `months` JSON'undan gelir (kullanılan ortamın tahsilatları ve kullanımın ortama göre tutulmasından önceki eskiler). Ödemeler durmadan önceki borç, yeniden çalıştıkları anda yine borçtur.

#### `pay_from_balance(database, user_id, reason)` -> `map<month, cents>`
Borçlu olunan kullanımı önce bakiyeden öder. Bir transaction içinde: kullanıcıyı kilitler, `counted::measure_one` çalıştırır, `owed` hesaplar, `money::pay_oldest_first(months, balance)` çalıştırır (önce en eski aylar). Bir şey ödendiyse: `status='charged'` ve ayrıntısı "paid from the balance" olan bir `overage_charges` satırı ekler, `transaction_id = "balance:<id>"` yapar (böylece bir Paddle transaction'ıyla asla eşleşmez), sonra en eski top-up'lardan harcar: `use` türünde `balance_entries` ekler (source `use:<charge>:<topup>`), her top-up'ın hâlâ sahip olduğu miktarla sınırlı (cents - refunded + uses). Hiçbir top-up'a ait olmayan bir artık (bir hediye ya da kazanılan bir chargeback) `use:<charge>` kaynaklı tek bir kayıt olur. Yani önce ödenmiş para gider, hediye ondan sonra. Commit eder ve HÂLÂ borçlu olunanı döndürür. Çağıranlar: `add_charge`, `charge_solo`.

#### `leave_to_balance(database, user_id, months)`
Solo aylarını ve sonunda aboneliği olmayan ayları kartın ödeyeceğinden çıkarır. Onların kartı yoktur: bakiyenin karşılamadığı bir top-up bekler, sonraki bir planla gelen kart onu asla ödemez.

#### `add_charge(database, user_id, reason)` -> `optional<int64_t>`
Bakiyeden sonra hâlâ borçlu olunan için, yalnızca bakiyenin ödediği aylar olmadan (`leave_to_balance`), kart tahsilat satırını oluşturur. Hesap satır yazılana kadar kilitlidir; bu yüzden aynı anda iki çağrı (iki iptal, ya da bir iptal ve haftalık çalıştırma) asla çifte tahsilat yapmaz. `kMinimumCents` altındaysa commit eder ve hiçbir şey döndürmez (gelecek haftayı bekler). Değilse `months` JSON'u ile `overage_charges` ekler ve kimliğini döndürür. Paddle ile İLETİŞİME GEÇMEZ.

#### `send_charge(database, charge_id)` -> bool
Bir tahsilatı Paddle'a gönderir. Kurallar:
- `catch_up::held()` doğruyken hiçbir şey yapmaz: geri yüklemeden sonra önce her şey Paddle ile karşılaştırılır. Diğer sunucuların yarıdan fazlası şu an main'in bu olduğunu söylemedikçe de yapmaz (`office::papers::may_charge`).
- Çalışan abonelik yok: `uncollectible` olarak işaretle, false.
- Abonelik `past_due`: hiçbir şey yapma, false (kartın çalışmasını bekle).
- `usage_product` yok: en az bir denemeyle `failed` olarak işaretle, false. Reddedilen bir tahsilat gibi bir saat bekler ama ret sayılmaz: adminin bir ayarı eksiktir.
- Ay başına bir fatura satırı oluşturur: "Use above the Studio plan in March 2026", USD, `tax_mode account_setting`.
- Tahsilatı sahiplenir: bir UPDATE, yalnızca `waiting` ya da `failed` iken onu `sent_at` ve abonelik kimliğiyle `unsure` yapar. Hiçbir satır değişmediyse tahsilat başka bir gönderendedir: false. Böylece bir tahsilatı tek bir gönderen gönderir ve ortada ölen bir sunucu onu iki kez gönderilmiş değil, `unsure` bırakır.
- `effective_from: immediately` ile `POST /subscriptions/{id}/charge`.
- `money::charge_outcome(status)`: `Charged`, `Refused`, `Unknown`. `Unknown` onu `unsure` bırakır (Paddle'ın idempotency anahtarı yoktur, bu yüzden transaction'lar olup olmadığını gösterene kadar yeniden gönderilmez). Aksi halde `charged` ya da `failed` olarak işaretler. Üçü de bir deneme sayılır.
- Net bir yanıttan sonra `refresh_rules`: ikinci ret plan üstü kullanımı durdurur, bir ödeme onu yeniden açar.
- Son başarısız denemede (`kMaxChargeAttempts`) admini uyarır.
Tahsil edildiyse true döner.

#### `charge_solo(database)`
`run_once` içinde her kullanım geçişinde çalışır (her `usage_every`, varsayılan 600 sn; "hour" kelimesi yalnızca tahsilat satırına yazılan `reason` metnidir), bakiye kayıtları olan ve Solo'da bulunan ya da çalışan aboneliği olmayan hesaplar ile ek bölgeli oyunları olan Solo hesapları için: `pay_from_balance(..., "hour")` ve `refresh_rules` (yeni bir ay krediyi yeniden başlatır, bir top-up harcanabilecek miktarı değiştirir).

#### `dollars(int64_t cents)` -> string
`"$12.34"` biçimlendirmesi.

#### `last_month_cents(database, user_id)` -> int64
Geçen ayın, fiyatı olan kullanımdan (`counted::priced`) maliyeti; planın dahil çalıştırmaları ve hesabın çarpanıyla. Bilinmeyen kullanıcı ve ödemesiz geçen bir ay için 0.

#### `curve_of(database, user_id, drawn)` -> `vector<int64_t>`
Harcama eğrisinin beş noktası (başlangıç, çeyrekler, bitiş). Kullanıcı 5 nokta çizdiyse onlar kullanılır. Aksi halde geçen ayın maliyetinin artı bir çeyreğine uzanan düz bir çizgi, en az 1000 cent ($10).

#### `spend_curve_at(database, user_id, drawn)` -> double
Eğrinin şimdiki değeri: ayın ne kadarının geçtiği (veritabanı saatinden) çarpı 4 segmenti seçer, sonra doğrusal ara değerleme (interpolation).

#### `check_notices(database)`
Bu ortamda bakiye kaydı olan veya active/past_due aboneliği olan her hesap için, hesabın duymak istediğini söylediği şeyleri bildirir (`site::notify`): bakiye düşük (`kBalanceLow`, henüz hiçbir şey alınmamış bir hediyede değil: o küçüktür, azalmamıştır; metin sonra ne olacağını söyler: Solo'da bölgelerin ve oyunun duracağını, abonelikte kartın devam edeceğini, verilen bir planda onu aşan kullanımın duracağını), bölgeler durdu (`kRegionsStopped`, bölge durdurma eşiğinde veya altında ek bölgeli Solo), oyun durdu (`kGameStopped`, `standing.reached` olduğunda), eğriden daha hızlı harcama (`kSpendFast`, used >= 100 ve şu anki eğrinin üstünde). Her biri `tell` ve `clear` edilir, böylece bir kez söylenir ve ancak temizlendikten sonra yeniden söylenir. Mailler ve örnekler `used_this_month` değerini sayar, ödemeler kapalıyken oluşan kullanım yoktur. Ayrıca saatlik bir `spend_samples` satırı saklar (son bir saatte yoksa) ve 40 günden eski örnekleri siler.

#### `settle_unsure(database)`
En az 10 dakikadır `unsure` olan tahsilatlar için: aboneliğin transaction'larını Paddle'dan listeler. Biri gönderim zamanından (eksi bir dakika) sonra oluşturulmuş bir `subscription_charge` ise, aynı subtotal'a sahipse ve başka bir tahsilat tarafından kullanılmıyorsa, tahsilat, zaten gelmiş bir iade düşülerek onunla `charged` olur. Hiçbiri yoksa tahsilat `failed` olur ("tekrar gider"); yeniden denemenin düzgün beklemesi için `updated_at` her deneme başına bir saat geriye itilir. Paddle'a sorulamazsa (200 değil) bekler. En sonda, sonuçlandırdığı her hesap için `refresh_rules`. Önceki bir görev numarası altında gönderilmiş olan, Paddle'da kaydı yoksa `unsure` kalır: önceki makinenin kapalı olduğunu yalnızca admin bilir.

#### `charge_usage(database)`
Haftalık aşım tahsilatı. Haftası gelmiş active/past_due abonelikleri bulur (`overage_weeks.next_at` null, geçmiş ya da iptalden önceki son gün). Her biri için: iptalden önceki son bakışta önce `refresh_rules`, böylece son tahsilattan sonra planın üstünde bir şey kullanılmaz. İlk görüş değilse (`next_at` null ilk kez demektir: yalnızca zamanlar), `end` nedeniyle (iptalden önceki son bakış) ya da `week` nedeniyle `add_charge`, sonra `send_charge`. Bir sonraki zamanı yazar (`now + settings.week`); iptalden önceki son bakıştan sonra, iki kez tahsilat yapılmasın diye bir sonraki zamanı iptalin ötesine taşır. Sonra `settle_unsure` ve ardından, `attempts` saat bekledikten sonra, attempts değeri maksimumun altında olan `waiting`/`failed` tahsilatları yeniden dener. Paddle son bir dakikada hiç cevap vermediyse (`paddle::silent`) ya da ödemeler bu arada kapatıldıysa tur erken biter: sonraki devam eder ve bir değişim yüzlerce çağrının arkasında beklemez.

#### `check_events()`
Günde bir kez, alamadığı sürece her turda Paddle'dan bir olay ister. Olayları okuyamayan bir anahtar uyarıdır: geri yüklemeden sonra bu sunucu okuyabilene kadar kimseden ücret alamazdı.

#### `check_overdue(database)`
Kaybolan webhook'lar için bir güvenlik ağı. Dönemi bir günden uzun süre önce bitmiş ya da iptali bir saat önce geçmiş ve son 6 saatte kontrol edilmemiş çalışan abonelikler için (çalıştırma başına en fazla 100), ayrıca 1.25.0 öncesinden kalan ve `price_id`'si olmayan, bir kez sorulanlar için: `GET /subscriptions/{id}`, `checked_at` ayarla ve `take_answer` yap. `price_id`'si olmayan ve denemesinde olan bir abonelik sorulmaz, fiyatı denemeyi bitiren olay getirir. Paddle cevap vermezse tur biter (`paddle::silent`): onu bekleyen bir çağrı bu thread'in geri kalan her işini bekletir, biri yeter. Böyle bir çağrı `checked_at` ayarlamaz, sonraki tur yeniden sorar.

#### `end_second_trials(database)`
Hâlâ `trialing` olan, iptali olmayan ve hesabının başka bir aboneliğinden sonra başlamış abonelikler (çalıştırma başına en fazla 100): `GET /subscriptions/{id}` ve `take_answer`; denemeyi sonraki tur bitirir. Olay geldiğinde Paddle'ın ya da bu sunucunun ulaşılamaz olduğu zamanlar içindir.

#### `replay_failed(database)`
Paddle'dan başarısız bildirimleri ister (`GET /notifications?status=failed&per_page=200`) ve onları yeniden oynatır (`POST /notifications/{id}/replay`). Yalnızca `subscription.*`, `transaction.completed`, `adjustment.*` türündeki gerçek olayları (`origin == "event"`) yeniden oynatır; zaten `billing_events` içinde olan olayları atlar; bildirim başına en fazla `kMaxReplays` = 5 kez (`billing_replays` içinde sayılır). 5'ten sonra loglar ve admini uyarır.

#### `end_gifts(database)`
`ends_at` süresi geçmiş ve `ended` olmayan hediyesi olan hesaplar için: hesap başına bir transaction hediyeleri bitmiş olarak işaretler ve `settle_account` çalıştırır. Sonra değişenler için `refresh_limits`, ardından `announce`: önce kurallar yazılır, böylece home'lar ikisini birlikte duyar.

#### `run_once(database, next_usage, next_check)`
Billing döngüsünün bir geçişi: (1) `paid_until` süresi geçen hesaplar `paid_plan`/`paid_until` değerlerini kaybeder ve yeniden yerleştirilir (settle), sonra `announce`; (2) `next_usage` vakti geldiğinde (her `usage_every`): `charge_usage`, `charge_solo`, `check_notices`; (3) `next_check` vakti geldiğinde (her `check_every`): `check_overdue`, `end_second_trials`, `replay_failed`.

#### Admin bölümü (ikinci anonim namespace)

#### `admin_revenue(const Request &)` -> Response
`GET /api/admin/revenue` rotası, yalnızca admin (rotayı gizlemek için aksi halde 404). Çalışan ortam için şunları verir: `billing_transactions` içinden tür ve para birimine göre `total` ve `month` toplamları (count, gross, fee, earnings, refunded), `since` (ilk transaction zamanı), `expected` (ay bitmeden yenilenecek active aboneliklerin, her biri çalıştığı fiyattan, `renewalsCents` değeri, hâlâ tahsil edilmemiş `usageCents`) ve `balance` (`addedCents`, `spentCents`, `refundedCents`, `heldCents`, `accounts`, `giftCents`): henüz bizim çekemeyeceğimiz, tutulan para. İçinde yalnızca ödenmiş olan sayılır. Her hesapta tutulan, bakiyedir ama top-up'larından kalandan asla fazla değildir, yani bir hediyeden kalan içinde yoktur. Harcanan, eklenenden geri giden ve tutulan çıkınca kalandır. `giftCents` ise verilen hediyelerdir, diğerlerinin yanında durur. `sums` lambda'sı gruplanmış sorguyu ve `refunded` SQL ifadesini oluşturur.

#### `admin_payments(const Request &)` -> Response
`GET /api/admin/payments` rotası, yalnızca admin. `environment`, `enabled`, `note`, `requests` (plan isteği formu açık mı), `sandbox`/`production` (bir şey satıyor mu, `prices::sells`), `adminEmail` (adminin e-postası var mı). Bu rotadaki değişikliklerin döndürdüğü yanıt da budur. Fiyatlar ve denemeler Planlar sayfasındadır.

#### `turn_payments(request, admin, wanted)`
Ödemeleri açar/kapatır. Bir boolean (400 `invalid_enabled`), bir admin e-postası (409 `admin_email_required`) gerekir ve açarken ortamın bir şey satıyor olması gerekir (`prices::sells`, yoksa 409 `payments_not_configured`). Değer değişmediyse yalnızca yanıtlar. Aksi halde `site_settings.payments_enabled` günceller, `site::load`, `counted::follow` (şimdiye kadarki kullanım ücretsizdir), `let_everyone_go`, loglar. Admin bunu mail ile duyar: ikinci adım açıkken admin tarafının kapısından, değilse buradan (zaman ve IP ile `kPaymentsChanged`).

#### `set_payments_note(request, wanted)`
Ödemeler kapalıyken checkout'un gösterdiği metni ayarlar. `kPaymentsNoteMax` uzunluğuna kadar bir metin (400 `invalid_note`). Hiçbir şey satmadığı için admin e-postası gerekmez.

#### `open_plan_requests(request, wanted)`
Plan isteği formunu açar/kapatır (boolean, 400 `invalid_requests`). Ödemeler açıkken de kapalıyken de çalışır.

#### `switch_payments(const Request &)` -> Response
`POST /api/admin/payments` rotası. Tek rota, JSON gövdesindeki bir anahtarla seçilen birçok iş: `enabled` -> `turn_payments`; `note` -> `set_payments_note`; `requests` -> `open_plan_requests`; hiçbiri değilse `environment`, sandbox ile production arasında geçiş yapar. `sell` ya da `trials` içeren bir gövde, 1.25.0 öncesinden kalan bir sayfanın gönderdiği gibi, 400 `invalid_request` alır: o da bir ortam adı söyler ve ödemeleri oraya taşımamalıdır. Bir geçiş için admin e-postası ve bir şey satan bir hedef gerekir ve zaten o çalışıyorsa hiçbir şey yapmaz. `site_settings.paddle_environment` yazar, yeniden yükler, `counted::follow` ve `let_everyone_go` çalıştırır, hiç aboneliği olmuş her hesabı yeniden yerleştirir (planlar artık yeni ortamı izler), `announce` ve loglar. Admin bunu `turn_payments`'taki gibi duyar. Admin olmayanlar 404 alır.

#### Genel fonksiyonlar

#### `ansekai::billing::configure(const core::Config &)`
`main.cpp` tarafından bir kez çağrılır. `paddle::configure` çağırır. Her ortam için bir `Account` oluşturur: webhook secret'ı kırpar ve bir boşluk, `#` ya da tırnak içeriyorsa uyarır (env dosyasında yanlışlıkla bir yorum). Üç zamanlama ayarını kopyalar. Sonra eski satırları taşır: `environment` değeri boş olan müşteriler ve abonelikler env dosyasının ortamını alır. En son `prices::take_over`, env dosyasındaki fiyat listesini her ortam için bir kez veritabanına alır. Yan etki: iki UPDATE, fiyatlar için en çok iki tane daha.

#### `ansekai::billing::enabled()` -> bool
Çalışan ortamın ödemeleri çalışıyorsa (`prices::runs`: anahtarları orada ve bir şey satıyor ya da satmış) VE admin ödemeleri açtıysa true. Bir şeyin satın alınabileceğini söylemez, onu `prices::sells` söyler: aboneliği olan biri, artık hiçbir şey satılmıyorken de duyulur, iptal edebilir ve kullanımını öder. Çok kullanılır, bu dosyanın dokümantasyon kapsamı dışında da.

#### `ansekai::billing::sale_changed()`
Satılan bir plan ya da fiyat değişti: önbellekteki teklifler unutulur ve yeniden okunur, o zamana kadar site fiyatlarla birlikte tutulanı gösterir. Çağıran: `plan_routes.cpp`.

#### `ansekai::billing::refresh_limits(database, user_id)`
`refresh_rules` gibi ama home'lara itme yok: kuralları yalnızca değiştiyse yazar. Home'lara haber vermek çağıranın işidir. `end_gifts`, `give_plan`, `cancel_plan` ve `games/routes.cpp` tarafından çağrılır.

#### `ansekai::billing::give_plan(database, user_id, plan, months, given_by)` -> `Gift`
Admin hediyesi. `Invalid` (plan seçilebilir/ücretli değil ya da months 1..`kMaxGiftMonths` aralığında değil), `UnknownUser`, `NotAbove` (hesap zaten bu plana ya da daha iyisine sahip ya da sınırsız planda; aynı plandan bir hediye çalışıyorsa ve uzatılabiliyorsa hariç) ya da `Done` döndürür. Tek bir transaction içinde kullanıcıyı kilitler, o plandaki çalışan hediye bittiğinde (ya da şimdi) başlayan bir hediye ekler ve `settle_account` çalıştırır. Sonra `refresh_limits` ve `announce`. `source` ile bir kez ve `plan_changed` maili olmadan verilir, bkz. [bölüm 1](part-1.md). Çağıranlar: `site/users.cpp`, `site/plan_requests.cpp`, `jams/gifts.cpp`.

#### `ansekai::billing::give_balance(database, user_id, cents, source)` -> `Gift`
Kimsenin ödemediği bakiye, her kaynak için bir kez: top-up'ı olmayan `gift` türünde bir kayıt, ardından `refresh_rules`. Geçersiz tutarda, boş kaynakta ve ödemeler kapalıyken `Invalid`. Çağıran: `jams/gifts.cpp`.

#### `ansekai::billing::cancel_plan(database, user_id)` -> `Cancel`
Admin ücretli planı hemen bitirir. `UnknownUser`, `NothingToCancel` (çalışan aboneliği olmayan ücretsiz plan), `PaddleFailed` (bir iptal çağrısı başarısız oldu; hemen döner, döngüde ondan önce iptal edilen abonelikler iptal kalır), `Done`. Ödemeler açıkken: önce borçlu olunanı tahsil eder (`add_charge` + `send_charge`), sonra çalışan her aboneliği Paddle'da hemen iptal eder (`effective_from: immediately`), `take_answer`, ve yerel satırı `canceled` olmaya zorlar (saklayamadığımız bir yanıt ya da geç gelen eski bir olay onu canlandırmamalıdır). Sonra bir transaction içinde bütün hediyeleri bitirir ve `settle_account` çalıştırır; hediyelerden önceki bir plana sahip hesap `solo`'ya gider. Sonra `refresh_limits` ve `announce`. Çağıran: `site/users.cpp`.

#### `ansekai::billing::subscribed(database, user_id)` -> bool
Ödemeler açık VE çalışan bir abonelik var. `games/routes.cpp` kullanır (Paddle'dan gelen bir plan yalnızca Paddle üzerinden değişir).

#### `ansekai::billing::add_routes(Router &)`
Bütün rotaları kaydeder, hepsi `RouteMode::Blocking` (veritabanında ya da Paddle'da bekleyebilirler):

| Method | Path | Handler |
|---|---|---|
| GET | `/api/billing` | `state` |
| GET | `/api/billing/offers` | `public_offers` |
| GET | `/api/billing/link` | `link` |
| POST | `/api/billing/checkout` | `checkout` |
| POST | `/api/billing/cancel` | `cancel(request, true)` |
| POST | `/api/billing/resume` | `cancel(request, false)` |
| POST | `/api/billing/portal` | `portal` |
| POST | `/api/billing/retry` | `retry_charges` |
| POST | `/api/billing/topup` | `topup` |
| POST | `/api/billing/extra-regions` | `set_extra_regions` |
| POST | `/api/billing/stops` | `set_stops` |
| GET | `/api/billing/spend` | `spend` |
| POST | `/api/billing/paddle` | `webhook` |
| GET | `/api/admin/payments` | `admin_payments` |
| GET | `/api/admin/revenue` | `admin_revenue` |
| POST | `/api/billing/limit` | `set_account_limit` |
| POST | `/api/billing/game-limit` | `set_game_limit` |
| POST | `/api/admin/payments` | `switch_payments` |

`/api/admin/plans` altındaki rotalar `add_plan_routes`'tan gelir, bkz. [bölüm 3](part-3.md#backendsrcbillingplan_routescpp--admin-tarafının-planlar-sayfası).

#### `ansekai::billing::run(std::stop_token)`
Billing thread'i (`main.cpp` içinde bir `std::jthread` olarak başlatılır). Durdurmayla ve `wake_billing` ile uyanan bir condition variable ile `kRunEvery` (5 sn) uyur. Her tur `run_round`'dur. Her tikte, yalnızca main üzerinde (`site::settings()->role == "main"`): `counted::follow`, `tell_homes`, `counted::measure_all`, ve o öyle söylerse ya da ay son seferkinden farklıysa (`synced`, başlangıçta boş) `refresh_everyone`; sonra `end_gifts`; sonra ödemeler etkinse `run_once`. Node'lar hepsini atlar. Her parça kendi try/catch içindedir, hata loglanır ve döngü devam eder. `keep_offers` thread'ini de o başlatır.

## Ayarlar, sabitler ve limitler

| Name | Value | Meaning |
|---|---|---|
| `kMinimumCents` | 100 | $1 altındaki bir kart tahsilatı gelecek haftayı bekler |
| `kTopups` | 1000, 2500, 5000 | Panelin sunduğu top-up tutarları (aralık içindeki diğerlerine izin verilir) |
| `kMinTopup` | 500 | Cent cinsinden en küçük top-up |
| `kMaxTopup` | 1,000,000 | Cent cinsinden en büyük top-up ($10,000) |
| `kTopupsPerHour` | 10 | Hesap başına saatlik top-up denemesi |
| `kMaxChargeAttempts` | 6 | Başarısız bir aşım tahsilatı için deneme sayısı |
| `kPausesAfter` | 2 | Plan üstü kullanım, ödenene kadar durmadan önce bir tahsilatın kaç kez reddedildiği |
| `kCallsPerHour` | 20 | Hesap başına saatlik checkout ve ayrıca müşteri sayfası sayısı |
| `kRetriesPerHour` | 3 | Reddedilen tahsilatların hesap başına saatlik yeniden deneme sayısı |
| `plan_store::kCheckoutFor` | 24 sa | Değiştirilmiş bir fiyatın ya da durdurulmuş bir planın fiyatının ne kadar süre daha abonelik başlatabildiği |
| `kPaymentsNoteMax` | 500 | "Ödemeler kapalı" notunun en büyük uzunluğu |
| `kOffersFor` | 10 dk | Paddle fiyatlarının önbellek süresi (Paddle başarısızlığından sonra 1 dk) |
| `kRunEvery` | 5 sn | Billing thread'inin tiki |
| `kMonthNames` | 12 İngilizce ad | Fatura satırı metni |
| `kMaxLimitCents` | 10,000,000 | En büyük aşım limiti (hesap ya da oyun) |
| `kMaxReplays` (`replay_failed` içinde yerel) | 5 | Başarısız bildirim başına yeniden oynatma |
| `kCheckEvery` (`paddle_is_waiting` içinde yerel) | 600 sn | Paddle'a bekleyen bildirimleri sormak arasındaki en az süre |
| reddedilen webhook uyarı eşiği | art arda 5 | Sonra Paddle'a sorulur ve bir uyarı yükseltilebilir |
| Durdurma alt sınırları (`set_stops`) | regions >= 100, game >= 50, en çok 100000 | Cent |
| Eğri minimumu (`curve_of`) | 1000 cent | Varsayılan eğrinin sonu en az $10 |
| `settings.usage_every` | config `billing_usage_seconds`, varsayılan 600 sn | Haftalık tahsilat/Solo/bildirim geçişi |
| `settings.check_every` | config `billing_check_seconds`, varsayılan 3600 sn | Gecikme kontrolü ve yeniden oynatma geçişi |
| `settings.week` | config `billing_week_seconds`, varsayılan 7 gün | Aşım tahsilat dönemi |
| Unsure tahsilat bekleme | 10 dk | `settle_unsure` bakmadan önce |
| Gecikme kontrolü | dönem 1 gün önce bitti / iptal 1 saat önce geçti, yeniden kontrol 6 sa, çalıştırma başına 100 | `check_overdue` |
| `spend_samples` | saatte bir, 40 gün tutulur | Eğri grafiği verisi |
| Env `ANSEKAI_PADDLE_PRICES` | `plan:interval:price_id[:again_id],...` | Bir kez veritabanına alınır, 1.25.0 öncesi sürümlerden (`prices::take_over`) |
| Hediye üst sınırı | `kMaxGiftMonths` = 120 (billing.hpp) | On yıl |

## Isıran şeyler

- **Önce transaction, sonra yavaş iş.** `store_subscription`, `settle_account`, `take_*` bir Transaction içinde çalışmalıdır. Paddle çağrıları, mail, `announce` ve `homes::push_user` commit'ten SONRA çalışmalıdır. Kaçınabiliyorsanız kullanıcı satırı kilidini tutarken Paddle'ı çağırmayın.
- **`settle_account` kilide ihtiyaç duyar.** Kullanıcı satırını `FOR NO KEY UPDATE` ile tutar, sonra okur ve yazar; bir Transaction olmadan çağırmak kilidin hemen bitmesine yol açar.
- **`FOR UPDATE` değil `FOR NO KEY UPDATE`.** Hesabı gösteren bir satır (abonelik, hediye) yazmak hesabı zaten biraz tutar. Bunu yapıp sonra `FOR UPDATE` isteyen iki webhook birbirini beklerdi.
- **Kullanımın yalnızca ödemeler çalışırken bir fiyatı vardır.** Ödemeleri açan, kapatan ya da başka ortama taşıyan yeni bir kod `counted::follow` ile bitmeli; tahsilat yapan yeni bir kod sayılarını `measure_one` sonrasında `counted::priced`'dan almalıdır.
- **Kullanıcı satırı kilit sırası.** `add_charge` kullanıcıyı kilitler, `pay_from_balance` çağırır ve o yeniden kilitler (aynı transaction, sorun yok, savepoint olarak iç içe). İki thread kilitlenmesin (deadlock) diye her para fonksiyonunun önce kullanıcı satırını kilitlemesini koruyun.
- **Webhook'lar sırasız ve iki kez gelir.** Idempotency (tekrar güvenliği) `billing_events` (bir kez ekle), `updated_at` ile korunan `ON CONFLICT` upsert'leri ve `balance_entries` içindeki `source` tekilliğinden gelir. Bir işleyiciyi değiştirirken bu korumaları koruyun.
- **Diğer ortamın olayları** bilerek `{ignored}` ile yanıtlanır; bunu asla hataya çevirmeyin, yoksa Paddle sonsuza kadar yeniden dener.
- **Paddle'ın idempotency anahtarı yoktur.** `Unknown` tahsilatların bu yüzden `unsure` olması ve körü körüne yeniden gönderilmeyip transaction'lar listelenerek (`settle_unsure`) çözülmesi bundandır. `send_charge`, Paddle'a sormadan önce tahsilatı `unsure` yapar; tahsilat gönderen yeni bir kod onun üzerinden geçmelidir.
- **Custom data tek başına hiçbir şeyi kanıtlamaz.** Paddle'ın taşıdığını tarayıcı yazar. Yeni bir abonelik `checkout_proof` ile yerleştirilir; bu yüzden panelin açtığı her checkout'ta `proof` bulunsun. Yeni bir webhook secret'ı, o anda açık olan checkout'ların proof'unu geçersiz kılar.
- **Tahsilatı tutara göre eşleştirme.** `take_transaction`, bir Paddle transaction'ını bir tahsilatla abonelik ve subtotal'a göre, en eskiden başlayarak eşleştirir. Aynı anda iki eşit tahsilat sırayla eşleşir.
- **`balance:` transaction id'leri** bakiyeden ödenen tahsilatları işaretler. `state` onları `fromBalance` için `transaction_id LIKE 'balance:%'` ile bulur. Bu öneki başka bir şey için kullanmayın.
- **Paddle, `offers_mutex` tutulurken hiç çağrılmaz.** Site için fiyatları yalnızca `keep_offers` okur. `sale_changed`, `offers_environment` ve `offers_tried` değerlerini boşaltır ve `offers_changed` değerini artırır; böylece önceden başlamış bir okuma saklanmaz.
- **Eski bir fiyat defterden asla çıkarılmaz.** Bir abonelik yalnızca fiyatıyla bilinir. `old` girdileri kalır, böylece mevcut abonelikler hâlâ çözülür (`prices::price_with`) ve kimse onların fiyatını başka bir plana veremez (`prices::owner_of`).
- **`runs` ve `sells` iki ayrı sorudur.** Ödeyenin birincisine ihtiyacı vardır (webhook, iptal, kart sayfası, tahsilatlar), satın almak isteyenin ikincisine (checkout, teklifler, ödemeleri açmak, taşımak). İkisi için tek soru olsaydı, son fiyatı almak herkesin yenilemelerini ve iptallerini durdururdu.
- **Admin rotaları admin olmayanlara 404 döndürür**, bilerek (yolu gizlemek için).
- **Kurallar varsayılan olarak "hiçbir şeye izin verme"dir.** `active` olmayan bir abonelikle, ödenmemiş bir şey varken (`unpaid_of`) ya da iptalden önceki son günde ücretli bir planın kuralları hesap ve oyun limitlerini 0 yapar. Hiç abonelik yoksa, eski bir tahsilat ödenmemiş olsa da, bakiyede ne varsa ona izin verirler.
- **Limiti düşürmek borcu azaltmaz.** `overage_floors`, düşürmeden önce kullanılanı tutar. Bir hesabın `overage_limit_cents` değerini düşüren yeni bir kod önce `keep_used` çağırmalıdır.
- **`run` yalnızca main'de çalışır.** Node'lar asla tahsilat yapmaz.
- **Solo'nun kartı yoktur, verilen bir planın da.** Krediyi aşan bütün harcamaları bakiyeden gelir; `owed` onlara çok büyük bir limit verir, çünkü `rules_for` onları zaten durdurur. Kimin ödediğine üç yerde karar verilir: `rules_for`, `used_above` ve `leave_to_balance`. Üçünü birlikte değiştirin.
- **Ayın planı şimdiki plan değildir.** `rules_for` da `used_above` da ayın en iyi planını alır. Sunucular onu bilemez, bu yüzden kredi ve çalıştırmalar kuralların içinde gider.
- **Para her yerde cent'tir; Paddle'dan gelen metinler** `amount_of` üzerinden geçer (rakam olmayan metin hata değil, 0 olur). Veritabanı değerleri üzerinde `std::stoll` geçerli sayıları varsayar.
- **Karışık content-type kontrolleri.** Bazı işleyiciler oturum açmayı content type'tan önce, bazıları sonra kontrol eder; hata kodları sıraya göre değişir. Düzenlerken sırayı koruyun.
- **`announce` öncesi/sonrası:** önce `refresh_limits`, `announce` içinde önce `enforce_game_limit`, sonra home'lar planı duyar. Bu sırayı koruyun.
- (belirsiz: `set_stops`, `billing::enabled()` kontrolü yapmaz; bilerek olabilir çünkü durdurma eşikleri yalnızca kartı olmayan bir hesap için önemlidir.)

## Nasıl değiştirilir

1. **Yeni bir webhook olay türü eklemek.** `webhook` içinde `subscription.`, `transaction.completed`, `adjustment.` yanına, anonim namespace içindeki yeni bir `take_xxx(database, event["data"])` fonksiyonunu çağıran bir dal ekleyin (`webhook`'un üstüne yazın). Aynı Transaction içinde ve idempotent tutun (`ON CONFLICT` kullanın). Kayıp olaylar yeniden oynatılabilsin diye aynı türü `replay_failed` içindeki `wanted` listesine ekleyin. Olay commit'ten sonra bir takip işi gerektiriyorsa, `transaction.commit()` bloğundan sonra ekleyin.
2. **Yeni bir ücretli plan ya da interval eklemek.** Admin planları Planlar sayfasında yapar ve fiyatlarını orada yazar, burada hiçbirinin adı geçmez: `settle_account` ve `rules_for`, `rank` ve `find_plan` üzerinden çalışır. Yeni bir aralık `plan_routes.cpp` içindeki `kIntervals`'a ve `prices::read_list` kontrolüne, sonra panele eklenir.
3. **Bir limiti değiştirmek (top-up aralığı, deneme sayısı, alt sınırlar).** Dosyanın başındaki sabitleri düzenleyin (`kMinTopup`, `kMaxTopup`, `kTopupsPerHour`, `kCallsPerHour`, `kRetriesPerHour`, `kMaxChargeAttempts`, `kPausesAfter`, `kMinimumCents`, `kMaxLimitCents`). Durdurma eşikleri için `set_stops` içindeki sayıları değiştirin. Panel bu sayıları gösteriyorsa, `balance_json` `minCents`/`maxCents` verir, yani panel onu takip eder. Haftalık dönem ve geçişler için `billing_week_seconds`, `billing_usage_seconds`, `billing_check_seconds` config değerlerini kullanın (`configure` içinde okunur).
4. **Yeni bir admin ödeme ayarı eklemek.** YENİ bir migration'a sütun ekleyin (eskisini asla düzenlemeyin), `open_plan_requests` gibi doğrulayan, `UPDATE site_settings` yapan, `site::load` çağıran ve `admin_payments` döndüren bir işleyici ekleyin; `switch_payments` içinde `environment` yedeğinden önce bir anahtar testi ekleyin ve değeri `admin_payments` içinde gösterin.
5. **Yeni bir rota eklemek.** İşleyiciyi anonim namespace içine yazın (`auth::request_user`, `billing::enabled()`, `auth::is_json` kontrol edin, `db::thread_connection()` kullanın), sonra `add_routes` içinde `RouteMode::Blocking` ile kaydedin. Para değişiklikleri: bir Transaction içinde kullanıcı kilidini alın, commit edin, sonra `refresh_rules`.
6. **Geliştiriciler için yeni bir bildirim eklemek.** `site::notify` içine (başka modül) bir tür ekleyin, sonra `check_notices` içinde koşul sağlandığında `notify::tell(...)`, sağlanmadığında `notify::clear(...)` çağırın; böylece her dönemde bir kez söylenir.
