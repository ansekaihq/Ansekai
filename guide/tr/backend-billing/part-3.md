# backend-billing — bölüm 3: para hesapları, Paddle istemcisi, fiyatlar ve Planlar sayfası

## Bu bölüm nedir

**Ansekai**, oyun backend platformudur. Oyuncular ve stüdyolar **planlar** (free, solo, studio, unlimited ve benzerleri) için ödeme yapar. Planları satan taraf **Paddle**'dır (Paddle Billing). Kartları, faturaları ve vergileri Paddle tutar, bu yüzden Ansekai hiçbir zaman kart numarası görmez. Ansekai yalnızca Paddle HTTP API'si ile konuşur ve **webhook**'ları (Paddle'ın bir şey olduğunda bize gönderdiği HTTP çağrıları) alır.

Bu bölüm, billing modülünün küçük `.cpp` dosyalarını kapsar:

- `money.cpp` saf aritmetiktir. Veritabanı, ağ ve saat kullanmaz. Bir aylık kullanımın ne kadar borç doğurduğunu, bir ay için hangi planın sayılacağını, ayın nerede başlayıp bittiğini, ön ödemeli bakiyenin eski borçları nasıl ödediğini ve bir tahsilat sonucunun ne anlama geldiğini belirler. Saf olduğu için her kuralın `backend/tests/billing_test.cpp` içinde bir birim testi vardır.
- `paddle.cpp`, Paddle için ince HTTP istemcisidir (libcurl kullanır) ve webhook imzasının kontrolünü yapar. Daha büyük akışların hepsi (ödeme sayfası, abonelikler, haftalık aşım tahsilatı, webhook işleyicisi) `billing.cpp` içinde yaşar (bu kılavuzun başka bir bölümü) ve bu iki dosyayı çağırır.
- `prices.cpp`, planların ne karşılığında satıldığını tutar: Paddle kodları, `site_settings.prices` içinde.
- `plan_routes.cpp`, admin tarafının planları yapan ve satan Planlar sayfasının rotalarını ve kritik işlerinin sözlerini tutar.

Burada kullanılan kelimeler: **aşım (overage)**, bir oyunun planın içerdiği kredinin üstünde harcadığı paradır. Hesabın kartından tahsil edilir. **Cent**, her tutarın birimidir ve `int64_t` tam sayı olarak tutulur. **Ay**, `YYYY-MM` biçiminde bir metindir. **Main**, hesapları ve ödemeleri elinde tutan tek sunucudur.

## Baştan sona nasıl çalışır

```
billing.cpp (weekly charge, main only)
   for every month with use:
       money::month_range(month)            -> from, until timestamps for the SQL query
       money::plan_of_month(had, current)   -> which plan's credit counts
       money::owed_for_month(...)           -> cents owed for that month
   money::pay_oldest_first(owed, balance)  -> the balance pays old months first
   paddle::call("POST", "/subscriptions/<id>/charge", ...)
       -> money::charge_outcome(status)    -> Charged / Refused / Unknown

billing.cpp (checkout, portal, cancel, prices, sync)
   paddle::call / paddle::call_in -> libcurl -> Paddle API
   paddle::problem(answer)        -> words for the log and for the user

Paddle -> POST /api/billing/paddle (webhook)
   paddle::signed_by_paddle(header, body, secret, now, &why)
```

1. Başlangıçta `billing::configure`, `paddle::configure(config)` çağrısını yapar. Bu çağrı iki ortamın (sandbox ve production) API adresini ve anahtarını, ayrıca varsayılan ortamı saklar.
2. Paddle'a ihtiyaç duyan her kod `paddle::call` (kullanımdaki ortam) ya da `paddle::call_in` (adı verilen ortam) çağırır. Cevap bir `Answer`'dır: bir durum kodu ve bir JSON gövdesi. Durum 0 ise Paddle'a ulaşılamamıştır.
3. Bir çağrı başarısız olursa `paddle::problem`, cevaptan okunabilir bir metin üretir.
4. Paddle bir webhook gönderdiğinde, route gövdeye güvenmeden önce `paddle::signed_by_paddle` ile kontrol eder.
5. Haftalık tahsilat, Paddle'dan kaç cent isteyeceğine ve cevabın ne anlama geldiğine `money::` fonksiyonlarıyla karar verir.

## Dosyalar

### `backend/src/billing/money.cpp` — billing hesapları, veritabanı yok

`ansekai/auth/plans.hpp` (`find_plan` ve `kUnlimited` için), `<algorithm>` ve `<format>` dosyalarını include eder. Her şey `ansekai::billing::money` namespace'i içindedir. Fonksiyonlar `billing.cpp` içinden (ayları dolaşan aşım kodunda) ve `backend/tests/billing_test.cpp` içinden çağrılır.

#### `owed_for_month(int64_t used_cents, int64_t included_cents, int64_t limit_cents, int64_t charged_cents)` döndürür `int64_t`

Bir ayın hâlâ ne kadar borcu olduğunu hesaplar. Formül:

```
owed = max( min( max(used - included, 0), limit ) - charged, 0 )
```

Adım adım: kullanımı al, plana dahil olan krediyi çıkar (0'ın altına inmez), sonucu limitte kes, bu ay için zaten tahsil edileni çıkar, 0'ın altına inme. Örnek: used 1500, included 1000, limit 300, charged 100 olursa min(500, 300) = 300, eksi 100 = 200 borç çıkar. Used 800 ve included 1000 ise sonuç 0'dır.

Neden var: haftalık tahsilat bir ay içinde birçok kez çalışabilir, bu yüzden yalnızca henüz tahsil edilmemiş kısmı istemelidir. Limit, bir ayın en fazla ne kadar aşım olarak tahsil edilebileceğine dair bir güvenlik sınırıdır. Yan etkisi yoktur. Uç durumlar: negatif `charged_cents` sonucu yükseltir (çağıranın gerçek tahsilatların toplamını vermesi beklenir); sonuç hiçbir zaman negatif olmaz. `billing.cpp` içindeki ay döngüsünden çağrılır (borcu hesaplayan ve `month_range` ile `plan_of_month` fonksiyonlarını da çağıran fonksiyon).

#### `plan_of_month(const std::vector<std::string> &plans, const std::string &now)` döndürür `std::string`

Bir ay için kredisi sayılacak planı seçer. `plans`, hesabın o ay içinde sahip olduğu plan id'leridir. `now`, hesabın bugün sahip olduğu plandır.

Kurallar, sırayla:
1. Planlardan herhangi biri unlimited planıysa (`ansekai::auth::kUnlimited`, `find_plan` ile bulunur), hemen onu döndür. Unlimited plan her şeyi karşılar, dolayısıyla o ayın borcu olmaz.
2. Aksi halde `included_cents` değeri en büyük olan planı döndür; kredisi aynı olanlardan en çok `included_runs` değeri olanı, sonra en pahalısını, sonra id'ye göre sonuncusunu. `find_plan`'ın tanımadığı bir plan id'si atlanır.
3. Hiçbir şey seçilmediyse (liste boş ya da hiçbir id bilinmiyor), `now` döndür.

Neden: daha pahalı bir planda başlayan ay, ay içinde sonradan geçilen daha ucuz plana göre tahsil edilmemelidir. Saf fonksiyondur; yan etkisi yoktur. Uç durum: listenin sırası hiçbir zaman önemli değildir, böylece aynı aya iki bakış aynı faturayı verir. `now`'ın bilinmeyen olsa bile olduğu gibi döndürüldüğüne dikkat: çağıran sonuca `find_plan` uygular ve "bulunamadı" durumunu ele almalıdır (`billing.cpp` içindeki çağıran `auto plan = find_plan(...)` yapar).

#### `month_range(const std::string &month)` döndürür `std::pair<std::string, std::string>`

Bir ayın ve sonraki ayın ilk anını UTC zaman damgası olarak verir, örneğin `"2026-12"` için `{"2026-12-01T00:00:00Z", "2027-01-01T00:00:00Z"}` döner. Aralık, ertesi yılın Ocak ayına geçer. Yılı ilk dört karakterden, ayı 6. ve 7. karakterlerden `std::stoi` ile okur ve `std::format("{:04}-{:02}-01T00:00:00Z")` ile biçimlendirir. Bir ayın kullanımını toplayan SQL sorgusunun `from` ve `until` değerlerini kurmak için kullanılır.

Uç durumlar: girdi `YYYY-MM` gibi görünmelidir. Kısa ya da sayısal olmayan bir metin `std::stoi` veya `substr` çağrısının exception fırlatmasına yol açar (`std::invalid_argument`, `std::out_of_range`). Fonksiyon ayın 1..12 arasında olduğunu kontrol etmez (13. ay `2026-14-01`... üretirdi). Çağıranlar veritabanından gelen ayları verir, bu yüzden pratikte güvenlidir.

#### `pay_oldest_first(const std::map<std::string, int64_t> &owed, int64_t balance)` döndürür `std::map<std::string, int64_t>`

Ön ödemeli bakiye (hesabın önceden yüklediği cent'ler) borçları en eski aydan başlayarak öder. `owed`, `YYYY-MM` değerini borç cent'ine eşler. `YYYY-MM` zaman sırasına göre sıralandığı ve `std::map` anahtar sırasıyla gezildiği için düz bir döngü en eskiden başlar. Her ay için `min(part, left)` alır ve yalnızca sıfırın üstündeyse kaydeder. Sonuç, her ayı bakiyenin o aydan ne kadarını ödediğine eşler. Negatif bakiye 0 sayılır.

Örnek: owed `{2026-10: 300, 2026-11: 500}`, balance 400 olursa `{2026-10: 300, 2026-11: 100}` çıkar. Saf fonksiyondur. `billing.cpp` içinde aylar hesaplandıktan sonra `balance_of(database, user_id)` ile çağrılır.

#### `counts_since(int64_t started, int64_t margin, int64_t since)` döndürür `bool`
Bir sunucunun bir andan beri saydığının fiyatı var mı? Ödemeler, bu tutulmadan önce de çalışıyorsa (`started` 0) ya da o an başlangıçtan bir pay kadar sonraysa true. Hepsi milisaniye. Çağıran: `counted.cpp` içindeki `has_price`.

#### `enum class Outcome { Charged, Refused, Unknown }`

Bir tahsilat isteğinin sonunda ne olduğu:
- `Charged`: Paddle tahsil etti.
- `Refused`: Paddle cevap verdi ve hiçbir şey tahsil etmedi, bu yüzden yeniden istenebilir.
- `Unknown`: cevap yok ya da neyin olduğunu söylemeyen bir cevap. Paddle'da burada idempotency key (aynı isteğin iki kez uygulanmasını önleyen anahtar) yoktur, bu yüzden tahsilat gerçekleşmiş olabilir; çağıran körü körüne yeniden denememelidir.

#### `charge_outcome(long status)` döndürür `Outcome`

Bir HTTP durum kodunu bir `Outcome`'a çevirir. 200 ve 201 `Charged` verir. 0 (Paddle'a ulaşılamadı), 408 (zaman aşımı) ve 500 ve üstündeki her durum `Unknown` verir. Geri kalan her şey (örneğin 400, 403, 404, 409) `Refused` verir. Neden: "reddedildi" ile "bilinmiyor" arasındaki fark, haftalık işin satırı `failed` (sonra yeniden dene) mi yoksa `unsure` (çifte tahsilatı önlemek için bir insanın ya da sonraki bir kontrolün Paddle'a bakması gerekir) olarak mı işaretleyeceğini belirler. `billing.cpp` içinde `/subscriptions/<id>/charge` çağrısından hemen sonra çağrılır.

### `backend/src/billing/paddle.cpp` — Paddle HTTP istemcisi ve webhook imza kontrolü

`auth/crypto.hpp` (HMAC ve sabit zamanlı karşılaştırma), `site/site.hpp` (yöneticinin seçtiği ayarlar), libcurl ve standart başlıkları include eder. Dosya düzeyinde iki sabit tanımlar ve adsız bir namespace içinde üç durum parçası tutar.

#### `using ansekai::billing::paddle::Answer; using json = nlohmann::json;`

`.cpp` için kısayollar. `Answer`, `paddle.hpp` içinde tanımlıdır: `long status = 0` (Paddle'a ulaşılamadığında 0) ve `nlohmann::json body` (başarıda `data` kısmı, başarısızlıkta `error` kısmı).

#### `constexpr long kTimeoutSeconds = 20`

Bir çağrının libcurl toplam zaman aşımı. 20 saniyedir, çünkü bir kartı hemen tahsil eden bir değişiklik Paddle'da bir okumadan daha uzun sürer. Bunu aşan bir çağrı curl hatasıyla ve durumu 0 olan bir cevapla biter.

#### `constexpr int64_t kSignatureTolerance = 300`

Bir webhook imza zamanının bu sunucunun saatinden kaç saniye farklı olabileceği. Daha eski ya da daha yeni imzalar reddedilir. Yorum, olayların zaten id'leriyle bir kez alındığını, bu yüzden geç gelen bir yeniden denemenin zarar veremeyeceğini söyler.

#### Adsız namespace: `struct Endpoint`, `sandbox`, `production`, `fallback`, `collect`

- `struct Endpoint { std::string base_url; std::string api_key; bool keys; }`, bir ortamın, anahtarının ve webhook'unun secret'ının da var olup olmadığının durduğu yerdir.
- `Endpoint sandbox;` ve `Endpoint production;`, `configure` tarafından doldurulan global değişkenlerdir. `std::string fallback = "sandbox";` varsayılan ortam adıdır.
- `collect(char *data, size, count, void *output)`, libcurl yazma callback'idir. Alınan baytları `output`'un gösterdiği `std::string`'e ekler ve işlenen bayt sayısını döndürür (daha azını döndürmek curl'ün hatayla durmasına yol açar).

Bu global değişkenler başlangıçta bir kez yazılır (`configure`) ve sonra birçok thread'den okunur. Kilitlenmezler: istekler çalışırken `configure`'u yeniden çağırmayın (belirsiz: bu dosyada bunu yapan kod yok; `billing::configure` başlangıçta bir kez çağrılır).

#### `configure(const core::Config &config)` döndürür `void`

Endpoint'leri saklar. Sandbox URL'si `config.paddle_api_url`'dir, boşsa `https://sandbox-api.paddle.com` olur. Production URL'si `config.paddle_api_url` ya da `https://api.paddle.com`'dur. Anahtarlar `config.paddle_sandbox.api_key` ve `config.paddle_production.api_key` içinden gelir. `fallback`, `config.paddle_environment` olur. Yorum, testlerin her ikisi için tek bir sahte Paddle adresi verdiğini söyler. `billing::configure` içinden çağrılır.

#### `environment()` döndürür `std::string`

Şu anda hangi ortamın kullanımda olduğunu verir: `"sandbox"` ya da `"production"`. `ansekai::site::settings()->paddle_environment` değerini okur (yöneticinin ayarlarda seçtiği). Boşsa `fallback` döndürür (env dosyası değeri, `ANSEKAI_PADDLE_ENVIRONMENT`, varsayılan `sandbox`; `core/config.cpp` başlangıçta başka her değeri reddeder). Metni önce kopyalar, çünkü ayarlar bu çalışırken yeniden yüklenebilir (ayarlar işaretçisi paylaşılan bir anlık görüntüdür). `call` tarafından ve `billing.cpp` içinde birkaç yerde çağrılır (örneğin hangi webhook secret'ının ve ayarların etkin olduğunu seçmek, ayrıca `environment` döndüren durum route'u).

#### `has_keys(const std::string &environment)` döndürür `bool`
Bir ortamın API anahtarı ve webhook'unun secret'ı var mı. Varsa satış yapabilir, fiyatları bunun üstüne gelir.

#### `call(std::string_view method, const std::string &path, const json &body = nullptr)` döndürür `Answer`

Gündelik çağrı: `call_in(environment(), method, path, body)` çalıştırır. `method` `"GET"`, `"POST"` ya da `"PATCH"` olur. `path` `/` ile başlar (örneğin `/transactions`). Gövde yalnızca GET dışındaki bir fiille gider. `billing.cpp` içinde birçok yerden çağrılır (ödeme sayfası, müşteriler, işlemler, aboneliklerin iptali, etkinleştirilmesi veya tahsilatı, portal oturumları, bildirimler ve yeniden oynatmalar).

#### `call_in(const std::string &environment, std::string_view method, const std::string &path, const json &body = nullptr)` döndürür `Answer`

Gerçek işi, seçilen bir ortamda yapar. Yönetici bunu, kullanımda olmayabilecek bir ortamın fiyatlarını listelemek için kullanır (`billing.cpp` içindeki fiyat içe aktarma ve kontrolü).

Adımlar:
1. `curl_easy_cleanup` silicisiyle (deleter) bir `std::unique_ptr` içinde curl handle'ı oluştur, böylece her yolda serbest bırakılır.
2. Endpoint'i seç: `"production"` production'ı seçer, başka her şey sandbox'ı seçer. URL = temel URL + path.
3. Gövde metni `body.dump()` olur, gövde null ise boştur.
4. Başlıklar: `Authorization: Bearer <api key>`, `Content-Type: application/json`, `Paddle-Version: 1`. Liste, `curl_slist_free_all` ile bir `unique_ptr` tarafından serbest bırakılır.
5. Seçenekler: URL, başlıklar, özel istek fiili, `kTimeoutSeconds` değerinde `CURLOPT_TIMEOUT`, `CURLOPT_NOSIGNAL` (thread'lerde gereklidir, böylece curl zaman aşımları için sinyal kullanmaz), `collect` yazma callback'i ve çıktı metni. GET dışındaki her fiil için post alanlarını ve boyutlarını ayarlar.
6. `curl_easy_perform`. Başarısız olursa (ağ yok, DNS, zaman aşımı) `std::cerr` üzerine `paddle <verb> <path> failed: <curl text>` yazar ve durumu 0, gövdesi null olan bir `Answer` döndürür.
7. Aksi halde HTTP durumunu okur. Cevabı exception fırlatmadan ayrıştırır (`core::parse_json`). Ayrıştırılan değer bir nesneyse, `body` 2xx durumda `data` alanı, aksi halde `error` alanıdır (yoksa null).
8. 2xx olmayan bir durumda `std::cerr` üzerine `paddle <verb> <path> answered <status>: <problem text>` yazar.

Yan etkiler: tek bir engelleyen (blocking) HTTP isteği (20 sn'ye kadar), bu yüzden tutmayı göze alamayacağınız bir kilit tutarken ya da engellememesi gereken bir thread'de çağırmayın. API anahtarı hiçbir zaman loglanmaz. Uç durumlar: anahtar boş olabilir (yapılandırılmamış), bu durumda Paddle 401 ya da 403 cevaplar. JSON olmayan bir gövde, gerçek durumu koruyarak `body`'yi null bırakır. Path URL'ye olduğu gibi konur; çağıranlar kullanıcı girdisini yüzde-kodlamalıdır (billing.cpp içinde müşteri sorgusu için `percent_encode` vardır). Aynı path ve fiil logda göründüğü için path'e asla secret koymayın.

#### `silent()` döndürür `bool`
Son çağrı bir dakikadan kısa süre önce hiç cevap almadı mı. Tahsilat turları ve `check_overdue` o zaman durur.

#### `class Place`, `busy()`, `failed(answer)`
Paddle'ı çağıran bir istek, herkese hizmet eden bir thread'i tutar; Paddle takılırsa 20 saniyeye kadar. Aynı anda `kPlaces` (3) tanesi bekler: müşterisi olmayan bir hesabın checkout'u, cancel, resume, portal, retry, top-up ve bir adminin yazdığı kodlar. Sonraki, `taken` değerini false bulur ve hesabın hiçbir sayacı artmadan `busy()` cevabını verir: `Retry-After` ile 503 `paddle_busy`. `failed`, `problem` sözleriyle 502 `paddle_error`'dur.

#### `problem(const Answer &answer)` döndürür `std::string`

Başarısız bir cevabın, log ve insanlar için kelimelerini üretir.
- Durum 0: `"Paddle couldn't be reached"`.
- Gövde, string bir `detail` alanı olan bir nesneyse metin onunla başlar. Ayrıca bir `errors` dizisi varsa, nesne olan her eleman ` <field>: <message>.` ekler (eksik parçalar `?` olur). Paddle'ın reddettiği bir istek için gönderdiği budur: almadığı her alanı ve nedenini adlandırır.
- Aksi halde `"Paddle answered <status>"`.

`call_in` tarafından log satırı için, `billing.cpp` tarafından ise tarayıcıya dönen 502 `paddle_error` mesajı, yönetici uyarıları (`site::alerts::tell`) ve bir tahsilatın `mark(...)` durum metni için çağrılır. Saftır, yan etkisi yoktur. Garip şekiller için exception fırlatmaz: her erişim `is_object`/`is_string`/`is_array` ile korunur.

#### `signed_by_paddle(std::string_view header, std::string_view body, const std::string &secret, int64_t now_seconds, std::string *why = nullptr)` döndürür `bool`

Şuna cevap verir: bu webhook gövdesini gerçekten Paddle mı gönderdi? Paddle `Paddle-Signature: ts=1671552777;h1=eb4d...` başlığını gönderir. `ts`, saniye cinsinden Unix zamanıdır. `h1`, webhook secret'ı anahtar olarak kullanılarak `<ts>:<raw body>` metninin hex HMAC-SHA256 değeridir.

Adımlar:
1. Küçük bir `refuse(reason)` lambda'sı, `why` null değilse nedeni `*why` içine yazar ve false döndürür. Neden hiçbir zaman secret'ı içermez.
2. Başlığı ayrıştır: `;` ile böl, sonra her parçayı ilk `=` ile böl. `ts` zamanı ayarlar (sonuncusu kazanır); her `h1` bir listeye eklenir (secret rotasyonu sırasında Paddle birden fazla `h1` gönderir).
3. `secret` boşsa reddet: "no webhook secret is set".
4. Zaman boşsa, 12 karakterden uzunsa, yalnızca rakamlardan oluşmuyorsa ya da hiç `h1` yoksa reddet: başlık eksik ya da `ts=...;h1=...` biçiminde değil. (Rakam ve uzunluk kontrolleri `std::stoll`'ün exception fırlatmasını önler.)
5. `away = now_seconds - ts` hesapla. `|away|`, `kSignatureTolerance` (300 sn) değerinin üstündeyse reddet ve kaç saniye farklı olduğunu söyle. Kontrol iki yönlüdür: gelecekteki zamanlar da reddedilir.
6. Beklenen değeri `ansekai::auth::hmac_sha256_hex(secret, ts + ":" + body)` ile hesapla.
7. Her `h1` ile `ansekai::auth::same_text` kullanarak karşılaştır (sabit zamanlı karşılaştırma, böylece zamanlama imzayı sızdırmaz). Bir eşleşme true döndürür.
8. Hiçbiri eşleşmezse reddet: secret bu hedefin secret'ı değil ya da gövde yolda değişti.

Önemli: `body`, alındığı gibi ham bayt olmalıdır, ayrıştırılıp yeniden yazılmış JSON olmamalıdır, yoksa HMAC eşleşmez. `billing.cpp` içinde webhook route'unda çağrılır: önce etkin ortamın secret'ıyla, başarısız olursa diğer ortamın secret'ıyla. Diğer secret eşleşirse route `{"ignored": <environment>}` ile cevap verir (Paddle yeniden denemeyi bıraksın diye duyulmuş sayılır, ama hiçbir şeyi değiştirmez). İkisi de eşleşmezse `why` metnini loglar ve 401 `invalid_signature` cevabı verir. `now_seconds` çağıran tarafından verilir (böylece testler saati ayarlayabilir).

### `backend/src/billing/prices.cpp` — planların ne karşılığında satıldığı

Bir Paddle fiyatı koduyla bilinir, `pri_01...` gibi. `site_settings.prices` içinde her ortam için bir **defter** vardır: `{"sandbox": {"sell": [...], "old": [...], "imported": true}, "production": {...}}`. `sell` bir plan ve aralık için en çok bir girdi tutar, `old` değiştirilenlerin hepsini, en yenisi başta. Bir girdi `{plan, interval, id, again, cents, currency, trial, replacedAt}` biçimindedir: `again` aynı fiyatın denemesiz hali, `cents`, `currency` ve `trial` Paddle'ın onun için söylediği, `replacedAt` en son ne zaman satıldığı. 1.25.0 öncesi sürümler aynı sütunu okuyup yazar ve bilmediklerini atlar.

#### `book_from(prices, environment)`, `put_book(...)`, `book_of(environment)`
Bir ortamın defterini okur ve yazar. `book_of` bellekteki ayarları kullanır. Fiyat olmayan bir girdi atlanır.

#### `runs(environment)` ve `sells(environment)`
Aynı olmayan iki soru. `runs`: anahtarlar orada ve satılan ya da eski herhangi bir girdi var. O zaman webhook, iptaller, kart sayfası ve tahsilatlar çalışır. `sells`: satılan bir planın fiyatı var. Ancak o zaman checkout vardır, site fiyat gösterir ve admin ödemeleri açabilir ya da oraya taşıyabilir.

#### `sold(environment)`, `price_for(book, plan, interval)`, `price_with(book, code)`, `last_known(book, plan, interval)`
Satılan planların fiyatları; bir planın ve aralığın `sell` içindeki girdisi, durdurulmuş bir planınki de; bir kodu taşıyan girdi, satılan ya da eski, kendisi ya da denemesiz hali olarak; tutarı bilinen en yeni girdi, beklenen gelir için. Defterin içine bir işaretçi verirler, defter o kadar yaşamalıdır.

#### `still_sold(book, price, now)`
Yeni bir abonelik bu fiyatla başlayabilir mi? Planı satılıyorsa ya da bir günden kısa süre önce durdurulduysa (`plan_store::kCheckoutFor`) ve fiyat `sell` içindeyse ya da bir günden kısa süre önce değiştirildiyse evet. O an açık duran bir checkout yine düzgün biter. Daha sonra plan verilmez: bir checkout'un proof'unda zaman yoktur, yani eski bir checkout'u bitiren tek şey budur.

#### `owner_of(book, code, plan, interval)`
Bu kod `id` ya da `again` olarak, satılan ya da eski, zaten kimin; bu plan ve aralık değilse. Bir kod ilk kaydedildiği yere kalıcı olarak aittir. Paddle bir aboneliğin yalnızca fiyatını söyler, bu yüzden başka bir plana geçen bir kod onu ödeyen herkesi taşırdı.

#### `replace(book, plan, interval, next, now)`
Bir planı başka bir fiyata ya da hiç fiyatsız satar. Önceki `old`'un başına gider, yeni olan oradaysa `old`'dan çıkar. `imported` değerini koyar: bundan sonra env dosyasının sözü geçmez.

#### `listed(price)`, `valid_code(code)`, `offers(prices)`
Bir Paddle fiyatı, bu sunucunun okuduğu haliyle; içindeki hiçbir şey exception fırlatamaz. Bir metin gerçekten bir kod mu: `pri_` arkasında harf, rakam ve alt çizgi, çünkü bir adresin parçası olur. Fiyatlar, sitenin istediği biçimde.

#### `take_over(database, environment, list)`, `read_list(...)`
1.25.0'a kadar fiyatlar env dosyasındaydı. Bir main başlarken, `imported` olmayan her ortam için: `sell` içinde girdi varsa yalnızca işaret konur, onları admin önceki bir sürümün sayfasında seçmiştir. Girdi yoksa env dosyasındaki liste `sell`'e gider ve `old` kalır. Boş bir liste için hiçbir şey olmaz. `read_list` satılamayacak olanı atlar ve log onu adıyla yazar: artık kimsenin bakmadığı bir satır bir sunucunun başlamasını asla engellemez. Burada Paddle'a sorulmaz.

#### `learn(database, environment, read)`
Paddle'ın fiyatlar için söylediğini, yeniyse yanlarına yazar. O sırada ayarların satırı tutulur.

### `backend/src/billing/payment_link.cpp` — bir ödeme bağlantısının sayfası ne bilebilir

Header `backend/include/ansekai/billing/payment_link.hpp`. Herkes bir bağlantı yazabilir ya da birine gönderebilir; bu yüzden cevap yalnızca sayfanın ihtiyaç duyduğunu söyler ve Paddle'a olabildiğince az sorar.

#### `look(request, environment, client_token)`
Adımlar bu sırayla: `txn_` ve 26 küçük harf ya da rakam olmayan bir id 404 `link_not_found`'dur ve Paddle'a hiç ulaşmaz. Az önce birinin baktığı bir işlem `known` içinden gelir (`kKnownFor`). `may_ask`, giriş yapmış ve aboneliği olan birini kendi başına sayar, onu hiçbir yabancı bitiremez. Ötekiler önce adresleriyle, sonra hepsi birlikte sayılır; o bitince her hattın (`limits::line_of`) hâlâ bir hakkı vardır, toplamda bir o kadar daha (429 `too_many_links`). `kAsking` yerden biri, yoksa 503 `paddle_busy`; bunlar `paddle::Place`'in yerleri değildir, böylece yabancılar satın alan birini asla bekletmez. Sonra `GET /transactions/<id>`: 404 ve 400 `link_not_found`'dur ve onlar da saklanır; 200 olmayan başka her şey, anahtar hakkında bir şey söyleyebilecek Paddle sözleri olmadan 502 `paddle_error`'dur. Cevap `{environment, clientToken, state, account, yours}`; `state` `open`, `paid` ya da `canceled` olur.

#### `read(transaction, environment)`, `whose(one, customer, environment)`
Hesap, işlemin müşterisinden (`billing_customers`) gelir, `o•••@example.com` olarak. Custom data hiçbir şeyi kanıtlamaz: onu bir tarayıcı yazar. Bir tarayıcının (`origin` `web` ise) bu sunucunun bilmediği bir müşteri için yaptığı işlem bu sitenin bağlantısı değildir.

### `backend/src/billing/plan_routes.cpp` — admin tarafının Planlar sayfası

| Method | Path | Ne yapar |
|---|---|---|
| GET | `/api/admin/plans` | sayfanın gösterdiği her şey |
| GET | `/api/admin/plans/price` | Paddle'daki haliyle bir kod, sorguda `environment` ve `id`. 404 `price_not_found`, 409 `payments_not_configured`, 502 `paddle_error`, 503 `paddle_busy` |
| POST | `/api/admin/plans/create` | kritik: `{revision, plan, prices?}`. `prices`, `{sandbox: {month, year}, production: {month, year}}` biçimindedir, her biri `{id, again}` ya da null. `sold` false değilse plan hemen satılır |
| POST | `/api/admin/plans/save` | kritik: `{revision, id, limits?, cents?, budgets?, prices?}`, değişen her şey için tek onay. Adı verilmeyen olduğu gibi kalır. `limits`, `cents` ve `budgets` yalnızca plan hiç kimsede olmadıysa (409 `plan_used`). `prices`, `create`'teki gibidir: orada olmayan bir ortam olduğu gibi kalır, null fiyatı kaldırır, ve fiyatı olan bir aralığın adı verilmek zorundadır (400 `invalid_request`) |
| POST | `/api/admin/plans/sell`, `/api/admin/plans/delete` | kritik: `{revision, id}` |
| POST | `/api/admin/plans/change` | `{id, name, note, featured}` |
| POST | `/api/admin/plans/stop`, `/api/admin/plans/trial` | `{id}` ve `{id, on}` |

Her değişiklik `GET /api/admin/plans` cevabının tamamıyla yanıtlanır. Planların kontrolleri [`plan_store.cpp`](../backend-auth/part-1.md) içindedir, fiyatlarınki burada.

#### `page()`
Yaşayan her plan, `auth::plan_json` gibi, ve `stoppedAt`, `used` (hiç kimsede oldu mu), `accounts`, `subscriptions`, `budgets`, `trial` ve iki ortam için `prices`. Yanlarında `keys` (hangi ortamlara sorulabilir), `environment` (çalışan), `most` ve `revision`.

#### `revision_of(standing)`
Adminin karar verdiği durum, 16 harf olarak: her plan ve hangi kodun nereye ait olduğu. Paddle'ın bir fiyat için söylediği buna dahil değildir, o biri sayfayı açık tutarken öğrenilir. Her kritik gövde bunu taşır.

#### `read_change(...)`, `carry_out(...)`, `run_change(...)`, `words_of(...)`
Kritik bir değişiklik önce okunur ve denetlenir, Paddle'a bir transaction dışında sorulur. Sonra `carry_out` ayarları ve bütün planları tek bir transaction içinde tutar, revision'ı veritabanındakiyle karşılaştırır ve değişikliği yapar, ya da 409 `plans_changed` der ve her şeyi belleğe yeniden okur. `keep` olmadan değişikliği geri alır: `words_of`, bir kod postalanmadan önce işin olup olmayacağını böyle bilir. `run_change` rotadır, `words_of` ise `critical::describe`'ın aldığı fonksiyon; ikisi aynı okuyucudan geçer (`create_plan`, `save_plan`, `sell_plan`, `delete_plan`).

#### `read_slot(environment, book, plan, interval, typed, place)`
Adminin yazdığı bir kod, orada olan girdiye karşı. Aynısına dokunulmaz ve sorulmaz. Başkası için: Paddle'da olmayan, arşivlenmiş ya da her ay veya yıl yenilenmeyen bir kodda `price_not_sold` (400); `price_taken` (409, `plan` ve `interval` ile); dolar değilse `price_currency` (400); denemesi olan ya da başka tutan bir ikizde `price_not_same` (400). Her cevapta ilgili `price` vardır. Kaldırılan bir fiyat hiç sorulmaz. `read_codes` bunu bir değişikliğin bütün kodları için yapar, hepsi Paddle'da tek bir yer tutar.

#### `month_differs(stored, plan, slots)`
Gerçek parada ay, planın söylediği kadar tutar, yoksa `price`, `listed` ve `paddle` ile 409 `price_differs`. Değişikliğin tamamı bilindikten sonra bakılır, yani bir planın fiyatı ve kodu, önce orada ne olursa olsun, tek kayıtta birlikte değişir. İkisine de dokunmayan bir kayıt, env dosyasından gelen ve başka tutan bir fiyata takılmaz. Test ortamında fark yalnızca sözlerde bir satırdır.

#### `limits_text`, `price_text`, `save_words`, `add_notes`
Postaların İngilizce ve Türkçe sözleri: bir kaydın neyi değiştirdiği, her sayı ve her fiyat önceki ve sonraki haliyle, her limit, bir fiyat koduyla, Paddle'daki adıyla, tutarı ve denemesiyle, plan ve Paddle farklıysa ne dedikleri, ve çalışan ortamın ilk fiyatıysa, planı satılmıyorken de, ödemelerin bununla başladığı (`runs`).

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kTimeoutSeconds` | 20 | Bir Paddle API çağrısının toplam zaman aşımı |
| `kPlaces` | 3 | Aynı anda Paddle'ı bekleyen istekler |
| `kOfOne` / `kOfAll` / `kOfLate` | 10 / 30 / 30 | Bir dakikada Paddle'a sorulan ödeme bağlantıları: bir adres ya da aboneliği olan bir hesap için, bütün yabancılar birlikte, ve onlar bitince her hat için bir tane |
| `kAsking` / `kKnownFor` | 2 / 30 sn | Aynı anda Paddle'ı bekleyen ödeme bağlantıları ve bir cevabın ne kadar saklandığı |
| `kSignatureTolerance` | 300 sn | Bir webhook imzası için kabul edilen en büyük saat farkı (her iki yönde) |
| Sandbox temel URL'si | `https://sandbox-api.paddle.com` | `ANSEKAI_PADDLE_API_URL` ayarlanmadıkça kullanılır |
| Production temel URL'si | `https://api.paddle.com` | `ANSEKAI_PADDLE_API_URL` ayarlanmadıkça kullanılır |
| `Paddle-Version` başlığı | `1` | Her çağrıyla gönderilir |
| `fallback` | `configure`'a kadar `"sandbox"` | Yönetici hiçbirini seçmediğinde kullanılan ortam; `ANSEKAI_PADDLE_ENVIRONMENT` değerinden gelir |
| `config.paddle_api_url` | env `ANSEKAI_PADDLE_API_URL` | Boş, gerçek API demektir; testler her iki ortam için sahte bir tane ayarlar |
| Site ayarı `paddle_environment` | `sandbox`, `production` ya da boş | Yöneticinin seçtiği; boş, `fallback` demektir |
| İmza zamanı boyutu | en çok 12 rakam | `std::stoll` öncesi güvenlik kontrolü |
| Outcome kodları | 200, 201 Charged; 0, 408, 5xx Unknown; diğerleri Refused | `charge_outcome` eşlemesi |

## Isıran şeyler

- `call_in`, çağıran thread'i 20 saniyeye kadar bloke eder. Zorunlu değilse bir veritabanı kilidi ya da mutex tutarken çağırmayın.
- Durum 0, "Paddle'a ulaşılamadı" demektir, bir HTTP durumu değildir. Bir tahsilat için 0, `Refused` değil `Unknown` olarak eşlenir: Paddle'a bakmadan böyle bir tahsilatı yeniden denemeyin, çünkü burada Paddle'da idempotency key yoktur ve ikinci bir tahsilat iki kez faturalandırır.
- `Answer.body`, başarıda `data`, başarısızlıkta `error`'dır. Başarısız bir cevapta `data` aramayın.
- İmza kontrolü ham istek gövdesine ihtiyaç duyar. Gövdede yapılan her değişiklik (trim, yeniden serileştirme) onu bozar.
- İmza ayrıca zamana bağlıdır (300 sn, her iki yönde). Saati yanlış bir sunucu her webhook'u reddeder. Log metni kaç saniye farklı olduğunu söyler.
- Webhook secret'ları ortama özeldir. Bir production hedefine gönderilen sandbox olayı, "secret bu hedefin secret'ı değil" nedeniyle başarısız olur.
- `month_range` kötü metinde exception fırlatır; `plan_of_month`, `now` bilinen bir plan id'si olmasa bile `now` döndürebilir.
- Endpoint global değişkenlerinin kilidi yoktur. Onları yalnızca `configure` yazar ve başlangıçta bir kez çalışmalıdır.
- `environment()` site ayarlarını her seferinde okur; bir yönetici değişikliği bir sonraki çağrıda etkili olur, bu yüzden aynı akışın iki çağrısı kuramsal olarak farklı ortamlara gidebilir (belirsiz: çağıranların buna karşı önlem alıp almadığı).
- `Outcome::Unknown` bilinçli bir üçüncü durumdur. Onu `Refused` saymak çifte tahsilat riski taşır; `Charged` saymak para kaybetme riski taşır.

## Nasıl değiştirilir

- **Yeni bir Paddle API çağrısı eklemek:** burada değişiklik gerekmez. `billing.cpp` içinde `paddle::call("GET"|"POST"|"PATCH", "/path", body)` çağırın ve `answer.status / 100 == 2` kontrol edin; başarısızlıkta mesaj için `paddle::problem(answer)` kullanın. Path içindeki her kullanıcı metnini yüzde-kodlayın. GET, POST ya da PATCH dışındaki bir fiil için (örneğin DELETE) `call_in` özel fiili zaten ayarlar, ama gövdenin GET dışındaki her fiil için gönderildiğine dikkat edin.
- **Yeni bir para kuralı eklemek:** `backend/include/ansekai/billing/money.hpp` içine (yorumla birlikte) saf bir fonksiyon ekleyin ve `money.cpp` içinde aynı üslupla gerçekleyin, sonra `backend/tests/billing_test.cpp` içine bir test ekleyin ve `billing.cpp` içinden çağırın. Veritabanından ve saatten bağımsız tutun.
- **Bir tahsilat için durumun nasıl ele alındığını değiştirmek:** `money.cpp` içindeki `charge_outcome`'u ve testini düzenleyin. Sonra `billing.cpp` içindeki çağıranı kontrol edin (`Charged`, `Refused`, `Unknown` durumlarını ele alan tahsilat fonksiyonu), böylece her sonuç hâlâ doğru satır durumunu ayarlar.
- **İmza penceresini ya da zaman aşımını değiştirmek:** `paddle.cpp` başındaki `kSignatureTolerance` ya da `kTimeoutSeconds` değerini düzenleyin. Daha uzun bir pencere, tekrar saldırganlarına (replay attacker) daha fazla zaman tanır; olay id'leri çifte işlemeyi zaten durdurur.
- **Üçüncü bir ortamı ya da başka bir API URL'sini desteklemek:** adsız namespace'e bir `Endpoint` ekleyin, `configure` içinde doldurun ve `call_in` içindeki seçim satırını genişletin (bugün yalnızca `"production"` özeldir). Ayrıca yalnızca `sandbox` ve `production`'a izin veren `core/config.cpp` içindeki yapılandırma kontrolünü de genişletin.
