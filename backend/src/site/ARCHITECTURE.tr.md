# `site` modülünün ARCHITECTURE'ı

Bu sayfa `site` modülünün nasıl kurulduğunu gösterir. Her fonksiyon ve route için bölüm dosyalarını oku: [bölüm 1](../../../guide/tr/backend-site/part-1.md) ve [bölüm 2](../../../guide/tr/backend-site/part-2.md). Dizin: [`README.md`](../../../guide/tr/backend-site/README.md). İngilizcesi: [`ARCHITECTURE.md`](ARCHITECTURE.md).

Kısa sözlük: **Ansekai** oyun arka ucudur. **Tsunagi** onun io_uring ağ motorudur. **main**, siteyi, admin tarafını ve hesap veritabanını taşıyan tek sunucudur. **node**, oyunları olan ama sitesi olmayan başka bir sunucudur. **member**, bir main ya da node'dur. **gossip**, member'ların birbirine yaşadığını söylemesidir. **admin**, `is_admin` olan hesaptur.

## 1. Parçalar ve birbirleriyle konuşmaları

Header'lar `backend/include/ansekai/site/` altındadır (`alerts.hpp`, `aws.hpp`, `critical.hpp`, `docs_search.hpp`, `hero.hpp`, `legal.hpp`, `notify.hpp`, `operations.hpp`, `secrets.hpp`, `site.hpp`). Kaynaklar bu klasördedir.

```
                          +----------------------------+
                          |  site.cpp                  |
   her istek -----------> |  gate, Settings (bellek),  | <---- site::load(db)  (site_settings'e her
                          |  admin_of, is_local,       |        yazıştan sonra, birçok modülden)
                          |  kurulum sihirbazı, admin  |
                          |  ayar/legal/content        |
                          +-------------+--------------+
                                        | settings(), admin_of()  (aşağıdaki her dosya kullanır)
   +-----------+-----------+------------+-----------+-----------+-----------+
   |           |           |            |           |           |           |
 alerts.cpp  notify.cpp  status.cpp  numbers.cpp  observe.cpp docs.cpp   operations.cpp
 sorunlar    geliştirici uptime,     ana sayfa    admin      doküman    mağaza sürümleri,
 -> admin    olayları,   kesintiler  şeridi       sağlık     sayfaları  AWS maliyeti, sunucular
   |         Telegram        |           ^
   |         botu            +-----------+ count_numbers (run_status çağırır)
   |
   +--- operations.cpp alerts::raise/clear çağırır (mağaza geride)
 hero.cpp: ana sayfanın başlığının arkasındaki sahneler, site::load'un doldurduğu kendi bellek kopyasıyla;
 dosyaları storage modülünün dosya deposundadır.
 docs_search.cpp: yapay zekâ asistanları için yayınlanmış sayfalarda arama, mcp.cpp'nin tool'ları çağırır; bir sayfa
 değişince docs tablosundan kurulan, bellekte bir dizin.
 aws.cpp: AWS'ye giden bir çağrıyı imzalar (Signature Version 4). operations.cpp onunla maliyetleri sorar, game_mail/ses.cpp mail atar.
 critical.cpp: admin tarafını açar ve kritik bir isteği kodunu getirene kadar tutar. Router her handler'dan önce ona sorar.
 users.cpp, plan_requests.cpp, pre_registrations.cpp, legal.cpp: admin ya da kayıt yardımcıları;
 auth, billing ve mail'i çağırırlar; legal.cpp sadece bir tabloya yazar.
```

Diğer modüllerle konuşma:

- `auth`: `request_user` (`admin_of` içinde), `create_admin`, `send_code`, `random_token`, `verify_password`, `google_user`, `set_everyone_unlimited`, `hmac_sha256_hex`, `encrypt_text` ve `decrypt_text` (bu ikisini yalnız `secrets.cpp` çağırır).
- `storage`: sahnelerin `site` bucket'ındaki dosyaları için `store()` ve `has_room`.
- `billing`: `give_plan`, `cancel_plan`, `kMaxGiftMonths`; billing de geri `notify::tell/clear/settings_of`, `legal`, `alerts` çağırır.
- `network` ve `rooms::network`: `gossip::health()`, `homes::call_member`, `homes::read_ticket`, `homes::call_stats`, `homes::games_differ`, `homes::misdirected`, `homes::push_user`, `regions`, `caller`, `call`, `create`, `setup_node`, `peers::set_transport`, `protocol::*`.
- `mail`: `send_to_user` ve şablonlar (`kAlert`, `kNotice`, `kPlanRequested`, `kPlanRequestRejected`, `kPreRegistered`, `kPreApproved`, `kPreRejected`, `kAccountHeld`, `kAccountReleased`).
- `mcp`: `search_docs` ve `read_doc` için `docs::current()`, `Index::search`, `Index::find`, `docs::below` ve `docs::parts_of` çağırır.
- `game_mail`: `ses.cpp`, Amazon SES'e çağrıları için `aws::signed_headers` kullanır.
- `db`: `thread_connection`, `Transaction`. `scylla`/`usage`: sadece `observe.cpp` okur.
- `http`: `Router`, `set_gate`, `limits::Limiter`, `take_counts`, `from_frontend`, `parse_range`, akış route'ları (`Exchange`).
- `games`, `loops`, `players`: `enforce_game_limit`, `apply_plan`, `stop_games_of`, `follow_hold`.
- Dışarıda, libcurl ile: Telegram, Discord webhook, heartbeat URL'si, GitHub, npm, Godot mağazaları, AWS Cost Explorer.

## 2. Ana veri akışları

### 2.1 Bir istek gate'ten geçer

```
istek
  |
  v
gate() -- /metrics ---------------------------------------> bırak geçsin
  | -- çerez + yabancı Origin, değiştiren metot ----------> 403 foreign_origin
  | -- /api/game, iki oyun adı ----------------------------> 400 game_mismatch
  | -- oyun/network/local//api/site değilse: limited() ----> limit + Retry-After
  | -- üye çağrısı, okunamayan protokol -------------------> 426
  | -- node: sadece oyun, network, biletli panel, /api/site,
  |      /api/mail/choices, /api/mail/tester --------------> yoksa 404
  | -- başka yerde home olan oyun -------------------------> misdirected cevabı
  | -- kurulmuş herkese açık site / local / /api/site -----> bırak geçsin
  | -- yoksa 404 (oyun/network yollarında ve iki /api/mail/ bağlantısında geçer)
  v
router -> critical::guard() (2.8) -> handler -> (admin) admin_of(): X-Ansekai-Admin başlığı == admin_path (sabit zamanlı)
                                         + giriş yapmış + is_admin + ikinci adım + sessions.admin_until   yoksa 404 not_found
```

### 2.2 Uyarılar

```
herhangi bir thread: alerts::raise/clear/tell  -> events kuyruğu (en çok 1000, bellekte)
                    |
alerts::run thread'i, her 5 sn
   check()   her 30 sn: disk, os güncellemeleri, yedek, başkalarının kopyaları, veritabanı, scylla, 5xx, yavaş, ölü member (main)
   deliver():  main -> take(event)       node -> main'e POST /api/network/alert
                                                 (bir olay söylenince kuyruktan çıkar)
   remind():   sadece main  "Problem" / "Still a problem" (30 dk) / "Resolved"
   send():     her admin'e e-posta + Telegram + Discord
```

### 2.3 Geliştirici bildirimleri ve Telegram botu

```
billing -> notify::tell(db,user,event,title,text,once)
             once? INSERT notices_told ... ON CONFLICT DO NOTHING (satır dönmezse zaten söylenmiş)
             settings_of(user) -> kanallar -> mail::send_to_user  ve/veya  Telegram sendMessage

panel -> POST /account/telegram/link -> telegram_codes'ta kod (10 dk) -> https://t.me/<bot>?start=<kod>
kullanıcı dokunur -> Telegram -> getUpdates (run_telegram) -> hear() -> user_telegram satırı, kod silinir
```

### 2.4 Sayılar ve durum (main, her dakika)

```
run_status döngüsü (60 sn)        check(): 3 dk'dan uzun sessizlikte count_gap; her bölge için:
   check()  ---------------------->    status_days +1 checked (+1 down), incidents aç/kapat
   count_numbers() --> own() + her "alive" node'da GET /api/network/numbers (bilet 60 sn)
   beat(heartbeat_url)                 -> last_numbers (mutex)
ana sayfa  --> GET /api/site/numbers, GET /api/site/status (herkese açık)
```

### 2.5 Operations (main)

```
operations::run (tick 30 sn)
  her 6 saatte : check_stores: GitHub son sürüm + her mağaza API'si -> store_listings
                               -> alerts::raise/clear("store <id>")
  her 24 saatte: check_costs : AWS Cost Explorer (aws.cpp imzalar) -> aws_costs, site_settings
admin düğmeleri: POST route'ları satırları değiştirir ve overview() döner; "check" ikisini isteğe göre çalıştırır
```

### 2.6 Kayıt bekleme listesi ve plan istekleri

```
kayıt (pre_registration açık) -> pre_register -> pre_registrations(pending) + e-posta
  bir game jam'in koduyla -> users satırı hemen, admin'in turned_away dediğine değil; close_request -> bekleyen istek approved olur
admin decide approve -> users satırı (ya da auth::google_user) -> approved + e-posta
kullanıcı plan ister -> plan_requests(pending, kullanıcı başına bir) + admin'lere e-posta
admin decide approve -> billing::give_plan -> approved
```

### 2.7 Ana sayfanın başlığının arkasındaki sahneler

```
POST /api/admin/hero/upload  -> ilk bayttan önce denetim -> Upload (bellek) -> ilk baytlardan tür
                                -> hero_files satırı (etag boş) -> baytlar "site" bucket'ına -> etag -> id
POST /api/admin/hero         -> read(): yalnızca bilinen alanlar, her biri denetlenir -> transaction, aynı anda tek kayıt:
                                her dosya yerinde -> site_settings.hero -> commit -> load() -> hiçbir sahnede olmayana forget()
GET /api/site                -> "hero": sıra + gösterilen sahneler, hiçbir şey kaydedilmediyse {}
GET /api/site/hero?id=       -> yalnızca kaydedilmiş bir sahnenin adını verdiği dosyalar, bütün ya da parça, tarayıcı bir yıl tutar
```

### 2.8 Admin tarafını açmak ve kritik işler

```
GET  /api/admin/state        kapalı: {locked, needs, gizlenmiş email, language, adminPath}, başka hiçbir şey
                             açık: ayarlar, yaşayan her plan, ve gate: bu sunucu kodları soruyor mu
POST /api/admin/unlock       parola + uygulama kodu (second_factor::ask), ikisiyle girişten sonraki 10 dk'da ikisi de sorulmaz
                               -> open_ticket("unlock"): admin_confirms satırı, admin_code postası -> {ticket}
POST /api/admin/unlock/code  take_ticket -> sessions.admin_until = now() + 8 saat.  E-posta yoksa: ilk adım açar
POST /api/admin/lock         bu oturumun admin_until ve admin_ready_at değerleri gider

panelin bir isteği -> guard(): kTable Plain diyor -> handler
                               Critical, ya da Sometimes ve asks() evet diyor:
   X-Ansekai-Confirm yok -> words_of(): 403 confirm_required + sözler, ya da işin hatası (doc_not_found gibi)
   POST /api/admin/confirm {path, body, password, second}
        sözler -> postaya yer var mı? (10 dk'da 5) -> parola + uygulama -> open_ticket("action") -> {ticket, words}
   aynı istek X-Ansekai-Confirm: <ticket>.<code> ile
        take_ticket: bir deneme (commit edilir) -> hesap, oturum, access_epoch -> özet -> kod -> used_at
                     bu oturumun aynı isteği onu daha önce kullandıysa: 409 confirm_done, iki kez çalışmaz
        settings, setup: words_of() bir kez daha, postadakilerden başkaysa: 409 confirm_changed
        -> handler -> 300'ün altı: her admine admin_done postası
```

Özet; bilet, metod, yol, sorgu, hesap, oturum ve gövdenin `nlohmann::json`'ın yazdığı hâli (anahtarlar sıralı) üzerinden SHA-256'dır; panel aynı baytları değil aynı değerleri gönderir. Boş gövde ve `{}` aynıdır.

### Dokümanlara bir soru

```
search_docs (mcp.cpp)
  docs::current()
     SELECT yayınlanmış sayfaların id ve xmin'i -- geçen seferkiyle aynı --> eldeki dizin
        değilse: sayfaları yeniden oku --> Index(pages, stems_of)
                 parts_of(page): ## ve ### başlıklarında böl, kod bloğunun içinde asla, doküman sitesinin anchor'larıyla
                 words_of(text): kelimeler, kod adları bütün hâliyle ve parçalarıyla, kökler PostgreSQL'den
                 her kelimeye her bölümde bir ağırlık: başlık 2.5, sayfa adı 2, üstteki ## 1, metin sıklığına göre en çok 2.2
  index->search(question, 8)
     sorudaki kelimelerin kökleri, bir şey söylemeyen kelimeler düşer
     her kelime: ne kadar nadir x ağırlığı, başında durduğu daha uzun kelime için yarısı, yan yana iki kelime fazladan sayılır
     en iyi bölümler önce, bir sayfadan en çok 3, her biri en iyi yerin çevresinden 600 baytlık bir parçayla
```

## 3. Durum ve nerede durduğu

| Durum | Nerede | Not |
|---|---|---|
| Site ayarları | `site_settings` tablosu (tek satır) ve `current` (`shared_ptr<const Settings>`, mutex) | `site::load` ile tazele |
| Sır anahtarı | `secret_key_path` dosyası (varsayılan `/etc/ansekai/secret.key`, 64 hex harf), `secrets::configure` bir kez okur | `install.sh` yapar; düz bir veritabanı yedeğinin yanında tutma, anahtarıyla birlikte sızan bir yedek ikisini de verir; kilitli kopyada birlikte dururlar |
| Uyarı kuyruğu `events`, `raised`, `active` | `alerts.cpp` belleği, tek mutex | yeniden başlatınca kaybolur; hâlâ süren sorunu `check` tekrar yükseltir |
| Çökme işareti | dosya `<storage klasörü>/.running` | `started` yazar, `stopping` siler |
| Telegram offset'i, bot adı | `notify.cpp` belleği | adı `bot_mutex` korur |
| Kullanıcının bildirimleri | `users.notifications` (jsonb), `notices_told`, `user_telegram`, `telegram_codes` | |
| Şart kabulü | `terms_acceptances` | sürüm `kTermsVersion` |
| Dokümanlar | `docs` tablosu (slug, section, position, published, body) | |
| Dokümanların dizini | `docs_search.cpp` içindeki `made` (`shared_ptr<const Index>` ve sayfalarının sürümü) | ilk soruda, sonra da bir sayfa değişince yeniden kurulur, kim değiştirmiş olursa olsun: PostgreSQL her yazmada satıra başka bir `xmin` verir |
| Ana sayfanın sahneleri | `site_settings.hero` (jsonb), `hero_files` tablosu, baytlar dosya deposunun `site` bucket'ında; `hero.cpp`'deki `current` (`shared_ptr<const State>`, mutex) | `site::load` ya da `hero::load` ile tazele |
| Sayılar | `last_numbers` (bellek, mutex); `rooms`, `games`, `status_days` okur | |
| Durum | `status_days`, `incidents`, `site_settings.status_checked_at`; bellekte `down_for` haritası | |
| Operations | `store_listings`, `aws_costs`, `servers`, `site_settings.aws_costs_*` | |
| Bekleme listesi, plan istekleri | `pre_registrations`, `plan_requests` | |
| Hesaplar | `users`, `sessions`, `account_revision` | |
| Açık admin tarafı | `sessions.admin_until`, `sessions.admin_ready_at` | tek bir oturumun, `auth/accounts.cpp` yazar |
| Admin tarafının biletleri | `admin_confirms` | yalnız özetler ve sözler; kullanılan bir tanesi süresi dolana kadar kalır: postası sayılır ve aynı istek ondan daha önce gönderildiğini öğrenir |
| Başka modüllerin sözleri | `critical.cpp` içindeki `described` (bellek) | sunucu çalışmadan önce `critical::describe` doldurur, sonra yalnız okunur |

(unclear: bazı sütun adları bölüm dosyalarından alındı; bir ada güvenmeden önce `backend/migrations` altındaki migration'lara bak.)

## 4. Thread'ler ve kilitler

`main.cpp` dört `std::jthread` başlatır:

- `alerts::run`: stop token ile bir `condition_variable_any` üzerinde bekler, 5 sn adım.
- `notify::run_telegram`: long polling, Telegram 25 sn bekler, curl zaman aşımı 35 sn; sessizken 1 sn uyur (on tane 100 ms adım).
- `site::run_status`: her `minute` (60 sn) için bir tur. `count_numbers`'ı da çağırır.
- `operations::run`: tick `min(30 sn, every)`; sadece main'de.

İstek handler'ları HTTP işçilerinde çalışır; `RouteMode::Blocking` handler'lar veritabanı ve curl kullanabilir.

Kilitler:

| Kilit | Neyi korur | Kural |
|---|---|---|
| `site.cpp`'deki `mutex`/`current` | ayar işaretçisi | işaretçiyi kopyala, çalışırken kilidi tutma |
| `hero.cpp`'deki `mutex`/`current` | sahneler ve dosyaları hakkında bilinenler | ayarlardaki gibi işaretçiyi kopyala |
| `hero.cpp`'deki `loading` | `hero::load` | yüklemeler birbiri ardına çalışır, bir değişiklikten önceki bakış sonrakinin yerine asla geçmez |
| `docs_search.cpp`'deki `reading` | dizinin işaretçisi ve sürümü | ikisini kopyala, altında arama yapma |
| `docs_search.cpp`'deki `making` | dizinin kurulması | bir thread kurar, ona ihtiyacı olan diğerleri bekler ve hazır bulur; bir sorgu boyunca tutulur |
| `alerts.cpp`'deki `mutex` | `events`, `raised`, `active`, modül ayarları | `send` kilit bırakıldıktan sonra çalışır (kanal başına 10 sn'ye kadar bloklar) |
| `numbers_mutex` | `last_numbers` | kısa |
| `bot_mutex` | bot adı önbelleği | `getMe` çağrısı sırasında tutulur (kilit altında bloklayan ağ çağrısı) |
| `operations.cpp`'deki `checking` | `check_stores` ve `check_costs` | döngü ile "check now" düğmesinin aynı anda çalışmasını engeller |
| `line_up("hero scenes")` | sahnelerin kaydı | PostgreSQL'de bir kilit, transaction bitene kadar tutulur |
| `db::Transaction` | kurulum, docs move, sahnelerin kaydı, `check_costs` | commit yoksa yıkıcısı geri alır |

`alerts::raise/clear/tell` ağda asla beklemez; sadece kuyruğa koyar. `http::take_counts()` sayaçları sıfırlar, bu yüzden sadece `check()` çağırmalı.

## 5. Nasıl bozulur, nasıl toparlanır

- **Veritabanı kapalı**: `database_answers()` (2 sn) başarısız olur, `database` uyarısı yükselir, `/api/health` 503 döner. `record_acceptance` fırlatır, yani kayıt ya da satın alma başarısız olur (bilerek).
- **Node main'e ulaşamıyor**: `deliver` olayları geri koyar ve her turda sonsuza kadar sessizce dener. 1000 olay birikince yenileri düşer. Main'in adı bellekte tutulur; böylece veritabanı giden bir node bunu yine de söyler.
- **Çökme**: işaret dosyası kalır; sonraki `started()` bir "started again" bildirimi kuyruğa koyar.
- **Uyarı belleği**: yeniden başlatma `raised` ve `active`'i unutur; hâlâ süren sorunları `check` tekrar yükseltir.
- **Telegram**: ağ hataları `call_bot`'tan null döndürür; döngü loglar ("the telegram bot failed") ve devam eder. Yeniden başlatma eski güncellemeleri tekrar getirebilir; bağlantı kodları tek kullanımlıktır.
- **Durum**: 3 dakikadan uzun yeniden başlatma boşluğu aşağı sayılır (`count_gap`) ve `stopped` olayı açılır. `down_for` yeniden başlatmada kaybolur ama açık olay satırı yeniden kullanılır.
- **Operations**: hatalar yakalanıp yazdırılır, döngü yaşar. Başarısız bir AWS sorusu yine de `aws_costs_checked_at`'ı ayarlar (bir aralık boyunca yeniden denenmez; düğme bir saat sonra deneyebilir).
- **İki adımlı yazmalar** (pre-registration approve, plan request approve, doc create ve yeniden numaralama) görünür tek bir transaction içinde değildir; aradaki çökme yarım sonuç bırakabilir (hesap yapılmış ama istek `pending`, pozisyonlar düzensiz).
- **Ana sayfanın bir sahnesi**: yarıda kesilen bir yükleme ya hiçbir şey bırakmaz ya da kimseye verilmeyen ve sonraki bir kaydın sildiği, etag'i olmayan bir satır. Eski bir dosyanın baytları satırından önce gider, böylece silinemeyen yeniden denenir. Eski dosyalarla ilgili bir sorun bir kaydı asla geri almaz.
- **Kurulum kodu**: `ANSEKAI_SETUP_TOKEN` ayarlıysa `POST /api/setup` onsuz 403 `wrong_setup_token` cevaplar. Kod `/etc/ansekai/ansekai.env` içindedir, `install.sh` gösterir.
- **Kurulum yarışı**: `UPDATE ... WHERE setup_done = false RETURNING` sayesinde sadece bir kurulum kazanır.
- **Sır anahtarı yok**: sunucu sırları (aşağıda) düz metin tutar ve bunu loglar; anahtar varsa bir sonraki başlangıçta kilitler (`secrets::seal_stored`). **Yanlış anahtar** (anahtar dosyası olmadan başka sunucuya kopyalanan veritabanı): `secrets::seal_stored` hata fırlatır ve doğru anahtar dosyası dönene kadar sunucu açılmaz. Boş bir sır, başlangıcın ticket veya üye anahtarını kalıcı olarak değiştirmesine yol açardı. Node'ların (`network_members.secret`) ve adminlerin (`users.totp_secret`) sırları da aynı şekilde denenir.

## 6. Güvenlik sınırları

Neye güvenir:

- Frontend'e, sadece `http::from_frontend` onu bir gizli anahtarla kanıtlarsa; `is_local` ve istemci adresi buna dayanır.
- İmzalı member çağrılarına: `/api/network/alert` için `rooms::network::caller(request)` (title hangi node'un konuştuğunu söyler, her biri için 20 açık sorun, bir saatte 20 yeni sorun ve 20 bildirim), `/api/network/numbers` için `homes::read_ticket` (user `"-"`, game `"-"`).

Neyi kontrol eder:

- Admin route'ları: önce `admin_of`, cevap 404. Başlık `CRYPTO_memcmp` ile karşılaştırılır.  İkinci adımı olmayan admin, kurana kadar `admin_of`'tan hiçbir şey alamaz (her yerde 404); yalnız `/api/admin/state` ve ikinci adım route'ları `admin_before_second_step` kullanır, böylece panel kurulumu isteyebilir. `set_second_step_required` (`config.admin_second_step`'ten, varsayılan açık) kuralı, onunla birlikte kilit açmayı ve kritik işlerin kodunu kapatır, e2e testleri kapatır.
- Açık admin tarafı: `admin_of` ayrıca gelecekte bir `sessions.admin_until` ister. `admin_before_unlock` onsuz aynı denetimdir, yalnız durum, kilit açma ve kilitleme kullanır.
- Kritik işler: `critical.cpp` içindeki `kTable`, `/api/admin/` altındaki her POST route'unu içerir. `check_routes`, orada olmayan, ağ thread'inde çalışan, ya da kritik olup gövdesini akıtan veya sözleri olmayan bir route için başlangıcı bitirir. Kapalı bir oturuma 404'ü guard kendisi verir: handler bir an sonra yeniden sorar ve arada açılan bir oturum geçerdi.
- Bir işin sözleri: sunucuda veritabanından yapılır, isteğin metinleri `in_quotes`'tan geçer (tek satır, 200 harf, tırnaksız, metni ters çeviren işaretler olmadan). Parolalar, token'lar ve webhook'lar içinde hiç durmaz.
- Siteler arası: değiştiren metotta yabancı `Origin` ile oturum çerezi 403 verir.
- Flood: IP başına limit (`site_limit`, `kAuthPaths` üzerinde daha sıkı `auth_limit`).
- Özel site ve node'lar: izin verilmeyen her şeye 404, hiçbir şey görünmez.
- Sahnelerin dosyaları: yalnızca bir admin gönderir, boyut gelmeden önce ve gelirken denetlenir, türünü sunucu ilk baytlardan kendisi bulur: MP4, WebM, PNG, JPEG ya da WebP; tarayıcının çalıştıracağı hiçbir şey değil. `nosniff`, hiçbir şeye izin vermeyen bir `Content-Security-Policy` ile ve yalnızca sitenin kendisi için verilirler, kaydedilmiş bir sahne adlarını vermeden önce ise hiç.
- Sahnelerin alanları ana sayfanın bir stiline ve bir betiğine girer: id'ler UUID ya da küçük harfli adlardır, renk `#` ve altı hex harftir, odak bir sayıdır, bilinmeyen alanlar atılır.
- Girdi: JSON içerik türü ve nesne şekli, uzunluklar (docs, olay, plan isteği, askıya alma nedeni), enum değerleri, uuid cast'inden önce `is_uuid`, Telegram token, chat ve Discord webhook için regex'ler (`good_webhook` başka sunuculara sunucu taraflı istekleri engeller), docs ve heartbeat URL'leri için `web_address`, mağaza URL'leri için `github_repo`/`version_api` (sadece https, bilinen sunucular).
- Bir member'dan gelen sayılar `kMaxMemberNumber`'a kırpılır.
- Sırlar: `network_secret`, `gossip_key`, `ticket_private`, `member_secret`, `member_private`, `scylla_password` ile `site_settings.alerts` içindeki `telegramToken` ve `discordWebhook` veritabanında AES-256-GCM ile kilitlidir (`secrets.cpp`, değerler `enc1:` ile başlar). Aynı kilit `site_settings` dışındaki iki yeri de kapsar: `network_members.secret` (main'in her node için tuttuğu sır, `network.cpp` yazar) ile `users.totp_secret` ve `users.totp_pending` (bir adminin doğrulayıcı sırrı, `auth/second_factor.cpp` yazar). Başlangıç yanlış anahtar için altı `site_settings` sütununa, bir node'un ve bir adminin sırrına bakar. Anahtar sunucudaki bir dosyadadır (`secret_key_path`, `ANSEKAI_SECRET_KEY_FILE`), bu yüzden tek başına veritabanı kopyası bir şey söylemez. `site::load`, Telegram okuyucusu, ağ anahtar route'u ve ikinci adım bunları açar (`secrets::open`, `open_alerts`); her yazan önce kilitler (`seal`, `seal_alerts`). Kilitten önceki değerler olduğu gibi okunur ve bir sonraki başlangıçta kilitlenir (`seal_stored`, yukarıdaki bütün sütunlar). Cevaplar sadece boolean gösterir. Herkese açık ayar JSON'unda sır yoktur. `secrets::derived` aynı dosyadan tek bir amaç için anahtar yapar (oyuncu kodları, oyunların postası); böylece birinin imzaladığı ötekine bir şey söylemez.
- Pre-registration: durumu sadece parolayı bilen öğrenir (`pre_registration_state`).
- Kurulum local istek ister ve tek kullanımlıktır.
- Davranış notları: `users::list` aramasında `%` ve `_` joker sayılır; kurulumda kötü bir `role` için `invalid_region` çıkar.

## 7. Performans sınırları

- `observe` her çağrıda member başına bir `count` ve yaklaşık bir düzine başka sorgu yapar; hızlı yoklama yapma.
- `count_numbers` canlı node'ları tek tek, bloklayan çağrılarla çağırır; bir yavaş node durum thread'ini geciktirir.
- `check_stores` her repo için GitHub'ı ve her mağazayı tek tek çağırır, her biri 20 sn zaman aşımlı.
- `unlimited` değişen bir `admin_settings` bütün kullanıcıları dolaşır (revision, oyun limiti, loop'lar).
- Bir sahnenin dosyası en çok 16 MiB (video) ya da 2 MiB'tır (resim) ve gelirken bellekte tutulur, toplam 100 dosya. Ziyaretçi onu 256 KiB'lık parçalarla alır; sahnelerin kendisi bellekten gelir.
- Dokümanların dizini 240 KB'lık 40 sayfa için 40 ms kadar sürer ve birkaç megabayt tutar, bir soru bir milisaniyenin çok altındadır. Her soru veritabanına sayfaların id'lerini ve kendi kelimelerinin köklerini sorar.
- Uyarı kuyruğu en çok 1000; docs en çok 500 sayfa, her biri 120 KiB; sayfa başına 50 kullanıcı; plan ve pre-registration sayfaları 50.
- Flood limiti varsayılanı IP başına dakikada 3000 (site) ve 30 (auth yolları).

## 8. Nasıl test edilir

`backend/tests/docs_search_test.cpp` dokümanlardaki aramayı veritabanı olmadan sınar: bir sayfanın bölümleri ve anchor'ları, kod blokları, tek bir başlık, sorular, kod adları, bir kelimenin başı ve parçalar. Gerisi uçtan uca test edilir, `backend/tests/e2e/` altındaki Python testleriyle:

- `website.py`: `test_setup`, `test_site`, `test_hero` (kim gönderebilir, neyin video ya da resim olmadığı, her alan, parçalar, özel bir site, neyin silindiği), `test_docs`, `test_status`, `test_pre_registration` (plan isteklerini de kapsar), `test_numbers`.
- `oauth.py` içindeki `test_docs_mcp`: gerçek sayfalar ve PostgreSQL'in kökleriyle arama, `/mcp/docs` üzerinden.
- `admin_gate.py`, her şeyi soran kendi sunucularında: `test_admin_unlock`, `test_admin_confirm`, `test_admin_guesses`, `test_admin_lost_things` (e-posta yok, `--admin-code` ile posta yok, telefon yok), `test_admin_table` (`kTable`'ın kaynaktan okunan her kritik route'u kodunu bekler ve iki dilde de şeyinin adını söyler), `test_every_mail`. `backend/tests/critical_test.cpp`, `check_routes` ve `in_quotes`'u sınar.
- `alerts.py`: `test_alerts`, `test_database_alert`, `test_watchdog`, `test_telegram` (sahte Telegram ve Discord alıcısı; env `ANSEKAI_TELEGRAM_API`, `ANSEKAI_ALERTS_EVERY`).
- `operations.py`: `FakeOutside` ile `test_operations` (env `ANSEKAI_OPERATIONS_URL`).
- `network.py`: member tarafı (gossip, sayılar, node'lardan uyarılar); `billing.py`, `oauth.py`, `native.py`, `faults.py` gate ve ayarlara dokunur. Giriş noktası: `__main__.py`.
- `ANSEKAI_STATUS_MINUTE` testlerde durum döngüsünü hızlandırır.
- `backend/tests/auth_test.cpp` içindeki `secrets_lock_and_open` AES-256-GCM kısmını (`encrypt_text`, `decrypt_text`) sınar. `security.py` içindeki `test_secrets_locked`, `network_secret`, `gossip_key`, `ticket_private`, `member_private` ve her `network_members.secret` değerinin veritabanında `enc1:` ile başladığını, ağ testlerinin yine de çalıştığını kontrol eder; `test_second_factor` aynısını `users.totp_secret` için kontrol eder. E2E sunucusu geçici klasörde `ANSEKAI_SECRET_KEY_FILE` ve `ANSEKAI_ADMIN_SECOND_STEP=false` ile çalışır.

## 9. Nasıl eklenir ya da değiştirilir

1. **Yeni bir uyarı**: `alerts.cpp` içinde `check()`'e, sabit bir eşikle testi ekle; `raise(key, sabit başlık, detay)` ya da `clear(key)` çağır. Tek seferlik olay: `alerts::tell`. Başlığı sabit tut.
2. **Yeni bir uyarı kanalı**: `good_webhook`'un yanına doğrulayıcı, `admin_set`'e alan, `send()` içinde `post_json` ile gönderim, `admin_view()`'a bayrak.
3. **Yeni bir geliştirici olayı**: `notify.hpp`'ye sabit, `kDefaults`'a varsayılanlar, sayısı varsa `save_notifications`'a aralık kontrolü, çağıran yerden `tell` ve `clear`, frontend'e kutu.
4. **Yeni bir admin route'u**: doğru dosyada handler, `admin_of` ile başla ve 404 dön, JSON'u ayrıştır, `add_*_routes` içinde `RouteMode::Blocking` ile kaydet. Yalnız ikinci adımı kuran route bunun yerine `admin_before_second_step` kullanır. Bir POST route'u ayrıca `critical.cpp` içindeki `kTable`'da bir satır ister, sunucu onsuz başlamaz: insanlardan bir şey alıyor, para hareket ettiriyor, bir giriş yolu açıyor ya da birini fark etmenin yolunu kapatıyorsa Critical, o zaman iki dilde sözleri için bir fonksiyon da. Şeylerini daha iyi bilen bir modül sözleri kendi `add_routes`'unda `critical::describe` ile verir. `admin_gate.py` içindeki `walk_bodies`'e onun için bir gövde ekle.
5. **Yeni bir site ayarı**: yeni migration (eskisini asla düzenleme), `Settings`'e alan, `site::load`'daki SELECT'in sonuna, `settings_json`, `admin_settings`; sonra Unreleased altına CHANGELOG satırı.
6. **Yeni oyun tarzı route**: önekini `site.cpp` içindeki `kGamePaths`'e ekle.
7. **Yeni mağaza türü**: `version_api`, `store_version`, `store_name`, `save_listing`'deki izinli türler (sütunda CHECK varsa migration).
8. **Şartları değiştirmek**: frontend'deki yasal sayfaları ve `kTermsVersion`'ı değiştir.
9. **Durum hızı**: `kDownToOpen`, `kGapToCount`, `ANSEKAI_STATUS_MINUTE`.
10. **Ana sayfanın bir sahnesine yeni ayar**: `hero.cpp` içinde `hero::read`, frontend'de `lib/hero.ts` ve `admin-hero.tsx`, `test_hero`. Migration yok, sütun JSON'dur.
11. `site_settings`'te her değişiklikten sonra: `site::load(database)` çağır.
12. **Dokümanlarda nasıl arandığı**: ağırlıklar `docs_search.cpp`'nin başındaki sabitlerdir. Bir değişikliği gerçek sorularla dene, `test_docs_mcp` içinde bir listesi var. Anchor'lar, doküman sitesindeki `idOf`'un ürettikleriyle aynı kalmalı (oradaki `src/lib/markdown.ts`).
