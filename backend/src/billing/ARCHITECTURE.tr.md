# Billing modülünün mimarisi

Kısaca: billing, Paddle üzerinden plan satar, her hesabı doğru planda tutar, aşımı (plan üstü kullanımı) tahsil eder ve ön ödemeli bakiyeleri tutar. Sadece **main** sunucu (hesapları elinde tutan sunucu) faturalar. **Node** (filonun diğer sunucuları) burada hiçbir şey yapmaz. **Home**, bir oyunun sahibi olan sunucudur. Para her zaman `int64_t` cent olarak tutulur. Paddle ödeme şirketidir: kartları, faturaları ve vergileri o tutar. Webhook'lar, Paddle'ın bize attığı HTTP çağrılarıdır.

Fonksiyon fonksiyon ayrıntı: [bölüm 1](../../../guide/tr/backend-billing/part-1.md), [bölüm 2](../../../guide/tr/backend-billing/part-2.md), [bölüm 3](../../../guide/tr/backend-billing/part-3.md). Dizin: [README](../../../guide/tr/backend-billing/README.md). İngilizcesi: [ARCHITECTURE.md](ARCHITECTURE.md).

## Parçalar ve nasıl konuşurlar

```
 header'lar (backend/include/ansekai/billing/)
   billing.hpp   money.hpp   paddle.hpp   prices.hpp   plan_routes.hpp   payment_link.hpp
 kaynaklar (bu klasör)
   billing.cpp  ------------> money.cpp     saf hesaplar, veritabanı yok, saat yok
                ------------> catch_up.cpp  bir kopyadan beri ne ödendiği, Paddle'a sorularak
        |  \---------------> paddle.cpp     libcurl istemcisi + webhook imza kontrolü
        |                        |
        |                        +--> auth (hmac_sha256_hex, same_text), site::settings (environment)
        +--> prices.cpp      planların ne karşılığında satıldığı, site_settings.prices içinde
        |         ^
        |   plan_routes.cpp  admin tarafının Planlar sayfası: auth::plan_store + prices + paddle, site::critical için sözler
        +--> payment_link.cpp  bir ödeme bağlantısının sayfası ne bilebilir: açan kişi kim olursa olsun, Paddle'ın tek bir işlemi
        +--> db (Database, Transaction, thread_connection)
        +--> auth (planlar, request_user), usage (month_spend, standing_of)
        +--> games::enforce_game_limit, loops::apply_plan, game_mail::try_again, network::homes::push_user
        +--> site (ayarlar, load, alerts, notify, mail, accepted_terms)
```

- `paddle.cpp`: üç global (`sandbox`, `production`, `fallback`), `has_keys`, `call`, `call_in`, `problem`, `Place`, `signed_by_paddle`.
- `prices.cpp`: her ortam için bir fiyat defteri, satılan ve eski (`runs`, `sells`, `sold`, `still_sold`, `owner_of`, `replace`), env dosyasından alınması (`take_over`) ve Paddle'ın onlar için söylediği (`learn`).
- `plan_routes.cpp`: `/api/admin/plans` altındaki rotalar ve kritik olanların sözleri.
- `payment_link.cpp`: `look`, `GET /api/billing/link` rotasının cevabı.
- `money.cpp`: `owed_for_month`, `plan_of_month`, `month_range`, `pay_oldest_first`, `counts_since`, `charge_outcome`.
- `counted.cpp`: hangi kullanımın fiyatı var (`follow`, `measure_all`, `measure_one`, `priced`, `rest`). `usage::measure` okur; `billing_spans`, `overage_use` ve `billing_servers` yazar.
- `steps.cpp`: bunun kuralları, veritabanı ve saat olmadan: bir sunucunun söylediği sayılarda ne yeni (`step_of`, `count`), hangi üyeliğe ait, bir sunucunun başka adı (`renamed`) ve önceki sürümün satırı (`fold`, `unnamed`).
- `use_page.cpp`: Network sayfasındaki sunuculardaki kullanım kartı: `GET /api/admin/network/usage` ve kritik `POST /api/admin/network/usage/decide`.
- `billing.cpp`: geri kalan her şey. Yardımcılar anonim namespace içindedir. Herkese açık fonksiyonlar sondadır: `configure`, `enabled`, `refresh_limits`, `give_plan`, `give_balance`, `cancel_plan`, `subscribed`, `add_routes`, `run`.

Dışarıdan çağıranlar: `main.cpp` (`configure`, `add_routes`, `run` çalıştıran bir `std::jthread`), `site/users.cpp` ve `site/plan_requests.cpp` (`give_plan`, `cancel_plan`), `jams/gifts.cpp` (`give_plan`, `give_balance`), `games/routes.cpp` (`subscribed`, `refresh_limits`).

## Ana veri akışları

### Plan satın alma

```
 tarayıcı           billing.cpp                         Paddle
   | POST /api/billing/checkout |                          |
   |--------------------------->| read_choice (kontroller) |
   |                            | customer_of --POST /customers--> 
   |<- {customerId, priceId, proof} |                      |
   | Paddle.js proof ile açılır, kullanıcı öder ---------->|
   |                            |<-- POST /api/billing/paddle (webhook)
   |                            | signed_by_paddle? (değilse 401)
   |                            | BEGIN
   |                            |  INSERT billing_events ON CONFLICT DO NOTHING (bir kez)
   |                            |  store_subscription -> settle_account -> users.plan
   |                            | COMMIT
   |                            | refresh_rules, look_at_trial, bildirimler, announce
```

Abonelik checkout rotasında oluşturulmaz. Webhook yeni bir aboneliği Paddle müşterisine göre yerleştirir; bunun için custom data'sı `checkout`'un verdiği `proof`'u (hesap ve müşteri üzerinde bir HMAC) taşımalı ve fiyatı şu anda satılıyor ya da en fazla bir gün önceye kadar satılmış olmalıdır. Bunu geçemeyen kimseye plan vermez ve admin uyarı alır. Zaten bilinen bir abonelik hesabında kalır.

### Bir maildeki bağlantıyla ödeme

```
 Paddle'ın maili         panel (/pay)                payment_link.cpp                 Paddle
   | /pay?_ptxn=txn_... --> |                              |                             |
   |                        | GET /api/billing/link?id= -->| id'nin biçimi, limitler     |
   |                        |                              |--GET /transactions/<id>---->| (30 sn saklanır)
   |                        |                              | müşteri -> billing_customers -> e-posta
   |                        |<- {environment, clientToken, state, account, yours}        |
   |                        | ödemenin kimin olduğunu söyler, Paddle.js işlemi açar ---->|
```

Burada kimse giriş yapmaz. Paddle'daki varsayılan ödeme bağlantısı `https://<site>/pay` adresidir; Paddle maillerinde arkasına `?_ptxn=<işlem>` koyar. Gerisini, her ödemede olduğu gibi webhook yapar.

### Admin tarafından planlar ve fiyatlar

```
 panel                     site/critical.cpp                 plan_routes.cpp                      Paddle
   | GET /api/admin/plans ------------------------------------> page(): planlar, fiyatlar, revision
   | POST .../plans/save        |                              |
   |--------------------------->| guard: sözler? -------------> words_of: read_change ----------> yalnız yeni kodlar
   |                            |                              |           carry_out, geri alınır
   |<-- 403 confirm_required, ya da değişikliğin hatası -------|
   |  parola, uygulama, mail: koduyla bir bilet                |
   | aynı istek yeniden ------->| kod bu gövdeye uyuyor -----> run_change: read_change ---------> yeniden sorulur
   |                            |                              |  BEGIN  ayarlar ve planlar FOR UPDATE
   |                            |                              |         revision adminin gördüğü mü? (değilse 409 plans_changed)
   |                            |                              |         auth::plan_store + prices::replace
   |                            |                              |  COMMIT load_plans, site::load, sale_changed
   |<-- sayfanın tamamı ---------------------------------------|
```

Revision her planı ve hangi kodun nereye ait olduğunu anlatır. Gövdenin içinde gider, yani maildeki kod adminin gördüğü duruma bağlıdır ve aynı anda iki kayıt birlikte yapılamaz. Bir değişiklik, kod postalanmadan önce denenir ve geri alınır: olmayacak bir iş kimseye bir kod harcatmaz.

Bir plan, `stopped_at` boşken **satıştadır**. Satıştaysa ve bir aralık için kodu varsa o aralıkta **satın alınabilir**. Bir kod ilk kaydedildiği plana ve aralığa kalıcı olarak aittir, eskiler defterde kalır, çünkü bir abonelik yalnızca fiyatıyla bilinir. Gerçek parada ay, planın söylediği kadar tutar. Bir planı durdurmak ya da bir fiyatı değiştirmek, o an checkout'ta olana bir gün bırakır (`still_sold`), ve fiyatı olmuş bir plan en erken durdurulduktan bir gün sonra silinir.

### Haftalık aşım tahsilatı (main thread'i `run`)

```
 run (5 sn'de bir) -> run_once -> charge_usage
    owed():  used_above (month_range, plan_of_month, owed_for_month, overage_floors, counted::priced) eksi tahsil edilen
    pay_from_balance (pay_oldest_first) -> balance_entries kind 'use'
    add_charge   -> overage_charges içine satır (kullanıcı satırı kilitli, hiçbir şey gönderilmez)
    send_charge  -> catch_up::held() doğruyken ya da diğer sunucular main'in bu olduğunu söylemedikçe hiçbir şey yapmaz (office::papers::may_charge)
                    satırı sahiplenir ('unsure', görevin numarasıyla), sonra POST /subscriptions/{id}/charge, her satırda ücretin numarası ve ayı
        charge_outcome(status): Charged -> 'charged'
                                Refused -> 'failed' (tekrar denenir, en çok 6)
                                Unknown -> 'unsure' kalır (asla körlemesine tekrar gönderilmez)
    refresh_rules: iki kez reddedildi -> ödenene kadar planın üstünde hiçbir şey yok
    sonra: webhook transaction.completed -> take_transaction satırı abonelik + tutar ile eşler
             burada kimsenin bilmediği bir ücreti önceki main göndermiştir: catch_up::write_down onu ödenmiş olarak yazar
           settle_unsure, 'unsure' olanları Paddle işlemlerini listeleyerek çözer; geri yüklemeden öncesine ait olup orada olmayan admini bekler
           POST /api/billing/retry -> retry_charges reddedilenleri yeniden gönderir (geliştirici kartı düzeltti)
```

`catch_up.cpp`, kopyadan geri gelen bir main'in yaptığıdır: Paddle'ın o zamandan beri olaylarını ve ücretlerini okur; bu bitene kadar ücret alınmaz ve satın alma açılmaz. Onu [office](../office/ARCHITECTURE.tr.md) çağırır.

İptalden önceki son gün son tahsilat yapılır ve o andan sonra planın üstünde hiçbir şeye izin yoktur. Limitini düşüren bir hesap, yüksek limit altında kullandığını borçlu kalır: `keep_used` onu önce `overage_floors`'a yazar.

### Ödemeler açılınca, kapanınca ya da diğer ortama geçince

```
 turn_payments / switch_payments / run'ın her turu (env dosyasındaki anahtarlar ve yeniden başlatma da sayılır)
   counted::follow   billing_spans: çalışan aralık biter, yenisi başlar (hesap sayısı ne olursa olsun tek satır)
   let_everyone_go   limitleri tek ifade kaldırır, home'lara billing thread'i haber verir
 billing thread'i, hemen ve sonra her dakika
   measure_all       overage_use: hesap, ay, sunucu -> seen, seen_at, ortama göre counted
     bir aralığın ilk turu: her sunucunun sayıları ya da hiçbiri, sonra started_at = başladığı an, limitler yeniden geçerli
     her tur: bir sunucunun yeni kullanımı, en son duyulduğundan beri ödemeler çalıştıysa counted değerine gider, yoksa ücretsizdir
     aynı adla yeniden katılan sunucu: sayıları sıfırdan başlar, üstüne eklenir (joined bir satırın hangi üyeliğe ait olduğunu söyler)
     hiçbir şey imzalamayan bir sürüme dönüp yeniden gelen sunucu: bir satır ötekinin yerine geçer
     başlangıçtan beri bir şey söylememiş sunucu: kurallarda "waiting", payı limitlerin dışında
     ScyllaDB yoksa hiç bir şey söylememiş sunucu: aynısı, ilk tam turuna kadar. O zamana kadar söylediği görülür ve fiyatı yoktur
```

Her sunucu `overage_use` ve `billing_servers` içinde kendi adıyla durur, main de; üyeliğinin başladığı anla birlikte. Böylece başka bir main aynı satırlarla devam edebilir. 1.25'e kadar main orada boş bir adla duruyordu ve geri konan bir sürüm hâlâ yalnız onu okur. Bu yüzden main'in her satırının boş adla ikinci bir satırı vardır: aynı `seen`, `counted` içinde hiçbir şey. Önceki bir sürüm orada hiçbir şeyi yeniden ücretlendirmeden devam eder, saydığı da sonraki başlatmada ya da sonraki kullanımda gerçek ada gelir (`name_rows`, `rows_kept`). Başka ad alan bir main satırlarını yanında götürür (`rename`), onu adlandıran transaction'da; bu sırada kimse eski adla ölçmez (`same_name`).

ScyllaDB'si olmayan bir ağda yeni bir üye, sayılmadan önce bir tur limitlerin dışında tutulur (`start_counting`); böylece her sunucu, ilk sayılarının ücretsiz olduğunu onları duymadan önce kurallardan bilir. Adminin attığı kullanım, sunucu onu geri alana kadar fiyatsız görülmüş sayılır (`write_off`); oradaki kullanımın fiyatı yokken gelip geçirilen de öyle (`had_price`): sunucu sayılmadan önceki ya da şimdiki ödemeler başlamadan önceki. Sonradan ayarlanan bir ScyllaDB ile hâlâ bekleyen bir ay, admin karar verene kadar faturanın ve limitlerin dışında kalır.

Kullanımın yalnızca ödemeler çalışırken bir fiyatı vardır. Hesabın onlar kapalıyken kullandığı, kredisinin üstüne eklenir (kurallardaki `free`) ve hiçbir borçta yer almaz; bakiyeden de ödese kartla da ödese. Tersine, fiyatı olan ama sunucuların okuduğu hiçbir satırda artık bulunmayan kullanım (yeniden katılan ya da bir şey imzalamadan ayrılan bir sunucu), okuduklarının fiyatına eklediği kadar (`Rest::with_gone` ve `Rest::seen`) `free` değerinden düşer; böylece limitler faturanın söylediği yerde tutar.

Açık olan üç ayın hepsi her turda ölçülür. Bu sürüm 1.19.0'ın bir satırına ilk baktığında, onun iki kez saydığını sayıların kesin gösterdiği yerde geri alır (`mend`): şu an 1.18.0'da olan, imzalı satırı yerinde duran (`Told::frozen`) ve bu satırı imzasızına eklenmiş bir sunucu ya da bir kez yeniden katılmış ve görüldüğünden fazlası sayılmış biri. Bu bakış, gossip sunucunun sürümünü söyleyene ve satırları görülen kadar yeni olana dek bekler (`may_look`). Yalnızca eskisinden azını söyleyen bir sunucu bir yedekten dönmüş olabilir ve ona dokunulmaz: görülen kalır ve onu geçene kadar hiçbir şey sayılmaz. Her seferi logda bir satırdır. Yapılmış bir tahsilat bununla geri ödenmez.

Kullanımı ile satırları ayrılan hesapların kuralları turdan sonra yeniden yazılır (`for_moved`), her biri başarılı olana kadar; ayrı kalanlarınki ise her turdan sonra: planın çalıştırmaları bir kez ücretsizdir, bu yüzden aradaki para farkı her çalıştırmayla değişir. ScyllaDB'nin satırları hakkında bir şey söylemediği bir hesap da bu listede kalır.

### Top-up (ön ödemeli bakiye)

```
 POST /api/billing/topup -> Paddle POST /transactions (özel satır) + balance_topups 'pending'
 webhook transaction.completed -> take_topup: 'paid', balance_entries 'topup' (source topup:<id>, benzersiz), sonra önce gelmiş bir iade için refund_topup
 iade/chargeback webhook'u -> take_adjustment -> refund_topup: balance_entries 'refund'
 bir game jam hediyesi -> give_balance: balance_entries 'gift' (arkasında top-up yok, benzersiz source)
```

### Harcama kuralları

```
 her para değişikliği -> refresh_rules -> rules_for -> users.spend_rules (sadece farklıysa)
                                       -> account_revision + 1 -> homes::push_user
 refresh_limits (public) aynısını yapar ama push ETMEZ: homes'a haber vermek çağıranın işidir
```

Planın üstündeki kullanımı kimin ödediği, bir kart olup olmamasına bağlıdır:

| Hesap | Kim öder | Kuralların kredinin üstünde izin verdiği |
|---|---|---|
| Solo | Bakiye, 10 dakikada bir (`charge_solo`) | Bakiyede ne varsa, geliştiricinin koyduğu stop'lara kadar |
| Aboneliği olmayan ücretli bir plan: adminin verdiği, bu ay içinde biten bir abonelikten sonra da | Bakiye, aynı şekilde | Aynısı, ek bölgelerin stop'u olmadan. Ücretli bir planın bölgeleri zaten vardır |
| Bir abonelik | Önce bakiye, sonra her hafta kart | Hesabın ve oyunlarının limitleri; karttan tahsilat yapılamazken ya da ödenmemiş bir şey varken 0 |

Sonunda çalışan bir abonelik yoksa ay bakiyenindir; süren ay, şu an çalışan bir abonelik yoksa bakiyenindir (`subscribed_in`). Böyle bir ay yalnızca bakiyeden ödenir (`leave_to_balance`). Sonraki bir planla gelen kart onu asla ödemez. Ödenmemiş kalan eski bir tahsilat aboneliği olan bir hesabı tutar, önceden ödeyen bir hesabı tutmaz.

Bir ay içinde en iyi plan sayılır, bitmiş olsa da (`plan_of_month`). Kredisi ve çalıştırmaları kuralların içindedir (`credit`, `runs`), çünkü sunucular yalnızca şimdiki planı bilir. Fatura da aynı şekilde sayar, böylece limitler faturanın söylediği yerde tutar. O ay için şimdiden tahsil edilen, kuralların izin verdiğinin üstüne eklenir (`taken`); aboneliği bitmeden önce kartın ödediği de. Hiçbir şey iki kez istenmez.

### Admin plan verir ya da bitirir

`give_plan`: transaction, kullanıcıyı kilitle, `plan_gifts` satırı ekle, `settle_account`, commit, sonra `refresh_limits` ve `announce`. `source` ile kaç kez çağrılırsa çağrılsın bir kez verilir ve yeni plan maili gitmez. `cancel_plan`: borçlu olunanı tahsil et, Paddle aboneliklerini hemen iptal et, sonra bir transaction'da gift'leri bitir ve hesabı yeniden yerleştir, sonra `refresh_limits` ve `announce`. Süresi dolan bir gift de aynı şekilde biter (`end_gifts`).

Kurallar `announce`'tan önce yazılır, böylece home'lar planı ve kurallarını tek seferde duyar. `announce`, bir Ansekai adresinin gününü bekleyen mailleri de yeniden sorar (`game_mail::try_again`), yeni planda onlara daha çok yer olabilir.

## Durum ve nerede yaşadığı

| Durum | Nerede | Not |
|---|---|---|
| Hesabın planı, harcama kuralları, limitler, stop'lar | veritabanı: `users` (`plan`, `spend_rules`, `account_revision`) | `settle_account` ve `refresh_rules` yazar |
| Abonelikler, müşteriler | `billing_subscriptions`, `billing_customers` | ortama göre. `price_id`, `price_cents` ve `currency` bir aboneliğin ödediğidir, planı bu arada başka bir fiyata satılıyor olabilir |
| Planların fiyatları | `site_settings.prices` | `prices.cpp`, satır tutulurken yazılır. `imported`, env dosyasının okunduğunu söyler |
| Görülen webhook olayları, tekrar oynatmalar | `billing_events`, `billing_replays` | idempotency |
| Tahsilatlar ve haftalık takvim | `overage_charges`, `overage_weeks`, `overage_notices` | durumlar: waiting, charged, failed, unsure, uncollectible |
| Bir ayın, sonradan düşürülen bir limit altında planın üstünde kullandığı | `overage_floors` | hesap ve ay başına bir satır, yalnızca büyür |
| Her hesap, ay ve sunucunun kullanımı ve bunun ne kadarının hangi ortamda fiyatı olduğu | `overage_use` | dolar değil sayı; o anki plan ve bölgelerle fiyatlanır. `joined` yalnızca `joined_for`, `seen_at` ile aynıyken geçerlidir: eski sürümdeki bir main yalnızca `seen_at` yazar |
| Ödemelerin ne zaman, hangi ortamda çalıştığı ve her sunucunun her şeyi ne zamana kadar söylediği | `billing_spans`, `billing_servers` | `counted::follow` ve `measure_all` yazar. `counts_from`, bir sunucudaki kullanımın ne zamandan beri sayıldığıdır, ilk tam turundan önce boştur; ScyllaDB'li ağlar onu okumaz |
| Bakiye | `balance_topups`, `balance_entries` | kayıt türleri `topup`, `use`, `refund`, `gift`; benzersiz `source`. Hediye top-up'lardan sonra harcanır, gelir değildir ve tutulan paraya girmez |
| Paddle'da görülen para | `billing_transactions`, `billing_adjustments` | gelir sayfası, iadeler |
| Gift'ler, plan geçmişi, harcama örnekleri | `plan_gifts`, `plan_history`, `spend_samples` | örnekler saatlik, 40 gün saklanır |
| Admin ayarları | `site_settings` (`payments_enabled`, `paddle_environment`, `prices`, `trials`, notlar) | `site::settings()` ile okunur |
| Süreç belleği | `settings` (süreler, iki `Account`), Paddle fiyat önbelleği (`offers`), `may_call`'un çağrı sayacı, iki atomic, `paddle.cpp` içindeki `Endpoint` globalleri | yeniden başlatınca kaybolur, yeniden kurulur |
| Dosyalar | yok | env dosyasını başlangıçta `core::Config` okur |

Planların kendisi `plans` tablosundadır, bkz. [auth](../auth/ARCHITECTURE.tr.md). Tabloları `backend/migrations/078_billing.sql`, `083_overage_limits.sql`, `120_balance.sql`, `172_billing_floors.sql`, `179_billing_starts.sql`, `183_use_by_membership.sql` ve `213_plan_prices.sql` (ve aradaki başkaları) oluşturdu. (unclear: billing tablolarına dokunan migration'ların tam listesi)

## Thread'ler ve kilitler

- HTTP rota işleyicileri worker thread'lerde `RouteMode::Blocking` olarak çalışır. Veritabanını ya da Paddle'ı bekleyebilirler (çağrı başına en çok 20 sn, `kTimeoutSeconds`).
- Bir `std::jthread`, `billing::run` çalıştırır. Her 5 sn'de (`kRunEvery`) ya da durdurma isteğinde uyanır. İçindeki ikinci bir thread (`keep_offers`), biri istediğinde Paddle'ın fiyatlarını okur.
- Önemli veritabanı kilidi, kullanıcı satırındaki `SELECT ... FOR NO KEY UPDATE`'tir (hesabı gösteren satırlar yine yazılabilir, böylece iki webhook birbirini hiç beklemez). Para fonksiyonları önce kullanıcı satırını kilitler (`add_charge`, `pay_from_balance`, `give_plan`, `settle_account`, `refresh_rules`, limit rotaları) ve ondan sonra okur. İç içe `Transaction`'lar savepoint olur. Deadlock olmasın diye bu sırayı koruyun.
- `offers_mutex`, Paddle fiyat önbelleğini korur. Bir Paddle çağrısı sırasında hiç tutulmaz. İstekler yalnızca hiç bilinmeyen fiyatları bekler, en fazla ikisi, en çok 2 sn.
- Planların kritik bir değişikliği sırada bekler (`db::line_up` "plans"), sonra ayarları, sonra her planı tutar. Bir plan veren, hesaptan önce planın satırını okumak için tutar (`plan_store::hold`). Paddle'a bunların hepsinden önce sorulur.
- `refused_webhooks` ve `refusals_checked_at` `std::atomic`'tir. Compare-and-swap sayesinde bekleyen bildirimleri Paddle'a sadece bir thread sorar.
- `paid_topups`, `left_subscription`, `second_subscription` ve `strange_price` `thread_local`'dır: bir transaction içinde dolar, commit'ten sonra okunur.
- Bir tahsilatın tek göndereni vardır: `send_charge` satırı, onu yalnızca `waiting` ya da `failed` iken bulan bir UPDATE ile sahiplenir; böylece döngü, bir iptal ve **Try again** aynı tahsilatı asla iki kez göndermez.
- `paddle.cpp` içindeki `Endpoint` globalleri ve `billing.cpp` içindeki `settings` kilitsizdir. Başlangıçta `configure` tarafından bir kez yazılırlar.

## Nasıl bozulur ve nasıl toparlanır

- **Webhook işleyicisi hata fırlatırsa**: transaction geri alınır, "olay görüldü" satırı da dahil. Yanıt 2xx olmaz, Paddle olayı yeniden gönderir. Hiçbir şey yarım kalmaz.
- **Webhook iki kez ya da sırasız gelirse**: `billing_events` (bir kez), `updated_at` ile korunan upsert'ler, `balance_entries` içinde benzersiz `source`. Ödemesinden önce gelen bir iade, ödeme geldiğinde düşülür; aynı anda gelen ikisi tek sırada bekler (`line_up_transaction`). Geç gelen bir olay planı yalnızca duyulduğu andan değil, olduğu andan itibaren değiştirir: `plan_history` içinde ikisi için de bir satır vardır.
- **Kopyadan gelen bir main hâlâ olay listesini beklerken gelen webhook**: 503. Yeniden gelir, liste önce hesabı geri getirir. Bkz. [office](../office/ARCHITECTURE.tr.md).
- **Aynı anda iki checkout açık**: iki abonelik de saklanır, iyi olan plan sayılır, admine söylenir, Plans sayfası ikisini de gösterir. İptal çalışan hepsini bitirir, geri almak birini tutar.
- **Sunucu ödemeler değişirken durursa**: değişim kısa tek bir transaction'dır, ilk ölçüm turu baştan yapılır.
- **Ödemeler başlarken ScyllaDB yoksa**: o cevap verene kadar hiçbir şey tahsil edilmez ve durdurulmaz, o zamana kadarki kullanım ücretsizdir. 20 dakika sonra adminler bunu duyar.
- **Bir değişim boyunca uzakta kalan sunucu**: payını söyleyene kadar limitlerin dışındadır, arada kullandığı ne kadar geç gelirse gelsin ücretsizdir. Yaşayan ve 20 dakika geciken birini adminler duyar.
- **Ödemeler dururken ScyllaDB yoksa**: ölçülmüş olan borç kalır, diğer sunuculardaki o zamandan beri olan kullanım tahsil edilmez ve adminler ne zamandan beri olduğunu duyar.
- **Kayıp webhook'lar**: `check_overdue`, dönemi bitmiş abonelikleri Paddle'a sorar. `replay_failed`, başarısız bildirimleri yeniden oynatmasını ister (bildirim başına en çok 5, sonra alarm).
- **Cevapsız tahsilat ya da sorarken ölen bir sunucu**: tahsilat `unsure` kalır. `settle_unsure` 10 dakika sonra aboneliğin işlemlerini listeler ve `charged` ya da `failed` yapar.
- **Başarısız tahsilat**: `attempts` saat beklenip yeniden denenir, en çok `kMaxChargeAttempts` (6) kez. Sonra admin'e alarm gider. `kPausesAfter` (2) retten sonra plan üstü kullanım, ödenene kadar durur. Paddle'ın yanıtını bekleyen bir tahsilat henüz ödenmemiştir.
- **Banka üzerinden geri alınan ödeme**: plan üstü kullanımı hemen durdurur, banka geri verene kadar. Onu hiçbir kart ödemez.
- **Bitirilemeyen ikinci deneme**: reddedilen bir kart aboneliği hemen kaybeder; başka her yanıtta admin uyarı alır ve `end_second_trials` her saat yeniden dener.
- **Hesapların denemesi sürerken bir planın denemesi kapatılır**: onlarınki son gününe kadar sürer, yalnızca sonradan başlayan (`subscription.created`) ikinci bir deneme gibi bitirilir.
- **Fiyatlar için Paddle'a ulaşılamıyor ya da Paddle takıldı**: eski teklifler kalır; bir başlangıçtan sonra fiyatlarla birlikte tutulanlar, onlar da yoksa site kendi fiyatlarını gösterir. `keep_offers` bir dakika sonra yeniden dener. Hiçbir istek onu beklemez.
- **`run` içindeki istisnalar**: her parçanın kendi try/catch'i var, loglanır, döngü devam eder. `counted::follow`, `measure_all` ve `refresh_everyone` sonraki turda yeniden denenir.
- **`cancel_plan` kısmi hata**: önceki Paddle iptalleri iptal kalır. Fonksiyon `PaddleFailed` döner ve başka bir şey değişmez.
- **env dosyasındaki fiyat listesinde bozuk bir satır**: log'da bir satırla atlanır, sunucu başlar. Liste her ortam için yalnızca bir kez okunur (`prices::take_over`), admin bir fiyat kaydettikten sonra hiç okunmaz.
- **Son fiyat gider ya da son plan durdurulur**: hiçbir şey satın alınamaz, diğer her şey sürer: yenilemeler, iptaller, kart sayfası, tahsilatlar (`prices::runs` ve `prices::sells`).
- **Hiçbir planda olmayan bir fiyatla çalışan abonelik**, örneğin Paddle'da elle yapılan bir değişiklikten sonra: bilinen bir abonelik planını korur ve bitişi duyulur, yenisi kimseye plan vermez. Admin ikisi için de uyarı alır.
- **Admin baktığından beri biri planları ya da fiyatları değiştirdi**: 409 `plans_changed`, hiçbir şey yapılmaz ve sunucu ikisini de yeniden okur.

## Güvenlik sınırları

- **Güvenilen**: env dosyası, admin (admin rotaları başkasına 404 verir), veritabanı.
- **Güvenilmeyen**: her webhook gövdesi. `signed_by_paddle`, `ts:rawbody` üzerinde HMAC-SHA256 kontrol eder, sabit zamanlı karşılaştırma ve iki yönde 300 sn zaman penceresi ile. Diğer ortamın olayları `{ignored}` yanıtı alır. Üst üste 5 reddten sonra billing Paddle'a sorar ve admin'e alarm verebilir.
- **Güvenilmeyen**: tarayıcıdan gelen girdi. Her rota oturum açmayı, ödemelerin açık olmasını, JSON'u, aralıkları (`kMinTopup`, `kMaxTopup`, `kMaxLimitCents`, stop tabanları), şartların kabulünü ve oyunun sahibini kontrol eder.
- **Güvenilmeyen**: tarayıcının Paddle'a verdiği. Bir checkout'un custom data'sını ve fiyatını tarayıcı yazar; bu yüzden yeni bir abonelik yalnızca `checkout`'un sabit zamanda karşılaştırılan proof'u ile ve yalnızca satılan bir fiyatla yerleştirilir.
- **Güvenilmeyen**: bir ödeme bağlantısını açan herkes. Sayfa, ödemenin hangi hesap için olduğunu bu sunucunun oluşturduğu müşteriden bilir ve e-postanın yalnızca ilk harfiyle söyler; id'lere Paddle'a sorulmadan önce bakılır, bir adres için dakikada 10, bütün yabancılar için 30, sonra her hat için bir tane. Aboneliği olan bir hesabın kendi hakkı vardır, böylece kimse onu ödemesinden alıkoyamaz.
- **Hız sınırları**, hesap başına saatte: 10 top-up (`kTopupsPerHour`), 20 checkout ve 20 müşteri sayfası (`kCallsPerHour`), reddedilen tahsilatlar için 3 yeniden deneme (`kRetriesPerHour`). Paddle'a sorulmadan önce sayarlar.
- Paddle JSON alanları `text` ve `amount_of` ile okunur, bunlar tuhaf biçimlerde hata fırlatmaz. Bir adminin yazdığı kod, ancak harf, rakam ve alt çizgiden oluşuyorsa (`prices::valid_code`) bir adresin parçası olur.
- Paddle API anahtarı ve webhook gizli anahtarı asla loglanmaz. Bir plan yapmak, fiyatlamak, satmak ve silmek ve ödemeleri değiştirmek admin tarafının kritik işleridir: parola, uygulama ve mail, sonrasında da her admin bunu duyar. İkinci adım yokken de ödemeler ya da fiyatlar değişince bir mail gider.
- Kart verisi Ansekai'ye hiç ulaşmaz.

## Performans sınırları

- Paddle çağrıları bloklayıcıdır, 20 sn'ye kadar sürer. Bir ağ ya da tick thread'inden asla çağırmayın.
- Paddle fiyat önbelleği `kOffersFor` (10 dk) kadar tutulur. Yavaş bir Paddle yalnızca onu okuyan thread'i yavaşlatır.
- Ödemelerin değişimi, hesap sayısı ne olursa olsun hızlıdır. Billing thread'i oyunu olan her hesabı dakikada bir, yüzer yüzer ölçer ve yalnızca bir şey yapmış olanları yazar.
- Aynı anda `kPlaces` (3) istek Paddle'ı bekler, sonraki 503 `paddle_busy` alır. Paddle cevap vermezse turun tahsilatları ve `check_overdue` durur.
- `check_overdue` ve `end_second_trials` her turda en çok 100 abonelik işler. `replay_failed` her turda 200 bildirim okur.
- Turlar: kullanım turu her `billing_usage_seconds` (600), kontrol turu her `billing_check_seconds` (3600), aşım her `billing_week_seconds` (604800).
- (unclear: yük sayıları; bu modülde ölçülmüş bir sayı yok.)

## Nasıl test edilir

- `backend/tests/billing_test.cpp`: `money.cpp`'nin birim testleri: `owed_months`, `plans_of_months`, `ranges`, `balances`, `outcomes`, hepsi `main`'den çağrılır; ve küçük bir ağın satırlarıyla `steps.cpp`'nin testleri: yazma başka bir main'e geçer ve geri döner (`moves`), önceki sürümün satırlarından başlayarak (`moves_from_the_release_before`), başka bir katılma anıyla (`moves_with_another_moment`), ayın ortasında yeni bir ad (`names`), eski bir kopyadan dönen bir sunucu (`old_copies`), önceki sürüme dönüş (`rollbacks`), ilk tur (`first_days`). Bkz. [tests ARCHITECTURE](../../tests/ARCHITECTURE.tr.md).
- `backend/tests/prices_test.cpp`: `prices.cpp`'nin birim testleri: defter, kodlar, bir kodun kimin olduğu, bir aboneliğin ne zaman başlayabileceği, env dosyasındaki liste.
- `backend/tests/e2e/plans.py`: Planlar sayfası, kodlar, bir plan dururken checkout'lar, içe alma ve kapı açıkken sözler: `test_plan_page`, `test_plan_prices`, `test_plan_checkouts`, `test_plan_import`, `test_plan_gate`.
- `backend/tests/e2e/billing.py`: sahte bir Paddle (`paddle_api_url`) ve imzalı webhook'larla uçtan uca: `test_billing`, `test_plan_ends`, `test_balance`, `test_solo_balance`, `test_gifted_balance`, `test_balance_after_subscription`, `test_revenue`, `test_payment_attacks`, `test_billing_fixes`, `test_overage_escapes`, `test_trials`, `test_payment_orders`, `test_payments_switched`, `test_paddle_hangs`, `test_payments_of_many`, `test_payments_on_servers`, `test_use_of_members`, `test_use_of_two_rows`, `test_use_counted_twice`, `test_prices`.
- `backend/tests/e2e/shares.py`: ScyllaDB olmadan sunucular üzerinden fatura.
- `backend/tests/e2e/website.py` ve `alerts.py` de billing rotalarına dokunur.

## Nasıl eklenir ya da değiştirilir

- **Yeni para kuralı**: `money.hpp` ve `money.cpp` içine saf fonksiyon, `billing_test.cpp` içine test, sonra `billing.cpp` içinde kullan.
- **Yeni Paddle çağrısı**: `paddle.cpp`'de değişiklik gerekmez. `paddle::call` kullanın, hata olunca `paddle::problem(answer)` gösterin. Yoldaki kullanıcı metnini percent-encode edin.
- **Yeni webhook olay türü**: `billing.cpp` içine bir `take_xxx` yazın, `webhook` içinde aynı transaction'da çağırın, idempotent yapın, türü `replay_failed` içindeki listeye ekleyin.
- **Yeni rota**: işleyiciyi anonim namespace'e yazın (`auth::request_user`, `enabled()`, `auth::is_json` kontrolleri), `add_routes` içinde `RouteMode::Blocking` ile kaydedin. Para değişikliğinde: bir `Transaction` içinde kullanıcı satırını kilitleyin, commit edin, sonra `refresh_rules`.
- **Yeni admin ayarı**: YENİ bir migration (eskisini asla düzenlemeyin), `open_plan_requests` gibi bir işleyici, `switch_payments` içinde bir anahtar dalı, `admin_payments` içinde gösterim.
- **Limit değiştirme**: `billing.cpp` başındaki sabitler ve `billing.hpp` içindeki `kMaxGiftMonths`. Süreler `configure` içinde okunan config değerleridir.
- **Yeni ücretli plan**: onu admin yapar, burada hiçbirinin adı geçmez. `settle_account` `rank`'i (fiyat, sonra id), `rules_for` planın limitlerini izler. Silinen bir planın satırı kalır, bu yüzden bitmiş aylar yine onunla faturalanır.
- **Bir planın yeni bir kritik değişikliği**: `plan_routes.cpp` içinde sözleriyle bir `Change` veren bir okuyucu, `add_plan_routes` içinde bir satır ve `site/critical.cpp` tablosunda bir satır.
- **Her özellik** ayrıca `CHANGELOG.md` içinde Unreleased altına bir satır ekler.
