# backend-migrations — bölüm 2: 128 ile 227 arası migration'lar (Content, üye anahtarları, faturalama düzeltmeleri, world'ler, sync, kodlar ve mailler, limitler, sayaçlar, oyunların mailleri)

## Bu bölüm nedir

Ansekai, bu projenin oyun backend'idir: hesaplar, kayıtlar (save), gerçek zamanlı veritabanı, dosyalar, odalar ve daha fazlası. Ana veritabanı PostgreSQL'dir. Veritabanı şeklindeki her değişiklik `Ansekai/backend/migrations/` içinde, numarayla adlandırılmış küçük bir `.sql` dosyasıdır, örneğin `128_content.sql`. Bu bölüm 128 ile 227 arasındaki dosyaları numara sırasıyla kapsar.

Buradaki dosyaların çoğu iki türdendir. Birinci tür veritabanını değiştirir: yeni tablolar, sütunlar, tetikleyiciler (trigger). İkinci tür, adı `_docs.sql` ile bitenler, yalnızca `docs` tablosundaki sayfaların metnini değiştirir (admin panelinin Docs sekmesinde yazılan Docs sitesi). Docs sayfaları veridir, bu yüzden onları değiştirmek de bir migration'dır. Bu dosyalar `UPDATE docs SET body = replace(body, old, new) WHERE slug = '...'` kullanır: eski metin bulunamazsa hiçbir şey değişmez ve hiçbir hata çıkmaz.

Aşağıda kullanılan bazı sözcükler. "Main", bir kümenin (cluster) merkezi sunucusudur; "member" (üye) ya da "node" kümedeki herhangi bir sunucudur (gossip, üyelerin birbirine kimin ayakta olduğunu söyleme yoludur). "Room" (oda) bir oyunun çalışan tek bir maçıdır, "room template" (oda şablonu) odaların üretildiği kayıtlı kurulumdur. "World", bir bölümün sabit çarpışma yapısıdır (zeminler, duvarlar) ve bir oda hareketleri kontrol etmek için bunu kullanır. "Synced objects" (AnsekaiSync, senkronlanan nesneler), bir oyuncunun hareket ettirdiği ve odadaki her istemcinin aynı şekilde gördüğü nesnelerdir. "Kura" nesne deposudur (object store), "Kumi" Luau'ya derlenen görsel betiklemedir, "Paddle" ödeme sağlayıcısıdır.

## Baştan sona nasıl çalışır

Çalıştırıcı (runner) `Ansekai/backend/src/db/migrations.cpp` içindedir. `schema_migrations` içinde olmayan `.sql` dosyalarını ada göre sıralı listeler ve her biri için `BEGIN` çalıştırır, dosyayı yürütür, adı ekler ve commit eder. Yani bir dosya bir transaction'dır ve bir kez, bütün olarak ya da hiç çalışmaz. Sunucunun başlangıcında ve `ansekai --migrate` ile, bir sürüm çalışan sunucunun yerini almadan önce çalışır; ayrıntılar [backend-db](../backend-db/part-1.md#srcdbmigrationscpp--migration-çalıştırıcısı) içinde.

```
start -> list *.sql -> sort by name -> skip names already in schema_migrations
      -> BEGIN -> run file -> INSERT name -> COMMIT
```

Sıralama dosya adına göre olduğundan sırayı numara öneki belirler (üç haneli, yani 128, 129'dan önce gelir).

## Dosyalar

### `128_content.sql` — Content için tablolar (çok dilli metinler ve uzaktan yapılandırma)

Content modülünün taslağını, sürümlerini ve hazır yanıtlarını oluşturur. Panel bir taslağı düzenler; yayınlama (publish) onu hiç değişmeyen bir sürüme dondurur; oyun yayındaki (live) sürümü okur.

#### Tablolar
- `content_settings`: oyun başına bir satır (`game_id`, cascade delete). `languages` (varsayılan `{en}`), `default_language`, `live_version` (hiçbir şey yayınlanmadıysa 0) ve `changed` (son yayından beri taslak düzenlendi mi) alanlarını tutar.
- `content_texts`: taslağın bir metni, anahtar `(game_id, key)`, `"values"` JSONB, örneğin `{"en":"Play","tr":"Oyna"}`.
- `content_config`: bir uzaktan yapılandırma değeri, `type` değeri `bool`, `int`, `float`, `string`, `json` ile sınırlı (check) ve `value` JSONB.
- `content_versions`: bir yayının dondurduğu şey: `default_language`, sayılar `texts` ve `config` (panel listesi için). Geri alma (rollback) eski bir sürümü yeniden yayına alır.
- `content_bundles`: bir oyunun bir sürümün tek bir dili için aldığı yanıt, yayın sırasında bir kez üretilir: `body`, `etag`. Anahtar `(game_id, version, language)`, `content_versions` tablosuna cascade'li yabancı anahtar. Bir dilde eksik olan metin, zaten varsayılan dilin metnini taşır.

Bunları kullanan kod: `Ansekai/backend/src/content/content.cpp`.

### `129_content_docs.sql` — Content docs sayfası

`content` sayfasını (bölüm Modules, sıra 160) `ON CONFLICT (slug) DO NOTHING` ile ekler, böylece var olan bir sayfanın üzerine yazılmaz. Paneli, dil yedeklemesini (fallback), SDK örneklerini (Web, Godot, Unity, C), ETag/304 başlangıçlarını, `X-Ansekai-Key` başlığıyla `GET /api/content?language=` HTTP rotasını ve MCP araçlarını anlatır. Ayrıca `ai-assistants` sayfasının tablosuna `read_content, save_content, publish_content` için bir satır ekler.

### `130_seo_description.sql` — yeni bağlantı önizleme açıklaması

`site_settings.content` alanını (açılış sayfası editörünün JSON'u) `en` ve `tr` için günceller: `seo.description` değerini yeni bir metne ayarlar, yalnızca açıklama hiç yoksa (`IS NULL`). Eski varsayılan yalnızca tek bir tarayıcı SDK'sını anlatıyordu.

### `131_content_last_version.sql` — silinen sürüm numarasını asla yeniden kullanma

`content_settings.last_version` ekler (varsayılan 0), onu `live_version` ile mevcut en yüksek sürümün büyüğünden doldurur ve `content` docs sayfasına bir cümle ekler: yayında olmayan bir sürüm silinebilir ve numarası bir daha kullanılmaz.

### `132_content_everywhere_docs.sql` — modül listelerinde ve SDK sayfalarında Content

Yalnızca docs. Content'i `introduction` ve `how-it-works` modül listelerine, "content" sözcüğünü `sdks` sayfasına, `no_content` hatasını `errors` sayfasına ekler; `web-sdk`, `godot-sdk`, `unity-sdk` ve `native-sdk` sayfalarına bir Content bölümü ekler (Rooms / Realtime Database / Files başlıklarından önce) ve `content` sayfasının yeni paneli anlatan kısımlarını yeniden yazar (dil çipleri, yan yana tablo, "Only missing", başlangıç yapılandırma değerleri, "Show all" sürümleri).

### `133_content_module_docs.sql` — Content yalnızca HTTP

Yalnızca docs. `connections` ve `limits-and-access` sayfaları Content'ten söz eder. `content` sayfası "Why HTTP" (ETag ve 304 önbelleği HTTP'nin parçasıdır), "Settings" (sekmeler Connection, Security, Rate limit, Access) ve "What is public" (oyun anahtarı oyunun içinde dağıtılır, yani her şey herkese açıktır) bölümlerini alır.

### `134_seo_description_saved.sql` — eski kayıtlı varsayılan açıklamayı düzeltme

Açılış sayfası editörü her alanı kaydediyordu; bu yüzden eski varsayılan açıklama sanki admin yazmış gibi kaldı ve 130 onu atladı. Bu dosya `en` ve `tr` açıklamalarını yalnızca eski varsayılana kelimesi kelimesine eşitse günceller. Adminin yazdığı bir açıklama olduğu gibi kalır.

### `135_member_keys.sql` — her üye kendi anahtarıyla imzalar

`site_settings.member_private` ve `member_public` (metin, varsayılan boş) ile `network_members.member_key` (metin) ekler. Main, genel yarıyı (public half) üyenin sertifikasına imzalar. Neden: içine sızılmış tek bir üye artık başka bir üye adına konuşamaz; gossip anahtarı yalnızca yabancıları dışarıda tutar. Hepsi `IF NOT EXISTS` kullanır. Kullanan: `Ansekai/backend/src/network/` (peers, gossip, network).

### `136_member_keys_docs.sql` — üye anahtarları hakkında cluster sayfası

Yalnızca docs, `cluster` sayfasında: sertifika ifadeleri, imzalı gossip, üye başına anahtarlar, rotasyonun yeni gossip ve ağ anahtarları vermesi, protokol biçimi 2 (sertifika anahtarı taşır taşımaz kullanılır; eski üyeler güncellenene kadar 1 konuşur).

### `137_forget_member_docs.sql` — bir üyeyi unutma

Docs: admin, diski kaybolmuş bir üyeyi unutabilir; adı boşta kalır, böylece yeni bir kurulum o adla katılabilir.

### `138_room_home_docs.sql` — başka sunuculardaki odalar

Docs: bir üye başka bir sunucuda oda açabilir, ama yalnızca home'u (home = bir oyunun yaşadığı sunucu) kendisi olan bir oyun için; sunucu main'e sorar.

### `139_billing_fixes.sql` — plan geçmişi ve "emin değil" ücret durumu

- `plan_history (user_id, plan, since)` tablosunu `plan_history_user` indeksiyle oluşturur. Bir planın üstündeki kullanım, geçerli plana göre değil, kendi ayının planına göre ücretlendirilir.
- Henüz satırı olmayan her kullanıcı için `users.created_at` kullanarak bir satır doldurur (backfill).
- `keep_plan_history()` tetikleyici fonksiyonu ve `users_plan_history` tetikleyicisi (`users` üzerinde `plan` için insert veya update sonrası): insert'te ya da plan gerçekten değiştiğinde bir satır yazar. Bir planın değiştiği her yol bundan geçer. Silinip yeniden oluşturulur, bu yüzden yeniden çalıştırmak güvenlidir.
- `overage_charges`: durum kontrolü artık `waiting`, `charged`, `failed`, `uncollectible`, `unsure` değerlerine izin verir ve yeni bir `sent_at` sütunu eklenir. Neden: Paddle'ın idempotency anahtarları yoktur, bu yüzden yanıtı hiç gelmeyen bir ücret, Paddle'ın işlemleri gerçekleşmediğini gösterene kadar yeniden gönderilmez. Kod: `Ansekai/backend/src/billing/billing.cpp`.

### `140_trials.sql` — ücretsiz deneme anahtarları

`site_settings.trials` JSONB ekler, varsayılan `{}`. Admin her ücretli planın denemesini açar ya da kapatır; adı geçmeyen plan, Paddle fiyatının sahip olduğu denemeyi korur.

### `141_prices.sql` — ortam başına Paddle fiyatları

`site_settings.prices` JSONB ekler, varsayılan `{}`, biçim `{"sandbox": {"sell": [...], "old": [...]}}`. 1.25.0'dan beri bütün fiyatlar burada durur, env dosyası bir kez okunur. Eskiler satılmaz, ama eski birine bağlı bir abonelik planını korur.

### `142_google_link_docs.sql` — Google ile giriş ve parolayla kayıtlar

`authentication` üzerinde docs: bir kayıt e-postasını hiç kanıtlamadı; bu yüzden Google aynı e-postayla girişi yaptırdığında oyuncu Google ile giriş yapar ve kaydın parolası kaybolur.

### `143_content_storage.sql` — Content, depolamada sayılır

Neden: 50 dilde 5000 metin ve 2 MB'lık bundle'ların 50 sürümü, hiçbir planın karşılığını ödemediği gigabaytlarca veriyi PostgreSQL'e koyabilirdi.
- `game_storage.content_bytes` sütunu.
- `add_content_storage(game, change)`: oyunun sahibini bulur; oyun yoksa ya da change 0 ise döner; aksi halde `game_storage.content_bytes` değerine (upsert) ve `users.storage_bytes` değerine ekler.
- `count_content_texts()`, `count_content_config()`, `count_content_bundles()`: insert, update veya delete için eklenen eksi çıkarılan oktet sayısını (anahtar artı değer ya da bundle `body`) hesaplayan ve `add_content_storage` çağıran tetikleyici fonksiyonlar.
- Üç `AFTER INSERT OR UPDATE OR DELETE` satır tetikleyicisi: `content_texts_storage`, `content_config_storage`, `content_bundles_storage` (önce silinir, yani yeniden çalıştırılabilir).
- `leave_storage()` değiştirilir: bir oyun gittiğinde sahip, depolamadan `data_bytes + realtime_bytes + content_bytes` ve `file_bytes` değerlerini kaybeder.
- Backfill: her oyunun mevcut content baytlarını hesaplar, ardından her kullanıcının `storage_bytes` değerini yeniden hesaplar.

### `144_login_devices.sql` — bilinen tarayıcılar

`login_devices (token_hash PK, user_id, created_at)` tablosunu `(user_id, created_at)` üzerinde bir indeksle oluşturur. Yabancılardan gelen elli yanlış parola bir hesabı beklemeye sokar, ama sahibinin kendi tarayıcısı (bir cookie ile tanınır) devam eder. Cookie yalnızca bir giriş denemesine izin verir; parola ve kod yine sorulur. Kod: `Ansekai/backend/src/auth/routes.cpp`.

### `145_physics_limits_docs.sql` — physics sayfası sınırları

`physics` üzerinde docs: 2D bir world'ün 65536 bölü `maxBodies` kadar sensörü vardır (en az 4); vektörler ve seçenekler düz tablo olarak okunur, hiçbir `__index` çalışmaz.

### `146_room_ended_heard.sql` — bir odanın bittiğini bir kez duyma

`rooms.ended_heard` BOOLEAN ekler, varsayılan false. Bir odayı başka bir sunucuda çalıştıran üye, bitişini tekrarlıyordu ve her seferinde kullanımı oyuna faturalanıyordu. Bayrak, bitişin bir kez sayılmasını sağlar. Kod: `Ansekai/backend/src/rooms/`.

### `147_signed_link_docs.sql` — imzalı bağlantılar oyunu izler

`files` üzerinde docs: imzalı bir bağlantı, durdurulmuş bir oyuna, aşım (overage) sınırına ve dosyalar için ayarlanan adreslere ve hız sınırlarına yine uyar.

### `148_link_bytes_docs.sql` — imzalı bağlantıları ne bitirir

`files` üzerinde docs: dosyayı silmek, yeni baytlar, başka bir erişim ya da yeni bir token sırrı (secret), önceki tüm bağlantıları bitirir.

### `149_hardening_docs.sql` — üç küçük docs sınırı

Docs: `rooms` (bir adım en çok 1000 mesaj ve 4 MB gönderir, bir yayın (broadcast) oyuncu başına bir kez sayılır), `physics` (`moveTo` saniyesi 1/240 ile 3600 arasında), `native-sdk` (`insecure_tls` yalnızca localhost ve 127.x için denetimi atlar).

### `150_worlds.sql` — world tabloları

- `worlds`: id, `game_id`, `name`, `engine` (kontrollü: `panel`, `unity`, `godot`), `version` (en yenisi, ilkinden önce 0), zaman damgaları, benzersiz `(game_id, name)`. Bir motordan gelen kilitlidir; yeni bir dışa aktarım yeni bir sürümdür.
- `world_versions`: anahtar `(world_id, version)`, `hash`, `size`, `bodies`, `triangles`, `source` JSONB. Bir sürüm, Kura'da `worlds/<game>/<hash>` yolunda tek bir dosyadır; eşit baytlar onu paylaşır. İndeks `world_versions_hash`.
- `world_file_gone()` artı `world_versions_gone` tetikleyicisi (delete sonrası): o oyunun başka hiçbir sürümü hash'i kullanmıyorsa, nesne yolunu `storage_trash` içine ekler (ya da `due_at` değerini şimdiye sıfırlar). Çöp süpürme (trash sweep) onu sonra Kura'dan kaldırır. Kod: `Ansekai/backend/src/worlds/`.

### `151_room_worlds.sql` — şablonlar bir world'e ad verir

`room_templates.world_id` ekler (`worlds` tablosuna FK, `ON DELETE SET NULL`) ve `room_template_versions` üzerinde `world_id`, `world_version`, `world_hash` ile `(world_id, world_version)` üzerinde kısmi (partial) bir indeks ekler. Yayınlama, world'ün o anda sahip olduğu sürümü korur, böylece çalışan bir oda bölümünü hiç değiştirmez.

### `152_kick_suspicion.sql` — atma eşiği

`room_templates.kick_suspicion` REAL ekler, NULL ya da kesinlikle 0 ile 1 arasında. NULL, kimsenin atılmadığı anlamına gelir.

### `153_worlds_docs.sql` — Worlds ve Synced objects sayfaları

"Server code" bölümüne iki sayfa ekler: `worlds` (sıra 252: Unity ve Godot dışa aktarımı, panel, şablonlar, oda kodu, kendi dışa aktarıcınız, sınırlar) ve `sync` (sıra 254: Unity, Godot, çağrılar olarak, odanın neyi kontrol ettiği, hileler, gecikme, sınırlar). Sonra `physics` (`world:castShape`), `rooms` (World satırı, `cheat` işleyicisi (handler), `ansekai.room.world`), `unity-sdk`, `godot-sdk` ve `native-sdk` (`ansekai_sync_*` çağrılarıyla sync bölümü) sayfalarını günceller.

### `154_unity_sdk_1_3_0.sql` — Unity kurulum etiketi

`unity-sdk` üzerinde `#upm/v1.1.0` değerini `#upm/v1.3.0` ile değiştirir.

### `155_world_objects_docs.sql` — world'ün hareketli nesneleri

Docs: hareket eden nesneler (`world:object(key)` ve çağrıları), dışa aktarıcı JSON'undaki `objects` listesi (anahtar 1 ile 64 harf, rakam, `-`, `_`; `motion` dynamic ya da kinematic; `mass`), `sync` üzerinde "Objects of the server", sınırlar (world'ün nesneleri oyuncu başına 8 ve oda başına 256 sınırına sayılır; tutulurken 30 m/s) ve native olay ifadeleri.

### `156_cheat_logs.sql` — hile raporları tablosu

`cheat_logs (id BIGSERIAL, game_id, template_name, failed, message, created_at)` tablosunu ve `(game_id, id DESC)` indeksini oluşturur. ScyllaDB olmayan sunucularda, log satırları gibi kullanılır; panel bunları listeler. Kod: `Ansekai/backend/src/logs/logs.cpp`.

### `157_interest_radius.sql` — ilgi yarıçapı (interest radius)

`room_templates.interest_radius` REAL ekler, NULL ya da 1 ile 10000 metre arasında. NULL, her nesneyi herkese gönderir.

### `158_sync_part3_docs.sql` — Web ve WebGL'de sync, ilgi alanı, hileler

Docs: sync çağrı tablosunda Web satırı, Web olayları, Rooms sekmesinde hile listesi, bir "Interest" bölümü, `web-sdk` içinde bir "Synced objects" bölümü.

### `159_world_editor_docs.sql` — world editörü

`worlds` üzerinde docs: panel editörü (şekil ekleme, gizmo).

### `160_room_sync_docs.sql` — oda kodunda senkronlanan konumları okuma

`sync` üzerinde docs: `ansekai.room.sync.position(player)` (Kumi: "Synced position") bir toplama (pickup) örneğiyle.

### `161_cube_party_docs.sql` — Cube Party demosu

`godot-sdk` üzerinde docs: demonun küpleri senkronlanan gövdelerdir (synced bodies).

### `162_unity_sdk_1_4_0.sql` — Unity kurulum etiketi

`#upm/v1.3.0` değerini `#upm/v1.4.0` ile değiştirir. 154'ten sonra gelmelidir.

### `163_sync_holding_docs.sql` — sync denetimi (audit)

Docs: tutulan bir top yine düşer (yeni rapor türü `float`, şüphe 0.25), kinematic duvar gecikmesi en düşük gidiş-dönüş süresini (en çok 300 ms) artı 200 ms kullanır, deploy anahtarı hile rotası e-postaları dışarıda bırakır, `setPosition` tutan kişinin önce gitmesine izin verir.

### `164_email_checks_docs.sql` — e-posta kontrolü hızı ve top yapışması

Docs: `email_taken`, bir oyunda adres başına saatte 100 ile hız sınırlıdır; tutanına sürekli itilen tutulan bir nesne geri alınır.

### `165_oauth_redirects.sql` — yönlendirme adresleri

`redirect_uri` değeri adres olmayan (`javascript:` gibi bir şema ya da içinde boşluk, kontrol karakteri, tırnak, süslü parantez veya ters eğik çizgi olan) bekleyen `oauth_requests` satırlarını ve `redirect_uris` içinde böyle bir adresi olan her programı `oauth_clients` tablosundan, ona ait her şeyle birlikte siler. Böyle bir program yeniden kaydolur.

### `166_codes_and_mail_order.sql` — e-postanın kodu, mail sırası, kullanılmış Google token'ları

- `email_codes.mailed` BOOLEAN: hangi satırların posta gönderdiği ve kod tuttuğu. Kod artık e-postasına aittir, bu yüzden bekleyen bütün kodlar bir kez silinir.
- `mail_outbox.priority` SMALLINT (0 hesapların kodları, 1 kayıtlar, 2 gerisi, varsayılan) ve `expires_at` (süresi dolan kod gönderilmez). Kısmi indeks `mail_outbox_waiting`, `(priority, id)` üzerinde yeniden kurulur.
- `google_tokens_used` tablosu (`token_hash` birincil anahtar, `used_at`, `expires_at`, `expires_at` üzerinde indeks): Google oyuncularının giriş yaptığı ID token'lar, süreleri dolana kadar.

### `167_purged_games.sql` — temizlenmiş oyunlardan kalanlar

`purged_at` taşıyan her oyun için `content_versions` (paketleri de onlarla gider), `content_texts`, `content_config`, `content_settings`, `deploy_keys` ve `data_leases` satırlarını siler. Bundan sonra aynısını `purge_game` yapar; trigger'lar içeriğin baytlarını hesabın bulut kaydından düşer.

### `168_limits_docs.sql` — docs'taki limitler

Docs. `worlds`: köşe, hull noktası ve örnek toplamları, şekillerin belleği, bir oyunun yüklemeleri. `files`: bir oyunun kaç dosya tuttuğu. `errors`: `too_many_files` ve yanlış parolalar için `rate_limited`. `authentication`: "Wrong passwords" bölümü ve bir Google ID token'ının bir kez giriş yaptığı. `configuration`: sekiz karakterlik kodlar ve beş mail. `installing`: kurulum kodu.

### `169_connection_limits_docs.sql` — bir bağlantı ne kadar yaşar

Docs. `configuration`: `ANSEKAI_ADDRESS_LIMIT` ve `ANSEKAI_SOCKET_QUIET`. `connections`: "How long a connection lives" bölümü (bir şey söylemeyen WebSocket'in ping'i, hiçbir şey okumayan istemci, duran yükleme, her portta bir adresin 256 bağlantısı).

### `170_shares_docs.sql` — bir oyunun sunucudaki zamanı

Docs. `plugins`: bir plugin'in 256 rpc'si ve 64 zamanlayıcısı, bir çalıştırmanın ve tek bir çağrısının ne kadar sürebileceği. `loops`: bir oyunun bütün loop'larının beklemeleri, bir saniyede kod sürelerinin on katı. `rooms`: bir oyunun bütün odalarının bir sunucuda paylaştığı zaman ve fazlasını aldıklarında tick'lerinin geç geldiği.

### `171_sync_objects.sql` — senkronlanan bir prefab'ın ne olduğunu şablon söyler

`room_templates.sync_objects` (JSONB, not null, `[]`): bir odanın her prefab'ı neyle denetlediği; şekil, merkez, hız, basamak ve skin. `rooms::read_prefabs` okur. Önceden nesneyi üreten istemciden gelirdi.

Docs. `sync`: "What the template says" bölümü; zamanın, hızın, ilgi yarıçapının ve nesne sayısının nasıl sayıldığı, kaydı olan bir şablonun her prefab için bir kayda ihtiyaç duyduğu ve hiç kaydı olmayanın yalnızca hızı denetlediği. `ansekai.room.kick` geçen her sayfa: atılan bir oyuncunun birkaç saniye beklediği ve `ansekai.room.spectate`. `rooms`, `web-sdk`, `native-sdk`, `unity-sdk`, `godot-sdk`: şeklin ve hızın artık nerede ayarlandığı. `errors`: `kicked`, `line_full`, `too_many_spawns`, `too_soon`, `unknown_prefab`.

### `172_billing_floors.sql` — daha yüksek bir limit altında kullanılan borç olarak kalır

Yeni tablo `overage_floors` (`user_id`, `YYYY-MM` biçiminde `month`, `cents` >= 0, kullanıcı ve ay üzerinde birincil anahtar, kullanıcıyla birlikte silinir): bir hesabın, sonradan düşürdüğü bir limit altında bir ayda planının üstünde kullandığı tutar. Bir limit düşerken `billing.cpp` içindeki `keep_used` yazar, `used_above` okur.

Docs. `plans-and-billing`: "When a card is refused" bölümü; bir tahsilatın kaç kez denendiği, ikinci retten sonra plan üstü kullanımın durduğu, açık tutarın ve **Try again** düğmesinin nerede olduğu, banka üzerinden geri alınan bir ödemenin onu banka geri verene kadar durdurduğu ve daha düşük bir limitin yalnızca kendisinden sonrasını tuttuğu.

### `173_join_codes.sql` — katılım kodları, unutulan anahtarlar, ScyllaDB girişi

Yeni tablo `network_invites` (birincil anahtar `code_hash`, `name`, `created_at`, `expires_at`, `used_at`, `used_by`): adminin yeni sunucular için yaptığı kodlar, yalnızca sırlarının SHA-256'sı. `name` boşsa onu herhangi bir sunucu kullanabilir. Yeni tablo `network_forgotten` (birincil anahtar `member_key`, `name`, `forgotten_at`): adminin unuttuğu üyelerin anahtarları; ad serbest olsa da onlardan birini taşıyan bir sertifika artık geçmez; onunla imzalanmış aylar faturada kalır.

`network_removed.member_key` (metin, varsayılan boş): çıkarılmış bir üyenin kullanımını neyle imzaladığı, ayları faturada kalır. `network_members.signs_keys` (boolean, false): anahtarları isteyen sorusunu bir kez imzalamış bir üye hep imzalamak zorundadır. `site_settings.scylla_user` ve `scylla_password` (metin, boş): Ağ sayfasındaki ScyllaDB girişi, şifre `site::secrets::seal` ile kilitlidir.

### `174_join_docs.sql` — ağın docs sayfaları

`cluster`: bir sunucunun kodla nasıl katıldığı, yalnızca main'in kabul ettiği ve anahtarının kodla geldiği, bir ada ne olduğu, ScyllaDB girişi ve TLS, imzalı satırlar, Ağ sayfasının hangi veritabanlarını gösterdiği, tek bir üye için olan ve bir kez geçerli çağrılar, biçim 3. `configuration`: `ANSEKAI_NETWORK_KEY` bir katılım kodu alır, `ANSEKAI_NETWORK_SEEDS` yoktur, `ANSEKAI_SCYLLA_USER`, `ANSEKAI_SCYLLA_PASSWORD` ve `ANSEKAI_SCYLLA_CA`. `installing`: bir oyun node'u kodla katılır.

### `175_gossip_incarnation.sql` — bir sunucunun ayakta olduğunu söylediği sayı

`site_settings.gossip_incarnation` (bigint, 0): bu sunucunun diğerlerine söylediği son incarnation. Bir sonraki başlangıç onun üstünden devam eder, saat önceden ileri olup geri alınmış olsa bile.

### `176_infrastructure_docs.sql` — silinen dosyalar, toplamlar ve uzaktaki sunucular hakkındaki docs sayfaları

`files`: bir yükleme bildirdiği kadarını getirir ve 12 saat içinde biter, silinen bir dosyanın baytları iki gün kalır. `cache`: silinen bir oyuncu anahtarlarını da götürür, küçülen bir sınır en uzun süredir kullanılmayan anahtarları düşürür. `player-data` ve `errors`: hiçbir sayının tutamadığı bir toplam, `upload_too_slow`, JSON derinliği, küçük harfli id'ler. `rooms`: home uzaktayken ne olduğu ve bir anahtarda son sözün kimde olduğu. `configuration`: `ANSEKAI_KEEP_DELETED`, `ANSEKAI_FILE_CHECK`. `cluster`: bir member'a çağrının süresi ve boyutu, yavaş isim sunucuları, ağdan çıkarılmış bir home.

### `177_count_by_statement.sql` — ifade başına sayaçlar ve çöpte boyutlar

`storage_trash`, `bytes` (bir nesnenin boyutu, biri depoya bakana kadar boş) ve `game` (nesnenin adından yapılır) sütunlarını alır. Böylece bir oyunun orada yalnızca belli bir miktarı bekleyebilir ve diskte yer azaldığında önce en büyükler gider.

Her oyunun `game_storage` satırı ilk andan itibaren vardır: `games_counters` trigger'ı `start_counters()` ile onu oyunla birlikte yapar, satırı olmayan oyunlar da onu burada alır. Yazan herkes bu satırı diğerlerinden önce alır (`data::line_up`), henüz olmayan bir satır ise alınamaz.

Bir oyunun tuttuğu, her satır için değil her ifade için bir kez sayılır. Çok satır silen bir ifade aynı iki sayacı her satır için değiştirirdi, her değişiklik bir öncekinden biraz daha yavaş: 18.000 satır 13 saniye sürerdi, artık 0,03 sürer. Trigger'lar ifadenin değişen satırlarını okur (`REFERENCING OLD TABLE AS removed NEW TABLE AS added`), oyuna göre toplar ve yardımcıyı bir kez çağırır.

| Tablo | Trigger'lar | Yardımcı |
| --- | --- | --- |
| `player_data`, `realtime_nodes` | satır başına çalışan eskisi, her seferinde tek satırın yazıldığı INSERT ve UPDATE için kalır; DELETE için `player_data_removed`, `realtime_nodes_removed` | `add_storage` |
| `content_texts`, `content_config`, `content_bundles` | `<tablo>_added`, `<tablo>_changed`, `<tablo>_removed` | `add_content_storage` |
| `storage_files` | `storage_files_added`, `storage_files_changed`, `storage_files_removed`; son ikisi eski nesneyi boyutuyla `storage_trash`'e de koyar | `add_file_storage`, burada yeni |

### `178_access_ends_at_once.sql` — bir hesabı açan her şey için tek numara
`users.access_epoch`, bir hesabın parolası ya da e-postası değişince artar; `email_codes` ve `second_factor_tickets`, yapıldıkları andaki numarayı taşır. Migration çalışırken bekleyenlerin değeri hesapları gibi 0'dır ve geçerli kalırlar. `oauth_tokens.names_family`, ailesini yazan yenileme token'larını eskilerden ayırır. Bir indeks, bir hesabın kodlarını bulur.

### `179_billing_starts.sql` — kullanım yalnızca ödemeler çalışırken ödenir
`billing_spans`, ödemelerin ne zaman ve Paddle'ın hangi ortamında çalıştığını tutar: milisaniye olan `started_at`, her hesap bir kez ölçülene kadar boştur, bu tutulmadan önce çalışan ödemeler için 0'dır; `ended_at` çalışanda boştur (indeksi en fazla birine izin verir). `overage_use`, her hesap, ay ve sunucu için en son görülen sayıları (`seen`, `seen_at`) ve bunların ne kadarının hangi ortamda fiyatı olduğunu (`counted`) tutar; main'in sunucusu boş addır. `billing_servers`, her sunucunun her şeyi ne zamana kadar söylediğini tutar. Bunları `billing/counted.cpp` yazar. `plans-and-billing` sayfası, ödemesiz kullanımın ücretsiz olduğunu söyler.

### `180_rooms_elsewhere_docs.sql` — kodun açtığı odalar ve başka sunuculardaki odalar hakkındaki docs sayfası
`rooms` docs sayfasını metni üzerinde `replace` ile değiştirir: kodun açtığı bir oda çalıştırması kaydedilince başlar, home'u bekleyen bir çağrı on saniye sonra biter ve bir oyunun 32 MB'ı başka bir sunucuda bekleyebilir.

### `181_limits_docs.sql` — sınırların belgeleri
`cache`, `cluster`, `configuration`, `files`, `errors`, `player-data`, `luau`, `physics`, `worlds` ve `lag-compensation` sayfalarındaki cümleleri `replace` ile değiştirir: cache'teki bir anahtarın bellekte ne tuttuğu, en yavaş yükleme, `player_not_found`, `database_unavailable` ve `connection_lost`, kodun, bir dünya adımının ve bir çökmenin nasıl bittiği.

### `182_cache_parts_docs.sql` — cache'in paylarının belgeleri
`cluster` sayfasındaki bir cümleyi değiştirir: yalnızca bir hesabın payından kullandığı sayılır, hesaplar paylarının var olandan fazlasını kullanınca paylar küçülür.

### `183_use_by_membership.sql` — yeniden katılan bir sunucu sıfırdan sayar
`overage_use.joined`, saklanan sayıların ait olduğu sunucu üyeliğinin ne zaman başladığını milisaniye olarak söyler; bitmiş bir üyelik ve main'in kendisi için 0'dır. `joined_for`, onunla birlikte yazılan `seen_at` değeridir: eski bir sürüme dönen bir main yalnızca `seen_at` değerini değiştirir ve `joined` o zaman artık geçerli olmaz. Önceki satırlar boştur, `billing/counted.cpp`'nin sonraki bakışı onları doldurur.

### `184_room_writes.sql` — bir home'un başka sunuculardaki odalar için yaptıkları
`room_writes`, her oyun ve odalarının sunucusu için yapılmış son yazmanın numarasını, sunucunun oyunun kendi tarafına verdiği ad altında tutar ve yazmaların transaction'ında kaydedilir. Kendi tablosudur, çünkü satırlarını başka kimse kilitlemez. `rooms.told_use`, home'u onu en son saydığında başka sunucudaki bir odanın toplamda ne kullandığıdır; `told_at` ise bunu söyleyen beat'in anıdır: eski sürümdeki bir main yalnızca `beat_at` değerini ilerletir ve toplam o zaman artık geçerli olmaz. İkisi de kaybolan bir cevap içindir: yeniden gelen, home yeniden başladıktan sonra da bir kez sayılır. `rooms/network.cpp` yazar.

### `185_files_counted.sql` — bir oyunun dosyaları sayılır
`game_storage.files`, bir oyunun dosyalarını baytlarının yanında sayar, `storage_files`'ın trigger'ları tutar (`add_files`). Boş bir dosya bayt tutmaz ve bir hesabın sınırı bütün oyunları için bu sayıyı ister. İkinci kilidin 300 ms'si vardır: yanındaki daha eski bir sunucu iki tabloyu iki sırada da alabilir ve migration, PostgreSQL onun için bir yüklemeyi bitirmeden geri çekilir.

### `186_resting_code_docs.sql` — dinlenen kodun belgeleri
`luau` ve `files` sayfalarındaki birer cümleyi değiştirir: sunucunun birlikte bittiği oyunun kodu dinlenir ve bir hesabın dosyaları birlikte sayılır.

### `187_unity_sdk_1_4_2.sql` — Unity kurulum etiketi
`unity-sdk` üzerinde `#upm/v1.4.0` değerini `#upm/v1.4.2` ile değiştirir. 162'den sonra gelmelidir.

### `188_game_mail.sql`: oyunların mail hesapları ve mailleri
`game_mail_accounts` tablosu: bir geliştiricinin oyununa bağladığı bir mail adresi; `host`, `port` (465, 587 ya da 2525), `username`, `password` (sunucunun anahtarıyla kilitli), `per_day` (sağlayıcının günde aldığı) ve `is_main` (bir indeksle oyun başına bir tane). `tested_at` bir deneme ulaşana kadar boştur, ondan önce oyunculara bir şey gitmez. `rest_until`, `rests`, `texts_refused`, `slow_until`, `served_at`, `last_stage` ve `last_code`, göndericinin hesap hakkındaki belleğidir.

`game_mails` tablosu: bekleyen bir mail ve diğerlerinin ne olduğu. `type`, `reset`, `verify`, `change`, `move`, `custom` ya da `test`; `state`, `waiting`, `sent`, `unsure` ya da `failed` olur. `priority` kodları öne alır, `next_at` ve `expires_at` ne zamandan ne zamana kadar gidebileceğini söyler, `dedupe_key` kodun verdiği key'dir (başarısızlar dışında oyuncu başına bir tane). `to_address` yalnız bir denemede vardır: diğer her mail adresi giderken okur. `player_id`'nin bilerek yabancı anahtarı yoktur; sunucu kodunun transaction'ında yazılan bir mail başkalarını oyuncu için bekletirdi.

Kod: `backend/src/game_mail/`, bkz. [backend-game-mail](../backend-game-mail/README.md).

### `189_player_codes.sql`: kanıtlanmış bir e-posta ve onun kodları
`players.email_verified_at`, bir oyuncunun e-postasını ne zaman kanıtladığıdır. `gmail.com` adresi olan Google oyuncuları hemen kanıtlanmış sayılır. `players.access_epoch`, bir hesaba giren eski yollar her kapandığında artar; 178'in `users.access_epoch`'u panel hesapları için aynısını yapar. `player_codes` tablosu: bir kod için bilet (SHA-256'sı), `purpose`'u (`reset`, `verify`, `change`), kodun gittiği adres, bir değişiklik için `from_address` ve `both_codes`, yapıldığı `access_epoch`, `mailed`, `tries` ve `expires_at`. Kodun kendisi orada yoktur, sunucunun diskindeki bir anahtarla biletten yapılır. `players/codes.cpp` yazar.

### `190_mail_templates.sql`: bir oyunun mailleri nasıl görünür
`mail_templates` (kodun söylediği ad, en yeni `version`), `mail_template_versions` (JSONB olarak `content`; her kayıt yeni bir satırdır ve hiçbiri değişmez), `mail_images` (bayt olarak bir PNG) ve `mail_looks` (kodlu maillerin rengi ve logosu) tabloları. `game_mails`, `template_id`, `template_version` ve mail bitince boşalan değerleri tutan `params` sütunlarını alır.

### `191_mail_refusals.sql`: bir oyuncunun istemedikleri
`mail_refusals` tablosu: bir oyuncu tek bir şablona ya da bir adresten gelen her şeye hayır dedi, id'leriyle değil adlarıyla. `mail_links` tablosu: bir mailin altındaki linkin neyi temsil ettiği, 256 bitlik rastgele bir anahtarla. Mailin gittiği posta kutusunu tutar, bu yüzden bir oyuncunun eski posta kutusu yenisi için hiçbir şeyi değiştirmez. `player_id`'nin yabancı anahtarı yoktur, gönderici oyuncuyu tutanı beklerdi.

### `192_mail_template_images.sql`: bir sürüm hangi resimleri gösterir
`mail_template_versions.images` bir sürümün resimlerini listeler; böylece temizlik, hiçbir sürümün göstermediği resimleri metin okumadan bulur. `mail_refusals.template_id` adın yanında id'yi tutar ve birincil anahtarın parçasıdır: bir hayır, sonra adı ne olursa olsun bu şablon için geçerlidir. Temizlik ve bir sürümle bekleyen mailler için indeksler.

### `193_mail_queue.sql`: oyunların maillerinin kuyruğu
Biten mailler hesapları kaldırılınca kalır; böylece giden bir mailin key'i ve bir oyuncunun günlük on maili sayılmaya devam eder. `game_mail_accounts.texts_rest_until`: reddedilen metinlerden sonra kodun gönderdiklerinin ne zamana kadar dinlendiği, kodlar devam eder. `mail_template_names` tablosu: bir şablonun taşıdığı adlar. Bekleyen denemeler ve eski mailler için indeksler.

### `194_mail_accounts_apart.sql`: bir mail kaldırılan hesabın id'sini tutar
`game_mails.account_id`'nin yabancı anahtarını ve indeksini kaldırır. Id'yi bir aylık mailden çıkarmak, onlardan birini bekleyen herkesi bekletirdi.

### `195_hero_scenes.sql`: landing'in sahneleri
`site_settings.hero` (JSONB, `{}`): landing başlığının arkasındaki sahneler, adminin ayarladığı gibi, sıraları ve metinleriyle. Boşsa sunucuyla gelenler gösterilir. `hero_files` tablosu: yeni sahnelerin videoları ve resimleri (`kind`, `content_type`, `size`, `etag`), baytları aynı id ile dosya deposundadır. Kod: `site/hero.cpp`.

### `196_mail_docs.sql`: Mail'in belgeleri
`mail` sayfasını (Modules bölümü, konum 170) `ON CONFLICT (slug) DO NOTHING` ile ekler. `authentication`, `luau`, `plugins`, `kumi`, `web-sdk`, `godot-sdk`, `unity-sdk`, `native-sdk`, `errors`, `introduction` ve `plans-and-billing` sayfalarını `replace` ile değiştirir: maille gelen kodlar, `ansekai.mail`, `player.verified` hook'u, her SDK'nın çağrıları, yeni hata kodları ve her planın adresleri. `unity-sdk` ve `connections` ayrıca odalar için daha açık bir örnek ve bir tarayıcının odaya nasıl katıldığını alır.

### `197_mail_languages.sql`: kodlu maillerin tasarımları, şablonların dilleri
`mail_code_designs` tablosu: bir oyunun kodlu maillerinin nasıl göründüğü, her `kind` (`reset`, `verify`, `change`) için bir satır; JSONB olarak `content` ve temizliğin tuttuğu resimler olan `images` ile. Bu maillerin sözleri sunucunundur ve hiçbir satırda durmaz. Satırı olmayan bir tür, `mail_looks`'taki (190) rengi ve logoyu alır.

Bir şablonun dilleri sütun istemez: metinleri bir sürümün `content`'inde durur. Önceki sürümler olduğu gibi kalır, sunucu iki biçimi de okur. Bir mailin gittiği dil, 188'in `game_mails.locale` sütunudur.

### `198_mail_languages_docs.sql`: dillerin, editörün ve görünümlerin belgeleri
`mail` sayfasını `replace` ile değiştirir: adreslerin nerede bağlandığı (oyunun ayarları, Mail sekmesi), editör ve parçaları, diller ve eksik bir dilde ne olduğu, önizleme ve deneme, kodlu mailler, `ansekai.mail.send` çağrısının `language`'i ve `no_language`'i, bir de Kumi. `authentication` ve `errors` da adresin ayarlarda olduğunu söyler. 196'dan sonra gelmelidir.

### `199_mail_pictures_docs.sql`: QR kodların, yazı tiplerinin ve resimlerin belgeleri
`mail` sayfasını `replace` ile değiştirir: parça listesindeki QR kod, mailin tamamı ve bir parça için yazı tipleri, bir QR kodun ne taşıdığı ve nasıl göründüğü, mailin içindeki ya da bir URL'den gelen bir resim, resmin kendi yüksekliği ve **Address of a picture** parametresi. Hiçbir tablo değişmez: bir yazı tipi, bir QR kod, bir resmin adresi ve yüksekliği bir şablonun ya da bir tasarımın `content`'inde durur. 198'den sonra gelmelidir.

### `200_usage_days.sql`: bir oyunun her gün ne kullandığı
`usage_days` tablosunu oluşturur, her oyun ve gün (UTC) için bir satır: aylık dört tablonun sayıları ve odaların payı loop'larınkinden ayrı. Meter bunu aylarla aynı transaction'da yazar. Güne göre bir indeks eskilerin silinmesine yarar. Öncesi için hiçbir şey doldurulmaz: o kullanımın günü yoktur.

### `201_costs_docs.sql`: Costs'un belgeleri
`plans-and-billing` sayfasını `replace` ile değiştirir: faturanın altına **Costs** bölümü, her hizmette neyin sayıldığı ve sayfanın neyi söyleyemediği.

### `202_jams.sql`: game jam'ler
`jams` (ad, link, kod, dört limit, yer sayısı, bitiş), `jam_members` (kim, nasıl ve hangi itch.io hesabıyla katıldı, bir de `game_id`, jam'in verdiği yerdeki oyun; bir oyun en çok bir yerdedir) ve `itch_accounts` (bir itch.io hesabı burada tek hesaba) tablolarını oluşturur. Bir oyunun jam'inin plana eklediği ve bittiği saniyeyle `games.extra_limits`, loop'ları ve diğer sunucuları henüz uymamış hesabın işareti `users.jams_unsettled` ve `site_settings.itch_client_id` sütunlarını ekler.

### `203_jams_docs.sql`: game jam'lerin belgeleri
`plans-and-billing` ve `admin-side` sayfalarını `replace` ile değiştirir: katılımcılar ne alır, nasıl katılır ve jam için oyunu nasıl seçer, admin bir jam'i nasıl ekler.

### `204_jams_by_hand_docs.sql`: elle yazılan jam'ler
`admin-side` sayfasına, itch.io sunucuyu sayfalarından uzak tuttuğunda ne yapılacağını ekler.

### `205_jams_by_code_docs.sql`: sadece kodla girilen jam'ler
`plans-and-billing` ve `admin-side` sayfalarını değiştirir: artık kimse itch.io ile giriş yapmaz, tek giriş yolu koddur ve linki jam'in sayfasında durabilir.

### `206_ready_mail.sql`: oyun mailleri için bizim adreslerimiz
`game_mail_accounts` tablosuna `kind` (`own` ya da `ready`) ve cevap adresi ekler. Main'de: `ready_names` (@'den önceki kısım ve oyunu), `ready_mails` (Amazon'a verilen her mail, bir ay, adresi olmadan), `ready_blocked`, `mail_testers` ve `mail_limit_requests`. Hesaplar onaylanan günlük mail sayısını ve durdurulma nedenini, site ayarları anahtarı ve kontrolünü alır. `mail_usage` ve `usage_days.mails` bunları fatura için sayar. `players.email_sure_at`, bir oyuncunun adresini bu adreslerden gelen bir mailin ya da Google'ın ne zaman kanıtladığını, `player_codes.ours` ise bir kodun böyle bir adresten gittiğini söyler. Var olan oyuncular için hiçbir şey doldurulmaz: kodlarının hangi yoldan gittiğini kimse bilemez, bunu Google ile sonraki giriş ya da bir kod daha getirir.

### `207_jam_gifts.sql`: bir game jam'in katılımcılarına hediyeler
`jam_gifts` (plan ve ay ya da sent; herkes, oyunu olanlar ya da tek kişi için; hemen ya da sonunda; ne zaman başladı, bitti ya da iptal edildi) ve `jam_gift_people` (bir hediyenin her kişide ne olduğu, ikisi için bir kez) tablolarını oluşturur. Benzersiz `plan_gifts.source` sütununu ekler: bir planın ne için verildiği, böylece hiçbir şey iki kez verilmez. Bir bakiye kaydının türü `gift` olabilir. `jams.let_in` durur, artık hiçbir şey onu okumaz.

### `208_docs_mcp_docs.sql`: MCP üzerinden dokümanlar
`ai-assistants` sayfasını `replace` ile değiştirir: **Connect**'in üstüne **Ask the docs** bölümü, hesap istemeyen `/mcp/docs` adresi ve onu Claude Code'a, Cursor'a, VS Code'a ve diğerlerine ekleme yolu. Hiçbir tablo değişmez, dokümanlardaki aramanın dizini bellektedir.

### `209_jam_gifts_docs.sql`: hediyelerin belgeleri
`admin-side` (admin nasıl hediye verir, kim hemen içeridedir) ve `plans-and-billing` (linkle kayıt olan içeridedir, hediye nedir) sayfalarını `replace` ile değiştirir.

### `210_ready_mail_docs.sql`: Ansekai adreslerinin belgeleri
Dört sayfayı `replace` ile değiştirir: `mail` (bir oyun adresini nasıl alır, deneme alanlar, bir günün mailleri, adresi iyi tutan şeyler, bir e-postanın hangi kanıtının sayıldığı, kodun duyduğu cevaplar), `plans-and-billing` (planların sayıları, fiyat, limitte ne durur, hediye edilen bir planın bakiyeden devam ettiği), `admin-side` (**Mail** sayfası) ve `configuration` (Amazon SES'in altı ayarı). Tablo değişmez, onlar 206'dadır.

### `211_plans.sql`: veritabanındaki planlar
`plans` tablosunu yapar: kalıcı id, iki dilde ad ve notlar, cent olarak fiyat, aralığı CHECK olarak duran her limit, bir planın ne zaman durdurulduğu ve silindiği. Ücretsiz olan yalnızca Solo'dur, o hiç durdurulmaz ve silinmez. Solo, Studio ve Live derlemedeki sayılarla yazılır. 002'nin `users.plan` üzerindeki CHECK'i gider, bir hesap tablodaki herhangi bir plana sahip olabilir. Bir node diğer planları, onlara sahip hesaplarla birlikte alır. Bkz. [`plans.cpp`](../backend-auth/part-1.md#srcauthplanscpp--plan-tablosu).

### `212_admin_gate.sql`: admin tarafını açmak ve kritik işler
`sessions.admin_until` (bu oturumun admin tarafını ne zamana kadar kullanabileceği) ve `sessions.admin_ready_at` (parola ve ikinci adımla bir girişin onu ne zaman yaptığı). `second_factor_tickets.with_password`: ilk adım parolaydı. `users.admin_fails` ve `admin_fails_since`: admin tarafındaki yanlış parola ve kodlar, girişinkilerden ayrı. `admin_confirms` tablosu: bir postanın kodunu bekleyenler, her bilet için özetleri, isteğin özeti, sözleri, denemeleri ve ne zaman kullanıldığı ya da biteceğiyle bir satır.

### `213_plan_prices.sql`: bir aboneliğin ne ödediği
`billing_subscriptions`, Paddle'ın her olayıyla yazılan `price_id`, `price_cents` ve `currency` sütunlarını alır. Bir planın fiyatları zamanla değişir, bir abonelik kendininkini korur: panel onu gösterir, beklenen gelir onunla sayılır. Önceki satırlar, saatlik kontrol Paddle'a bir kez sorana kadar boştur; ücretsiz denemede olanlar, denemeyi bitiren olaya kadar. Planların fiyatları 141'deki `site_settings.prices` içinde kalır, dosya girdilerinin artık hangi alanları olduğunu yazar.

### `214_plans_docs.sql`: planların, admin tarafının kodlarının ve fiyatların docs metinleri
`admin-side` sayfasına Planlar sayfası, admin tarafını parola, uygulama ve e-postayla açmak, neyin yeniden sorduğu ve e-posta gelmediğinde ne yapılacağı eklenir. `plans-and-billing`, üç planın yeni bir sunucunun başladıkları olduğunu, birinde olan bir planın asla değişmediğini ve bir planın artık satılmamasının ne demek olduğunu söyler. `configuration`, Paddle ayarlarını, fiyatların nereye gittiğini ve `ansekai --admin-code`'u alır. `installing`, `balance`, `mail`, `cluster`, `errors` ve `rooms` sayfalarında küçük değişiklikler.

### `215_refused_trials.sql`: bitmesi gereken bir deneme
`billing_subscriptions` için tek bir sütun: `trial_refused`. Admin planın denemesini kapatmışken başlayan bir denemede true olur. Sunucu buna aboneliği ilk kaydettiğinde bir kez karar verir, bu yüzden süren bir deneme bu anahtarla hiç bitmez. Reddedilenleri billing thread'i bitirir, Paddle'a ulaşılamadıysa bir saat sonra da.

### `216_usage_told.sql`: main üzerinden kullanım
ScyllaDB'si olmayan bir ağ için, main'inde dolar. Bir node'da `usage_told` yalnız main'in ona verdiği satırları tutar, main uzaktayken başlatılırsa diye. `usage_told`, her hesap, tür (`saves`, `2026-12` gibi bir ay, `told`) ve sunucunun en yeni satırını, sunucunun imzaladığı haliyle tutar; ne zaman söylediği ve main'in onu ne zaman aldığıyla. `most`, `used_until` ve `rate`, `usage/brake.cpp`'nin frenine aittir; satır artık daha azını söylüyorsa limitler `most`'u sayar. `thrown` ve `good`, adminin en son attığı ve ondan önceki en büyük sayılardır. `usage_apart`, olması gerekenden fazlasını söyleyen satırları admin karar verene kadar, sunucunun ilkinden önce her şeyi ne zamana kadar söylediğiyle (`heard`), `usage_left` ayrılan sunucuların aylarını tutar. `billing_servers.counts_from`, bir sunucudaki kullanımın ne zamandan beri sayıldığıdır. İlk üçünü `usage/member_store.cpp`, sonuncuyu `billing/counted.cpp` yazar.

### `217_usage_docs.sql`: birçok sunucudaki kullanımın docs metinleri
`cluster` (ScyllaDB olmadan), `configuration` (`ANSEKAI_USAGE_DOLLARS_AN_HOUR`), `installing`, `plans-and-billing` (bütün sunucular için tek alan ve dolunca ne olduğu) ve `admin-side` (Network sayfasındaki kart) sayfalarını `replace` ile değiştirir.

### `218_new_games.sql`: hangi sunucular yeni oyun kabul eder ve bir üye nereden cevap verir
`network_members` üzerinde iki sütun. `takes_games`, admin ya da sunucunun kurulumu hayır demediyse true'dur; onu yalnızca main, yeni bir oyunun home'unu seçerken okur. Gossip onu hiç değiştirmez; gossip'in kendi yazmak zorunda kaldığı bir satır ise admin söyleyene kadar yeni oyun kabul etmez. `addresses`, bir üyenin son bir günde bu sunucunun ping'ine nereden cevap verdiğini, altında cevap verdiği gossip anahtarının bir işaretiyle söyler (`{"key": ..., "at": {ip: saniye}}`): gossip yazar; firewall listesi ve gossip'in bir sonraki başlangıcı okur.

### `219_network_docs.sql`: yeni oyunların, ödeme bağlantılarının ve kilitli kopyaların docs metinleri
`cluster` (hangi sunucular yeni oyun kabul eder, bir üye nerededir, diğer sunuculardaki kopyalar), `configuration` (Paddle'ın varsayılan ödeme bağlantısı), `installing` ve `admin-side` sayfalarını `replace` ile değiştirir. Hiçbir şey bulamayan bir `replace` bunu söylemez: iki dosya aynı satırı değiştiriyorsa sonraki, öncekinin orada bıraktığını aramalıdır.

### `220_office.sql`: main hangi makine ve neyi kapatır
`office` şeması; yalnızca bu sunucuyla ilgilidir, başkasından asla alınmaz. `papers` bu sunucunun gördüğü her kağıdı tutar, `private_key` yalnız kendi kağıdında doludur. `here` tek satırdır: kök anahtarı olmayan bir main'in numarası, son başlangıçları, parayla ilgili kaç şey olduğu, ücretlerin tutulup tutulmadığı, kopyanın ne zaman yapıldığı ve hangi geri yüklemeden geçtiği. `told` bu main'in kağıdını hangi üyelerin bildiğini söyler. `parts` geri yüklemeden sonra bakılanları durumları, bekleme nedenleri ve sayfanın satırlarıyla tutar. `apart` başka bir sunucunun farklı bildiği hesapları, admin seçene kadar tutar.

### `221_charges_known.sql`: bir ücretin numarası
`overage_charges.office` bir ücretin hangi görev numarası altında gönderildiğidir. Önceki bir numara altında cevap almamış olan kendiliğinden yeniden gönderilmez. Bir index, ücreti Paddle'ın işlemiyle bulur.

### `222_office_log.sql`: değişiklik kaydı
`office` şeması ve kaydın tabloları: `log_word`, `log_fresh`, `log_lines`, `log_batches`, `log_shadow`, `log_armed` ve `log_lost` sequence'i, bkz. [backend-office](../backend-office/README.md). Burada hiç trigger kurulmaz: onlara yalnızca bir main'in ihtiyacı vardır ve sunucu onları `office/tables.cpp` içindeki listeden, tabloları birer birer ele alarak kurar. Hepsini bir seferde kuran bir migration, main'in bütün tablolarını birlikte tutardı.

### `223_came_from.sql`: bir hesabın nereden geldiği
`users`, `email_codes` ve `pre_registrations` üzerinde `came_from`; `CHECK` ile a'dan z'ye harfler, rakamlar ve eksi işaretinden 1 ila 32 karakter. Etiket, kayıt kodunun ya da başvurunun yanında bekler ve hesap açıldığında ona geçer.

### `224_life.sql`: bunun bir sunucunun hangi ömrü olduğu
`site_settings` tablosunda bir sütun: sunucunun bir kopyadan ya da taşınarak bu makineye getirildiği saniye, ilk makinesinden hiç ayrılmadıysa 0. `ansekai --after-restore` yazar (`office/restore.cpp`), `network/life.cpp` okur.

### `225_way_back_docs.sql`: geri gelmenin ve taşınmanın docs metinleri
`cluster`, `installing` ve `configuration` sayfalarını `replace` ile değiştirir: kilitli kopyalarda oyuncuların dosyaları ve onlara ayrılan yer, bir kopyanın ne kadar kaldığı, bir sunucuyu geri getirmek, birini taşımak, ve daha sonraki ömür.

### `226_office_docs.sql`: numaranın ve geri yüklemenin docs metinleri
`cluster` (main hangi makine) ve `admin-side` (Geri yüklemeden sonra kartı) sayfalarını `replace` ile değiştirir. `219` ve `217`'nin bıraktığı başlıkları arar.

### `227_log_docs.sql`: kaydın ve etiketlerin docs metinleri
`admin-side` (bir hatayı geri almak, hesapların nereden geldiği) ve `configuration` (kaydın ayarları) sayfalarını `replace` ile değiştirir.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlam |
| --- | --- | --- |
| `content_settings.default_language` | `en` | Bir oyunun varsayılan dili |
| `content_config.type` | bool, int, float, string, json | İzin verilen türler |
| overage status | waiting, charged, failed, uncollectible, unsure | Ücret durumları |
| `worlds.engine` | panel, unity, godot | Bir world'ün nereden geldiği |
| `kick_suspicion` | 0 < x < 1 ya da NULL | Atma eşiği |
| `interest_radius` | 1 ile 10000 arası ya da NULL | Metre |
| `game_mail_accounts.port` | 465, 587, 2525 | Bir mail sunucusunun portları |
| `game_mail_accounts.per_day` | 1 ile 10000000 arası | Sağlayıcının günde aldığı mailler |
| `game_mails.state` | waiting, sent, unsure, failed | Bir mailin ne olduğu |
| `game_mail_accounts.kind` | own, ready | Geliştiricinin mail hesabı ya da bizim bir adresimiz. Bir oyunun en çok bir `ready` adresi olur |
| `ready_mails.kind` | text, code, test, check | Main'in Amazon'a verdiği şey: kodun attığı mail, bir kod, bir deneme ya da adminin kontrolü |
| `ready_mails.state` | sending, sent, later, unsure, refused | Ne kadar ilerlediği |
| `users.mail_stopped` | texts, all ya da NULL | Bizim adreslerimizden giden maillerin hangisi bekletiliyor |
| `balance_entries.kind` | topup, use, refund, gift | Bakiyenin bir satırı nedir |
| `player_codes.purpose` | reset, verify, change | Bir kodun ne için olduğu |
| `mail_code_designs.kind` | reset, verify, change | Bir tasarımın hangi kodlu mail için olduğu |
| `mail_templates.name` | küçük harf, rakam ve `-`, en çok 40 | Kodun bir şablona verdiği ad |
| Content sınırları (docs) | 4 KB'lık 5000 metin, 16 KB'lık 500 yapılandırma, dil başına 2 MB, son 50 sürüm | `content` sayfası metninden, kodda uygulanır (belirsiz: burada kontrol edilmedi) |

## Isıran şeyler

- Zaten çalışmış bir migration'ı asla düzenlemeyin (proje kuralı): sonraki numarayı ekleyin.
- Docs migration'ları tam eski metni eşleştirir; bir sayfa admin panelinde düzenlendiyse replace sessizce hiçbir şey yapmaz.
- 129 `ON CONFLICT (slug) DO NOTHING` kullanır, bu yüzden sonraki bir metin değişikliği yeni bir migration olmalıdır.
- 143 `leave_storage()` fonksiyonunu değiştirir; ona sonradan yapılacak her değişiklik fonksiyonun tamamını kopyalamalıdır.
- 139'un tetikleyicisi plan geçmişinin yazıldığı tek yerdir; elle insert yapmayın.
- 134 yalnızca eski varsayılana eşit açıklamalara dokunur.
- 154 ve 162, docs metninin etiketi içermesine bağlıdır.
- 198, `mail` sayfasının 196'daki metnine, 199 da 198'deki metnine bağlıdır. 210, bunların `mail` sayfasında bıraktığı metne ve `admin-side` sayfasında 203'e bağlıdır. 214, 210'un `mail` ve `admin-side` sayfalarındaki metinlerine ve 209'a bağlıdır.

## Nasıl değiştirilir

1. Tablo ya da sütun eklemek: sonraki dosyayı oluşturun, örneğin `220_name.sql`, mümkün olan yerde `IF NOT EXISTS` kullanın, ilgili `src/` modülündeki C++ kodunu güncelleyin.
2. Bir docs sayfasını değiştirmek: yeni `NNN_name_docs.sql`, içinde `UPDATE docs SET body = replace(body, $old$...$old$, $new$...$new$) WHERE slug = '...'`; eski metni birebir kopyalayın.
3. Bir docs sayfası eklemek: `INSERT INTO docs (slug, title, section, position, body, published) ... ON CONFLICT (slug) DO NOTHING`.
4. Bir plan için yeni depolanan baytları saymak: 143'teki gibi bir bayt sütunu ve bir yardımcı, 177'deki gibi ifade başına tetikleyiciler, bir backfill ve `leave_storage()` güncellemesi.
