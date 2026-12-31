# backend-billing — bölüm 1: herkese açık başlık dosyaları (billing.hpp, money.hpp, paddle.hpp)

## Bu bölüm nedir

Bunlar faturalama (billing) modülünün üç başlık dosyasıdır (header). Bir başlık dosyası yalnızca bildirim yapar: isimler, parametreler, dönüş tipleri ve yorumlar. Gerçek kod `backend/src/billing/billing.cpp`, `money.cpp` ve `paddle.cpp` içindedir (rehberin diğer bölümleri). Bu bölüm, bildirilen her şeyin ne işe yaradığını ve kimin kullandığını anlatır. Gerekli yerlerde `.cpp` dosyasının ne yaptığını da söyler. Bu bilgiler `.cpp` dosyalarından okunmuştur.

Önce birkaç kelime. **Ansekai** oyun backend'inin tamamıdır. **Main**, hesapları ve hesap veritabanını elinde tutan tek sunucudur. **Node**, filonun (fleet) diğer sunucularından biridir ve hesap tutmaz. **Paddle**, ücretli planları satan şirkettir. Kartları, faturaları ve vergileri o tutar, Ansekai ise yalnızca onun HTTP API'siyle konuşur. **Plan**, bir hesabın satın aldığı şeydir: free, solo, studio, unlimited ve benzeri. **Abonelik** (subscription), her ay veya her yıl yenilenen bir Paddle planıdır. **Hediye** (gift), yöneticinin (admin) ödeme almadan birkaç aylığına verdiği ücretli plandır. **Aşım** (overage, "krediyi aşan kullanım"), bir oyunun planının kapsadığından fazla harcadığı paradır. Her hafta tahsil edilir. Para her zaman **sent** olarak sayılır (tam sayı, `int64_t`).

Modülün üç katmanı vardır. `paddle.hpp`, Paddle için ince bir HTTP istemcisi ve webhook imza kontrolüdür. `money.hpp` veritabanı ve ağ içermeyen saf aritmetiktir, böylece her kural birim testle sınanabilir (bkz. `backend/tests/billing_test.cpp`). `billing.hpp` ise sunucunun geri kalanının gördüğü kısımdır: yapılandırma, route'lar, arka plan thread'i ve yöneticinin plan verme ve plan iptal etme işlemleri.

## Baştan sona nasıl çalışır

```
main.cpp
  billing::configure(config)      -> paddle::configure(config), reads accounts, fixes old rows
  billing::add_routes(router)     -> /api/billing/..., /api/admin/payments..., webhook
  jthread: billing::run(stop)     -> every 5 s: gifts end, weekly charges (main only)

Browser -> /api/billing/checkout -> billing.cpp -> paddle::call("POST", "/transactions"...) -> Paddle
Paddle  -> POST /api/billing/paddle (webhook) -> paddle::signed_by_paddle(...) -> plan moves
Admin   -> site/users.cpp -> billing::give_plan / billing::cancel_plan
Games   -> games/routes.cpp -> billing::subscribed / billing::refresh_limits
Weekly charge: money::owed_for_month, plan_of_month, month_range, pay_oldest_first, charge_outcome
```

1. Başlangıçta `main.cpp` önce `billing::configure(config)`, sonra `billing::add_routes(server.router())` çağırır. Ayrı bir `std::jthread`, sunucu duruncaya kadar `billing::run(stop)` çalıştırır.
2. Kullanıcı, `billing.cpp` içindeki bir route ile plan satın alır. Bu route Paddle'ı `paddle::call` ile çağırır. Paddle daha sonra `POST /api/billing/paddle` adresine bir webhook gönderir. Webhook route'u imzayı `paddle::signed_by_paddle` ile kontrol eder, ardından hesabı plana geçirir.
3. Arka plan thread'i, süresi dolan hediyeleri bitirir. Main üzerinde ve ödemeler açıksa aşımı tahsil eder ve abonelikleri kontrol eder.
4. Yönetici, kullanıcılar sayfasından plan verebilir ya da ücretli bir planı bitirebilir. `site/users.cpp` içindeki route'lar `give_plan` ve `cancel_plan` çağırır. Plan talebini onaylayan route (`site/plan_requests.cpp` içinde) yalnızca `give_plan` çağırır.

## Dosyalar

### `backend/include/ansekai/billing/billing.hpp` — faturalamanın herkese açık yüzü

Bu başlık dosyası `core/config.hpp` (`core::Config` için), `db/database.hpp` (`db::Database` için) ve `http/router.hpp` (`http::Router` için) ile birlikte `<stop_token>` ve `<string>` dosyalarını içerir. Her şey `namespace ansekai::billing` içindedir. Büyük yorum şunu söyler: planlar Paddle üzerinden ödenir. Faturalama; ödeme sayfalarını (checkout), iptalleri, hesapları planlar arasında taşıyan webhook'u ve geliştiricinin aşım limitlerine kadar her hafta tahsil edilen aşımı kapsar. Çalışan bir abonelik planını ve aralığını (interval) korur. Başka bir abonelik ancak o bittikten sonra satın alınabilir.

#### `void configure(const core::Config &config)`

Paddle ayarlarını config'ten okur ve hatırlar. Route'lar eklenmeden önce `main.cpp` içinden bir kez çağrılır. `.cpp` içinde yaptıkları:
- Önce `paddle::configure(config)` çağırır.
- `sandbox` için bir, `production` için bir dahili `Account` oluşturur. İstemci token'ını (client token), webhook sırrını (webhook secret) ve kullanım ürününü (usage product) kopyalar. Webhook sırrının çevresindeki boşlukları kırpar. Sır içinde hâlâ boşluk, `#` ya da tırnak varsa stderr'e bir uyarı yazar, çünkü bu neredeyse her zaman env dosyasındaki bir hatadır. Env dosyasındaki fiyat listesi (`plan:interval:price_id,...`) bir kez veritabanına gider, bkz. [`prices.cpp`](part-3.md#backendsrcbillingpricescpp--planların-ne-karşılığında-satıldığı).
- Zamanlamaları config'ten kopyalar: `billing_usage_seconds`, `billing_check_seconds`, `billing_week_seconds`.
- Veritabanındaki yan etkisi: iki `UPDATE`, `billing_customers` ve `billing_subscriptions` içindeki eski satırların boş ortamını (environment) env dosyasındaki ortamla doldurur. Bu satırlar ortamların var olmadığı döneme aittir.
`db::thread_connection()` kullanır, bu yüzden veritabanı ayakta olmalıdır. Hiçbir şey döndürmez. Veritabanı çağrısı exception fırlatırsa exception `main`'e kadar yükselir.

#### `bool enabled()`

Ödemelerin açık olup olmadığını söyler. Yalnızca kullanımdaki ortamın anahtarları ve şu an ya da daha önce satılmış herhangi bir fiyatı varsa (`prices::runs`) ve site ayarlarındaki yönetici anahtarı `payments_enabled` true ise true olur. Bir şeyin satın alınıp alınamayacağı başka bir sorudur (`prices::sells`): aboneliği olan biri, artık hiçbir şey satılmıyorken de duyulur ve iptal edebilir. `billing.cpp` içindeki her route, `subscribed`, `cancel_plan` ve `run` tarafından çağrılır.

#### `void sale_changed()`

Satılan bir plan ya da fiyatı değişti. Paddle'ın fiyatlar için söylediği yeniden okunur. Çağıran: `plan_routes.cpp`.

#### `bool subscribed(db::Database &database, const std::string &user_id)`

Bu hesap, çalışan bir abonelik üzerinden mi ödüyor? Evetse planı yalnızca Paddle üzerinden değişir. `enabled() && running_subscription(...).has_value()` döndürür. Yani ödemeler kapalıyken false olur. Çağıran: `games/routes.cpp`, kullanıcının kendi planını daha ucuz bir plana değiştirdiği route. `subscribed` true ise o route 409 `subscription_active` cevabı verir, çünkü plan Paddle üzerinden değişmelidir.

#### `void refresh_limits(db::Database &database, const std::string &user_id)`

Bir hesabın planı değiştikten sonra, planının üstünde ne harcayabileceğini yeniden yazar. Kuralları `rules_for(...)` ile hesaplar ve `users.spend_rules` (jsonb) içine kaydeder. Yalnızca değiştiyse yazar ve yazdığında `users.account_revision` değerini bir artırır. Revizyon artışı, diğer kısımların hesabın değiştiğini fark etme yoludur. Yorum, **çağıranın oyunlarının home'larına haber vereceğini** söyler: bu fonksiyon haberi oyun sunucularına itmez (push etmez). "Home", bir oyunu barındıran node'dur. Çağıranlar: `games/routes.cpp` içindeki plan değiştirme route'u (`change_plan` sonrasında, ardından `homes::push_user`; o route home'lara bu şekilde haber verir), `give_plan`, `cancel_plan` ve `billing.cpp` içindeki bir çağrı daha.

#### `constexpr int kMaxGiftMonths = 120`

En uzun hediye: on yıl. `give_plan` daha fazlasını reddeder. `site/users.cpp` ve `site/plan_requests.cpp` içindeki yönetici route'ları da bunu kontrol eder. `users.cpp` içinde 1..120 dışındaki bir ay sayısı 0'a çevrilir, bu da `Gift::Invalid` sonucunu verir.

#### `constexpr int64_t kMinGiftCents = 100`, `kMaxGiftCents = 100000`

Bir bakiye hediyesinin sınırları, bir dolardan bin dolara. `give_balance` başkasını reddeder, `jams/gifts.cpp` de aynı sınırlara bakar.

#### `enum class Gift`

`give_plan` ve `give_balance` sonucu:
- `Done`: hediye yazıldı ya da kaynağıyla zaten oradaydı.
- `Invalid`: geçersiz plan ya da geçersiz ay sayısı. Bakiyede geçersiz tutar, kaynağın olmaması ya da kapalı ödemeler.
- `UnknownUser`: böyle bir hesap yok.
- `NotAbove`: hesapta bu plan ya da daha iyisi zaten var, ya da hesap sınırsız planda. Route'lar 409 `not_above` cevabı verir.

#### `Gift give_plan(db::Database &database, const std::string &user_id, const std::string &plan, int months, const std::string &given_by, const std::string &source = "")`

Yönetici, bir hesaba ödeme almadan birkaç aylığına ücretli plan verir. Kendiliğinden biter. Parametreler: kullanıcı kimliği (uuid metni), plan kimliği, ay sayısı (1..120) ve hediyeyi veren yöneticinin kimliği (boş olabilir, o zaman NULL olarak saklanır). `.cpp` içindeki adımlar:
1. Plan `auth::choosable_plan` değilse, ücretsizse (`auth::paid_plan`) veya ay sayısı aralık dışındaysa `Invalid` ile reddedilir. Satılmayan bir plan da verilebilir.
2. Bir `Transaction` açılır. Plan tutulur (`plan_store::hold`, az önce silindiyse `Invalid`), sonra kullanıcı satırı `SELECT ... FOR NO KEY UPDATE` ile kilitlenir. Satır yoksa `UnknownUser` döner.
3. Planın rank'i hesabın mevcut rank'inin üstünde değilse ya da hesap sınırsız plandaysa (karşılaştırılacak bir fiyatı yoktur) ve aynı plandan hâlâ süren bir hediye yoksa `NotAbove` döner. Süren aynı plan hediyesine izin verilir, çünkü yalnızca uzar.
4. `plan_gifts` içine bir satır eklenir. O planın süren hediyesi bittiğinde (ya da şimdi) başlar ve `months` kadar sürer. Yani süren planın hediyesi onun ardından devam eder. Başka bir plan yan yana çalışır ve daha iyisi geçerli olur.
5. `settle_account`, hesabın hangi plana sahip olması gerektiğini yeniden hesaplar. Değiştiyse değişiklik hatırlanır. Commit yapılır.
6. Commit'ten sonra: `refresh_limits` yeni kuralları yazar, sonra `announce(...)` değişikliği diğerlerine duyurur. Bu sırayla home'lar planı ve kurallarını birlikte duyar.
Örnek: free plandaki bir hesaba 3 aylığına "studio" verilir. `plan_gifts(plan=studio, ends_at=now+3 months)` satırı oluşur ve hesabın planı studio olur. Çağıranlar: `site/users.cpp` (yönetici kullanıcıları), `site/plan_requests.cpp` (plan talebini onaylama) ve `jams/gifts.cpp` (game jam hediyeleri).

`source` verilirse (`plan_gifts.source`, benzersiz) hediye kaç kez istenirse istensin bir kez verilir. İkinci çağrı onu bulur, planın üstte olup olmadığına bakmaz, loop'lara ve home'lara bir kez daha haber verir ve `Done` döndürür: sunucu ilkinin hemen ardından durmuş olabilir. Kaynakla verilende `plan_changed` maili gitmez, sahibine çağıran kendi mailiyle haber verir.
Uyarı: transaction kapsamı içindeki erken dönüşler kapsamı sadece terk eder, yani transaction commit edilmeden bırakılır (yıkıcıda (destructor) geri alma (rollback) olduğu varsayılır, bkz. `db`).

#### `Gift give_balance(db::Database &database, const std::string &user_id, int64_t cents, const std::string &source)`

Yönetici bir hesaba ödeme almadan bakiye verir, her kaynak için bir kez. Çalışan ortama, top-up'ı olmayan `gift` türünde bir `balance_entries` satırı yazar, ardından top-up'tan sonra olduğu gibi `refresh_rules` çalışır. Yalnızca ödemeler açıkken. Bunu kimse ödemedi: `admin_revenue` onu `giftCents` dışında hiçbir yere katmaz, iadenin gidebileceği bir Paddle transaction'ı da yoktur. Çağıran: `jams/gifts.cpp`, sahibine maili de o gönderir.

#### `enum class Cancel`

`cancel_plan` sonucu: `Done`; `UnknownUser`; `NothingToCancel` (hesap zaten free planda ve çalışan aboneliği yok); `PaddleFailed` (Paddle aboneliği iptal etmedi, hiçbir şey değişmedi). Route'lar 409 `nothing_to_cancel` ya da 502 `paddle_failed` cevabı verir.

#### `Cancel cancel_plan(db::Database &database, const std::string &user_id)`

Yönetici, bir hesabın ücretli planını hemen bitirir. Hediyeleri biter, abonelik anında iptal edilir, hesap free plana geçer ve oyun limitinin üstündeki oyunlar kilitlenir (kilitleme `settle_account` tarafından yapılır; başlık böyle der, ayrıntılar başka bir bölümde). `.cpp` içindeki adımlar:
1. Bilinmeyen kullanıcı `UnknownUser` verir. Free plan ve çalışan abonelik yoksa `NothingToCancel` verir.
2. Ödemeler açıksa: kullanımdaki ortamın, durumu active, trialing ya da past_due olan abonelikleri için önce planın üstünde borçlu olunan tutar tahsil edilmeye çalışılır (`add_charge`, ardından `send_charge`). Sonra her biri için Paddle `POST /subscriptions/{id}/cancel` çağrılır ve `effective_from: immediately` verilir. Herhangi bir cevap 200 değilse hemen `PaddleFailed` döner. Aksi hâlde cevap saklanır ve satır `canceled` olarak işaretlenir; böylece geç gelen eski bir olay onu yeniden başlatamaz.
3. Bir transaction içinde: süren her hediye biter (`ends_at = now()`, `ended = true`), `settle_account` çalışır. Planı hiçbir şey tutmuyorsa, hesabın hiç aboneliği ya da hediyesi olmamış ama ücretli bir planı varsa (hediyelerden önceki bir plan), plan elle `solo` yapılır.
4. Commit'ten sonra: `refresh_limits`, sonra `announce`. `Done` döner.
Uç durum: birden çok abonelikten ilki iptal edildikten sonra Paddle başarısız olursa, o ilk abonelik iptal kalır. Kod bunu geri almaz. Çağıran: `site/users.cpp`.

#### `void add_routes(http::Router &router)`

HTTP route'larını kaydeder, hepsi `RouteMode::Blocking` (veritabanında ya da Paddle'da bloklanabilirler). `.cpp` içindeki liste:

| Metot | Yol | Handler |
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

`main.cpp` içinden bir kez çağrılır. Her handler'ın ne yaptığı bu rehberin sonraki bölümlerindedir.

#### `void run(std::stop_token stop)`

Arka plan döngüsü. Başlık şunu söyler: ödemesi yapılmış süresi geçen planlar düşürülür ve bir planın üstündeki kullanım her hafta tahsil edilir. Bunu yalnızca main yapar. Kendi thread'i vardır, çünkü bir Paddle çağrısı saniyeler sürebilir ve sunucu tick'i bekleyemez. `main.cpp` içinde `std::jthread` olarak başlatılır. Her `kRunEvery` (5 saniye) sonunda ya da stop token tetiklendiğinde uyanır. Her turda:
1. Bu sunucunun rolü `main` ise: `counted::follow`, ödemelerin açıldığını, kapandığını ya da taşındığını not eder, env dosyası ve yeniden başlatmayla geldiyse de; `counted::measure_all` her hesabı dakikada bir ölçer. Bu, limitlerin karşılaştırdığını değiştirirse, başlangıçta ve yeni bir ayda `refresh_everyone` her hesabın aşım kurallarını yeniden yazar. Hata olursa loglar ve sonraki turda yeniden dener.
2. Rol main ise `end_gifts` çağrılır. Hata olursa loglar.
3. Ödemeler kapalıysa ya da rol main değilse gerisi atlanır. Node hesap tutmaz, hepsini main faturalar.
4. Aksi hâlde iki zamanlayıcıyla (kullanım her `billing_usage_seconds`, kontrol her `billing_check_seconds`) `run_once(...)` çalışır. Exception'lar yakalanır ve "billing failed" olarak loglanır.
Durdurma isteği dışında hiçbir şey döngüden kaçamaz.

### `backend/include/ansekai/billing/money.hpp` — faturalamanın hesapları, veritabanı yok

Namespace `ansekai::billing::money`. Yalnızca saf fonksiyonlar vardır, böylece her kuralın `backend/tests/billing_test.cpp` içinde kendi birim testi olur. `<cstdint>`, `<map>`, `<string>`, `<utility>`, `<vector>` dosyalarını içerir. Uygulamalar `money.cpp` içindedir.

#### `int64_t owed_for_month(int64_t used_cents, int64_t included_cents, int64_t limit_cents, int64_t charged_cents)`

Bir aylık kullanımın planının üstünde ne borçlandığı: kredinin üstündeki kullanım, en çok limit kadar, ondan zaten tahsil edilen düşülmüş hâliyle. Kodda: `max( min( max(used - included, 0), limit ) - charged, 0 )`. Asla negatif olmaz. Örnek: kullanılan 1500, dahil olan 1000, limit 300, tahsil edilen 100 ise aşım = 500, limite kısılır 300, eksi 100 = 200 borç. Dahil olan krediden az kullanım 0 verir.

#### `std::string plan_of_month(const std::vector<std::string> &plans, const std::string &now)`

Bir ay için hangi planın kredisinin geçerli olduğunu belirler. Hesabın o ay içinde sahip olduğu planlar arasından en çok `included_cents` değerine sahip olanı seçer (`auth::find_plan` ile aranır); kredisi aynı olan ikisinden daha çok çalıştırması olanı, sonra daha pahalı olanı. Yani daha pahalı bir planla başlayan ay, sonradan alınan daha ucuz bir plana göre ücretlendirilmez. Aralarında sınırsız plan (`auth::kUnlimited`) varsa hemen o döner, çünkü hiçbir şey borçlanmaz. Bilinmeyen plan kimlikleri yok sayılır. Kullanılabilir bir şey bulunmazsa `now` (bugünün planı) döner.

#### `std::pair<std::string, std::string> month_range(const std::string &month)`

`"YYYY-MM"` alır ve o ayın ile bir sonraki ayın ilk anını, PostgreSQL'in okuduğu `2026-12-01T00:00:00Z` gibi UTC zaman damgaları olarak döndürür. Aralık, ertesi yılın Ocak ayına sarar. Sabit konumlarda `std::stoi` kullanır, bu yüzden bozuk biçimli bir metin exception fırlatabilir (`std::invalid_argument` ya da `std::out_of_range`) veya anlamsız sonuç verebilir. Çağıranlar düzgün biçimli bir ay vermelidir. (belirsiz: her çağıranın bunu doğrulayıp doğrulamadığı; bu bölüm yalnızca fonksiyonu gösterir.)

#### `std::map<std::string, int64_t> pay_oldest_first(const std::map<std::string, int64_t> &owed, int64_t balance)`

Bir bakiye (önceden ödenmiş para) en eski ayları önce öder. `owed`, `"YYYY-MM"` değerini borçlu olunan sente eşler. `YYYY-MM` zaman gibi sıralandığı için map'in sırası en eskiden başlar. Her ay için `min(owed, left)` alınır ve bakiyeden düşülür. Hiçbir şey alamayan aylar sonuçtan çıkarılır. Negatif bakiye 0 sayılır. Örnek: borç {2026-10: 300, 2026-11: 500}, bakiye 400 ise sonuç {2026-10: 300, 2026-11: 100}.

#### `enum class Outcome`

Paddle'dan istenen bir tahsilatın akıbeti: `Charged`, `Refused` (Paddle cevap verdi ve hiçbir şey tahsil etmedi, bu yüzden yeniden istenebilir), `Unknown` (cevap yok ya da bir şey söylemeyen bir cevap; Paddle'da idempotency anahtarları yoktur, yani tahsil etmiş olabilir).

#### `Outcome charge_outcome(long status)`

Bir HTTP durumunu `Outcome` değerine çevirir. 200 ya da 201 `Charged` verir. 0 (Paddle'a ulaşılamadı), 408 veya 500 ve üstü `Unknown` verir. Geri kalan her şey `Refused` verir. Neden önemli: `Unknown` durumunda kod körü körüne yeniden tahsil etmemelidir, yoksa müşteri iki kez ödeyebilir.

### `backend/include/ansekai/billing/paddle.hpp` — Paddle HTTP istemcisi ve webhook kontrolü

Namespace `ansekai::billing::paddle`. `core/config.hpp`, `nlohmann/json.hpp`, `<cstdint>`, `<string>`, `<string_view>` dosyalarını içerir. `paddle.cpp` içinde libcurl ile uygulanmıştır.

#### `struct Answer`

Bir çağrının döndürdüğü şey. `long status` HTTP durumudur ve Paddle'a ulaşılamadığında 0'dır. `nlohmann::json body`, başarıda Paddle'ın `data` alanını, başarısızlıkta `error` alanını tutar. Cevap bir JSON nesnesi değilse body null kalır.

#### `void configure(const core::Config &config)`

Her iki ortamın temel URL'sini ve API anahtarını, ayrıca yedek (fallback) ortam adını hatırlar. `config.paddle_api_url` boşsa URL'ler `https://sandbox-api.paddle.com` ve `https://api.paddle.com` olur. Boş olmayan bir değer her ikisi için kullanılır (testler sahte bir Paddle verir). `billing::configure` tarafından çağrılır. Bunlar düz global değişkenlerdir, bu yüzden diğer thread'ler kullanmadan önce başlangıçta bir kez çağrılmalıdır.

#### `std::string environment()`

`sandbox` ya da `production` döndürür: yöneticinin site ayarlarında seçtiği ya da seçilmediyse env dosyasındaki değer. Metni bilerek kopyalar, çünkü ayarlar o çalışırken yeniden yüklenebilir.

#### `Answer call(std::string_view method, const std::string &path, const nlohmann::json &body = nullptr)`

Kullanımdaki ortamın Paddle API'sini çağırır. `method` "GET", "POST", "PATCH" ve benzeridir. `path` `/` ile başlar ve temel URL'ye eklenir. GET olmayan her şey için bir body gönderilir (body null ise boş metin). Sadece `call_in(environment(), ...)` çağrısıdır. Çağıran thread'i en fazla 20 saniye bloklar, bu yüzden asla bir ağ thread'inde çağrılmamalıdır. Route'ların `Blocking` olmasının ve `run`'ın kendi thread'ine sahip olmasının nedeni budur.

#### `Answer call_in(const std::string &environment, std::string_view method, const std::string &path, const nlohmann::json &body = nullptr)`

Aynısı, adını verdiğiniz bir ortamda. Yönetici, kullanımda olmayan bir ortamın fiyatlarına bakmak için kullanır. `.cpp` içinde: tam olarak `production` metni dışındaki her ortam sandbox demektir. `Authorization: Bearer <key>`, `Content-Type: application/json`, `Paddle-Version: 1` başlıklarını gönderir. Zaman aşımı `kTimeoutSeconds` = 20'dir ve thread güvenliği için `CURLOPT_NOSIGNAL` ayarlanır. libcurl başarısız olursa stderr'e loglar ve durum 0 döndürür. Aksi hâlde durumu doldurur, JSON'u fırlatmadan ayrıştırır ve 2xx olmayan her cevabı `problem()` ile loglar. API anahtarı asla loglanmaz.

#### `std::string problem(const Answer &answer)`

Başarısız bir cevap için, loglara ve insanlara yönelik kelimeler. Durum 0 ise "Paddle couldn't be reached" verir. Body'de metin türünde bir `detail` varsa onu, ayrıca `errors` içindeki her giriş için bir ` field: message.` ekleyerek döndürür. Aksi hâlde "Paddle answered <status>". Faturalama route'ları bu metni 502 `paddle_error` mesajlarına koyar.

#### `bool signed_by_paddle(std::string_view header, std::string_view body, const std::string &secret, int64_t now_seconds, std::string *why = nullptr)`

Bu webhook'u gerçekten Paddle mı gönderdi? `Paddle-Signature` başlığı `ts=1671552777;h1=eb4d...` gibi görünür. İmza, `ts + ":" + raw body` verisinin webhook sırrıyla anahtarlanmış HMAC-SHA256 (hex) değeridir. Adımlar:
1. `ts` ve her `h1` ayrıştırılır (sır rotasyonu ikinci bir `h1` ekler).
2. Boş sır, "no webhook secret is set" gerekçesiyle reddedilir.
3. Eksik ya da sayısal olmayan `ts` (12 haneden uzun olması da reddedilir) ya da `h1` yokluğu: ret.
4. `ts`, `now_seconds` değerinden her iki yönde 300 saniyeden (`kSignatureTolerance`) fazla uzaksa: ret. Böylece bir olayın eski bir kopyası sonradan geri gelemez.
5. Beklenen HMAC hesaplanır (`auth::hmac_sha256_hex`) ve her `h1` ile `auth::same_text` kullanılarak karşılaştırılır; bu, sabit zamanlı (constant time) olacak şekilde yapılmış bir karşılaştırmadır (bkz. auth bölümü).
`why`, null değilse log için sebebi alır. Sırdan hiçbir şey içermez. **Ham** (raw) body baytlarını vermelisiniz, yeniden serileştirilmiş JSON'u değil; yoksa HMAC eşleşmez. `now_seconds` dışarıdan verilir, böylece testler saati sabitleyebilir.

## Ayarlar, sabitler ve limitler

| İsim | Değer | Anlamı |
|---|---|---|
| `kMaxGiftMonths` | 120 | en uzun hediye, on yıl |
| `kMinGiftCents`, `kMaxGiftCents` | 100, 100000 | bir bakiye hediyesi |
| `kTimeoutSeconds` (paddle.cpp) | 20 | tek bir Paddle çağrısının zaman sınırı |
| `kSignatureTolerance` (paddle.cpp) | 300 s | bir webhook zaman damgasının sunucu saatinden ne kadar uzak olabileceği |
| `kRunEvery` (billing.cpp) | 5 s | `run` döngüsünün uyanma aralığı |
| `config.billing_usage_seconds` | 600 | main'in tahsil edilecek ay için ne sıklıkla baktığı |
| `config.billing_check_seconds` | 3600 | aboneliklerin ne sıklıkla kontrol edildiği |
| `config.billing_week_seconds` | 604800 | aşımın ne sıklıkla tahsil edildiği (testler bunu kısa yapar) |
| `config.paddle_environment` | env dosyası | yönetici birini seçene kadar kullanılan ortam |
| `config.paddle_api_url` | boş | boş, gerçek Paddle demektir; testler sahte bir tane ayarlar |
| `config.paddle_sandbox` / `paddle_production` | ortam başına | `api_key`, `webhook_secret`, `client_token`, `prices` (`plan:interval:price_id,...`, bir kez veritabanına alınır), `usage_product` |
| `payments_enabled` (site ayarları) | yönetici anahtarı | `enabled()` için ikinci koşul |
| `kMinimumCents` (billing.cpp) | 100 | bundan küçük aşım sonraki haftaya bekler |
| `kMaxChargeAttempts` (billing.cpp) | 6 | tahsilat başına deneme sayısı |

## Isıran şeyler

- `enabled()` hem anahtarlara hem yönetici anahtarına ihtiyaç duyar. Ödemeler kapalıyken bir plan abonelik dışı görünebilir, çünkü o zaman `subscribed()` false döndürür.
- `give_plan` ve `cancel_plan` veritabanı işini bir transaction içinde yapar, ama `refresh_limits` ve `announce` commit'ten sonra, bu sırayla çalışır. `refresh_limits` oyun home'larına haber vermez; bunu hemen ardından `announce` yapar, kurallar o sırada yenidir.
- `cancel_plan` bazı Paddle aboneliklerini iptal edip sonra sonrakinde başarısız olabilir. Önceki iptaller iptal kalır.
- `Unknown` tahsilatlar (`charge_outcome`) körü körüne yeniden denenmemelidir: Paddle'da idempotency anahtarları yoktur.
- Webhook imzası ham body'ye ve doğru bir sunucu saatine ihtiyaç duyar (300 s tolerans).
- `paddle::call` en fazla 20 s bloklar. Asla bir ağ ya da tick thread'inden çağırmayın.
- `paddle::configure` global değişkenleri kilitsiz doldurur. Thread'ler başlamadan önce bir kez yapın.
- `month_range` girdisini hiç doğrulamaz.
- Eski (ortamdan önceki) satırlar ortamlarını yalnızca `configure` çalıştığında alır.

## Nasıl değiştirilir

1. **Yeni bir para kuralı eklemek**: saf fonksiyonu `money.hpp` ve `money.cpp` içine koyun, `backend/tests/billing_test.cpp` içine bir test ekleyin, sonra `billing.cpp` içinden kullanın. Başlığın vaat ettiği gibi veritabanından ve ağdan bağımsız tutun.
2. **Yeni bir faturalama route'u eklemek**: handler'ı `billing.cpp` içindeki anonim namespace'e yazın, sonra `billing::add_routes` içine `RouteMode::Blocking` ile bir satır ekleyin. Paddle'ı çağırıyorsa `paddle::call` kullanın ve hata olunca `paddle::problem(answer)` gösterin.
3. **Planlar üzerinde yeni bir yönetici işlemi eklemek** (verme ya da iptal gibi): `billing.hpp` içinde bir enum sonucu ve fonksiyon bildirin, `billing.cpp` içinde bir transaction, `settle_account`, `refresh_limits` ve `announce` ile yazın ve `site/users.cpp` içinden çağırın (her sonucu orada bir HTTP durumuna eşleyin).
4. **Hediye limitini değiştirmek**: `billing.hpp` içindeki `kMaxGiftMonths` değerini düzenleyin. Yönetici route'ları aynı sabiti kullanır, bu yüzden başka bir şeyi değiştirmeye gerek yoktur.
5. **Başka bir Paddle endpoint'i çağırmak**: `paddle.hpp` içinde değişiklik gerekmez. `paddle::call(method, path, body)` çağırın ve `answer.status` değerini kontrol edin.
