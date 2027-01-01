# backend-site — bölüm 2: Operations, plan istekleri, ön kayıtlar, site çekirdeği, durum ve yönetici hesapları

## Bu bölüm nedir

Bu bölüm, Ansekai backend'indeki `site` modülünün ikinci yarısıdır. Ansekai oyun backend'idir (hesaplar, oyunlar, odalar, eklentiler, depolama). `site` modülü, web sitesi ve onun yönetici tarafıyla ilgili her şeydir. Bölüm 1 alerts, notify, legal, docs, numbers, observe dosyalarını ve ortak başlık dosyası `site.hpp`'yi anlattı. Bu bölüm, yönetici route'larının çoğunu ve istek kapısını (gate) barındıran altı `.cpp` dosyasını ve AWS çağrılarını imzalayan küçük `aws.cpp` dosyasını anlatır:

- `site.cpp`: site ayarlarının bellekteki kopyası, **gate** (bu sunucunun hangi isteklere cevap vereceğine karar veren fonksiyon), kurulum sihirbazı ve yönetici ayar route'ları.
- `status.cpp`: herkese açık durum sayfasının sayıları (çalışma süresi, olaylar) ve ağın dakika dakika kontrolü.
- `pre_registrations.cpp`: bir bekleme listesi. Açıkken kayıt olmak hesap oluşturmaz; yöneticinin onaylayacağı ya da reddedeceği bir istek bırakır. Yalnızca bir game jam'in kodu hesabı hemen oluşturur.
- `plan_requests.cpp`: bir hesabın yöneticiden ücretli plan istediği form ve karar verilen yönetici tarafı.
- `users.cpp`: yönetici hesap listesi, askıya alma/yasaklama, plan hediye etme, plan iptal etme.
- `operations.cpp`: yönetici Operations sayfası: SDK'ların nerede yayımlandığı (npm, Godot mağazaları, Unity mağazası) ve en son GitHub sürümüyle karşılaştırması, AWS faturası ve yöneticinin ödediği sunucuların listesi.

Bilmeniz gereken sözcükler. **main**: siteyi, yönetici tarafını ve hesap veritabanını barındıran tek sunucu. **node**: ağdaki diğer her sunucu; oyunları vardır ama sitesi yoktur. **member** (üye): bir main ya da bir node. **admin** (yönetici): `is_admin` olan kullanıcı. Yönetici tarafı gizli bir yolun altında durur; sunucu yönetici route'larına yalnızca istek bu yolu bir header içinde taşıyorsa cevap verir. **home**: bir oyunu çalıştıran üye. **Tsunagi**, her şeyin altındaki io_uring ağ motorudur; bu bölüm yalnızca `Router` üzerinde HTTP route'ları kaydeder. **Kura** nesne deposudur (burada kullanılmaz). **gossip**, üyelerin birbirine hayatta olduklarını söyleme yoludur. **loop**, bir oyunun zamanlanmış script'i/işidir (burada yalnızca durdurulur ya da yeniden uygulanır). **Self packet**, **Kumi**, **sync** bu bölümde kullanılmaz.

Buradaki neredeyse her route `RouteMode::Blocking` kullanır; yani handler bloklayabilir (veritabanı, curl) ve bloklamaya izin verilen yerde çalışır. Hemen hemen her yönetici handler'ı aynı kontrolle başlar: `if (!ansekai::site::admin_of(request)) return error_response(404, "not_found")`. Yabancı biri, var olmayan bir route için alacağı cevabın aynısını alır.

## Baştan sona nasıl çalışır

Başlangıç (`src/main.cpp`):

```
site::load(db)                 // fill the memory copy of the settings
operations::configure(config)  // AWS key, fake URL, intervals
router.set_gate(site::gate)    // every request passes the gate first
add_user_routes / add_pre_registration_routes / add_plan_request_routes
add_status_routes / operations::add_routes / site::add_routes(router, config)
jthread  operations::run(stop)                       // stores every 6 h, costs every 24 h
jthread  site::run_status(stop, status_minute)       // every 60 s
```

Bir isteğin yaşamı:

```
request -> site::gate()
             /metrics?            -> let go
             foreign cookie?      -> 403 foreign_origin
             /api/game with two game names? -> 400 game_mismatch
             flood limit (not game, not network, not local, not /api/site) -> limiter's status + Retry-After
             unreadable protocol on member calls -> 426
             node: only games, network, panel with ticket, /api/site, /api/mail/choices and /tester -> else 404
             game on main for a game homed elsewhere -> redirect answer
             public site -> go on; local or /api/site -> go on; /api/mail/choices and /tester -> go on; else 404
        -> router finds the route -> handler
             admin route: admin_of(request) checks header X-Ansekai-Admin
                           (constant-time compare with admin_path) + signed-in user + is_admin
```

Ayar akışı: yönetici bir şeyi değiştirir -> handler `site_settings` tablosuna yazar -> `site::load(database)` çağırır -> yeni bir `shared_ptr<const Settings>`, bir mutex altında eskisinin yerine geçer. Okuyucular `site::settings()` çağırır ve kopyalarını tutar; veritabanını asla beklemezler.

Durum akışı (yalnızca main):

```
run_status loop, every `minute`:
   check(): was the last check too long ago? -> count_gap (time we did not run counts as down)
            for each region from rooms::network::regions():
                 up = healthy servers > 0
                 add a row to status_days (checked +1, down +1 if down)
                 down 1st minute: open hidden incident; 2nd minute: show it; back up: close it
   count_numbers()  (part 1, the strip of the landing)
   beat(heartbeat_url)  (an outside service watches for silence)
```

Operations akışı (yalnızca main):

```
operations::run (tick = min(30 s, every)):
   every `every` (6 h): check_stores -> GitHub latest release + each store version
                                         -> update store_listings, alerts::raise/clear
   if costs_due (24 h, kept in DB): check_costs -> AWS Cost Explorer (SigV4) -> aws_costs table
admin page: GET /api/admin/operations returns overview(); POST routes edit rows and return overview()
```

## Dosyalar

### `src/site/operations.cpp` — Operations sayfası: mağaza sürümleri, AWS maliyetleri, sunucular

Bu dosyada, AWS anahtarını, "sahte" (fake) test sunucusunu ve aralıkları tutan anonim namespace içinde bir `options` struct'ı, arka plan döngüsü ile elle yapılan kontrolün birlikte çalışmasını engelleyen bir `checking` mutex'i ve küçük bir curl sarmalayıcısı bulunur. Genel API `include/ansekai/site/operations.hpp` içinde bildirilir (`ansekai::site::operations` namespace'i: `configure`, `run`, `add_routes`). GitHub'a, npm'e, Godot mağazalarına ve AWS Cost Explorer'a bağlanır; `store_listings`, `aws_costs`, `servers` tablolarına ve `site_settings` tablosunun `aws_costs_checked_at` ile `aws_costs_problem` sütunlarına yazar.

#### Dosyanın başındaki sabitler

`kTimeoutSeconds = 20` (curl zaman aşımı), `kTick = 30 s` (çalışma döngüsünün ne sıklıkta uyandığı), `kCostsByHandSeconds = 3600` (elle yapılan kontrol, AWS'ye yalnızca son sorgu bir saatten eskiyse yeniden sorar; her sorgu bir sent tutar), `kCostsHost = "ce.us-east-1.amazonaws.com"`, `kCostsTarget = "AWSInsightsIndexService.GetCostAndUsage"`.

#### `struct Settings` ve `options` değişkeni (anonim namespace)

`ansekai::site::Settings` ile aynı tür değildir. Alanlar: `key_id`, `secret` (AWS anahtarları), `fake` (boş değilse her dış çağrı bu sunucuya gider; testlerde kullanılır), `every` (mağaza aralığı, varsayılan 6 saat), `costs_seconds` (varsayılan 24 saat), `grace_seconds` (varsayılan 24 saat). `operations::configure` ile doldurulur.

#### `std::mutex checking`

`check_stores` ve `check_costs` tarafından kilitlenir. Döngünün ve bir düğmeye basışın birlikte çalışmasını engeller.

#### `struct Fetched { status, body }`

Tek bir HTTP çağrısının sonucu. `status` 0 ise "karşı tarafa ulaşılamadı" demektir.

#### `collect(data, size, count, output)`

curl'ün yazma callback'i; alınan baytları bir `std::string`'e ekler. İşlenen bayt sayısını döndürür (curl bunu ister).

#### `reach(url)`

`options.fake` boşsa URL'yi olduğu gibi döndürür. Değilse şemayı ve host'u atar, yolu koruyarak önüne sahte sunucuyu koyar. Böylece testler GitHub'a, npm'e ve AWS'ye tek bir sahte sunucudan cevap verebilir.

#### `fetch(url, header_lines = {}, body = nullptr)`

curl ile tek bir HTTP çağrısı yapar (GET, `body` verilmişse POST). Her zaman `User-Agent: Ansekai` gönderir, zaman aşımı 20 sn, `CURLOPT_NOSIGNAL`, yalnızca `http,https` protokolleri. Hiçbir şey sızmasın diye curl handle'ı ve header listesi için `unique_ptr` kullanır. curl başarısız olursa `status` 0 kalır. `latest_release`, `store_version`, `ask_costs` tarafından çağrılır. İş parçacığını bloklar.

#### `text_field(body, name)`

Bir JSON nesnesinden string alanı okur; alan yoksa ya da string değilse boş string döndürür. Aynı yardımcı modülün birkaç dosyasında tekrarlanır.

#### `trimmed(text)`

İki uçtan boşluk, sekme, CR, LF keser. (Dikkat: metin tamamen boşluksa `find_first_not_of` `npos` döndürür ve ilk `erase` her şeyi siler; ikinci `erase` boş string üzerinde çalışır, bu sorun değildir.)

#### `plain(text, extra)`

Metin boş değilse ve her karakter bir harf/rakam ya da `extra` karakterlerinden biriyse doğrudur. İsimler, sürümler ve URL parçaları için beyaz liste (white-list) kontrolüdür.

#### `part_after(url, marker, parts = 1)`

Bir adreste `marker`'dan sonra gelen kısmı, sonraki `/`, `?` ya da `#`'ye kadar alır. `parts = 2` ile iki yol parçası alır (`owner/repo` gibi). Marker yoksa ya da istenenden az parça varsa boş string döndürür. Örnek: `part_after("https://github.com/a/b/issues", "github.com/", 2)` sonucu `a/b` verir.

#### `github_repo(text)`

Yöneticinin yazdığı şeyi (`owner/repo`, tam bir GitHub adresi, `.git` ile ya da `.git` olmadan) `owner/repo` haline getirir. Sonuç tam olarak iki sade parça (harf, rakam, `-_.`) değilse boş string döndürür. `save_listing` tarafından kullanılır.

#### `version_api(kind, url)`

Bir liste türü (kind) ve herkese açık mağaza adresi verildiğinde, mağazanın sürümü söyleyen API'sinin adresini döndürür; adres bu kodun bilmediği bir adresse boş string döndürür. Türler:
- `npm`: `npmjs.com/package/<name>` adresinden (kapsamlı `@scope/name` için iki parça) `https://registry.npmjs.org/<name>` adresine; `/` karakteri `%2F` olarak kaçırılır.
- `godot_assetlib`: `godotengine.org/asset-library/asset/<id>` adresindeki rakamlardan oluşan kimlikten asset-library API'sine.
- `godot_store`: `store.godotengine.org/asset/<a>/<b>` adresinden `https://store.godotengine.org/api/v1/releases/<a>/<b>/` adresine.
- diğer her şey: URL `assetstore.unity.com/packages/` içeriyorsa `"unity"` döndürür, yoksa boş. Unity'nin API'si yoktur, bu yüzden sürümü elle yazılır.
`save_listing` (doğrulamak için) ve `check_stores` tarafından kullanılır.

#### `clean_version(version)`

Kırpar ve baştaki `v` ya da `V` harfini atar. `v1.2.3` olur `1.2.3`.

#### `compare_versions(first, second)`

İki sürümü harflere göre değil sayıya göre karşılaştırır. Soldan başlayarak parça parça karşılaştırır; bu yüzden `1.2.10` ile `1.3` karşılaştırıldığında "ikincisi büyük" (ortadaki parçalar: 2 < 3), `1.2.10` ile `1.2.9` karşılaştırıldığında "birincisi büyük" (10 > 9, metin karşılaştırması bunu yanlış yapardı) sonucu çıkar. -1, 0 ya da 1 döndürür. Sayı olmayan bir parça listeyi bitirir (yani `1.2.3-beta`, `1.2.3` gibi okunur). `stol` içinde taşmayı önlemek için her sayı 15 haneye kesilir. Eksik parçalar 0 sayılır. Bir sürümün başında rakam yoksa boş liste verir (sıfıra eşit).

#### `struct Look { version, problem }`

Bulunan bir sürüm ve bulunamadıysa insan tarafından okunabilir bir sorun metni.

#### `latest_release(repo)`

GitHub JSON accept header'ı ile `https://api.github.com/repos/<repo>/releases/latest` adresine sorar. Durum 200 ve `tag_name` bir string ise temizlenmiş etiketi döndürür. Aksi halde boş bir sürüm ve bir sorun döndürür ("GitHub couldn't be reached" ya da "GitHub answered N for the latest release of ..."). `check_stores` tarafından çağrılır.

#### `store_version(kind, api)`

Mağaza API'sine sorar ve sürümü okur: npm `dist-tags.latest` kullanır; Godot Asset Library `version_string` kullanır; Godot Asset Store bir sürüm dizisi döndürür ve (`compare_versions`'a göre) en yüksek olan kazanır, hiç yoksa "The store has no release yet" olur. 200 dışı durum bir sorun string'i verir; bilinmeyen biçim "The store answered something unknown" verir.

#### `store_name(kind)`

Mesajlar için güzel bir isim: "npm", "the Godot Asset Library", "the Godot Asset Store", aksi halde "the Unity Asset Store".

#### `check_stores(database)`

`checking` mutex'ini kilitler. `store_listings` tablosunun her satırı için (id, kind, url, github, version): her depo için GitHub'a bir kez sorar (yerel bir map'te önbelleğe alınır), Unity olmayan türler için mağazaya sorar. Unity, elle yazılan sürümü korur. `behind`, iki sürüm de biliniyorsa ve mağaza GitHub'dan eskiyse doğrudur. `problem` metni, varsa GitHub sorunudur, yoksa mağaza sorunudur. Sonra tek bir UPDATE `version`, `latest` (yenisi boşsa eski değer korunur), `problem`, `checked_at` ve `behind_since` değerlerini yazar (zaten ayarlı değilse şimdiye ayarlanır; geride değilse temizlenir). İkinci bir sorgu `grace_seconds` süresinden uzun süredir geride olan listeleri bulur ve `alerts::raise("store <id>", ...)` çağırır; diğerleri için `alerts::clear` çağrılır. `run` ve `check_now` tarafından çağrılır. Ağ çağrıları tek tek yapılır, bu yüzden çok sayıda listede uzun sürebilir.

#### `ask_costs(request)`

AWS Cost Explorer'a tek bir çağrı: `kCostsTarget` hedefiyle `kCostsHost` adresine bir `POST /`. [`aws::signed_headers`](#includeansekaisiteawshpp-ve-srcsiteawscpp-aws-çağrılarının-imzası) imzalar, `fetch` gönderir. Bölge ve servis sabittir (`us-east-1`, `ce`). Bir `Fetched` döndürür.

#### `check_costs(database)`

`checking` mutex'ini kilitler. `REGION` ile gruplanmış günlük `UnblendedCost` değerlerini, geçen ayın ilk gününden bugüne kadar, `NextPageToken` sayfalarını izleyerek ister. Satırlar bellekte (gün, bölge, tutar, birim) olarak toplanır. Herhangi bir başarısızlıkta (`status != 200` ya da JSON nesnesi yok) AWS mesajından bir `problem` metni oluşturur ve durur. Sonra bir `Transaction` içinde: sorun yoksa başlangıç gününden itibaren `aws_costs` satırlarını siler ve yenilerini ekler (`ON CONFLICT (day, region) DO UPDATE`); sorun varsa stderr'e log yazar. Her iki durumda da `site_settings` içinde `aws_costs_checked_at = now()` ve `aws_costs_problem` ayarlanır, sonra commit edilir. Yani bir başarısızlık da "kontrol edildi" sayılır ve döngü bir maliyet aralığı boyunca yeniden denemez (belirsiz: bunun kasıtlı olup olmadığı). Bölgesi olmayan servisler `global` ya da `NoRegion` olarak gelir.

#### `costs_due(database, seconds)`

AWS anahtarı ayarlı değilse yanlıştır. Aksi halde `aws_costs_checked_at` NULL ise ya da `seconds` değerinden eskiyse doğrudur. Zaman veritabanında tutulur, böylece bir yeniden başlatma AWS'ye yeniden sormaz.

#### `number(value)` ve `text_of(value)`

`number`, null olabilen bir veritabanı değerini `double` olarak okur (null ya da boşsa 0). `text_of` string'i ya da boş değeri verir. (`Value`, isteğe bağlı (optional) bir string'dir.)

#### `overview(database)`

Tüm sayfanın JSON'unu oluşturur: `listings` (`checkedAt`, `behindSince` ile tüm mağaza listeleri), `behind` (`behind_since` olan liste sayısı), `servers` (`servers` tablosunun tüm satırları; sunucunun `aws_region` değeri varsa `awsMonth` ile) ve `costs` (`configured`, `checkedAt`, `problem`, `currency`, `month`, `lastMonth`, `days` bu ayın günlük toplamları, `regions` bu ayın bölge bazlı toplamları). Aylar UTC'ye göre kesilir. Birçok küçük sorgu yapar; yazma yoktur.

#### `show(request)`

`GET /api/admin/operations`. Yalnızca yönetici; `overview` döndürür.

#### `admin_body(request, refused)`

POST route'ları için ortak başlangıç: yönetici kontrolü (404), sonra bir JSON content type ve bir JSON nesne gövdesi ister (400 `invalid_body`). Gövdeyi döndürür ya da `refused` değerini ayarlayıp hiçbir şey döndürmez.

#### `save_listing(request)`

`POST /api/admin/operations/listings`. Bir mağaza listesi oluşturur ya da düzenler. `id`, `name`, `kind`, `url`, `github`, `version` alanlarını okur. Kontroller: isim 1..100 (`invalid_name`); kind `npm`, `godot_assetlib`, `godot_store`, `unity` değerlerinden biri, URL `https://` ile başlar, en çok 500 karakter ve `version_api` bir API bulur (`invalid_url`); geçerli bir GitHub deposu (`invalid_github`); sürüm en çok 40 karakter ve sade (`invalid_version`). Bir `id` ile güncelleme yapar (UUID değilse ya da bulunamazsa 404); yazılan `version` yalnızca `unity` listeleri için saklanır (diğerleri sürümü mağazadan öğrenir). `id` olmadan ekleme yapar. `overview` döndürür. Bir sonraki bakış gerçek sürümleri doldurur.

#### `save_server(request)`

`POST /api/admin/operations/servers`. `servers` tablosunda (yöneticinin ödediği şeyler) bir satır oluşturur ya da düzenler: `name` (<=100), `provider` (<=60, zorunlu), `region` (<=60), `address` (<=200), `notes` (<=2000) için hata `invalid_server`; `monthlyCost` 0 ile 1e9 arasında bir sayı olmalı (`invalid_cost`); `currency` üç büyük harf (`invalid_currency`); `renewsOn` boş ya da `YYYY-MM-DD` biçiminde (`invalid_date`); `panelUrl` boş ya da `https://` ile başlayan, <=500 (`invalid_panel_url`); `awsRegion` boş ya da `-` ile sade, <=30 (`invalid_aws_region`). Maliyet iki ondalıkla biçimlendirilir. PostgreSQL'in reddettiği bir tarih (2026-02-31 gibi) `DatabaseError` fırlatır, bu yakalanır ve `invalid_date` olarak döndürülür. Güncelleme `id` kullanır; bulunamazsa 404. `overview` döndürür.

#### `remove(request, listing)`

`id` ile bir listeyi (`listing` doğruysa) ya da bir sunucuyu siler. Kötü bir kimlik ya da hiçbir şey silinmemişse 404. Bir liste silindiğinde `"store <id>"` uyarısını temizler, böylece silinmiş bir liste takılı kalmış bir uyarı bırakmaz. `overview` döndürür.

#### `check_now(request)`

`POST /api/admin/operations/check`. "Şimdi bak" düğmesi. `check_stores` çalıştırır, sonra `check_costs` yalnızca `costs_due(database, 3600)` doğruysa çalışır. Tüm süre boyunca bloklar. `overview` döndürür. Boş `{}` olsa bile bir JSON gövdesi gerekir (`admin_body` kullanır).

#### `operations::configure(config)`

AWS anahtar kimliğini, secret'ı, `operations_url` (sondaki `/` kaldırılır), `operations_seconds`, `costs_seconds`, `store_grace_seconds` değerlerini `options` içine kopyalar. `main` tarafından bir kez çağrılır. Config şu ortam değişkenlerinden gelir: `ANSEKAI_AWS_ACCESS_KEY_ID`, `ANSEKAI_AWS_SECRET_ACCESS_KEY`, `ANSEKAI_OPERATIONS_URL`, `ANSEKAI_OPERATIONS_EVERY`, `ANSEKAI_COSTS_EVERY`, `ANSEKAI_STORE_GRACE`.

#### `operations::run(stop)`

Kendi `jthread`'inde çalışan arka plan döngüsü. `min(30 s, every)` tick'li bir `do ... while (!wake.wait_for(...))` döngüsüdür. Her tick'te: `settings()->role == "main"` değilse atlar; mağaza aralığı geçtiyse `check_stores` çalıştırır; `costs_due` ise `check_costs` çalıştırır. İstisnalar yakalanıp yazdırılır, böylece döngü hayatta kalır. İlk turun başlangıçta hemen çalıştığına dikkat edin (`next_stores` şimdiyle başlar). Bir `do-while` içindeki `continue` koşula atlar, yani bir node yalnızca bekler.

#### `operations::add_routes(router)`

Altı route kaydeder: `GET /api/admin/operations`, `POST .../listings`, `.../listings/delete`, `.../servers`, `.../servers/delete`, `.../check`.

### `include/ansekai/site/aws.hpp` ve `src/site/aws.cpp`: AWS çağrılarının imzası

AWS bir çağrıya, gizli bir anahtarla atılmış imzayı taşıyorsa inanır: Signature Version 4. Bu dosya yalnızca header satırlarını hazırlar, çağrıyı yapan onları curl ile gönderir. `operations.cpp` onunla maliyetleri sorar, `game_mail/ses.cpp` mail atar ve kuyruğu okur. Bunun için AWS'nin bir kütüphanesi gerekmez.

#### `struct Key`, `struct Call`

`Key`, `id` ve `secret` taşır. `Call` tek bir çağrıyı anlatır: imzadaki adıyla `service` (`ce`, `ses`), `region`, `host`, `path` (verilmezse `/`; içinde kaçış gerektiren bir şey olmaz), gövdenin türü `type`, tek yolu olan servisler için `target` (diğerlerinde boş) ve `body`.

#### `signed_headers(key, call, now, method = "POST")`

`X-Amz-Date` ve `Authorization` satırlarını, çağrıda varsa `Content-Type` ve `X-Amz-Target` satırlarını döndürür. Adımlar: zaman damgası, canonical request (metot, yol, alfabe sırasıyla header'lar, gövdenin SHA-256'sı), imzalanacak metin ve bu gün, bölge ve servis için anahtar: `AWS4+secret -> day -> region -> service -> aws4_request`, arka arkaya HMAC. İmza `now` çevresindeki birkaç dakika için geçerlidir, bu yüzden her çağrıda yeniden atılır. Anonim yardımcılar `bytes_of` (hex'ten ham bayta) ve `hmac` (ham bayt olarak HMAC-SHA256) adımları zincirler.

### `src/site/plan_requests.cpp` — hesaplar yöneticiden plan ister

Bir hesap bir form doldurabilir (tür bireysel ya da şirket, isim, plan, amaç, mesaj). Yönetici listeyi görür ve onaylar (bu, `billing::give_plan` ile N ay boyunca planı hediye olarak verir) ya da reddeder. Tablo: `plan_requests`. Kısmi bir unique index, kullanıcı başına tek bir `pending` isteğe izin verir (insert `ON CONFLICT (user_id) WHERE status = 'pending'` kullanır).

#### Sabitler

`kPageSize = 50`, `kNameMax = 120`, `kPurposeMax = 500`, `kMessageMax = 2000`.

#### `text_field`, `trimmed`

Diğer dosyalardaki aynı küçük yardımcılar. Buradaki `trimmed` her iki uçta `std::isspace` kullanır.

#### `askable(plan, current)`

Plan istenebiliyorsa doğrudur: satılıyordur (`auth::sellable_plan`) ve ücretlidir, hesap sınırsız planda değildir, herkes de sınırsız değildir ve plan şimdikinin üstündedir (`auth::plan_rank`; bilinmeyen biri her planın altındadır). Gereksiz istekleri ya da daha ucuz bir plan istemeyi engeller. Admin yerine ücretli ve yaşayan herhangi bir planı verebilir, satılsa da satılmasa da.

#### `request_json(row, at = 0)`

Bir isteğin JSON'unu, `at` indeksinden başlayan sütunlardan oluşturur: `id, kind, name, company, plan, purpose, message, status, createdAt, decidedAt` (karar verilmediyse null).

#### Makro `ANSEKAI_REQUEST_ROW`

Sorgularda kullanılan sütun listesi: `r.id ... r.status` ve ISO UTC string olarak iki zaman. `request_json` ile eşleşir. Sorgu tabloya `r` takma adını (alias) vermelidir.

#### `mine(request)`

`GET /api/plan-requests`. Oturum açmış bir kullanıcı gerekir (401). `{open: settings.plan_requests, request: latest request or null}` döndürür. Plan sayfaları düğmeyi ve durumu göstermek için bunu kullanır.

#### `ask(request)`

`POST /api/plan-requests`. Oturum açma gerekir (401), `plan_requests` anahtarı açık olmalı (403 `plan_requests_closed`), bir JSON nesnesi (400). Doğrulama: kind `individual` ya da `company` (`invalid_kind`); isim ve, şirket için, şirket adı boş değil ve <=120 (`invalid_name`); `askable` bir plan (`invalid_plan`); amaç 1..500 ve mesaj <=2000 (`invalid_text`). Tek bir `INSERT ... ON CONFLICT ... DO UPDATE ... RETURNING (xmax = 0), ...`: `xmax = 0`, satırın yeni eklenip eklenmediğini gösteren bir PostgreSQL hilesidir (yeniyse doğrudur). Yeniyse: e-postası olan her yöneticiye hesabın e-postasını, türü ve planı söyleyen bir mail gider (`mail::templates::kPlanRequested`). Ad, şirket ve metinler başvuranın sözleridir, admin tarafındaki sayfada kalır: sitenin maili yalnızca kendi sözünü söyler. Yalnızca bekleyen bir isteği güncellediyse: mail yok (yöneticinin gelen kutusunu doldurmamak için). Yeni için 201, değişiklik için 200 döndürür, `request` ile birlikte. E-posta formdan değil, hesaptan gelir.

#### `list(request)`

`GET /api/admin/plan-requests?status=&page=`. Yalnızca yönetici. Status `pending`, `approved` ya da `rejected` olmalı (varsayılan `pending`). `more` değerini öğrenmek için 51 satır alır, fazlalığı atar. Her öğe, `users` ile yapılan bir join'den `email`, `currentPlan`, `userId` ekler. Üç durum için `counts` de döndürür. Sayfa 0'dan başlayan bir sayıdır.

#### `decide(request)`

`POST /api/admin/plan-requests/decide`; `id`, `decision` (`approve` ya da `reject`) ve onay için isteğe bağlı `plan` ile `months` alır. Hatalar: 400 `invalid_request` / `invalid_decision`, 404 `request_not_found`, 409 `already_decided`. Reddetme: durumu `rejected` yapar ve `decided_at` ayarlar, kullanıcıya `kPlanRequestRejected` maili gönderir. Onaylama: plan varsayılan olarak istenen plandır (yönetici başka bir plan verebilir), months 1 ile `billing::kMaxGiftMonths` (120) arasında bir tamsayıdır, plan `askable(plan, "")` ile kontrol edilir; bu kontrolden geçemeyen bir plan ya da eksik ya da tamsayı olmayan `months` 400 `invalid_gift` verir; sonra `billing::give_plan(database, user, plan, months, admin->id)` çağrılır. Sonuç `Done` değilse 409 `not_above` (plan, hesabın sahip olduğunun üstünde değil) ya da 400 `invalid_gift` verir. Başarıda istek, gerçekten verilen planla `approved` olur. Kullanıcı bunu billing'in normal plan değişikliği akışı üzerinden öğrenir, bu dosyadan değil. Hediye ve durum güncellemesi tek bir transaction içinde değildir (belirsiz: `give_plan`'ın kendi transaction'ı olup olmadığı).

#### `add_plan_request_routes(router)`

`GET`/`POST /api/plan-requests`, `GET /api/admin/plan-requests`, `POST /api/admin/plan-requests/decide` route'larını kaydeder.

### `src/site/pre_registrations.cpp` — bekleme listesi

`settings.pre_registration` açıkken kayıt olmak (e-posta/şifre ya da Google) bir `users` satırı oluşturmaz. `pre_registrations` tablosunda bir satır oluşturur (durum `pending`). Yönetici onaylar (hesap o anda oluşturulur) ya da reddeder. Bir game jam'in koduyla gelen beklemez: `auth/routes.cpp` önce `jams::opened_by`'a (bkz. [Kodlar](../backend-jams/part-1.md#kodlar)) ve `turned_away`'e sorar, sonra `users` satırını ve jam'deki yerini hemen oluşturur. Bu dosyanın dışındaki çağıranlar: `auth/routes.cpp`, `pre_register`, `pre_registration_state`, `pre_register_google`, `turned_away` ve `close_request` fonksiyonlarını çağırır.

#### Sabit

`kPageSize = 50`.

#### `text_field`

Başka yerlerdeki aynı yardımcılar.

#### `waiting(email)`

Kayıt sayfasına "listedesiniz" diyen 202 cevabını `{"preRegistration": {"email", "status": "pending"}}` oluşturur.

#### `list(request)`

`GET /api/admin/pre-registrations?status=&page=`. Yalnızca yönetici; plan istekleriyle aynı sayfalama örüntüsü (51 satır, `more`, `counts`). Her satır `id, email, displayName, method` (`google_id` varsa `google`, yoksa `email`), `status`, `createdAt`, `decidedAt` gösterir.

#### `decide(request)`

`POST /api/admin/pre-registrations/decide`; `id` ve `decision` alır. Yönetici kontrolü JSON ayrıştırmadan sonra gelir (yani gövde yönetici olmayanlar için bile ayrıştırılır; zararsızdır). Satır yoksa 404 `request_not_found`.
- Reddetme: zaten `approved` ise 409 `already_approved` verir (hesap mevcut; onun yerine o hesabı askıya alın ya da silin). Aksi halde durum `rejected`, `decided_at`, mail `kPreRejected`. Şifre hash'i kalır, böylece yönetici fikrini değiştirebilir. Reddedilen bir e-posta yeniden istekte bulunamaz (`pre_register` bunu reddeder).
- Onaylama: zaten onaylıysa `{}` döndürür (idempotent). Google isteği için `auth::google_user(...)` çağırır; `EmailTaken` 409 `email_taken` verir. Şifre isteği için kayıtlı hash ile doğrudan `users` tablosuna ekler; unique ihlali 409 `email_taken` verir, diğer veritabanı hataları yeniden fırlatılır. Ne Google kimliği ne de şifre hash'i varsa 409 `ask_again`. Sonra `approved` ayarlar, `password_hash` değerini temizler (NULL), `decided_at` ayarlar, `kPreApproved` maili gönderir. Insert ve durum güncellemesi tek bir transaction içinde değildir.

#### `pre_register(database, email, display_name, password_hash)`

`site.hpp` içinde bildirilmiştir. E-posta kontrol edildikten sonra kayıt route'u tarafından çağrılır. Bu e-postaya sahip bir kullanıcı zaten varsa: 409 `email_taken`. Bu e-posta için bir istek `rejected` olmuşsa: 403 `pre_registration_rejected`. Aksi halde satırı upsert eder (`ON CONFLICT (email)`: daha yeni ismi ve hash'i alır, `pending` durumuna döner, `created_at` değerini yeniler; yani onaydan sonra silinen bir hesap yeniden istekte bulunabilir). `kPreRegistered` maili gönderir. `waiting(email)` döndürür. Şifre hash'ini çağıran üretmiştir; düz şifre buraya asla gelmez.

#### `pre_register_google(database, google_id, email, display_name)`

Google ile giriş için aynısı. E-posta ya da google kimliğine göre arar; reddedilmişse `"rejected"` döndürür. Aksi halde upsert eder (`ON CONFLICT (email)`: `google_id` ayarlar, durum `pending`, `decided_at` temizlenir; `pre_register`'ın aksine `created_at` yenilemez ve eski bir `password_hash`'e dokunmaz) ve mail gönderir. `"pending"` döndürür. Çağıran bunları `pre_registration_rejected` / `pre_registration_pending` hatalarına çevirir.

#### `turned_away(database, email, google_id = "")`

Yönetici bu e-postanın, ya da verilmişse bu Google kimliğinin bir isteğini reddettiyse true. Bir game jam'in kodu, ona sahip herkese kapıyı açar, ama yöneticinin geri çevirdiğine açmaz.

#### `close_request(database, email)`

Hesap istekten başka bir yolla oluşturuldu, artık kimsenin o isteğe karar vermesi gerekmez: bu e-postanın `pending` isteği `approved` olur, `password_hash` değeri temizlenir ve `decided_at` ayarlanır. Mail gitmez. Reddedilmiş bir istek olduğu gibi kalır. Şifreyle ya da Google ile hesap oluşturan her kayıttan sonra çağrılır.

#### `pre_registration_state(database, email, password)`

Bir giriş başarısız olduğunda çağrılır. O e-posta için onaylanmamış bir istek varsa ve verilen şifre kayıtlı hash'iyle eşleşiyorsa (`auth::verify_password`), durumunu döndürür (`pending` ya da `rejected`); aksi halde boş döndürür. Bu sayede durumu yalnızca istekte bulunan öğrenir, yanlış bir şifre hiçbir şey öğrenmez. Google isteklerinin hash'i yoktur, bu yüzden burada her zaman boş döner.

#### `add_pre_registration_routes(router)`

`GET /api/admin/pre-registrations` ve `POST /api/admin/pre-registrations/decide` route'larını kaydeder.

### `src/site/site.cpp` — bellekteki ayarlar, gate, kurulum ve yönetici ayarları

Bu çekirdek dosyadır. Ayarların kopyasını tutar, bu sunucunun hangi isteklere cevap vereceğine karar verir ve ilk çalıştırma kurulumuna ve yönetici ayar route'larına sahiptir.

#### Sabitler

- `kSessionCookie = "ansekai_session"`: giriş cookie'sinin adı.
- `kAdminHeader = "X-Ansekai-Admin"`: yönetici tarafı gizli yolunu bu header içinde gönderir.
- `kMinUsername = 3`, `kMaxUsername = 32`, `kMinPassword = 8`, `kMaxPassword = 128`.
- `kMaxContent = 120 * 1024`: en büyük site içeriği JSON'u.
- `kAdminPathBytes = 8`: yönetici yolu için rastgele baytlar (16 onaltılık harf).
- `kMaxDocsUrl = 300`: en uzun docs ya da heartbeat adresi.
- `kSiteWait = 10`, `kAuthWait = 120`: flood yapan bir adresin beklediği saniyeler (giriş yolları daha uzun bekler).
- `kAuthPaths`: kendi daha sıkı sınırı olan 11 yol öneki (login, register, forgot, reset, account email, setup, admin second factor, admin unlock, admin confirm, admin alerts test, `/oauth/`).
- `kGamePaths`: oyunlara ait 10 önek (`/api/players/`, `/api/link/`, `/api/data/`, `/api/realtime/`, `/api/plugins/call`, `/api/storage/`, `/api/socket`, `/api/rooms/`, `/api/cache/`, `/api/content`). Özel bir sitede ve node'larda açık kalırlar ve site flood sınırı yerine oyun geliştiricisinin koyduğu sınırları izlerler.

#### `mutex` ve `current`

`current`, `mutex` ile korunan bir `shared_ptr<const Settings>`'tir (varsayılanlarla başlar). Okuyucular işaretçiyi kopyalar; yazıcılar onu değiştirir.

#### `loopback(address)`

`127.*`, `::1`, `::ffff:127.*` için doğrudur.

#### `text_field(body, name)`, `valid_username(name)`, `known_language(language)`

`valid_username`: harf, rakam, `_`, `-`, `.` karakterlerinden oluşan 3..32 karakter. `known_language`: yalnızca `en` ya da `tr`.

#### `settings_json(settings, local)`

Ayarların herkese açık JSON'u: `setup`, `local`, `language`, `public`, `landing`, `signIn`, `signUp`, `role`, `unlimited`, `preRegistration`, `planRequests`, `docsUrl`, `legal` (ayrıştırılmış JSON), `content` (ayrıştırılmış JSON), `hero` (`hero::shown()`, başlığın arkasındaki sahnelerin sırası ve gösterilenleri), `plans` (satılan planların `auth::plans_json` hali, fiyata göre). Gizli bilgiler asla içinde yoktur.

#### `regions(request)`

`GET /api/site/regions`. `{regions: rooms::network::regions(db)}` döndürür: her bölgenin kaç sunucusu olduğu ve kaçının cevap verdiği. Ziyaretçinin tarayıcısı her bölgenin probe'unu kendisi pingler.

#### `site_info(config, request)`

`GET /api/site` (bloklamaz). Ön yüz bunu her ziyaretçi için sorar. Kurulumu yapılmış bir node yalnızca `{setup, local, public:false, role:"node"}` cevabını verir. Kurulmamış ya da herkese açık olmayan bir sunucudaki, yerel olmayan bir ziyaretçi yalnızca `setup` ve `public:false` öğrenir. Diğer herkes `settings_json` alır, kurulum bitene kadar ayrıca `setupToken`: kurulum `install.sh`'ın kodunu soruyor mu. (Gate bu yola her zaman izin verir.)

#### `setup(config, request)`

`POST /api/setup`: ilk çalıştırma sihirbazı. Bir JSON nesnesi, henüz kurulmamış bir sunucu ve yerel bir istek gerekir (aksi halde 404). `config.setup_token` ayarlıysa `token` alanı onunla aynı olmalıdır (`same_text`), main için de node için de: değilse 403 `wrong_setup_token`. `role` `main` (varsayılan) ya da `node`'dur. Bir node `network::setup_node(body, config)` çağırır (dil bilinen bir dil olmalı). Bir main için: `main` ya da `node` olmayan bir `role` reddedilir (gövdede bir `region` alanı varsa 400 `invalid_region`, yoksa `invalid_request`; ortak tek bir kontrolün tuhaflığı); isteğe bağlı bir `region`, `network::clean_region` ile bir şeye temizlenmelidir (`invalid_region`); kullanıcı adı geçerli (`invalid_username`); şifre 8..128 (`invalid_password`); normalleştirilince boş olmayan bir e-posta (`invalid_email`); bilinen bir dil ve boolean `public` ile `landing`, isteğe bağlı boolean `unlimited` ve `takesGames` (aksi halde `invalid_request`). Sonra bir `Transaction` içinde: `UPDATE site_settings SET setup_done = true ... WHERE setup_done = false RETURNING id` (bu, iki açık kurulum penceresinin ikisinin birden kazanamamasını sağlar; kaybeden 404 alır), rastgele bir `admin_path` üretir, yöneticiyi oluşturur (`auth::create_admin`; kullanıcı adı alınmışsa 409 `username_taken`), `network::create(database, config, region, takes_games)` çağırır (bu sunucuda yeni oyun açılsın mı, söylenmediyse evet), commit eder ve ayarları yeniden yükler. Commit'ten sonra `auth::send_code(... kEmail ...)` ile bir e-posta kodu gönderir (e-posta yalnızca kod geri geldiğinde kaydedilir; mail sunucusu yoksa kod log'a gider) ve ekstra `code: {ticket, email}` ile birlikte `auth::signed_in(config, admin, 201)` döndürür. Yönetici hemen oturum açmış olur.

#### `admin_state(request)`

`GET /api/admin/state`. Yalnızca yönetici. `settings_json` artı satılmayanlar dahil yaşayan bütün planlarla `plans`, `adminPath`, `region`, `nodeName`, `heartbeatUrl` ve `nameLocked` (bu sunucudan başka herhangi bir üye varsa doğru, çünkü üyeler bu sunucuyu adıyla tanır).

`admin_of` değil `admin_before_second_step` kullanır ve cevaba `secondStep` ekler: yalnız kural açıkken ve bu adminin TOTP'si yokken false. Panel o zaman ikinci adım kurulumundan başka bir şey göstermez.

Bu oturumun admin tarafı kapalıyken cevap yalnız `critical::locked_state`'tir: `locked`, `needs`, gizlenmiş `email`, `language` ve `adminPath`. Açıkken `locked: false` ve `gate` vardır; `gate`, bu sunucunun şifreyi ve iki kodu hiç isteyip istemediğini söyler. `ANSEKAI_ADMIN_SECOND_STEP=false` ile false'tur: o zaman panelin kilitleyecek bir şeyi yoktur.

#### `web_address(body, name, current)`

Bir URL ayarını okur. Alan yoksa: `current` korunur. String değilse, 300'den uzunsa, `http://` ya da `https://` ile başlamıyorsa (boş değilse) ya da boşluk, sekme, CR, LF, `<`, `>`, `"` içeriyorsa: hiçbir şey döndürmez (çağıran reddeder). Boş string ayarı temizler.

#### `admin_legal(request)`

`POST /api/admin/legal`. Yalnızca yönetici. `name` (<=200), `address` (<=500), `country` (<=80), `email` (normalleştirilir; verilmiş ama geçerli değilse `invalid_legal`) alanlarını okur. `legal` JSON'unu `site_settings` içine kaydeder, yeniden yükler, onu döndürür. Hukuki sayfalar ve Paddle bunu kullanır. (Kabul kaydı yardımcıları `legal.cpp` içindedir, bölüm 1.)

#### `admin_settings(request)`

`POST /api/admin/settings`. Yalnızca yönetici. Zorunlu: `language` (en/tr) ve dört boolean `public`, `landing`, `signIn`, `signUp`. İsteğe bağlı (atlanırsa mevcut değer korunur): `unlimited`, `preRegistration` (boolean'lar), `docsUrl`, `heartbeatUrl` (`web_address` üzerinden; hatalar `invalid_docs_url`, `invalid_heartbeat_url`). Tek bir UPDATE her şeyi yazar, sonra `load`. `unlimited` değiştiyse, her kullanıcı için: `account_revision + 1` (böylece her üyenin hesap kopyası yenilenir), `games::enforce_game_limit` (yeni plan sınırının üstündeki oyunlar kilitlenir, sınırlar kaldırıldıysa serbest bırakılır) ve `loops::apply_plan` (buradaki loop'lar yeni planı izler). Bu döngü çok kullanıcıda ağırdır. `{}` döndürür. Güncellemenin, kullanıcı başına döngüyle bir transaction içine alınmadığına dikkat edin.

#### `admin_content(request)`

`POST /api/admin/content`. Yalnızca yönetici. Gövde `{content: {...}}`, bir nesne olmalı; dump'ı 120 KB'tan büyükse 413 `content_too_large`. `site_settings.content` içine kaydeder, yeniden yükler. Landing metni oradan okunur.

#### `site_limit`, `auth_limit`, `public_origin`

Dakika başına sınırları tutan atomic'ler (varsayılan 3000 ve 30, `add_routes` içinde config'ten ayarlanır) ve herkese açık origin string'i (sunmadan önce bir kez ayarlanır).

#### `origin_of(url)`

Bir URL'nin şema ve host kısmını küçük harfle döndürür: `https://example.com/panel` olur `https://example.com`.

#### `foreign_session(request)`

Bir şeyi değiştirebilen bir istek (GET/HEAD/OPTIONS dışında) oturum cookie'sini taşıyor ama `Origin` header'ı herkese açık origin olmayan bir değerse doğrudur. Bir tarayıcının cookie'sini kullanan siteler arası istekleri engeller. `Origin`'i olmayan bir program engellenmez (zaten oturumu yoktur).

#### `limited(request)`

Flood sınırı. `kAuthPaths` içindeki yollar için auth sınırını, aksi halde site sınırını seçer. Tek kural: aynı IP, 60 saniyelik pencere, en çok sayı, bekleme süresi 10 sn ya da 120 sn. Statik bir `limits::Limiter` kullanır. Reddedilirse gövdede `retryAfter` ve bir `Retry-After` header'ı ile bir hata döndürür.

#### `site::load(database)`

`site_settings` tablosunun tek satırını (35 sütun) yeni bir `Settings` içine okur, eş (peer) taşımasını ayarlar (`network::peers::set_transport`, bilinmiyorsa varsayılan Http), `auth::set_everyone_unlimited(unlimited && role == "main")` ayarlar (yalnızca main karar verir; node'lar planları main'den öğrenir), ana sayfanın sahneleri için `hero::load` çağırır (onların kendi bellek kopyası vardır) ve `current` değerini mutex altında değiştirir. `ready_mail` ve `ready_mail_...` sütunları `Settings` içinde değildir: onları `game_mail/post.cpp` kendisi okur ve yazar. Tabloda satır yoksa döner ve eski kopyayı korur. Başlangıçta ve neredeyse her ayar değişikliğinden sonra birçok modül (network, billing, setup) tarafından çağrılır.

Sır kolonları (`network_secret`, `gossip_key`, `ticket_private`, `member_secret`, `member_private`, `scylla_password`) ve `alerts` burada `secrets::open` ve `secrets::open_alerts` ile açılır, böylece bellekteki `Settings` kopyası düz değerler tutar.

#### `site::admin_of(request)`

Oturum açmış yönetici kullanıcıyı yalnızca şu durumda döndürür: kurulum tamamlanmıştır, `admin_path` boş değildir, `X-Ansekai-Admin` header'ı `admin_path` ile aynı uzunlukta ve aynı baytlardadır (`CRYPTO_memcmp` ile karşılaştırılır, sabit zamanlı) ve `auth::request_user`, `is_admin` olan bir kullanıcı bulur. Aksi halde hiçbir şey. Bu modüldeki ve başka birçok yerdeki her yönetici route'u bunu kullanır.

İkinci adım zorunlu olduğundan beri önce `admin_before_second_step` çağrılır; `second_step_required` true ise ve `auth::second_factor::required(database, admin->id)` adminin TOTP'si olmadığını söylüyorsa hiçbir şey dönmez (yani her yerde 404). Sonra `auth::admin_session` bu oturumun admin tarafını açtığını söylemelidir.

#### `site::admin_before_unlock(request)`

Son denetimi olmayan `admin_of`: adminin her şeyi var, oturumu admin tarafını henüz açmadı. Yalnız `critical.cpp`'nin onu açan ve kilitleyen route'ları kullanır.

#### `site::admin_before_second_step(request)`

`admin_of`'un ikinci adım kuralı olmayan kontrolleri: kurulum bitmiş, `X-Ansekai-Admin` başlığı `admin_path`'e eşit (sabit zamanlı) ve `is_admin` olan giriş yapmış kullanıcı. İkinci adım route'ları (`auth/second_factor.cpp`) ve `admin_state` kullanır; ikinci adımı olmayan adminin okuyabildiği tek admin cevapları bunlardır.

#### `site::set_second_step_required(required)`

`second_step_required` bayrağını saklar (`std::atomic<bool>`, başlangıçta true). `main.cpp` bunu `config.admin_second_step`'ten ayarlar. `site::second_step_required()` onu okur: kapalıyken kilit açma ve kritik işlerin kodları da kapalıdır.

#### `site::settings()`

Mevcut `shared_ptr<const Settings>` değerini mutex altında döndürür.

#### `site::is_local(request)`

Eş (peer) bir loopback adresiyse ve `http::from_frontend(peer, request)` doğruysa doğrudur (ön yüz kendini bir secret ile kanıtlar). Ön yüz secret'ı olmayan bir loopback bağlantısı yerel değildir; bu, aynı makinedeki bir proxy'nin her ziyaretçiyi yerel gibi göstermesini engeller.

#### `site::gate(request)`

Dosyanın en önemli fonksiyonu; `router.set_gate` ile ayarlanır, ayrıca `storage/routes.cpp` tarafından kendi yolu için de çağrılır. Sırasıyla:
1. `/metrics` geçer (kendi token kontrolü vardır).
2. `foreign_session` 403 `foreign_origin` verir.
3. `homes::games_differ` isteğin iki oyun adlandırdığını söylüyorsa, `/api/game` ya da `/api/game/...` 400 `game_mismatch` verir.
4. Bir oyun yolu, ağ yolu (`/api/network/`), yerel ya da `/api/site` değilse: `limited` uygulanır.
5. Bu yapının okuyamadığı bir protokol sürümü belirten bir üye çağrısı (bir ağ yolu ya da `X-Ansekai-Ticket` taşıyan bir istek) en eski ve en yeni sürümlerle birlikte 426 `protocol_unsupported` alır. Hiçbir sürüm belirtmeyen bir çağrı daha sonra imzasına göre değerlendirilir.
6. Kurulumu yapılmış bir node'da: yalnızca oyun yolları, ağ yolları, aynı oyun için ticket'lı panelin oyun route'ları, `/api/site`, `/api/mail/choices` ve `/api/mail/tester` geçer; geri kalan her şey 404.
7. Oyunu başka yerde barındırılan bir oyun yolu `homes::misdirected` cevabını alır (istemciye nereye gideceğini söyler).
8. Kurulmuş herkese açık bir site geçer.
9. Yerel bir istek ya da `/api/site` geçer.
10. Aksi halde: kurulmamışsa ya da oyun/ağ yolu değilse 404; değilse geçer. `/api/mail/choices` da burada geçer: bir oyunun postasının altındaki bağlantıdır ve postayı alan kişi onu o oyunun home'unda açar, site özel olsa da. Birine deneme maili isteyip istemediğini soran mailin bağlantısı `/api/mail/tester` da öyle geçer.
404, var olmayan bir route'unkiyle aynıdır, bu yüzden özel bir sunucu hiçbir şey göstermez.

#### `site::add_routes(router, config)`

Sınırları ve herkese açık origin'i saklar, sonra `GET /api/site`, `GET /api/site/regions`, `POST /api/setup` (o ve `GET /api/site`, `config`'i referansla yakalar, yani config router'dan uzun yaşamalıdır), `GET /api/admin/state`, `POST /api/admin/settings`, `/api/admin/legal`, `/api/admin/content` route'larını kaydeder ve `hero::add_routes` çağırır (bölüm 1).

### `include/ansekai/site/critical.hpp` ve `src/site/critical.cpp`: admin tarafının kapısı

#### `kTable`
`/api/admin/` altındaki her POST route'u, `Kind` değeriyle: `Plain` (açık admin tarafı yeter), `Critical`, ya da `asks(body, settings)` fonksiyonuyla `Sometimes`; sitenin ayarları kimin girebileceğini değiştirdiğinde olduğu gibi. Kritik olanın sözleri için bir fonksiyonu vardır. Planlarınki `describe` üzerinden `billing/plan_routes.cpp`'den gelir.

#### `describe(path, words)`
Şeylerini daha iyi bilen bir modül, yollarından birinin sözlerini kendi `add_routes`'unda verir. Fonksiyon veritabanını, gövdeyi ve sitenin Türkçe konuşup konuşmadığını alır. İlki işin adını söyleyen bir satır listesi döndürür, ya da işin vereceği hatayı (`std::unexpected(error_response(404, "plan_not_found"))`).

#### `in_quotes(text)`
İsteğin bir metni, sözlerin içinde: tek satır, 200 harf, tırnak içinde, kendi tırnakları ve görünmeyen işaretleri olmadan.

#### `check_routes(router)`
`main.cpp` bütün route'lar eklenince bir kez çağırır. Bir şeyi değiştiren ama tabloda olmayan, ağ thread'inde çalışan, kritik olup gövdesini akıtan ya da sözleri olmayan bir admin route'u için ve route'u olmayan bir tablo satırı için fırlatır; sunucu başlamaz.

#### `guard(request)`
Router her blocking ve akış handler'ından önce ona sorar. Admin tarafının POST'u olmayanı, sıradan olanı ve ikinci adım zorunlu değilken her şeyi bırakır. Gerisi için: açık bir admin tarafı yoksa 404, nesne olmayan bir gövdeye 400, 409 `admin_email_required`. `X-Ansekai-Confirm` yoksa sözlerle 403 `confirm_required`, ya da işin hatası. Varsa `take_ticket` karar verir. `/api/admin/settings` ve `/api/admin/setup` sitenin açılıp kapanan bütün ayarlarını birden yazar, bu yüzden bu ikisinin sözleri bir kez daha yapılır: bu arada başkası birini değiştirdiği için postadakiler değillerse cevap 409 `confirm_changed` olur ve hiçbir şey geri çevrilmez. Handler'dan sonra cevap 300'ün altındaysa her admin `admin_done` alır, log'da her durumda bir satır olur.

#### `open_ticket(...)`, `take_ticket(...)`, `spent(...)`
Bir `admin_confirms` satırı ve postası; ve dönüş yolu. `open_ticket`, adminin postalarını kendi kilidi altında sayar (`line_up`): on dakikada beş. `take_ticket` bir şey karşılaştırmadan önce tek bir ifadeyle bir deneme alır, sonra hesaba, oturuma ve epoch'a (410 `code_expired`), özete (409 `confirm_changed`), koda (401 `wrong_code`) bakar ve satırı kullanıldı diye işaretler; bunu iki istekten yalnız biri yapabilir. Artık hiçbir şey açmayan bir bilet `spent`'e gider: iş yapıldıktan sonra cevabı kaybolabilir, bu yüzden aynı hesabın ve oturumun aynı isteği, biletin ömrü boyunca 409 `confirm_done` duyar, başka her şey 410 `code_expired`.

#### `unlock`, `unlock_code`, `lock`, `confirm`
Dört route. `unlock`, giriş ikisini az önce vermediyse `second_factor::ask`'a sorar, sonra bir kod postalar; e-postası olmayan admin hemen içeridedir. `confirm` önce sözleri yapar ve postaya yer arar, böylece olmayacak bir şey uygulamanın bir kodunu harcamaz.

#### `renew_code(database)`
`ansekai --admin-code` için: en yeni açık bilete yeni bir kod, sözleri, hesabı ve zamanıyla.

### `src/site/status.cpp` — durum sayfası ve dakikalık kontrol

Herkese açık "status" şeridini (90 gün, çalışma süresi, olaylar) ve yönetici olaylar sekmesini doldurur. Tablolar: `status_days` (region, day, checked, down), `incidents` (kind outage/maintenance/notice, elle yapılanlar için boş ya da otomatikler için `region_down`/`stopped` olan `cause`, title, body, region, started_at, ended_at, hidden) ve `site_settings.status_checked_at`.

#### Sabitler

`kDownToOpen = 2` (kesintinin görünmesi için bir bölgenin üst üste kaç dakika kapalı olması gerektiği; kaçırılmış tek bir gossip atışı kesinti sayılmaz), `kGapToCount = 3` (kontrol edilmeyen sürenin kapalı sayılması için kontrolsüz geçmesi gereken dakika), `kDays = 90`, `kMaxTitle = 120`, `kMaxBody = 4000`, `kHeartbeatSeconds = 5`.

#### `text_field`

Aynı yardımcılar.

#### `count_gap(database, region, from, minute)`

Bu sunucu bir süre çalışmadığında (yeniden başlatma ya da çökme), eksik dakikalar bu sunucunun bölgesi için kapalı sayılır. Boşluktaki her gün için `status_days` içine ekler ya da ona ilave eder (`generate_series`, dakikalar = saniye / dakika uzunluğu, gece yarısı sınırlarında kesilir) ve `from` ile şimdi arasında bir `incidents` satırı ekler (`outage`, cause `stopped`). `check` tarafından çağrılır.

#### `ignore(...)`

Gövdeyi atan curl yazma callback'i.

#### `beat(url)`

Heartbeat URL'sine 5 saniye zaman aşımıyla GET; cevap yok sayılır. Bir dış servis sessizliği izler. Hatalar sessizdir.

#### `check(database, down_for, minute)`

Bir dakikalık iş. `status_checked_at` değerini okur; 3 dakikadan eskiyse (`kGapToCount * minute`) bu sunucunun bölgesi için `count_gap` çağırır. Önce `gossip::health()` tarafından henüz listelenmeyen üyelerin bölgelerini toplar (yeni açılmış bir main üyelerini bir worker üzerinde okur): böyle bir bölge açık değilse o dakika atlanır, kapalı değil bilinmiyordur, böylece main'in yeniden başlaması kesinti açmaz. `rooms::network::regions` içindeki her bölge için: `up`, `healthy > 0` demektir; bugünün `status_days` satırına bir `checked` (ve `up` değilse bir `down`) ekler. Açıksa: `down_for[name] = 0` olur ve açık bir `region_down` olayını kapatır. Kapalıysa: ilk kapalı dakika gizli bir olay açar (yalnızca açık olan yoksa); `kDownToOpen` dakikada olay gizlilikten çıkarılır, böylece durum sayfası onu gösterir. Son olarak `status_checked_at = now()`. `down_for`, yalnızca döngünün belleğinde tutulan bir map'tir (yeniden başlatmada kaybolur; olay satırları kalır).

#### `incident_json(row)` ve `kIncidentColumns`

Bir olayın JSON'u ve eşleşen sütun listesi (zamanlar UTC ISO). Açıksa `endedAt` null.

#### `status(request)`

`GET /api/site/status`. Son 90 gün için günlük `checked` ve `down`, genel `uptime` (kesir, ya da hiç kontrol yoksa null), görünür olaylar (gizli olmayan, 90 gün içinde bitmiş ya da hâlâ açık, 30 gün sonrasından önce başlamış, yani yakın gelecekteki planlı bakım da görünür; en yenisi önce, en çok 200), `outages` sayısı, `longestSeconds` ve `operational` (başlamış görünür açık bir kesinti yok) döndürür. Herkese açık (yönetici kontrolü yok).

#### `admin_list(request)`

`GET /api/admin/incidents`. Yalnızca yönetici. Tüm olaylar (açık olanlar önce, en yenisi önce, 200) ve `unexplained`: hiçbir olayın kapsamadığı kapalı dakikaları olan günler (her dakikanın bir olay açmasından önceki dönemden kalanlar). Yönetici bunları açıklar ya da temizler.

#### `admin_save(request)`

`POST /api/admin/incidents/save`. Yalnızca yönetici. Alanlar `id`, `kind` (`outage`/`maintenance`/`notice`, `invalid_kind`), `title` (<=120), `body` (<=4000), `region` (<=80) (`too_long`), `startedAt`, `endedAt` (string ya da null, aksi halde `invalid_time`), `hidden`. `id` yoksa: oluşturur (başlık ve başlangıç zorunlu, `title_and_start`), id ile 201. `id` varsa: bir UUID olmalı; title, body ve hidden her zaman güncellenir; kind, region, başlangıç ve bitiş yalnızca elle yapılmış olaylar için (cause boş) güncellenir, çünkü "sunucunun gördüğü, gördüğü gibi kalır". Elle yapılmış bir olayda `endedAt` olmayan bir güncelleme `ended_at` değerini yeniden NULL yapar (yeniden açar) ve boş bir `startedAt` eski başlangıcı korur. 404 `incident_not_found`. PostgreSQL'in reddettiği bir zaman 400 `invalid_time` verir.

#### `admin_change(request, remove)`

Bir olayı `id` ile kapatır (`ended_at = COALESCE(ended_at, now())`) ya da siler. Yoksa 404.

#### `admin_clear_day(request)`

`POST /api/admin/incidents/clear-day`. `status_days` içinde bir bölge ve gün için `down = 0` yapar (kesinti olmayan bir test ya da sunucu taşıma). 404 `day_not_found`; kötü bir tarih 400 verir.

#### `site::run_status(stop, minute)`

Kendi iş parçacığındaki döngü: her turda, kurulumu yapılmışsa ve rol `main` ise `check`, `count_numbers` ve (heartbeat URL'si ayarlıysa) `beat` çalıştırır; istisnalar yazdırılır. Sonra `minute` kadar (varsayılan 60 sn; `ANSEKAI_STATUS_MINUTE` testlerde bunu kısaltır) ya da stop gelene kadar bekler.

#### `site::add_status_routes(router)`

`GET /api/site/status`, `GET /api/admin/incidents` ve POST `save`, `close`, `delete`, `clear-day` route'larını kaydeder.

### `src/site/users.cpp` — yönetici tarafında hesaplar

#### Sabitler ve makrolar

`kUsersPerPage = 50`, `kMaxHoldDays = 3650`, `kMaxReason = 300`. `ANSEKAI_ISO(column)` makrosu SQL'de UTC ISO zaman string'i üretir. `ANSEKAI_USER_ROW` makrosu bir kullanıcı satırının sütun listesidir: id, email (null ise boş), görünen ad, kullanıcı adı, plan, is_admin, created, geçerli durum (süresi bitmiş bir askı `active` olarak görünür), status_until, status_reason, canlı oyun sayısı, silinmiş oyun sayısı ve süren hediye (`plan` + boşluk + bitiş zamanı) ya da boş, bir de geldiği bağlantının etiketi (`came_from`). Sorgu `users u` takma adını vermelidir.

#### `user_row(row)`

14 sütunu JSON'a çevirir: `id, email, displayName, username, plan, isAdmin, createdAt, status, statusUntil` (aktifse ya da bitiş yoksa null), `statusReason` (aktifse boş), `games`, `deletedGames`, `gift` (`{plan, endsAt}` ya da null), `from` (etiket yoksa boş).

#### `list(request)`

`GET /api/admin/users?search=&page=`. Yalnızca yönetici. E-posta, görünen ad ve kullanıcı adında büyük/küçük harfe duyarsız arama, ayrıca kelimeyle birebir aynı olan etiket (kelime parametre olarak geçirilir, yani SQL injection yoktur; yönetici tarafından yazılan `%` ve `_` kaçırılmaz, bu yüzden joker olarak çalışırlar), sayfa başına 50, en yenisi önce. `users`, `total` (arama için), `perPage` ve aramadan bağımsız tüm hesaplar üzerinden `stats` (`accounts`, `held`, `newThisWeek`, `games`) döndürür. `cameFrom`, en çok hesabı olan 20 etiketi verir (`{from, accounts}`).

#### `hold(request)`

`POST /api/admin/users/hold`. Yalnızca yönetici. Gövde: `userId`, `status` (`active`, `suspended`, `banned`), isteğe bağlı `reason` (<=300), `days` (tamsayı 1..3650, ya da sonsuza kadar için eksik/null); aksi halde 400 `invalid_request`. 404 `user_not_found`; bir yönetici askıya alınamaz: 400 `cannot_hold_admin`. Adımlar: askıda olup olmadığını hatırlar (`active` dışındaki her durum, bitiş tarihi geçmiş bir askı bile); `status`, `status_until`, `status_reason` ve `account_revision + 1` UPDATE'i; `banned` için kullanıcının tüm `sessions` kayıtlarını siler; her askı için `loops::stop_games_of(user)` çağırır (buradaki oyunlar şimdi durur); `players::follow_hold` çağırır (oyunlarının oyuncuları askıyı izler) ve `network::homes::push_user` çağırır (diğer üyelerin home'larına haber verir; kapalı olan bir home bunu bir sonraki değişiklikle duyar). Sonra sahibine `kAccountHeld` (durum, bitiş tarihi, sebep) ya da askıdaydı ve artık değilse `kAccountReleased` maili gönderir. Yeni `user` satırını döndürür. Askıya alınmış bir hesap panelini görebilir ama hiçbir şeyi değiştiremez; yasaklanmış olan giriş yapamaz.

#### `give_plan(request)`

`POST /api/admin/users/gift`. Yalnızca yönetici. Gövde: `userId`, `plan`, tamsayı `months`. 1..120 dışındaki months 0 olur ve `billing::give_plan` bunu reddeder. Sonuçlar: `UnknownUser` 404 `user_not_found`, `NotAbove` 409 `not_above`, diğer başarısızlık 400 `invalid_request`. Kullanıcı satırını döndürür.

#### `cancel_plan(request)`

`POST /api/admin/users/cancel-plan`. Yalnızca yönetici. `billing::cancel_plan` çağırır. `UnknownUser` 404, `NothingToCancel` 409 `nothing_to_cancel`, diğer başarısızlık 502 `paddle_failed` (ödeme sağlayıcısı çağrısı başarısız oldu). Kullanıcı satırını döndürür.

#### `add_user_routes(router)`

`GET /api/admin/users` ve POST `hold`, `gift`, `cancel-plan` route'larını kaydeder.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `ANSEKAI_SITE_LIMIT` (`site_limit`) | 3000 / dakika / IP | Site ve panel yolları için flood sınırı |
| `ANSEKAI_AUTH_LIMIT` (`auth_limit`) | 30 / dakika / IP | `kAuthPaths` içindeki giriş türü yollar için sınır |
| `ANSEKAI_ADMIN_SECOND_STEP` (`admin_second_step`) | true | Her admin TOTP kurmalı; yalnız tam olarak `false` metni kapatır (testler) |
| `ANSEKAI_SECRET_KEY_FILE` (`secret_key_path`) | `/etc/ansekai/secret.key` | Veritabanındaki sırları kilitleyen anahtarın dosyası |
| `kSiteWait` / `kAuthWait` | 10 sn / 120 sn | Flood yapan bir adresin ne kadar bekleyeceği |
| `kMaxContent` | 120 KB | Landing içeriği JSON'u |
| `kAdminPathBytes` | 8 (16 onaltılık karakter) | Kurulumda üretilen rastgele yönetici yolu |
| kullanıcı adı / şifre | 3..32 / 8..128 | Kurulum kontrolleri |
| `kMaxDocsUrl` | 300 | Docs ve heartbeat adresi |
| `ANSEKAI_STATUS_MINUTE` | 60 sn | Durum döngüsündeki bir "dakika"nın uzunluğu |
| `kDownToOpen` | 2 | Bir kesintinin görünmesi için gereken kapalı dakika |
| `kGapToCount` | 3 | Boşluğun kapalı sayılması için gereken sessizlik dakikası |
| `kDays` | 90 | Durum sayfasında gösterilen gün |
| `kMaxTitle` / `kMaxBody` | 120 / 4000 | Olay metni |
| `kHeartbeatSeconds` | 5 | Heartbeat curl zaman aşımı |
| `ANSEKAI_OPERATIONS_EVERY` | 21600 sn (6 sa) | Mağaza kontrol aralığı |
| `ANSEKAI_COSTS_EVERY` | 86400 sn (24 sa) | AWS maliyet sorgu aralığı |
| `ANSEKAI_STORE_GRACE` | 86400 sn | Bir mağazanın uyarıdan önce geride kalabileceği süre |
| `ANSEKAI_OPERATIONS_URL` | boş | Tüm dış çağrılara cevap veren test sunucusu |
| `ANSEKAI_AWS_ACCESS_KEY_ID` / `_SECRET_ACCESS_KEY` | boş | Cost Explorer için salt okunur anahtar; boşsa maliyetler kapalı |
| `kCostsByHandSeconds` | 3600 | Elle kontrol için son AWS sorgusunun en az yaşı |
| `kTick` | 30 sn | Operations döngüsünün uyanma aralığı |
| `kTimeoutSeconds` | 20 | Operations curl zaman aşımı |
| `kPageSize` (plan istekleri, ön kayıtlar) | 50 | Sayfa başına satır |
| plan isteği sınırları | isim/şirket 120, amaç 500, mesaj 2000 | `ask` kontrolleri |
| `kUsersPerPage` | 50 | Sayfa başına hesap |
| `kMaxHoldDays` | 3650 | En uzun süreli askı |
| `kMaxReason` | 300 | Askı sebebi uzunluğu |
| `billing::kMaxGiftMonths` | 120 | En uzun hediye |
| `kAdminHeader` | `X-Ansekai-Admin` | Gizli yönetici yolunu taşır |
| `kConfirmHeader` | `X-Ansekai-Confirm` | Kritik bir işin `<ticket>.<code>` değeri |
| `auth::kAdminHours` | 8 | Bir oturumun admin tarafını kaç saat açık tuttuğu |
| `kLifeMinutes` (`critical.cpp`) | 10 | Bir biletin ve kodunun ömrü |
| `kTries`, `kMails` (`critical.cpp`) | 5, 5 | Bir biletin aldığı yanlış kod, bir adminin on dakikada aldığı posta |
| `kMostLetters` (`critical.cpp`) | 200 | Sözlerin içinde isteğin bir metninden |
| `kMaxFails`, `kFailWindowMinutes` (`second_factor.cpp`) | 10, 15 | Admin tarafındaki yanlış parola ve kodlar, sonra bekler |

## Isıran şeyler

- `site_settings` tablosuna yazdıktan sonra `site::load(database)` çağırmayı asla unutmayın. Okuyucular bellekteki kopyayı kullanır; bu olmadan yeniden başlatmaya kadar hiçbir şey değişmez.
- `admin_of` hem doğru header yolunu hem de bir yönetici oturumunu ister. Her yeni yönetici route'u önce onu çağırmalı ve route'u gizlemek için 404 (401/403 değil) döndürmelidir.
- `gate` sırası önemlidir. Flood sınırı node kontrolünden önce gelir, bu yüzden bir node'un oyun yolları "oyun" yolu olarak onu atlar; oyun tarzı yeni route'lar `kGamePaths` içine eklenmelidir, yoksa flood sınırına takılır ve özel bir sitede gizlenir.
- `/api/site` flood sınırı tarafından asla reddedilmemelidir, yoksa ön yüz gerçek bir ziyaretçiye kapalı site sayfası gösterir.
- `is_local` ön yüz secret'ını ister; düz bir loopback çağrısı (örneğin curl ile bir test) yerel değildir.
- `check_costs`, başarısız olsa bile sorguyu yapılmış olarak işaretler, bu yüzden başarısız bir sorgu bir aralık boyunca yeniden denenmez. `check_now` bir saat sonra yeniden deneyebilir.
- `check_stores` ve `check_costs` tek bir mutex'i paylaşır ve bloklayan curl çağrıları yapar; "şimdi bak" düğmesi bir istek iş parçacığını uzun süre bloklayabilir.
- Maliyetler imzada sabit `us-east-1` bölgesini ve `ce` servisini kullanır; host'u değiştirmek imza kapsamını (scope) değiştirmek demektir.
- `ask`, yeni bir satırı bir güncellemeden ayırt etmek için `RETURNING` içindeki `xmax = 0` değerine (PostgreSQL iç yapısı) dayanır. Ayrıca `plan_requests(user_id) WHERE status = 'pending'` üzerindeki kısmi unique index'e de ihtiyaç duyar.
- Ön kayıt onayı ve plan isteği onayı iki yazmayı burada görünür bir ortak transaction olmadan yapar; ortada bir çökme, hesabı oluşturulmuş ama isteği hâlâ `pending` olan bir durum bırakabilir.
- Migration'lar yalnızca eklemelidir (append-only): bu tablolara sütun eklerken yeni bir migration ekleyin, eskisini asla düzenlemeyin.
- `unlimited` değişen bir `admin_settings` her kullanıcıyı dolaşır; büyük bir veritabanında yavaş olabilir.
- `run_status` içindeki `down_for` yalnızca bellekte yaşar; yeniden başlatmadan sonra kapalı olan bir bölge saymaya yeniden 1'den başlar (açık olay satırı `NOT EXISTS` korumasından dolayı yeniden kullanılır).
- `text_field` ve `trimmed` gibi yardımcılar birkaç dosyada (anonim namespace'lerde) kopyalanmıştır ve paylaşılmaz; birindeki bir düzeltme diğerlerine ulaşmaz. Ayrıca `operations.cpp` içindeki `trimmed`, `plan_requests.cpp` içindekinden farklıdır.
- İkinci adımı olmayan admin, `admin_state` ve ikinci adım route'ları dışındaki her admin route'undan 404 alır. Yalnız parolayla admin girişi yapan bir test veya yerel sunucu `ANSEKAI_ADMIN_SECOND_STEP=false` ister.
- Admin tarafını açmamış bir oturum için de aynısı: ona yalnız `admin_state`, `unlock`, `unlock/code` ve `lock` cevap verir. Ondan önce çalışması gereken yeni bir route `admin_before_unlock` kullanır ve sunucu hakkında hiçbir şey söylemez.
- Digest, gövdenin `nlohmann`'ın yeniden yazdığı hali üzerinedir. İsteğin başka bir şeyini, örneğin bir başlığını okuyan handler, onun için hiçbir kodun durmadığını bilmelidir.

## Nasıl değiştirilir

1. **Yeni bir yönetici route'u ekleme** (örneğin users içinde): doğru dosyanın anonim namespace'inde bir handler yazın; `admin_of(request)` ile başlayın ve yoksa `error_response(404, "not_found")` döndürün; JSON'u `core::parse_json(request.body)` ile ayrıştırın ve `auth::is_json(request)` kontrol edin; en alttaki `add_*_routes` fonksiyonunda `RouteMode::Blocking` ile kaydedin. Bir POST route'unun `critical.cpp` içindeki `kTable`'da da bir satırı olmalıdır, kritikse sözleriyle birlikte; yoksa sunucu başlamaz. JSON'u `Response{.body = ...}` içinde `.dump()` ile döndürün.
2. **Operations'a yeni bir mağaza türü ekleme**: türü `version_api` içine ekleyin (API adresini ya da yoksa `"unity"` gibi bir işareti döndürün), cevabını `store_version` içinde okuyun, `store_name` içinde bir isim verin ve `save_listing` içindeki izin verilen türlere ekleyin. Veritabanında `kind` üzerinde bir CHECK varsa yeni bir migration ekleyin (eskisini asla düzenlemeyin).
3. **Yeni bir site ayarı ekleme**: `site_settings` sütunu için bir migration ekleyin, alanı `include/ansekai/site/site.hpp` içindeki `struct Settings`'e ekleyin, `site::load` içindeki SELECT'in sonuna ekleyin ve satırdan okuyun (sütun sırasını koruyun), ön yüz ihtiyaç duyuyorsa `settings_json` içine koyun ve `admin_settings` içinde okuyun (`docsUrl` gibi "atlanırsa mevcut korunur" kuralını kullanın). Unreleased altına bir CHANGELOG satırı ekleyin.
4. **Oyun tarzı bir route'u özel bir sitede ya da node'larda istemcilere açma**: yol önekini `site.cpp` içindeki `kGamePaths` listesine ekleyin (ve türdeki dizi boyutunu artırın).
5. **Durum sayfasının tepki hızını değiştirme**: `kDownToOpen` (bir kesintinin görünmesinden önceki dakikalar) ya da `ANSEKAI_STATUS_MINUTE` değerini değiştirin; `kGapToCount`, bir yeniden başlatma boşluğunun ne zaman kapalı sayılacağını belirler.
