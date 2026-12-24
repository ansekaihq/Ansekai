# backend-migrations — 1. bölüm: ScyllaDB şeması ve PostgreSQL migration'ları 001 ile 127 arası

## Bu bölüm nedir

Ansekai (oyun backend'i: hesaplar, oyunlar, modüller, odalar, faturalama, docs sitesi) verisini iki veritabanında tutar. PostgreSQL neredeyse her şeyi tutar. ScyllaDB (Cassandra ile uyumlu bir veritabanı) ise çok sayıda sunucunun yazdığı kullanım sayılarını ve logları tutar. Bu bölümdeki dosyalar iki veritabanının da şemasıdır. Burada C++ kodu yoktur. Bunlar, sunucunun başlarken okuduğu düz SQL ve CQL dosyalarıdır.

Aşağıda geçen bazı proje sözcükleri. **Main**, ağın sahibi olan tek sunucudur (ticket'ları imzalar, planları dağıtır, her oyunun home'unu bilir). **Node**, bir main'in ağına katılmış sunucudur. **Home**, bir oyunu tüm ömrü boyunca tutan sunucudur. **Region** (bölge), sunucuların bulunduğu yerdir (örneğin `fra`). **Module** (modül), bir oyunun backend'indeki tek bir özelliktir (Authentication, Player Data, Realtime Database, Storage = Files, Cache, Plugins, Content). **Plugin**, çağrıldığında sunucuda çalışan Luau kodudur. **Loop** (döngü), belirli bir tick hızında çalışan Luau kodudur. **Room** (oda), bir **room template** (oda şablonu) kodunun yönettiği, kısa ömürlü, sunucu tarafı bir maçtır. **Kumi**, Luau üreten görsel düğüm editörüdür. **Tsunagi** io_uring tabanlı ağ motorudur, **Kura** nesne deposudur (dosyaların baytları orada durur). **Paddle** ödeme satıcısıdır. Docs sitesi (`docs` tablosu) Ansekai'nin kendi yönetici tarafında yazılır.

Migration'lar numaralıdır. Her biri `backend/migrations` içinde tek bir `.sql` dosyasıdır. Bir migration neyin neden değiştiğini söyler. Bu klasörün büyük bir kısmı (127 dosyanın yaklaşık 45'i) şemayı hiç değiştirmez. Docs sitesinin sayfalarını yazar ya da düzenler, çünkü docs veritabanında durur (`docs` tablosu).

## Baştan sona nasıl çalışır

PostgreSQL migration'larını `backend/src/db/migrations.cpp` içindeki `ansekai::db::run_migrations` çalıştırır (`backend/src/main.cpp` bunu başlangıçta `ANSEKAI_SOURCE_DIR "/migrations"` ile çağırır):

```
server starts
  -> take a lock (kLock) so two servers do not migrate at once
  -> CREATE TABLE IF NOT EXISTS schema_migrations
  -> list every *.sql file in the folder, sort by file name
  -> for each file: is its name in schema_migrations?  yes -> skip
                    no  -> BEGIN
                           run the whole file
                           INSERT its name into schema_migrations
                           COMMIT   (any error -> ROLLBACK and the error is thrown)
                           print "migration applied: <name>"
```

Yani bir dosya ya tamamen çalışır ya da hiç çalışmaz, dosya adı sırasıyla ve her veritabanında bir kez. Bu yüzden numara öneki önemlidir ve yazılmış bir migration'ın asla düzenlenmemesi gerekir ("Dikkat edilecekler" bölümüne bakın).

ScyllaDB dosyalarını `backend/src/scylla/scylla.cpp` içindeki `apply_schema` çalıştırır:

```
open every *.cql file, sort by name
drop lines starting with "--"
run every statement (they end with ";") one by one
```

Uygulanmış dosyaların tutulduğu bir tablo yoktur. Her ifade `IF NOT EXISTS` der, bu yüzden her sunucu her başlangıçta hepsini çalıştırabilir.

## Dosyalar

### `backend/cql/001_usage.cql` — bir hesabın her sunucuda kullandığı (Scylla)

İki tablo. Her sunucu yalnızca kendi satırını yazar (anahtar `node` içerir), bu yüzden sunucular hiçbir zaman aynı satıra yazmaz. Sunucu her seferinde sayının tamamını yazar, bu yüzden tekrarlanan bir yazma hiçbir şeyi değiştirmez.

#### `account_usage`
Anahtar `(account, node)`. Sütunlar `storage_bytes` (Player Data ve Realtime Database), `file_bytes` (Storage'ın Files'ı), `updated_at`. Plan limitinin denetlenebilmesi için bir hesabın her sunucuda ne kadar yer kapladığını bilmekte kullanılır. Postgres tablolarının `account_limits`, `node_usage` yerine geçer (bkz. 028 ve 029).

#### `monthly_usage`
Anahtar `((account, month), node)`. Sütunlar `runs`, `read_bytes`, `write_bytes`, `download_bytes`, `upload_bytes`, `loop_byte_seconds`, `updated_at`. Fatura için bir ayın sayıları, node başına bir satır. Fatura her node'u toplar. `month` metindir (text).

### `backend/cql/002_logs.cql` — plugin'lerin ve loop'ların yazdığı satırlar (Scylla)

#### `game_logs`
Partition key `(game, source, day)`, clustering `at` (bir timeuuid, en yeni önce). `source` `plugin` ya da `loop`'tur; `day` UTC olarak `YYYY-MM-DD`'dir; diğer sütunlar `name`, `failed`, `message`. Bir oyunun bir günü bir partition'dır, bu yüzden partition sonsuza kadar büyümez. `default_time_to_live = 2592000` (30 gün) ve 1 günlük pencereli TimeWindowCompactionStrategy vardır, bu yüzden eski günler tek dosya olarak düşer. Scylla'lı bir Postgres sunucusu logları `plugin_logs`/`loop_logs`/`room_logs` yerine burada tuttuğu için gereklidir.

### `backend/cql/003_compute.cql` — ay başına kullanılan işlem gücü (Scylla)

#### `monthly_compute`
Anahtar `((account, month), node)`. Sütunlar `ticks`, `loop_cpu_micros`, `plugin_cpu_micros`, `plugin_byte_seconds`, `updated_at`. Bir ayda bir sunucudaki loop'ların ve plugin'lerin CPU süresi ve zamana yayılmış bellek kullanımı. Ayrı bir tablodur, çünkü `monthly_usage`'a eklenen bir sütun `IF NOT EXISTS` diyemezdi.

### `backend/cql/004_signed.cql` — bir sunucunun bir hesap hakkında söylediği, imzalı (Scylla)

`signed_usage` (`account` uuid, `kind`, `node`, `body`, `signature`; hesap ve türe göre bölünür, node başına bir satır): bir hesabın tek bir sunucudaki kullanımı. `kind`, `2026-12` gibi bir ay ya da orada sakladıkları için `saves`'tir. `body`, sayıları ve `at` zamanını taşıyan JSON'dur; `signature`, sunucunun üye anahtarıyla ağ, hesap, tür, sunucu ve gövde üzerinde atılır. Fatura ve limitler bu satırları okur (`usage/shared.cpp`); 001 ve 003 tabloları onlardan önceki üyeler için kalır.

### `backend/migrations/001_accounts.sql` — panel hesapları
`users` (id, benzersiz email, display_name, boş olabilen password_hash; böylece yalnızca Google ile girenler de çalışır), `identities` (dış sağlayıcı hesapları: sağlayıcı + sağlayıcı kimliğinden kullanıcıya, bir kullanıcının birden çok kimliği olabilir), `sessions` (yalnızca `token_hash` saklanır, böylece sızan bir tablo kimseyi oturum açtıramaz; kullanıcı ve `expires_at` üzerinde indeksler) tablolarını oluşturur.

### `002_games.sql` — planlar ve oyunlar
`users.plan` sütununu ekler (`solo`, `studio`, `live`, varsayılan `solo`, ücretsiz plan) ve `games` tablosunu (owner, name, genre, created_at) oluşturur; `(owner_id, lower(name))` üzerindeki benzersiz indeks sayesinde bir kullanıcı aynı adlı iki oyun açamaz.

### `003_game_modules.sql` — modüller, giriş yöntemleri, oyuncular
`games.api_key` ekler (hangi oyunun çağırdığını söyler, gizli değildir). `game_modules` (oyun başına modül başına ayarlar, eksik satır varsayılanlar demektir, ilk sütun `protocol` tcp/udp), `game_auth_methods` (eksik satır yöntemin kapalı olduğu anlamına gelir), `players` (bir oyuncu tek bir oyuna aittir, `(game_id, email)` benzersizdir, yani bir email birçok oyunda oynayabilir), `player_sessions` (hash'lenmiş token'lar, son kullanma) tablolarını oluşturur.

### `004_module_delivery.sql` — teslim garantisi
Protocol check'ini kaldırır, `protocol` sütununu `delivery` olarak yeniden adlandırır, her satırı `reliable` yapar, `reliable`, `reliable_unordered`, `sequenced`, `unreliable` değerlerine izin verir. Neden: protokolü istemcinin bağlantısı seçer; modül yalnızca bir garanti ister.

### `005_module_transport.sql` — mod ve şifreleme
`game_modules.mode` (`http`, `tcp`, `udp`) ve `encryption` (`chacha20_poly1305`, `aes_256_gcm`) ekler: istemcinin nasıl bağlandığı ve mesajların nasıl mühürlendiği.

### `006_module_key_exchange.sql` — daha fazla şifre, anahtar değişimi
`encryption` check'ini altı şifreyle değiştirir (AES-128-GCM, AES-256/128-GCM-SIV, ARIA-256-GCM eklenir). `key_exchange` ekler (`tls`, `ml_kem_512`, `ml_kem_768`, `ml_kem_1024`): oturum anahtarının nasıl kararlaştırıldığı.

### `007_module_limits.sql` — hız kuralları ve IP listeleri
`game_modules.limits` JSONB ekler, varsayılan `{"rules":[],"allow":[],"block":[]}`.

### `008_player_tokens.sql` — oyun başına token ayarları
`game_tokens` tablosunu oluşturur (oyun başına bir satır): `type` (`opaque`, `jwt_hs256`, `jwt_eddsa`, `paseto_v4_public`), `days` (1 ile 3650, varsayılan 30), `secret`, `private_key`, `public_key`. Oyun her token için anahtarlara ihtiyaç duyduğundan anahtarlar veritabanında kalır; yalnızca public key dışarı çıkar.

### `009_player_list.sql` — oyuncu listesi
`players.last_sign_in_at` ekler (eski satırlar için `created_at`'ten doldurulur) ve panelin oyuncuları en yeniden eskiye listelemesi için `players_game_created` indeksini ekler.

### `010_endless_tokens.sql` — hiç bitmeyen token'lar
`days = 0` değerine (hiç sona ermez) izin verir ve `player_sessions.expires_at` değerinin NULL olmasına izin verir.

### `011_module_sdk_access.sql` — yalnızca sunucuya açık modüller
`game_modules.sdk_access` ekler (varsayılan true). False olduğunda modüle yalnızca sunucu tarafı kod ulaşır.

### `012_player_data.sql` — Player Data
`player_data` tablosunu oluşturur (oyun, oyuncu, key başına bir satır; JSONB `value`, `version`, `updated_at`, böylece küçük bir değişiklik her şeyi yeniden yazmaz). Yalnızca tek bir modüle ait ayarlar için `game_modules.settings` JSONB ekler.

### `013_realtime.sql` — Realtime Database
`realtime_nodes` (path başına bir satır; path bayt sırası için "C" collation kullanır), `realtime_games` (revizyon sayacı ve node sayısı; satır aynı zamanda bir oyunun yazma sırasını belirleyen kilittir), `realtime_changes` (son değişiklikler, böylece geri dönen bir istemci yalnızca kaçırdıklarını ister; NULL `value` silindi demektir) tablolarını oluşturur. `mode = 'websocket'` değerine izin verir.

### `014_storage_usage.sql` — saklanan baytları sayma
`game_storage` (oyun başına data ve realtime baytları) tablosunu oluşturur, `users.storage_bytes` ekler (bir plan bir hesabın tüm oyunlarını kapsar; satır aynı zamanda bir hesabın yazmalarını sıraya dizer), `realtime_usage` (aylık okuma/yazma baytları) tablosunu oluşturur. Fonksiyonlar: `add_storage(game, data_change, realtime_change)` (`game_storage`'a ve sahibin `users.storage_bytes` değerine ekler; oyun zaten yoksa hiçbir şey yapmaz), trigger fonksiyonları `count_player_data`, `count_realtime_nodes` (boyut = key/path baytları + value metin baytları, yeni eksi eski), `leave_storage` (bir oyun silinmeden önce baytlarını sahibinden düşer). Trigger'lar `player_data_storage`, `realtime_nodes_storage`, `games_storage`. Mevcut satırlardan geriye dönük doldurma (backfill) yapar. Gerekçe: bir silme zincirleme (cascade) çalışsa bile trigger'lar doğru kalır. `177`'den beri bir silme, ifadesinin tamamı için bir kez sayılır.

### `015_plugins.sql` — plugin'ler
`plugins` (taslak `source`, `enabled`, `live_version`, benzersiz `(game_id, name)`), `plugin_versions` (her yayın saklanır, böylece geri dönmek tek tıktır), `plugin_handlers` (canlı sürümün sunduğu şeyler, yayın sırasında okunur: `kind` rpc/hook/job, oyuncu gerektirmeyen bir rpc için `public_call`, `every_seconds`, `next_run`; oyun başına rpc adları için benzersiz indeks, hook'lar için indeks, zamanı gelen job'lar için indeks), `plugin_logs`, `plugin_usage` (ay: çalıştırmalar, hatalar, mikrosaniyeler; ilk günden sayılır, böylece fiyat sonradan gelebilir) tablolarını oluşturur.

### `016_loops.sql` — loop'lar
`loops` (`tick_rate` 1 ile 60, `running` = sahibinin istediği durum, böylece yeniden başlayan sunucu ona döner, `last_error`), `loop_versions`, `loop_logs`, `loop_usage` (tick'ler, hatalar, mikrosaniyeler) tablolarını oluşturur.

### `017_loop_memory.sql`
`loop_usage.byte_seconds` ekler: zamana yayılmış tutulan bellek, bir loop'un maliyetidir.

### `018_exclusive_connections.sql` — özel bağlantı (exclusive)
`game_modules.exclusive` ekler (modül kendi bağlantısı dışındaki her bağlantıyı reddeder). `games.sdks TEXT[]` ekler, varsayılan `{web}`; Web SDK'lı bir oyun HTTP'yi her zaman açık tutar.

### `019_exclusive_from.sql`
`exclusive` yerine `exclusive_from` (zaman damgası) koyar. Daha önce exclusive olan satırlar `now()` alır. Neden: exclusive mod daha sonra başlar, böylece çevrimiçi istemcilerin geçmek için zamanı olur.

### `020_storage.sql` — Files (Storage modülü)
`storage_files` (id asla değişmez; baytlar Kura'da `object` altında durur, baytların her yeni sürümü için yeni bir key; `access` private/players/public; boş olabilen `owner_id`), `storage_trash` (hiçbir şeyin işaret etmediği Kura nesneleri; `due_at`; bir yükleme önce çöp satırını geç bir vade zamanıyla yazar ve commit onu kaldırır, böylece bir çökme arkasında hiçbir şey bırakmaz) tablolarını oluşturur, `game_storage` ve `users`'a `file_bytes` ekler, `storage_usage` (aylık indirme/yükleme baytları) tablosunu oluşturur. Trigger fonksiyonu `count_storage_files` (silme ya da nesne değişiminde eski baytları hemen çöpe koyar, oyunun ve sahibin dosya baytlarını günceller) ve trigger'ı `storage_files_count`, ikisinin yerini de `177` aldı. `leave_storage`'ı, dosya baytlarını da sahibinden düşecek şekilde değiştirir.

### `021_storage_folders.sql`
`storage_files.folder` ekler (`avatars/2026` gibi path, kök boştur), bunun için bir indeks ve `storage_folders` ekler (içinde dosya olduğu sürece klasör vardır, panel boş bir klasör de oluşturabilir). Bir dosya taşındığında id'si aynı kalır.

### `022_plugin_settings.sql`
`plugins.own_settings` ekler. Bir plugin kendi ayarlarını `game_modules` içinde `plugin:<id>` modül adıyla tutabilir. `drop_plugin_settings` fonksiyonu ve `plugins_settings` trigger'ı, plugin silindiğinde o satırı siler.

### `023_site.sql` — site ayarları
`site_settings` tablosunu oluşturur (her zaman tek satır, `id BOOLEAN` true'ya sabitlenmiş): `setup_done`, `language` (en/tr), `public`, `landing`, `sign_in`, `sign_up`, `admin_path` (gizli yönetici URL'si; tahmin 404 alır), `content` JSONB. Satırı ekler. `users.email` alanını boş olabilir yapar, `username` (benzersiz), `is_admin` ekler ve email ya da username'den birinin bulunmasını isteyen bir check ekler.

### `024_network.sql` — main/node ağı
`site_settings`'e şunları ekler: `role` (`main`/`node`), `network_id`, `network_secret` (her üyede durur, release'ler onunla istenir; `173`'ten beri yeni üyeler bir kodla katılır), `node_name`. `network_members` (name, role, joined_at, last_seen) tablosunu oluşturur: bu sunucunun bildiği sunucular.

### `025_gossip.sql`
`site_settings.gossip_key` (her gossip UDP paketini imzalar), `network_members.gossip_port` (bildirilene kadar 0), `network_members.status` (`alive`, `suspect`, `dead`) ekler.

### `026_regions.sql`
`site_settings` ve `network_members`'a `region` ekler; `games.home` (oyunu tutan üyenin adı, boş = bu sunucu), `games.region` ve `games_home` indeksini ekler. Main her home'u bilir; bir node yalnızca kendisininkini tutar.

### `027_tickets.sql`
`site_settings.ticket_public` ve `ticket_private` ekler (private yalnızca ticket'ları imzalayan main'de bulunur). `games.state` ekler (`pending`, `ready`): başka bir sunucudaki oyun, home onu yazana kadar pending'dir. Kısmi indeks `games_pending`.

### `028_quotas.sql`
`account_limits`, `node_usage`, `node_monthly` tablolarını oluşturur (planın sunucu başına payları ve üyelerin bildirdikleri). Hepsi 029'da silinir.

### `029_scylla_usage.sql`
028'in üç tablosunu siler. Kullanım Scylla'ya taşındı (`cql/001_usage.cql`).

### `030_no_genre.sql`
`games.genre` sütununu siler; panel yalnızca ad ve bölge sorar.

### `031_member_certificates.sql`
`network_members.certificate` (main tarafından imzalı: ad, rol, bölge, zaman, JSON olarak) ve `secret` (yalnızca main'de), `site_settings.certificate`, `member_secret` ekler. `network_removed` tablosunu oluşturur (main'in çıkardığı adlar; kimse onları bir daha kabul etmez ya da dinlemez).

### `032_deleted_games_and_holds.sql`
`games`'e şunları ekler: `deleted_at`, `purged_at`, `home_stopped` (main'de, home silinmeyi duyana kadar false). Silinmiş bir oyun kaydını korur ve faturalanır; oyuncular, veri ve dosyalar 60 gün sonra gider. Benzersiz ad indeksi yalnızca `deleted_at IS NULL` olan yerlerde geçerli olacak şekilde yeniden kurulur; `games_deleted` indeksi. `users`'a şunları ekler: `status` (`active`, `suspended`, `banned`), `status_until` (askıdayken boşsa = kalıcı), `status_reason`.

### `033_account_deliveries.sql`
`users.account_revision` ekler (plan ya da askı değiştiğinde artar). `account_deliveries` tablosunu oluşturur (yalnızca main: her home'un aldığı son revizyon, böylece kapalı kalmış bir home kalanını alır).

### `034_compute_usage.sql`
`plugin_usage`'a `cpu_micros` ve `byte_seconds`, `loop_usage`'a `cpu_micros` ekler: gerçek CPU süresi için ödeme.

### `035_guest_players.sql`
`players.email` ve `password_hash` alanlarını boş olabilir yapar; `players_guest_or_account` check'i ikisinin de boş ya da ikisinin de dolu olduğunu söyler. Bir misafir bunları sonradan ekleyebilir ve her şeyini korur.

### `036_unlimited.sql`
`site_settings.unlimited` ekler: sahibine ait bir sunucu herkese sınırsız planı verir.

### `037_rooms.sql` — odalar
`room_templates` (tick_rate 1,2,4...128; max_players 1 ile 1000; saniye ya da NULL olarak `empty_close`; `lifetime` 10 ile 86400; source; live_version), `room_template_versions`, `rooms` (açılan her oda: node, region, version, open, players, closes_at, close_reason, result JSONB; açık olanlar kendi sunucularının belleğinde yaşar), `room_players` (bir odanın kimin için açıldığı ya da kime gönderildiği, böylece bir oyuncu odasını bulur) tablolarını oluşturur. Kısmi indeks `rooms_open`.

### `038_room_logs.sql`
Scylla'sız sunucular için `room_logs` tablosunu oluşturur.

### `039_room_connections.sql`
`room_templates`'e şunları ekler: `mode` (`websocket`, `tcp`, `udp`), `delivery`, `encryption`, `key_exchange`, modül ayarları gibi.

### `040_room_network.sql`
`games.room_regions TEXT[]` ekler; room_templates'e `match_size`, `match_wait`, `players_open`; rooms'a `beat_at`, `close_request` (odanın sunucusunun henüz duymadığı bir kapatma); room_players'a `invited` ekler. Odalar ağın herhangi bir sunucusunda çalışabilir.

### `041_room_invites.sql`
`room_players.invited` sütununu `IF NOT EXISTS` ile tekrarlar, çünkü 040 bu sütunu, bazı sunucular onu zaten çalıştırdıktan sonra almıştı.

### `042_docs.sql` — docs tablosu
`docs` tablosunu oluşturur (regex check'li slug, title, section, position, markdown gövdesi, published). İlk sayfaları ekler: `introduction`, `getting-started`, `web-sdk`, `rooms`, `physics`, `cluster`.

### `043_more_docs.sql`
Bu altı sayfayı yeni bölümlere ve sıralara taşır (yalnızca hâlâ özgün bölümlerdelerse, böylece yönetici düzenlemeleri kalır). Şu sayfaları ekler: how-it-works, authentication, player-data, realtime-database, files, cache, luau, plugins, loops, connections, limits-and-access, errors, plans-and-billing, admin-side, writing-docs, installing, configuration, examples.

### `044_pre_registrations.sql`
`site_settings.pre_registration` ekler; `pre_registrations` tablosunu oluşturur (benzersiz email, display_name, password_hash ya da google_id, status pending/approved/rejected). Bir kayıt, yönetici içeri alana kadar bekler.

### `045_pre_registration_docs.sql`
Yalnızca docs: yönetici tarafı sayfası ön kayıttan söz eder. `replace` kullanır, böylece elle değiştirilmiş metin kalır.

### `046_admin_docs_drafts.sql`
Yalnızca docs: sunucuları çalıştıran kişilere yönelik sayfaları (`admin-side`, `writing-docs`, `installing`, `configuration`, `cluster`) yayından kaldırır; yayındaki sayfalardan onlara giden bağlantıları siler.

### `047_mail_outbox.sql`
`mail_outbox` tablosunu oluşturur (to, template, language, values JSONB, attempts, `next_at`, `sent_at`, `last_error`). Mailler, mail sunucusu alana kadar bekler; yeniden başlatma hiçbirini kaybettirmez. Gönderilmemişler üzerinde kısmi indeks. `166`, `priority` ve `expires_at` ekler.

### `048_mail_docs.sql`
Yalnızca docs: Configuration sayfasına bir Mail bölümü eklenir (SMTP değişkenleri).

### `049_lag_compensation_docs.sql`
Yalnızca docs: rooms sayfasına `room.time`, `room.ping`, `history` eklenir; yeni sayfa `lag-compensation` (Server code, 245).

### `050_room_state_docs.sql`
Yalnızca docs: oda durumu çağrıları (`state.set/get/delete/keys`) ve ikili biçim, rooms ve Web SDK sayfalarında.

### `051_room_webtransport.sql`
`room_templates.mode = 'webtransport'` değerine izin verir.

### `052_webtransport_docs.sql`
Yalnızca docs: rooms, Web SDK ve configuration sayfalarında WebTransport.

### `053_peer_transport.sql`
`site_settings.peer_transport` ekler (`http`, `tcp`, `quic`, varsayılan `tcp`): üyelerin birbirini nasıl çağırdığı.

### `054_peer_transport_docs.sql`
Yalnızca docs: cluster sayfası, peer portu ve çağrı transport'ları.

### `055_module_webtransport.sql`
`game_modules.mode = 'webtransport'` değerine izin verir.

### `056_module_webtransport_docs.sql`
Yalnızca docs: connections sayfası.

### `057_docs_url.sql`
`site_settings.docs_url` ekler: docs'un durduğu yer; landing oraya bağlanır.

### `058_status.sql` — durum sayfası
`status_days` (bölge başına gün başına: kontrol edilen ve kapalı kalan dakikalar), `incidents` (`kind` outage/maintenance/notice, `cause` region_down/stopped, title, body, region, zamanlar) tablolarını oluşturur. `site_settings.heartbeat_url`, `status_checked_at` ekler (bundan sonraki boşluk, sunucunun çalışmadığı zamandır).

### `059_status_docs.sql`, `060_numbers_docs.sql`, `061_sharing_docs.sql`
Yalnızca docs: admin-side sayfası (durum, incident'ler, heartbeat; landing sayılarının ve oyunlarının nereden geldiği, her dakika heartbeat; arama ve paylaşım bölümü, robots.txt).

### `062_module_browser_modes.sql`
`game_modules.browser_modes TEXT[]` ekler (varsayılan `{webtransport,websocket}`, bu değerlerden 1 ile 2 tane). Neden: bir tarayıcı TCP ya da UDP açamaz, bu yüzden modül tarayıcıların bunun yerine neyi kabul ettiğini söyler.

### `063_browser_modes_docs.sql`
Yalnızca docs: connections sayfası.

### `064_ansekai.sql` — yeniden adlandırma
Her docs başlığı/gövdesi içinde Anteiku'yu Ansekai, Kagune'yi Tsunagi, Kakuhou'yu Kura, Takatsuki'yi Ansekai Docs olarak yeniden adlandırır (`ANTEIKU_` yerine `ANSEKAI_`, `X-Anteiku-` yerine `X-Ansekai-` ve benzerleri). Ayrıca plugins, plugin_versions, room_templates, room_template_versions, loops, loop_versions içindeki Luau kaynağında `anteiku.` ifadesini `ansekai.` olarak yazar.

### `065_kumi.sql`
plugins, plugin_versions, loops, loop_versions, room_templates, room_template_versions tablolarına `graph JSONB` ekler (IF NOT EXISTS). Kumi düğüm grafiğini burada tutar; NULL = elle yazılmış kod.

### `066_kumi_docs.sql`
Docs: yeni sayfa `kumi` (Server code, 215) ve Luau sayfasından ona bir yönlendirme.

### `067_native_sdk_docs.sql`
Docs: yeni sayfa `native-sdk`, introduction ona yönlendirir.

### `068_file_roads_docs.sql`
Yalnızca docs: dosya baytları storage modülünün bağlantısını izler.

### `069_storage_streams.sql`
Veri düzeltmesi: `tcp` üzerindeki storage modülleri `websocket` olur, `udp` üzerindekiler `webtransport` olur; docs metni güncellenir.

### `070_kumi_history_docs.sql`, `071_native_sdk_more_docs.sql`
Yalnızca docs: Kumi lag compensation atışları (shots) ve `if` içinde değişken; native SDK'da düzgün çizim, oda devri (hand-off), iptal, devam ettirilebilir indirmeler.

### `072_email_codes.sql`
`email_codes` tablosunu oluşturur (hash'lenmiş ticket, `purpose` sign_in/sign_up/reset, email, user_id, hash'lenmiş kod, attempts, expires_at; bir kayıt, kodu gelene kadar parola hash'ini tutar). Bir email'in yakın zamanda aldığı kodları saymak için indeks. `166`, `mailed` ekler.

### `073_sign_in_code_docs.sql`, `074_server_deploy_docs.sql`
Yalnızca docs: Configuration'da giriş kodları; deploy klasörü, proxy header'ı, WebTransport portları.

### `075_deploy_keys.sql`
`deploy_keys` tablosunu oluşturur (oyun başına; `prefix`, benzersiz `key_hash`, read/write/publish/delete `scopes`, `last_used_at`). Panel bir anahtarı yalnızca bir kez gösterir.

### `076_cli_docs.sql`, `077_history_2d_docs.sql`
Docs: yeni sayfa `cli` (Server code, 255); lag compensation için 2B şekiller.

### `078_billing.sql` — Paddle faturalama
`billing_customers`, `billing_subscriptions` (status, plan, interval, period, cancel_at, paid_plan/paid_until, `updated_at`, böylece geç gelen eski bir kopya yok sayılır), `billing_events` (alınan olaylar; Paddle yeniden gönderir), `usage_charges` (plan üstü kullanım, kullanıcı başına ay başına) tablolarını oluşturur.

### `079_account_email.sql`
`email_codes.purpose = 'email'` değerine izin verir: bir kod yeni bir email'i kanıtlayabilir (Paddle bir tane ister).

### `080_legal.sql`
`site_settings.legal` JSONB ekler; `terms_acceptances` tablosunu oluşturur (kind sign_up/purchase, version, ip).

### `081_billing_checks.sql`
subscriptions'a `started_at`, `period_starts_at`, `checked_at` ekler; `billing_replays` tablosunu oluşturur (yeniden gönderilen bildirimler).

### `082_paddle_environments.sql`
`site_settings.paddle_environment` ekler (`''`, `sandbox`, `production`); customers ve subscriptions'a `environment` sütunu ekler; customers'ın birincil anahtarı `(user_id, environment)` olur. Öncesindeki satırlar, sunucu başlarken env dosyasındaki ortamı alır.

### `083_overage_limits.sql`
users ve games'e `overage_limit_cents`, `users.spend_rules` JSONB ekler. `overage_charges` (reason week/cancel/end, status waiting/charged/failed/uncollectible, `months` JSONB), `overage_weeks`, `overage_notices` (ayda bir kez bildirilir) tablolarını oluşturur.

### `084_data_leases.sql`
`data_leases` tablosunu oluşturur: bir oyuncu başka bir sunucudaki odadayken, o sunucu oyuncunun verisini tutar ve home değişiklikleri önce oraya gönderir. Satırlar bir home yeniden başlatmasından sonra da durur.

### `085_remote_rooms_and_overage_docs.sql`, `086_remote_room_turns_docs.sql`, `088_remote_rooms_distance_docs.sql`
Yalnızca docs: diğer bölgelerdeki odaların verisi (rooms sayfası), dahil olan kullanım ve aşım limitleri (plans-and-billing sayfası), ölçülen mesafe sonucu.

### `087_billing_adjustments.sql`
`overage_charges`'a `transaction_id` ve `refunded_cents` ekler; `billing_adjustments` tablosunu oluşturur (refund, credit, chargeback...).

### `089_alerts.sql`
`site_settings.alerts` JSONB ekler, varsayılan `{"email": true}` (email, Telegram, Discord).

### `090_second_factor.sql`
`users`'a TOTP sütunları ekler (`totp_secret`, `totp_pending`, bir kodun yalnızca bir kez çalışması için `totp_last_step`, `second_factor_fails`, `second_factor_fails_since`). `recovery_codes` ve `second_factor_tickets` tablolarını oluşturur.

### `091_metrics.sql`
`metric_server` ve `metric_games` tablolarını oluşturur (çözünürlük saniye olarak: dakika ya da saat; `values` JSONB, böylece yeni bir sayı yeni sütun gerektirmez). Her sunucu kendisininkini tutar; main onlara sorar.

### `092_godot_sdk.sql`
`games.sdks` varsayılanı `{web,godot}` olur; mevcut oyunlar `godot` alır.

### `093_account_profile.sql`
`users.avatar` (bytea), `avatar_type`, `avatar_at` ekler.

### `094_docs_address.sql`
Yalnızca docs: örnek adresler `https://ansekai.dev` ile değiştirilir.

### `095_oauth.sql` — OAuth 2.1
`oauth_clients`, `oauth_requests` (onay bekleyenler, PKCE challenge), `oauth_grants` (scope'lar + oyunlar, kullanıcı ve istemci başına benzersiz), `oauth_codes` (bir kez kullanılır; ikinci kullanım token'ları sonlandırır), `oauth_tokens` (access ve refresh hash'leri, family; refresh'in iki kez kullanılması family'yi sonlandırır) tablolarını oluşturur. Yalnızca hash'ler saklanır.

### `096_ai_assistants_docs.sql`, `098_ai_assistants_tools.sql`
Docs: MCP sunucusu hakkında yeni sayfa `ai-assistants` (Start, 25); araçlar ekler (`set_sign_in_methods`, `list_api_routes`).

### `097_oauth_logos.sql`
`oauth_clients.logo_uri` ekler.

### `099_plan_gifts.sql`
`plan_gifts` tablosunu oluşturur (yönetici tarafından aylarca verilen plan, hesaplaşma bitince `ended`).

### `100_game_locks.sql`
`games.locked_at` ekler: planın oyun limitini aşan bir oyun kilitlenir.

### `101_subscription_failed_payment.sql`
`billing_subscriptions.was_past_due` ekler.

### `102_game_keep_choice.sql`
`games.preferred_at` ekler: sahibinin açık kalması için seçtiği oyun öne geçer.

### `103_unity_sdks.sql`
`games.sdks` varsayılanı `{web,godot,unity,unity-webgl}` olur; mevcut oyunlar ikisini de alır.

### `104_sdk_docs.sql`, `105_unity_sdk_docs.sql`, `106_unity_sdk_platforms.sql`, `107_unity_sdk_closing.sql`, `110_unity_sdk_1_0_3.sql`
Docs: SDK bölümü `SDKs` olarak yeniden adlandırılır; yeni sayfalar `sdks`, `godot-sdk`, `unity-sdk` (105 yayımlayana kadar gizli); Unity etiketi yükseltilir (`#upm/v1.0.1`, `v1.0.2`, `v1.0.3`).

### `108_guest_cleanup.sql`
`players.last_seen_at`, `game_tokens.guest_days` (0 misafirleri korur), `game_tokens.guests_from` (varsayılan `-infinity`; bir oyun durdurulmuşken ilerler, böylece bir kilit misafirleri gitmiş gibi göstermez) ekler; `players_idle_guests` indeksi.

### `109_guest_cleanup_docs.sql`, `111_rooms_memory_docs.sql`, `112_rooms_update_docs.sql`
Yalnızca docs: misafir temizliği, bir odanın neyi tuttuğu, sunucu güncellemesinde odaların `stop` ile bitmesi.

### `113_rollouts.sql`
`rollouts` (sürüm dizisi başına: state running/paused/failed/done/replaced, `wave` varsayılan 5, `canary_minutes` varsayılan 30) ve `rollout_members` (position, state, progress, `ask_id`) tablolarını oluşturur. Main bir sürümü yayar (rollout): önce bir canary node, sonra dalgalar.

### `114_google_players.sql`, `115_google_players_docs.sql`
`players.google_id` ekler (oyun başına benzersiz), `players_guest_or_account` check'ini günceller, `game_auth_methods.client_ids` ekler. Docs ve Unity etiketi `v1.1.0`.

### `116_payments_switch.sql`, `118_payments_note.sql`
`site_settings.payments_enabled` (varsayılan true) ve `payments_note` ekler.

### `117_operations.sql`
`store_listings` (npm, Godot mağazaları, Unity; gösterilen sürüm ile son GitHub sürümü), `servers` (maliyetler), `aws_costs` tablolarını oluşturur; `site_settings`'e AWS kontrol sütunları ekler.

### `119_plan_requests.sql`
`site_settings.plan_requests` ekler; `plan_requests` tablosunu oluşturur (kind individual/company, status). Benzersiz kısmi indeks: hesap başına bir bekleyen istek.

### `120_balance.sql`
`balance_topups` ve `balance_entries` (kind topup/use/refund, benzersiz `source`) tablolarını oluşturur. `users.balance_floor_cents` ekler (121'de kaldırılır).

### `121_extra_regions.sql`
`games.extra_regions` ekler; aşım nedeni `hour` değerine izin verir; `users.stop_regions_cents` (varsayılan 200) ve `stop_game_cents` (varsayılan 50) ekler, `stop_regions_cents >= stop_game_cents` check'iyle; `balance_floor_cents` sütununu siler.

### `122_notifications.sql`
`user_telegram`, `telegram_codes`, `notices_told`, `spend_samples` tablolarını oluşturur; `users.notifications` JSONB ekler.

### `123_balance_docs.sql`, `125_notifications_docs.sql`, `126_notifications_drawer_docs.sql`
Docs: yeni sayfa `balance` ve plans-and-billing içinde bir balance bölümü; sonra notices'ın adı notifications olur; sonra drawer (çekmece).

### `124_revenue.sql`
`billing_transactions` tablosunu oluşturur (kind plan/overage/balance/other), `(environment, completed_at)` üzerinde indeksle.

### `127_incident_hidden.sql`
`incidents.hidden` ekler. Kapalı olan her bölge bir incident açar; kısa olanlar gizlenir.

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
| --- | --- | --- |
| `game_logs` TTL | 2592000 s (30 gün) | Scylla logları kendiliğinden süresi dolar |
| tick_rate (loop'lar) | 1 ile 60 | Loop hızı |
| tick_rate (odalar) | 1,2,4,8,16,32,64,128 | Oda hızı |
| room max_players | 1 ile 1000 | |
| room lifetime | 10 ile 86400 s | |
| token days | 0 (hiç) ile 3650 | |
| rollouts wave / canary | 5 / 30 dk | varsayılanlar |
| stop_regions / stop_game | 200 / 50 cent | varsayılanlar |
| misafir temizliği | `guest_days` 0 | misafirleri kalıcı olarak tutar |

## Dikkat edilecekler

- Yazılmış bir migration'a asla ekleme yapılmaz. Geliştirme sunucusu onu çalıştırmış olabilir. Sonraki numarayı kullanın (bu 040/041'de yaşandı).
- Bir dosya tek bir transaction içinde çalışır. Tek bir ifadenin başarısız olması tüm dosyayı geri alır ve başlangıcı durdurur.
- Sıralama dosya adına göredir, bu yüzden numara önekleri üç haneli kalmalıdır.
- Docs migration'ları metin üzerinde `replace` kullanır. Bir yönetici o metni elle değiştirdiyse replace bilerek hiçbir şey yapmaz.
- Scylla `.cql` dosyaları her ifadeyi `;` ile bitirmeli ve `IF NOT EXISTS` demelidir; yorum satırları satır başında `--` ile başlamalıdır.
- Postgres storage sayaçlarını trigger'lar tutar, bunları kodda güncellemeyin.
- `schema_migrations` tablosunu bir dosya değil, çalıştırıcı (runner) oluşturur.

## Nasıl değiştirilir

1. Yeni Postgres tablosu ya da sütunu: sonraki `backend/migrations/NNN_name.sql` dosyasını oluşturun. Tek satırlık bir `--` gerekçesiyle başlayın. Eski dosyaları düzenlemeyin.
2. Bir docs sayfasını düzeltmek ya da eklemek: `UPDATE docs SET body = replace(body, $old$...$old$, $new$...$new$) WHERE slug = '...'` ya da `INSERT INTO docs (...) ... ON CONFLICT (slug) DO NOTHING` içeren yeni bir migration.
3. Yeni Scylla tablosu: `CREATE TABLE IF NOT EXISTS` ile yeni bir `backend/cql/00N_name.cql`. Eski bir dosyayı asla değiştirmeyin.
4. Bir CHECK'i genişletmek: yeni bir dosyada kısıtı silip yeniden ekleyin (bkz. 006, 013, 051, 055, 079, 121).
