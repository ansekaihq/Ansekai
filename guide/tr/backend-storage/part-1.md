# backend-storage — bölüm 1: dosya depolama (veritabanı satırları, Kura baytları, yükleme/indirme rotaları)

## Bu bölüm nedir

Ansekai oyunlar için bir backend'dir. Oyun geliştirici panelde bir "oyun" oluşturur, o oyunun oyuncuları da Ansekai sunucusuyla konuşur. **Storage** (depolama), bir oyunun **dosyalarını** tutan modüldür: avatarlar, ekran görüntüleri, seviye dosyaları, bir oyuncunun ya da geliştiricinin yüklediği her şey. Her dosyanın bir adı, bir içerik türü (`image/png` gibi), bir boyutu, bir sahibi (bir oyuncu; dosyayı panel ya da sunucu kodu oluşturduysa kimse), bir erişim seviyesi ve isteğe bağlı bir klasörü vardır.

Bir dosya aynı anda iki şeydir. **Satır** (kim, hangi ad, hangi boyut, hangi erişim) PostgreSQL tablolarında durur: `storage_files`, `storage_folders` ve `storage_trash`. **Baytlar** ise **Kura**'da durur (Kura = Ansekai nesne deposu; io_uring tabanlı ağ ve dosya motoru olan **Tsunagi** üzerine kurulmuştur). Tüm oyunlar `files` adlı tek bir Kura bucket'ını paylaşır. Bir dosyanın Kura anahtarı `<gameId>/<fileId>/<random>` biçimindedir (random kısım 16 onaltılık karakterdir) ve dosyanın `object` değeri diye anılır. Object adı kimseye gösterilmez. Bir dosyayı dosyanın tüm ömrü boyunca bulan şey dosya id'sidir (bir UUID).

Bu bölümde dört dosya vardır. `storage.hpp` ve `storage.cpp` HTTP içermeyen mantığı taşır: deponun açılması, disk alanı rezervasyonları, ad ve klasör doğrulaması, veritabanı sorguları, imzalı bağlantılar, ölü baytları silen süpürme (sweep) ve deponun veritabanıyla günlük karşılaştırması. `routes.hpp` ve `routes.cpp` HTTP tarafını taşır: JSON çağrıları (`info`, `list`, `url`, `update`, `delete`), akışlı (streamed) yükleme ve indirme, panel rotaları ve aynı yükleme ile indirmenin WebSocket ya da WebTransport akışı üzerinden de çalışmasını sağlayan "tünel" (tunnel).

Aşağıda kullanılan terimler: **main** = merkezi Ansekai sunucusu. **node** = oyunları barındıran filonun tek bir sunucusu. **home** = bir oyunun üzerinde yaşadığı node; oyunun dosyaları kendi home'unda durur. **plugin** = bir oyun için sunucuda çalışan Luau betiği (`server_call` kullanır). **module** = bir oyunun tek bir özelliği (storage, kendi ayarlarıyla bir modüldür). **plan** = oyunun sahibi hesabın aboneliği; dosya boyutunu ve toplam alanı sınırlar. **account** = oyunların sahibi olan kullanıcı. **cloud saves** = Player Data, Realtime Database, diskteki cache ve dosyalar arasında paylaşılan, hesap genelindeki alan bütçesi. **world** = bir fizik sahnesi dosyası (world'ler de baytlarını `put_object` ile tutar). **Exchange** = HTTP katmanının akışlı bir gövde (body) için kullandığı nesne (`write`, `finish`, `read` metotları vardır).

## Baştan sona nasıl çalışır

```
startup (main.cpp)      storage::open(path)        -> opens Kura store, makes bucket "files"
                        storage::add_routes(router)
                        open_tunnel handed to the WebSocket and WebTransport servers
main.cpp (own thread)   storage::run(...)          -> removes dead bytes, compacts now and then, compares store and database

UPLOAD  (HTTP POST /api/storage/upload, or a tunnel head {"method":"upload"})
  open_tunnel (tunnel only): build a fake HTTP head, run site::gate
  open_upload
     caller_of      : who is this? game key (+ player token) or panel cookie
     checks         : folder, content type, name, access, size vs plan
     reserve        : hold disk + account room for the bytes
     begin_file     : pick id + object name, insert storage_trash row (due in 1 day)
     -> Upload exchange
  Upload::write  (each piece) -> counts bytes and time -> Kura writer
  Upload::finish -> Kura writer finishes -> thread pool -> commit_file
     commit_file (one transaction): count limit, INSERT/UPDATE storage_files,
                  storage-full check, DELETE the trash row, COMMIT
     fail -> refuse_file: trash row due at once, the next sweep drops the bytes

DOWNLOAD (HTTP GET /api/storage/file, or a tunnel head {"method":"download"})
  open_download: find file, signed link OR key/cookie, readable?, gate, ETag, Range
  Download::finish -> headers ; Download::read -> pieces of 256 KiB, metered

JSON CALLS (POST /api/storage/info|list|url|update|delete)
  http_call -> client_call(access, "storage.xxx", params, token)
  (WebSocket etc. call client_call directly; plugins call server_call)

SWEEP: rows of storage_trash that were due two days ago -> does a row still name the bytes? -> Kura remove -> delete the row
LOOK:  once a day, the names in the store against the rows of the database, both ways
```

Ana fikir şudur: **önce baytlar, sonra satır**. Baytlar Kura'ya yazılır ve ancak diske güvenle yerleştiklerinde `commit_file` dosyayı görünür yapar. Yazmadan önce bir `storage_trash` satırı "bir gün içinde bu baytlara kimse sahip çıkmazsa sil" der. Commit bu satırı kaldırır. Silinen ya da değiştirilen bir dosyanın object'i de çöpe (trash) gider ve orada iki gün bekler: daha önce alınmış bir veritabanı yedeği onu hâlâ adlandırır.

## Dosyalar

### `include/ansekai/storage/storage.hpp` — depolama mantığının genel arayüzü

Sabitleri, veri türlerini (`Settings`, `File`, `FilePage`, `Folder`, `NewFile`, `Commit`, `Reservation`) ve `storage.cpp` içindeki her fonksiyonu bildirir. Header'lar yalnızca ihtiyaç duyduklarını include eder; Kura ileri bildirim (forward declaration) ile tanıtılır.

#### `kBucket`
Tek Kura bucket'ının adı: `"files"`. Tüm oyunlar bunu paylaşır. Bir anahtar oyun id'siyle başlar. Baytların okunduğu, yazıldığı ya da silindiği her yerde kullanılır.

#### `kMaxNameSize`, `kMaxFolderSize`, `kMaxFolderPart`, `kMaxFolderDepth`
Ad ve klasör yolu sınırları: ad en fazla 255 bayt, klasör yolu en fazla 512 bayt, tek bir klasör parçası en fazla 100 bayt, en çok 16 seviye. `valid_name` ve `clean_folder` tarafından kullanılır.

#### `kMaxReadSize`
1 MiB. `read_bytes`'ın belleğe tek seferde okuyacağı en büyük miktar (plugin gibi sunucu kodu için).

#### `kMaxUrlSeconds`, `kDefaultUrlSeconds`
İmzalı bir bağlantının en uzun ömrü (7 gün) ve varsayılanı (1 saat). `sign_url` ve routes.cpp içindeki `url_json` tarafından kullanılır.

#### `struct Settings`
Bir oyunun storage modülünün neye izin verdiği. Alanlar: `player_uploads` (true: oyuncular yükleyebilir; false: yalnızca panel), `max_file_size` (varsayılan 10.000.000 bayt), `default_access` (`"private"`), `max_files_per_player` (100), `file_road` (`"auto"`: baytların hangi yoldan gideceği). Boyut konusunda son söz plandadır (bkz. `max_file_size`). `parse_settings` ile oluşturulur.

#### `struct File`
Bir dosya satırı: `id`, `game_id`, `owner_id` (panelin ya da sunucu kodunun dosyası için boş), `name`, `content_type`, `size`, `etag`, `access` (`private`, `players` veya `public`), `folder` (`avatars/2026` gibi; boş olması kök demektir), `object` (Kura anahtarı, asla gösterilmez), `created_at`, `updated_at` (UTC ISO metinleri).

#### `struct FilePage`
Bir liste sayfası: `files` ve `next`; sonraki sayfa için `after` olarak verilecek id (sonda boştur).

#### `struct Folder`
Açık olan klasörün hemen altındaki bir klasör: `name`, `path`, ayrıca her derinlikte içindekilerin sayıldığı `files` ve `bytes`.

#### `struct NewFile`
Bir yüklemenin olmak istediği şey: `id`, `game_id`, `owner_id`, `name`, `content_type`, `access`, `folder`, `object` ve `replace` (id zaten varsa ve yalnızca baytları değişiyorsa true).

#### `enum class Commit`
`commit_file` sonucu: `Done`, `NotFound` (artık var olmayan bir dosyanın değiştirilmesi ya da beklenmeyen bir hata), `StorageFull` (planın alanı dolu), `TooManyFiles` (oyuncu dosya sınırında ya da oyun planının dosya sınırında).

#### Bildirilen fonksiyonlar
`open`, `store`, `disk_full`, `has_room`, `Reservation` ile `reserve`, `known_access`, `valid_name`, `clean_folder`, `valid_content_type`, `parse_settings`, `known_file_road`, `file_road`, `max_file_size`, `find_file`, `list_files`, `list_folders`, `make_folder`, `move_folder`, `delete_folder`, `begin_file`, `commit_file`, `refuse_file`, `refuse_later`, `update_file`, `delete_file`, `sign_url`, `signature_valid`, `read_bytes`, `put_object`, `get_object`, `object_size`, `run`, `file_json`, `folder_json`. Her biri aşağıda `storage.cpp` altında açıklanır.

### `include/ansekai/storage/routes.hpp` — HTTP tarafının genel arayüzü

Router'ı, akış türlerini ve `players.hpp`'yi include eder.

#### `add_routes(http::Router &router)`
Tüm `/api/storage/...` rotalarını (oyun istemcileri) ve `/api/game/storage...` rotalarını (panel) kaydeder. `main.cpp` içinden bir kez çağrılır.

#### `open_tunnel(head, peer, secure, context, body_size)`
Bir yükleme ya da indirmeyi HTTP head'i yerine bir JSON head'inden açar. Head JSON'dur: `{"method":"upload","key","token","size","name","access","folder","id","contentType"}` veya `{"method":"download","key","token","id","offset","length"}`. Thread pool üzerinde çalışır. `body_size`, bir yüklemenin bayt sayısına ayarlanır. Dönen bir `Response` (`std::expected`'ın hata tarafı) "hayır" demektir. `main.cpp` içinde WebSocket ve WebTransport sunucularına verilen fonksiyon işaretçileri üzerinden çağrılır.

#### `file_road(const players::GameAccess &)`
Bir oyun istemcisinin dosya baytlarının hangi yoldan gideceği; modül ayarlarından ve bağlantı modundan belirlenir.

#### `client_call(access, method, params, token)`
Bir oyun istemcisinin tek bir JSON çağrısını çalıştırır. Herkese açık (public) bir dosya oyuncu olmadan da cevaplanır.

#### `server_call(access, method, params)`
Bir plugin'in tek bir JSON çağrısını çalıştırır (`plugins/vm.cpp` içinden çağrılır; `client_call` da HTTP olmayan bağlantılar için `players/routes.cpp` içinden çağrılır). Sunucu tarafında durduğu için oyununun her dosyasına erişir.

### `src/storage/storage.cpp` — mantık: depo, rezervasyonlar, doğrulama, sorgular, bağlantılar, süpürme

#### Dosyanın sabitleri
- `kMinFileSize` = 1000: `parse_settings`'in kabul ettiği en küçük `maxFileSize` ayarı.
- `kMaxFilesPerPlayer` = 10000: kabul ettiği en büyük `maxFilesPerPlayer` ayarı.
- `kMinFiles` = 10000: her planda bir hesabın bu sunucudaki bütün oyunlarında birlikte sahip olabileceği dosya.
- `kBytesForFile` = 16 KB: planın bulut kaydının bu kadarı için bir dosya daha; bu daha çok veriyorsa geçerlidir. Depo her dosyanın adını bellekte tutar.
- `kMaxFoldersInGame` = 10000: panelin bir oyunda oluşturduğu boş klasörler.
- `kSweepBatch` = 200: bir kerede istenen satır sayısı. `kSweepFor` = 3 saniye: bir süpürme bu süre boyunca parti parti devam eder; bir istemcinin iki süpürme arasında atabileceğinden fazladır.
- `kSweepPeriod` = 5 saniye: iki süpürme arasındaki süre.
- `kCompactEvery` = 120: her 120. süpürmede sıkıştırma (compaction), yaklaşık her 10 dakikada bir. `kCompactInNeed` = 6: diskte yer azaldığında her 6. süpürmede.
- `kShareEvery` = 12: her 12. süpürmede, dakikada bir, `keep_to_share` çalışır. `kMostWaitingOfGame` = 2 GB ve `kMostFilesWaiting` = 10000: bir oyunun silinen dosyalarından bekleyen bayt ve dosya sayısı. `kMostFilesOfAccount` = 50000: bir hesabın, silinenler dahil, bütün oyunlarından birlikte bekleyen dosya sayısı.
- `kMostRefused` = 100000: sonraki süpürmeyi bellekte bekleyen, reddedilmiş yüklemeler.
- `kLookPage` = 1000: karşılaştırmanın bir adımda baktığı nesne ya da satır; bir adım bir süpürmeyle birlikte çalışır.
- `kFirstLook` = 10 dakika: ilk karşılaştırma açılıştan bu kadar sonra gelir, daha kısaysa `ANSEKAI_FILE_CHECK` kadar sonra.
- `kShortShare` = 10: ayrılan alanın üstünde diskin onda birinden azı boşsa silinen baytlar artık beklemez.
- `kCompactBelow` = 0.5: canlı baytları yarıdan az olan bir Kura segmenti yeniden yazılır.
- `kMaxContentTypeSize` = 127.
- `kMaxReserve` = 512 MiB, `kReserveShare` = 20: yüklemelerin boş bıraktığı alan (512 MiB ile diskin yirmide birinden küçük olanı); çünkü Kura günlüğü (log) ve sıkıştırma buna ihtiyaç duyar.
- `ANSEKAI_FILE_COLUMNS` makrosu: her dosya sorgusunun seçtiği, `file_from`'un beklediği sırayla sütun listesi. `owner_id` NULL olduğunda boş metne dönüşür ve iki zaman damgası UTC `YYYY-MM-DDTHH:MM:SSZ` olarak biçimlenir.

#### Özel durum: `opened_store`, `opened_path`
Kura deposu ve yolu; `open` tarafından ayarlanır. Süreç genelinde globaldir.

#### `file_from(const Row &)` (özel)
Bir veritabanı satırını (`ANSEKAI_FILE_COLUMNS` sırasında 12 sütun) bir `File`'a çevirir. Boyut için `std::stoll` kullanır. Her sütunu dereference eder, yani NULL bir sütun hata olurdu (makro `owner_id`'den NULL'u kaldırır).

#### `signature_of(database, file, expires)` (özel)
`id.expires.etag.access` metninin HMAC-SHA256 onaltılık değeri; anahtar oyunun token secret'ıdır (`players::token_settings(...).keys.secret`). Etag ve access içeride olduğundan, **yeni baytlar ya da değişen erişim, daha önce yapılmış tüm bağlantıları geçersiz kılar**. `sign_url` ve `signature_valid` tarafından çağrılır.

#### `unix_now()` (özel)
Epoch'tan beri geçen saniye cinsinden geçerli zaman.

#### `open(path)`
Kura deposunu özel bir Tsunagi loop'unda (64 giriş) açar ve asenkron sonucu `wait_for` ile bekler. `files` bucket'ı yoksa oluşturur. Depo ya da bucket başarısız olursa `std::runtime_error` fırlatır. Sunucu başlamadan önce çalışır (`main.cpp`, yol `config.storage_path` ya da `<source>/storage` içinden gelir). Depoyu ve yolu globallerde saklar. Kura okuyamadığı değişiklikler bulduysa (`unread_records`: logunun bozuk bir yerinin arkasındaki bütün kayıtlar ya da birinin sonunda eksik olanlar) bir log satırı yazar ve adminlere söyler: depo okuyabildiğiyle devam eder, kalanı bir `.log.broken` dosyasında tutar ve sonraki açılışa kadar sıkıştırma yapmaz.

#### `disk_full()`
`has_room(0)` false ise, yani disk ayrılan alanın altındaysa true döner. routes.cpp içindeki `write_failure`, "storage_failed" ile "disk_full" arasında karar vermek için bunu kullanır.

#### Rezervasyon durumu: `reserved_mutex`, `reserved_total`, `reserved_of`
Bir mutex, ayrılan baytların toplamı ve hesap id'sinden ayrılan baytlara bir map. Yolda olan yüklemeleri sayarlar.

#### `Reservation::~Reservation()`
Ayrılan alanı mutex altında geri verir: `bytes` değerini toplamdan (asla sıfırın altına inmeden) ve hesap girdisinden çıkarır, sıfıra inen girdiyi siler. `Upload` exchange'i rezervasyonu `shared_ptr` ile tutar, bu yüzden yükleme nasıl biterse bitsin, yükleme nesnesi öldüğünde alan serbest kalır.

#### `reserve(bytes, account, account_used, account_limit, refusal)`
Bir yükleme için alan ayırır. Mutex altında iki şeyi denetler. Önce `has_room(reserved_total + bytes)`: değilse `refusal = "disk_full"`. Sonra baytları hesapta kalanla, `account_limit - account_used` ile karşılaştırır: sığmıyorsa `refusal = "storage_full"`. İkisi de, çağıran hangi boyutu söylerse söylesin hiçbir toplam taşmayacak şekilde yazılmıştır. İkisi de `nullptr` döndürür. Aksi halde toplamlara ekler ve bir `Reservation` döndürür. Neden var: tek başına sığan yüklemeler birlikte diski doldurabilir. `account`, bir limiti paylaşan herhangi bir addır: `open_upload` hesabı, `worlds::keep_upload` bir oyunun dünyalarını kullanır.

#### `has_room(bytes)`
Deponun yolu için `std::filesystem::space` sorar. Ayrılan alan `min(512 MiB, capacity/20)`'dir. `available >= reserve` ve `available - reserve >= bytes` ise true döner. Diske sorulamazsa (hata) true döner: "yazma işlemi söyler".

#### `store()`
Açık olan Kura deposunu döndürür. `opened_store`'u denetlemeden dereference eder, bu yüzden yalnızca `open`'dan sonra çağrılmalıdır.

#### `known_access(access)`
`private`, `players`, `public` için true.

#### `valid_name(name)`
Bir ad 1 ile 255 bayt arasında olmalı; kontrol karakteri (0x20'nin altı), 0x7f, `"` ve ters eğik çizgi içermemelidir. Ad header'lara ve panele girer, bu karakterler onları bozabilir. Ad yalnızca gösterilir; dosyayı id bulur.

#### `clean_folder(folder)`
İki uçtaki eğik çizgileri atar, sonra denetler: toplam boyut en fazla 512; her parça boş olmayan, en fazla 100 bayt, `.` ya da `..` olmayan, başında veya sonunda boşluk bulunmayan, kontrol karakteri veya ters eğik çizgi içermeyen; derinlik en fazla 16. Temizlenmiş yolu ya da kullanılamıyorsa `nullopt` döndürür. Boş girdi boş metin (kök) verir ve geçerlidir. Örnek: `"/avatars/2026/"` `"avatars/2026"` olur; `"a/../b"` `nullopt` verir.

#### `valid_content_type(type)`
İlk ya da son olmayan bir eğik çizgi gerekir, boyut en fazla 127, yalnızca harfler, rakamlar ve `/ + - . ; = _` ile boşluk kabul edilir. Header olarak geri çıktığı için yalnızca header'a uygun karakterlere izin verilir.

#### `parse_settings(text)`
Modülün ayar JSON'unu fırlatmadan ayrıştırır. Nesne olmayan bir girdi varsayılanları verir. Anahtarlar: `playerUploads` (bool), `maxFileSize` (tamsayı, en az 1000), `defaultAccess` (bilinen bir erişim), `fileRoad` (bilinen bir yol), `maxFilesPerPlayer` (1 ile 10000 arası tamsayı). Kötü değerler varsayılanlara döner.

#### `known_file_road(road)`
`auto`, `http`, `websocket`, `webtransport` için true.

#### `file_road(settings, mode)`
Ayar `auto` değilse ayarın kendisi; değilse modülün bağlantı modu metni (`mode`).

#### `max_file_size(database, game_id, settings)`
Oyunun sahibinin planına bakar ve ayar ile planın `max_file_size` değerinden (`auth::plan_or_free`) küçüğünü döndürür. Oyun bulunamazsa 0 döndürür.

#### `find_file(database, id)`
`storage_files` tablosundan id ile tek bir satırı `SELECT` eder. Boş sonuç böyle bir dosya olmadığı anlamına gelir. Not: oyunu denetlemez; çağıranlar `game_id`'yi kendileri karşılaştırır.

#### `list_files(database, game_id, owner_id, folder, after, limit, shared_only)`
Dosyaları en yeniden eskiye (`created_at DESC, id DESC`) keyset sayfalama ile listeler: `after` önceki sayfanın son dosyasının id'sidir ve sorgu `(created_at, id) < (o dosyanın)` koşulunu kullanır. `limit + 1` satır ister; fazla satır yalnızca `next`'in ayarlanıp ayarlanmayacağına karar verir (`next`, sayfadaki son dosyanın id'sidir). Filtreler: `owner_id` (isteğe bağlı), `folder` (isteğe bağlı; tam olarak o klasör, alt klasörleri değil), `shared_only` (`private` dosyaları sayfalamadan önce SQL içinde dışarıda bırakır; böylece sayfa ve imleç, başkalarının private dosyaları hakkında hiçbir şey söylemez).

#### `list_folders(database, game_id, owner_id, folder, shared_only)`
`folder`'ın hemen altındaki klasörleri, içlerinde her derinlikteki her şeyin sayısı ve toplam baytıyla verir. Dosyaların klasör sütunundan ve `storage_folders` satırlarından (boş klasörler; yalnızca sahip istenmediğinde, çünkü boş klasörler kimseye ait değildir) oluşan bir `paths` CTE'si kurar. Sonra önekten sonraki ilk yol parçasını `split_part` ile keser, gruplar ve küçük harfe çevrilmiş ada göre sıralar. Örnek: `a/b` ve `a/c/d` içindeki dosyalar `a` altında listelenirse `a/b` ve `a/c` klasörleri çıkar.

#### `make_folder(database, game_id, path)`
`storage_folders` tablosuna ekler, kopyaları yok sayar. `db::line_up("folders:" + game)` sonrasında tek bir transaction içinde sayar ve ekler, böylece aynı anda gelen iki istek son yeri birlikte alamaz; false, oyunun zaten `kMaxFoldersInGame` klasörü olduğu anlamına gelir (rota 403 `too_many_folders` cevaplar). Üst klasörler kendiliğinden görünür çünkü `list_folders` yolları keser.

#### `move_folder(database, game_id, from, to)`
`from` ya da `to` boşsa, ikisi eşitse veya `to`, `from`'un içindeyse false döndürür. Tek bir transaction içinde `from` altındaki (ve `from`'un kendisindeki) tüm dosyaların `folder` değerini yeniden yazar, boş klasör satırlarını yeni öneke kopyalar ve eski satırları siler. true döndürür. Önek yeniden yazımı `substr(folder, length(from)+1)` kullanır.

#### `delete_folder(database, game_id, path)`
Boş yol 0 verir. Tek bir transaction içinde oyunun sayıları için sıraya girer (`data::line_up`), yol altındaki (ve yolun kendisindeki) her dosya satırını (`DELETE ... RETURNING`, bir CTE ile sayılır) ve boş klasör satırlarını siler. Giden dosya sayısını döndürür. Baytlar burada silinmez; bkz. "Dikkat edilmesi gerekenler".

#### `begin_file(database, file)`
id boşsa bir id seçer (`gen_random_uuid()`), `object = game_id/id/<random>` kurar; `<random>` değeri `auth::random_token(8)`'dir (8 rastgele bayt, 16 onaltılık karakter) ve bir gün sonrası için vadesi gelen bir `storage_trash` satırı ekler. Tamamlanmış `NewFile`'ı döndürür. Neden: sunucu yükleme ortasında ölürse süpürme baytları daha sonra temizler.

#### `commit_file(database, file, size, etag, settings, result)`
Yüklemeyi tek bir transaction içinde görünür yapar.
1. Sıraya girer (`data::line_up`): oyunun sayıları, sonra varsa oyuncu; böylece iki yükleme son hakkı birlikte alamaz. Bir sahip varsa ve bu bir replace değilse oyuncunun dosyalarını sayar, sınırdayken `TooManyFiles` döndürür.
2. Bir replace, `UPDATE storage_files` yapar (ad yalnızca boş değilse değişir; yeni content type, size, etag, object), id ve oyunla, varsa sahiple sınırlı olarak. Yeni bir dosya `INSERT` yapar. Satır dönmezse `NotFound` verir.
3. Hesabın kullandığı alanı sorar (`storage_bytes + file_bytes`); veritabanı trigger'ı bu satırı zaten saymıştır. `usage::saves_fit` hayır derse `StorageFull` döndürür.
4. Yeni bir dosya için: hesabın dosyalarını sayar, boş bir dosya da dosyadır (`game_storage.files`, migration 185). Silinen bir oyununkiler oyun temizlenene kadar sayılır, yoksa yerine açılan yeni bir oyunun yine yeri olurdu. `kMinFiles` ile `planın storage_bytes'ı / kBytesForFile` değerlerinin büyüğünden fazlası `TooManyFiles` verir. Trigger bu noktada hesabın satırını tutar, bu yüzden aynı anda gelen yüklemeler birbirini sayar.
5. Yeni object için trash satırını siler ve commit eder. `Done` döndürür.
Artık yerinde olmayan bir trash satırı, baytları süpürmenin aldığını söyler; dosya hiçbir şeyi göstermeyeceği için `NotFound` ile reddedilir.
Erken dönüşler `Transaction`'ın kapsam dışına çıkınca geri alınmasına (rollback) bırakılır (commit edilmez). Çağıran bu durumda yeni baytları `refuse_file` ile bırakır.

#### `refuse_later(file)`
Veritabanını bekleyemeyen bir thread için ya da veritabanı uzaktayken `refuse_file` ile aynısı. Dosyayı bellekte tutar, sonraki süpürme onu bırakır. `kMostRefused` aşılırsa baytlar çöpteki satırları için bir gün bekler.

#### `refuse_file(database, file)`
Dosya olamayan bir yüklemenin baytlarını bırakır. Tek bir ifade trash satırını `-infinity` vadesiyle yazar, sonraki süpürme onu alır: bu baytları hiç kimse görmedi, silinen bir dosyanınkiler gibi beklemezler. Satır gitmişse yeniden yazar; bir `storage_files` satırı nesneyi adlandırıyorsa hiçbir şey yapmaz: cevabı kaybolan bir commit dosyayı aslında yapmıştır. `Upload::commit` tarafından çağrılır.

#### `update_file(database, game_id, id, name, access, folder, result)`
`COALESCE` ile `UPDATE`: yalnızca verilen alanlar değişir; `updated_at = now()`. Satır yoksa false döndürür. Erişimi değiştirmek bağlantı imzasını değiştirir (access imzalanır).

#### `delete_file(database, game_id, id)`
Satırı siler. Bir satırın gidip gitmediğini döndürür. Baytlar iki gün kalır (`ANSEKAI_KEEP_DELETED`), diskte yer azalırsa daha kısa. Dosyaları değiştiren her şey gibi önce oyunun sayıları için sıraya girer (`data::line_up`). Veritabanı trigger'ları object'i `storage_trash`'e koyar (`177_count_by_statement.sql` içindeki `storage_files_removed` ve `storage_files_changed`, bir DELETE'te ya da object'i değiştiren bir UPDATE'te eski object'i boyutuyla ve `due_at = now()` ile ekler; ayrıca hesabın `file_bytes` sayaçlarını da taşırlar, her ifade için bir kez).

#### `sign_url(database, file, seconds)`
Saniyeyi 1..7 gün aralığına sıkıştırır ve `/api/storage/file?id=...&expires=...&signature=...` döndürür. Bağlantıya sahip herkes süresi dolana kadar dosyayı okuyabilir.

#### `signature_valid(database, file, expires, signature)`
`expires` değerini katı biçimde ayrıştırır (yalnızca rakamlar), geçmiş zamanları reddeder, imzayı yeniden hesaplar ve `CRYPTO_memcmp` ile karşılaştırır (sabit zamanlı).

#### `read_bytes(file)`
Sunucu kodu için. 1 MiB'den büyük dosyaları reddeder. İş parçacığının kendi loop'unu (`thread_loop()`) kullanır, Kura'dan bir okuyucu alır ve bir döngüyle bir string doldurur. Herhangi bir hatada ya da kısa okumada boş döndürür. `plugins/vm.cpp` tarafından çağrılır.

#### `put_object(object, bytes)`
Baytları bucket'a çağıranın seçtiği bir adla yazar (modülün bir dosyası değil; örneğin bir world dosyası). Hata olursa stderr'e yazdırır; işe yarayıp yaramadığını döndürür. Aynı adı taşıyan bir `storage_trash` satırı onları daha sonra kaldırır, o sırada bir dünya sürümü onları adlandırmıyorsa. `worlds/routes.cpp` tarafından çağrılır.

#### `get_object(object, max_size, range)`
Bu tür baytları ya da bir bayt aralığını `(offset, length)` okur. Eksikse, `remaining()` değeri `max_size`'ın üzerindeyse veya disk başarısız olursa boş döner. `worlds/shapes.cpp`, `worlds/routes.cpp`, `rooms/network.cpp` tarafından çağrılır.

#### `object_size(object)`
Kura `head` ile boyut; eksikse boş. `rooms/network.cpp`, `worlds/routes.cpp` ve karşılaştırma tarafından çağrılır.

#### `kUuid` ve `kNamed` (özel)
Veritabanındaki bir satırın `o` nesnesini adlandırıp adlandırmadığını cevaplayan bir SQL parçası. Sunucunun yaptığı iki ad biçimini bilir: `<oyun>/<dosya>/<rastgele>` `storage_files` içinde, `worlds/<oyun>/<özet>` `world_versions` içinde aranır, ikisi de bir indeksle. Adın tamamı satırın gösterdiği ad olmalıdır; kimlikleri büyük harfle yazılmış bir ad kimsenin değildir. Başka her biçim adlandırılmış sayılır, böylece sunucunun bilmediği hiçbir şeye dokunulmaz.

#### `missing_space()` (özel)
Dosyaların diskinde eksik olan bayt: yüklemelerin boş bıraktığı alanın üstünde diskin onda birinden (`kShortShare`) azı kaldıysa aradaki fark. Yeterince yer varken ya da diske sorulamadığında sıfırdır.

#### `enum class Taken` ve `take_out(database, loop, object, keep)` (özel)
Bir nesneyi çöpten tek transaction içinde çıkarır. Vadesi hâlâ geçmişse satırı kilitler (`FOR UPDATE SKIP LOCKED`; başkasının tuttuğu satır sonraya kalır ve `Held` verir), `kNamed`'e sorar, hiçbir satır adlandırmıyorsa baytları Kura'dan siler, trash satırını siler ve commit eder: `Gone`. Kura'nın `NotFound` cevabı silinmiş sayılır. Satır baytlar gidene kadar kilitli kalır; aynı baytları yeniden getiren bir yükleme bekler ve onları ondan sonra saklar. Kura'nın başka bir hatası yazdırılır ve `Failed` verir, satır sonraki deneme için kalır.

#### `take_all(database, loop, query, values, keep, until, enough)` (özel)
Bir sorgunun bulduklarını çöpten çıkarır, `kSweepBatch`'lik partilerle art arda. Bir parti dolu değilse ya da hiçbiri gitmediyse, deponun bir sorununda, `until` anında ya da `enough` bayt gittiğinde durur. Giden baytları verir.

#### `refuse_waiting(database)` (özel)
`refuse_later`'ın tuttuğu yüklemeleri bırakır. Veritabanının bir hatası denediğini geri koyar ve süpürmeyi bitirir.

#### `learn_sizes(database)` (özel)
Boyutu olmayan trash satırları onu depodan alır, bir süpürmede `kLookPage` kadar: boyutlardan önceki satırlar ve bir dünyanınkiler.

#### `keep_to_share(database, loop, until)` (özel)
Bir oyunun silinen dosyalarından bekleyeni `kMostWaitingOfGame` bayt ve `kMostFilesWaiting` dosya, bir hesabınkileri `kMostFilesOfAccount` altında tutar. Bunlar planının dışındadır. Tek bir sorgu boyutları oyuna göre en yeniden başlayarak toplar ve sınırı aşan satırları verir, yani en eskiler gider.

#### `sweep(database, keep_deleted)` (özel)
Bir tur, en çok `kSweepFor` sürer. Önce `refuse_waiting` ve `learn_sizes`. Sonra `due_at` değeri en az `keep_deleted` kadar önce olan trash satırları, en eskiden başlayarak. Diskte yer azaldığında (`missing_space`) en büyük satırlar vaktinden önce gider, eksik olan kadar bayt gidene kadar, ve depo hemen sıkıştırılır. Her `kShareEvery`. turda `keep_to_share` çağırır. Her `kCompactEvery`. turda (yer azaldıysa `kCompactInNeed`) depoyu sıkıştırır (`kCompactBelow` = 0.5); bir `Busy` sonucu yok sayılır, diğer hatalar yazdırılır.

#### `class Look` (özel)
Deponun veritabanıyla bir karşılaştırması, her adımda `kLookPage` kadar. İkisinden birinin geri konan yedeği ötekinden başka bir andan kalmadır, bu sınıf birbirine uymayanı bulur.
- `step(database, keep_deleted)`: sonraki sayfaya bakar, her şeye bakıldıysa true. Önce deponun nesneleri, sonra `storage_files` satırları, sonra dünya sürümleri.
- `objects(...)`: bir sayfa ad listeler ve hiçbir satırın adlandırmadıklarını `keep_deleted`'in iki katı sonraki vadeyle çöpe koyar. Süpürmenin beklemesiyle birlikte bu, silinen bir dosyanınkinin üç katıdır: yanlış yedeğin geri konduğunu fark etmeye zaman kalır. Sunucunun kullandığından başka harf içeren bir ada dokunulmaz.
- `rows(...)`: bir sayfa satırın adlandırdığı her nesnenin boyutunu Kura'ya sorar. Eksik olan, bir satır onu hâlâ adlandırıyorsa sayılır.
- `tell()`: sayıları loga yazar. Baytları olmayan dosyalar ayrıca bir uyarı olur, aynı kayıp için bir kez.

#### `run(stop, keep_deleted, check_every)`
Dosyalara bakan thread'in döngüsü; `main.cpp` onu `ANSEKAI_KEEP_DELETED` ve `ANSEKAI_FILE_CHECK` ile başlatır. Her 5 saniyede bir `sweep` ve, bir karşılaştırma sürüyorsa, onun bir adımını yapar. İlk karşılaştırma açılıştan 10 dakika sonra, sonrakiler bir öncekinin bitişinden `check_every` sonra başlar. Bir istisna yazdırılır ve sonraki tur devam eder; süren bir karşılaştırmayı bitirir, yarısı bir şey söylemez, sonraki en geç 10 dakika sonra başlar. Döngü stop token ile biter.

#### `file_json(file)` ve `folder_json(folder)`
SDK'nın gördüğü JSON. Dosya anahtarları: `id`, `name`, `contentType`, `size`, `etag`, `access`, `folder`, `ownerId` (sahip yoksa null), `createdAt`, `updatedAt`. Klasör anahtarları: `name`, `path`, `files`, `bytes`. Kura object adı asla eklenmez.

### `src/storage/routes.cpp` — HTTP tarafı

#### Dosya sabitleri
`kReadPiece` = 256 KiB (sokete her okumada giden bayt), `kDefaultPageSize` = 50, `kMaxPageSize` = 100, `kMaxSettingFileSize` = 5.000.000.000 (panelin kaydedeceği en büyük `maxFileSize`).

#### `write_failure(error)` (özel)
Bir Kura yazma hatasını bir cevaba çevirir: `TooLarge` 413 `file_too_large` verir; değilse Kura'nın `NoSpace` hatası ya da `disk_full()` 507 `disk_full` verir; yoksa 500 `storage_failed`.

#### `named(response, access)` (özel)
`X-Ansekai-Files` header'ını ekler (bu oyunun dosya baytlarının nereye gitmesini istediği, `file_road(access)`'ten gelir) ve `players::name_protocol`'ü çalıştırır. Bir oyun istemcisine verilen her cevap buradan geçer.

#### `text_field(body, name)` ve `optional_text(body, name)` (özel)
Bir JSON nesnesinin string alanını okurlar: birincisi alan eksikse ya da string değilse boş string verir; ikincisi `nullopt` verir.

#### `page_size(body)` (özel)
`limit` değerini okur, 1..100 aralığına sıkıştırır; eksikse ya da tamsayı değilse varsayılan 50.

#### `readable(file, player)` (özel)
Dosya `public` ise ya da bir oyuncu varsa ve dosya `players` ise veya o oyuncuya aitse true. Başkasının private dosyası, var olmayan bir dosyayla aynı görünür.

#### `session_of(game_id, token, player)` (özel)
Boş token: oyuncu yok, hata yok. Aksi halde `players::session_player` şunlardan birini verir: `Missing` (401 `not_signed_in`), `Expired` (401 `token_expired`) veya `Active` (`player`'ı doldurur). Yalnızca başarısızlıkta bir cevap döndürür.

#### `page_json(page, shown, folders)` (özel)
`{files, folders, next}` kurar; her dosya `shown` filtresinden geçer (çağıranın okuyamadığı dosyaları gizlemek için kullanılır).

#### `folder_param(params, folder)` (özel)
`folder` anahtarı yoksa ya da null ise: true döner ve `folder`'ı boş bırakır ("her klasör" anlamına gelir). Bir string `clean_folder` ile temizlenir; string olmayan ya da geçersiz bir yol false döndürür. Boş string kök demektir.

#### `url_json(file, params)` (özel)
`expiresIn` değerini okur (saniye, varsayılan bir saat); 1..7 gün dışı 400 `invalid_expiry` verir. `sign_url`'den `{url}` döndürür.

#### `update_json(game_id, file, params)` (özel)
İsteğe bağlı `name`, `access`, `folder` değerlerini okur; her birini doğrular (400 `invalid_folder`, `invalid_file_name`, `invalid_access`); `update_file`'ı çağırır; dosya gittiyse 404 `file_not_found`; `{file}` döndürür. İstemciler, plugin'ler ve panel tarafından ortak kullanılır.

#### `file_of(game_id, params)` (özel)
`id` değerini okur, UUID olup olmadığını denetler, dosyayı bulur ve yalnızca oyuna aitse döndürür. Yetkilendirme (kim neyi yapabilir) daha önce çağıran tarafından belirlenir.

#### `http_call(request, method)` (özel)
Beş JSON rotasının handler'ı. Nesne olan bir JSON gövde gerekir (400 `invalid_request`). `players::request_access(request, "storage")` oyunu key ile bulur (401 `invalid_key`), sonra `check_gate` (durdurulmuş oyun, sınırlar, adresler). `client_call`'ı çağırır ve `named` ile sarar.

#### `url_encode(text)` (özel)
Harfler, rakamlar ve `-._~` dışındaki her şeyi yüzde ile kodlar. `open_tunnel` içinde sahte sorguyu kurmak için kullanılır.

#### `shown_inline(content_type)` (özel)
Inline ile attachment arasında karar verir. `;` sonrası parametreleri atar, kırpar, küçük harfe çevirir. Yalnızca `audio/*`, `video/*` ve sabit bir liste için inline (png, jpeg, gif, webp, avif, bmp, x-icon, vnd.microsoft.icon, text/plain, application/json). HTML ve SVG asla inline olmaz, çünkü sitede açılırlarsa açanın oturumuyla betik çalıştırırlardı.

#### `disposition(name, content_type)` (özel)
`Content-Disposition` kurar: `inline` ya da `attachment`, ASCII bir `filename` (ASCII olmayan baytlar `_` olur) ve RFC 5987 `filename*=UTF-8''...`.

#### `class Upload : Exchange` (özel)
Bir yüklemenin gövdesini Kura'ya alır. Üyeler: context, `NewFile`, `Settings`, `metered_`, bir Kura `ObjectWriter`, `holding_` (Kura'nın callback'ine kadar canlı tutulan baytlar), `failure_`, `Reservation`, `size_` (head'inin getireceğini söylediği), `received_` ve `started_`.
- `write(bytes, done)`: oyun için bir `cpu::Scope` açar (CPU hesabı); zaten başarısızsa ya da writer başlayamıyorsa `done(false)`. Geleni sayar: `size_`'dan fazlası 413 `file_too_large` ile, `time_for`'un izin verdiğinden geç gelen bir parça 408 `upload_too_slow` ile biter. Aksi halde baytları tutar ve yazar; hatada bir `write_failure` cevabı saklar.
- `finish(answer)`: başarısızsa saklanan hatayla cevap verir. Değilse writer'ı bitirir; başarıda `commit`'i thread pool'a, `game:<oyun>` grubunun `files:<oyun>` şeridine verir, böylece biten yüklemeler oyunlarının payından gider; cevabı loop'a geri gönderir, iş bir `http::Returning` tutar. Pool meşgulse `busy_response` cevaplar ve baytları `refuse_later`'a verir.
- `time_for(bytes)` (özel): bu kadar bayt geldiğinde bir yüklemenin almış olabileceği süre, `kUploadGrace` ve her `kSlowestUpload` bayt için bir saniye, en çok `kMaxUploadTime`.
- `start()` (özel): Kura writer'ını content type ile tembel (lazy) olarak oluşturur; oluşturamazsa bir hata saklar.
- `commit(size, etag)` (özel, thread pool): `commit_file`'ı try/catch içinde çağırır. `Done` durumunda: metered ise `usage::meter().add_files(game, 0, size)`; replace için 200, yeni dosya için 201 ile `{file}` cevaplar. Aksi halde baytları `refuse_file` ile, veritabanı onu almazsa `refuse_later` ile bırakır; veritabanı uzaktaysa ya da çok yavaşsa 503 `database_unavailable`, değilse 403 `storage_full`, 403 `too_many_files` ya da 404 `file_not_found` cevaplar.

#### `class Download : Exchange` (özel)
Bir dosyayı Kura'dan parçalar halinde okur. Bir Kura okuyucusu, dosya bu arada değiştirilse bile baytlarını korur.
- `finish(answer)`: bir Kura okuyucusu açar (varsa aralıkla); Kura NotFound derse 404 `file_not_found`, değilse 500 `storage_failed`. Cevabı kurar: aralık varsa durum 206, yoksa 200, content type, uzunluk ve şu header'lar: `ETag`, `Accept-Ranges: bytes`, `Cache-Control` (public dosyalar için public bir saat, diğerleri için private max-age 0), `Content-Disposition`, `X-Content-Type-Options: nosniff`, `Content-Security-Policy: sandbox`, `Referrer-Policy: no-referrer` ve aralıklar için `Content-Range`.
- `read(piece)`: en fazla 256 KiB okur; son ya da hata boş bir parça gönderir; metered ise bayt sayısını oyunun dosya trafiğine ekler (`add_files(game, bytes, 0)`).

#### `struct Caller` (özel)
Bir yükleme ya da indirmeyi kimin gönderdiği: `game_id`, `settings`, `player` (bir istemcinin oturum açmış oyuncusu), `panel` (panel için true), `metered` (yalnızca oyun istemcileri para tutar), `access` (bir istemcinin).

#### `class Hinted : Exchange` ve `hinted(exchange, access)` (özel)
Bir iç exchange'e yönlendiren ve son cevabı `named`'den geçiren bir sarmalayıcı; böylece yüklemeler ve indirmeler de `X-Ansekai-Files` header'ını taşır. `hinted` yalnızca bir access varsa (bir oyun istemcisi) sarar; panel sarılmaz.

#### `caller_of(request, panel_game)` (özel)
Çağıranın kim olduğuna karar verir. Bir `X-Ansekai-Key` header'ı ya da `key` sorgu değeri varsa: `players::find_access` (401 `invalid_key`), boş modla `check_gate` (modül ne isterse istesin, baytlar için HTTP açık kalır), ayarları ayrıştırır ve token'ın oturumunu bulur (bir oyuncu, isteğe bağlı). Yoksa panel: `auth::request_user` (401); bir node üzerinde main'in ticket'ı bu oyunu adlandırmalı (404 `game_not_found`), `games::find_game` (404) ve oyunun home'u başka bir sunucuysa main, home URL'siyle 421 `wrong_home` cevaplar. Panel çağıranlarında `panel = true`, `metered = false` olur.

#### `open_upload(request, body_size, context)` (özel)
Bir yüklemeden önceki uzun geçit, sırayla: çağıran; klasör; content type varsayılanı `application/octet-stream`; bir istemcinin oyuncuya (401) ve `player_uploads`'a (403 `uploads_disabled`) ihtiyacı var; panel durdurulmuş bir oyunda reddedilir (`games::refuse_stopped`: 423 `game_locked`, 403 `account_suspended`) ve bir `playerId` verebilir (oyunda var olmalı, yoksa 404 `player_not_found`); content type geçerli; `id` sorgusu replace demektir (dosya bu oyunda olmalı ve bir istemci ona sahip olmalı, yoksa 404; sahip eski sahip kalır ve bir istemci kendisini korur); varsayılan access ayarlardan gelir; replace olup ad verilmediği durum dışında ad geçerli; access bilinen biri; `body_size` en fazla `max_file_size`; sonra rezervasyon (disk doluysa 507, yoksa 403 `storage_full`), bir replace'te hesabın kullandığı alandan eski boyut çıkarılarak. En sonda `begin_file` ve `Upload`. Tüm retler `players::client_cors` üzerinden geçer.

#### `open_download(request, size, context)` (özel)
Dosyayı `id` ile bulur (404). Bir `signature` verilmiş ve geçerliyse bağlantı yeterlidir (bir img etiketi header gönderemez); yine de oyun access'ini yükler ve `check_gate` çalıştırır, çünkü bir bağlantı durdurulmuş bir oyunu, aşım (overage) sınırını ya da adres kurallarını atlamamalıdır (oyun access'i yoksa 404). Var olan ama geçersiz bir imza 403 `link_expired` verir. İmza yoksa: `caller_of`, dosya oyuna ait olmalı ve bir istemci için `readable` olmalı (panel hepsini görür). Sonra etag'e eşit bir `If-None-Match` 304 verir. Sonra `parse_range` (geçersizse `Content-Range: bytes */size` ile 416). Bir `Download` döndürür.

#### `panel_game(request, game_id)` (özel)
Panel kullanıcısı artı bir UUID oyun id'si, sonra o kullanıcı için `games::find_game`.

#### `panel_list(request)` (özel)
`GET /api/game/storage?id=&playerId=&after=&folder=`. Doğrular, bir sayfa (50) listeler, klasörleri yalnızca ilk sayfada verir ve tüm oyunun `count` ile `bytes` değerlerini ekler. `{files, folders, folder, next, count, bytes}` döndürür.

#### `panel_change(request, run)` (özel)
Tek bir dosya üzerindeki panel çağrılarının ortak çerçevesi: JSON gövde, `gameId` ile oyun, `fileId` ile dosya, sonra lambda'yı çalıştırır.

#### `folder_call(request, run)` (özel)
Panel klasör çağrılarının ortak çerçevesi: JSON gövde, `gameId` ile oyun, sonra lambda'yı oyun id'si ve gövdeyle çalıştırır.

#### `change_settings(request)` (özel)
`POST /api/game/storage/settings`. Şunlar gerekir: `playerUploads` (bool), `maxFileSize` (1000 ile 5.000.000.000), `maxFilesPerPlayer` (1 ile 10000), `defaultAccess`, isteğe bağlı `fileRoad` (varsayılan `auto`); yoksa 400 `invalid_settings`. `games::set_module_settings(..., "storage", ...)` ile kaydeder; oyun kullanıcıya ait değilse 404.

#### `storage::client_call(access, method, params, token)`
`storage.list`: oturum açmış bir oyuncu gerekir (401). `playerId` başka bir oyuncuyu listeler; bu durumda `shared_only` true olur (private dosyalar ve klasörleri gizlenir). Varsayılan sahip çağırandır. Dosyaları ve, bir klasör verilmişse ilk sayfada, klasörleri döndürür. Diğer metotlar (`info`, `url`, `update`, `delete`): `id` bir UUID olmalı (400 `invalid_file`); dosya oyunda var olmalı ve `readable` olmalı (yoksa 404). `info` ve `url` burada durur. `update` ve `delete` için oyuncunun sahip olması gerekir (403 `not_your_file`). Bilinmeyen metot 404 `unknown_method` verir.

#### `storage::server_call(access, method, params)`
`client_call` gibi ama oyuncu kuralları yok: `storage.list` herhangi bir `playerId` ile filtreleyebilir, her şeyi gösterir (private dahil); diğer metotlar dosyayı oyunda bulur ve `info`, `url`, `update` ya da `delete` çalıştırır.

#### `storage::open_tunnel(head, peer, secure, context, body_size)`
JSON head'i ayrıştırır (400 `bad_request`). Header enjeksiyonu koruması: `key`, `token`, `contentType` CR ya da LF içermemelidir. `upload` için: `size` zorunludur (işaretsiz sayı, yoksa 400 `invalid_size`; `http::kMaxBodySize` üstü 413 `file_too_large`); `name` (her zaman), `access`, `folder`, `id` (boş değilse) değerlerini bir sorgu metnine kopyalar; `body_size`'ı ayarlar; `Content-Length` ve `Content-Type` ile sahte bir `POST /api/storage/upload` head'i kurar. `download` için: sorgu `id`; `GET /api/storage/file`; `offset` ve `length` bir `Range` header'ına dönüşür. Bilinmeyen metot 400 `unknown_method` verir. `Host: tunnel`, `X-Ansekai-Key` ve `Authorization: Bearer` ekler. Bunu `http::parse_head` ile ayrıştırır, `peer` ve `secure` değerlerini ayarlar, `site::gate` çalıştırır (aynı geçit uygulanır), sonra `open_upload` ya da `open_download`'ı çağırır. Böylece tek bir denetim kümesi her taşıma yoluna (transport) hizmet eder.

#### `storage::add_routes(router)`
Şunları kaydeder:
- `players::add_client_route` ile `http_call`'ı çağıran `POST /api/storage/info`, `/list`, `/url`, `/update`, `/delete`.
- Akış rotaları olarak `POST /api/storage/upload` ve `GET /api/storage/file`, ayrıca ikisi için CORS preflight.
- Panel (hepsi `RouteMode::Blocking`): `GET /api/game/storage`, `POST /api/game/storage/settings`, `/update`, `/delete`, `/folder` (oluşturur; 201 `{path}`; yol boş olmamalı), `/folder/move` (hedefin `{path}` değerini cevaplar; bozuk yolda ya da kendi içine taşımada 400 `invalid_folder`), `/folder/delete` (`{files}` sayısını döndürür), `/url`.

#### `storage::file_road(access)`
`file_road(parse_settings(access.settings), access.mode)`.

### `src/storage/objects.cpp` — kilitli kopyalar için her dosya

`ansekai-backup` root olarak çalışır ve depoyu açamaz, çünkü onu yalnızca tek bir program açık tutabilir. Bu yüzden baytları ona sunucu verir.

- `of_root(request, path)`: bu root'un çalışması mı. İstek bu makineden gelir, TLS üzerinden değildir ve o an `config.copy_token_path` içinde duran token'ı bearer olarak taşır. Dosya her istekte okunur, yalnızca yedek çalışırken oradadır. Sabit sürede karşılaştırılır.
- `list(request, token, alone)`: `GET /objects?bucket=&after=`, anahtar sırasıyla 1000 dosya; boyutu, türü, SHA-256'sı ve anahtardaki oyunun sahibi olan `account` ile (`name_accounts`): `ansekai-copies` hiçbir hesabın herkesin yerini doldurmasına izin vermez. `ansekai --objects` veritabanı açmaz, onu yazmaz. Bucket'lar `files` ve `site`'tır, bu sunucunun hiç yapmadığı bir bucket boştur.
- `Download`: `GET /objects/bytes?bucket=&key=`, 256 KB'lık parçalarla baytlar.
- `add_routes(router, config)`: ikisi birden. Sitenin kapısı bu iki yolu her rolde geçirir, root olmayan 404 alır.
- `serve(config)`: `ansekai --objects`, 127.0.0.1 üzerinde yalnızca bu iki yolla, veritabanı olmadan bir sunucu.
- `put(config)`: `ansekai --put-objects`. Bir satır okur (`said_in`), depoda o dosyanın o hash'le olup olmadığına bakar, yoksa yazar (`put_one`): hash yolda sayılır ve dosya ancak tutarsa görünür. Tutmayan ya da adını deponun kabul etmediği dosya `wrong` sayılır ve sıradaki gelir. Satır olmayan bir satır ya da ortada biten bir akış onu 1 ile bitirir. Stdout'taki son satır kaçının yazıldığını, önceden orada olduğunu ve yanlış olduğunu söyler.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kBucket` | `files` | tek Kura bucket'ı |
| `kMaxNameSize` | 255 | en uzun dosya adı |
| `kMaxFolderSize` | 512 | en uzun klasör yolu |
| `kMaxFolderPart` | 100 | en uzun klasör parçası |
| `kMaxFolderDepth` | 16 | en derin klasör |
| `kMaxReadSize` | 1 MiB | `read_bytes`'ın okuduğu en çok |
| `kMaxUrlSeconds` | 604800 (7 gün) | en uzun imzalı bağlantı |
| `kDefaultUrlSeconds` | 3600 | varsayılan imzalı bağlantı |
| `kMinFileSize` | 1000 | en küçük `maxFileSize` ayarı |
| `kMaxFilesPerPlayer` | 10000 | en büyük `maxFilesPerPlayer` ayarı |
| `kMinFiles`, `kBytesForFile` | 10000, 16 KB | bir hesabın bu sunucudaki bütün oyunlarındaki dosyalar: 10000 ya da daha çoksa planın her 16 KB'ı için bir |
| `kMaxFoldersInGame` | 10000 | bir oyunun boş klasörleri |
| `kSweepBatch` / `kSweepPeriod` / `kSweepFor` | 200 / 5 sn / 3 sn | bir kerede istenen trash satırı, süpürmeler arası süre, bir süpürmenin süresi |
| `kCompactEvery` / `kCompactInNeed` | 120 / 6 | sıkıştırmalar arası süpürme sayısı, ve diskte yer azaldığında |
| `kShareEvery` | 12 | her oyunun payına iki bakış arasındaki süpürme sayısı |
| `kMostWaitingOfGame` / `kMostFilesWaiting` | 2 GB / 10000 | silinen dosyalarından bekleyen bayt ve dosya sayısı |
| `kMostRefused` | 100000 | bir süpürmeyi bellekte bekleyen reddedilmiş yüklemeler |
| `kShortShare` | 10 | yer azaldı: ayrılan alanın üstünde diskin onda birinden azı boş |
| `kLookPage` / `kFirstLook` | 1000 / 10 dk | karşılaştırmanın adım başına ad sayısı, ilk başlangıcı |
| `kMaxUploadTime` | 12 saat | en uzun yükleme |
| `kUploadGrace` / `kSlowestUpload` | 5 dk / saniyede 16 KB | ilkinden sonra bir yükleme, geçen her saniye için en az ikincisi kadar getirmiştir |
| `ANSEKAI_KEEP_DELETED` | 172800 sn | silinen bir dosyanın baytlarının ne kadar kaldığı |
| `ANSEKAI_FILE_CHECK` | 86400 sn | depo ile veritabanının ne sıklıkta karşılaştırıldığı |
| `kCompactBelow` | 0.5 | canlı payı bunun altındaki segment yeniden yazılır |
| `kMaxContentTypeSize` | 127 | en uzun content type |
| `kMaxReserve` / `kReserveShare` | 512 MiB / 20 | boş tutulan alan: min(512 MiB, disk/20) |
| `kReadPiece` | 256 KiB | indirme okuma boyutu |
| `kDefaultPageSize` / `kMaxPageSize` | 50 / 100 | liste sayfa boyutları |
| `kMaxSettingFileSize` | 5.000.000.000 | panelin kaydettiği en büyük `maxFileSize` |
| `Settings.player_uploads` | true | oyuncular yükleyebilir |
| `Settings.max_file_size` | 10.000.000 | dosya başına sınır (planla da sınırlanır) |
| `Settings.default_access` | `private` | access verilmeyen dosyanın erişimi |
| `Settings.max_files_per_player` | 100 | oyuncu başına dosya sayısı |
| `Settings.file_road` | `auto` | `auto`, `http`, `websocket`, `webtransport` |
| trash gecikmesi (`begin_file` içinde) | 1 gün | terk edilmiş baytların ne zaman süpürüleceği |

Erişim seviyeleri: `private` (sahip ve panel), `players` (oyunun oturum açmış herhangi bir oyuncusu), `public` (herkes).

## Dikkat edilmesi gerekenler

- **Önce baytlar, sonra satır.** Bir dosyanın görünür olduğu tek yer `commit_file`'dır. Bayt yazan yeni bir yol eklerseniz, önce bir `storage_trash` satırı eklemeli ve commit'te kaldırmalısınız.
- **Başarısız commit'ler object'i bırakmalı.** `Upload`, dosyasız biten her yolda `refuse_file` ya da `refuse_later` çağırır. Bu olmazsa baytlar bir gün, sonra iki gün daha beklerdi.
- **Yeni bir object adı biçimi `kNamed`'e de eklenmeli.** Bilmediği bir ad adlandırılmış sayılır; süpürme trash satırını siler ve baytları sonsuza kadar tutardı.
- **`open`'dan önce asla `store()` çağırmayın.** Null işaretçiyi dereference eder. `store()` denetlemez.
- **Rezervasyon ömrü.** Alan, `Upload`'ın tuttuğu `Reservation`'ın destructor'ında geri verilir. Bayt sayısını başka bir yere kopyalarsanız çift serbest bırakmayın.
- **Kilitler.** `reserved_mutex`, `has_room` sırasında tutulur (bir dosya sistemi çağrısı); kısa tutun. `commit_file`, `delete_file` ve `delete_folder` önce sıraya girer (`data::line_up`: oyunun sayıları, sonra oyuncu satırı); kilitlenmeleri (deadlock) önlemek için bu sırayı koruyun, dosyalar en son. Transaction erken dönüşlerde commit edilmez, destructor'daki rollback'e güvenir.
- **Thread'ler.** `Upload::commit` ve tüm veritabanı işi `db::thread_connection()` ile thread pool üzerinde çalışır; Kura çağrıları loop üzerinde çalışır. `read_bytes`, `put_object`, `get_object` ve süpürme `thread_loop()` kullanır ve `wait_for` üzerinde bloke olur, bu yüzden ağ loop'unda çalışmamalıdır.
- **Bağlantılar etag'i ve access'i taşır.** Baytları değiştirmek ya da erişimi değiştirmek eski bağlantıları bilerek geçersiz kılar.
- **İmzalı bağlantı yine geçitten geçer.** Durdurulmuş oyunları, sınırları ya da adres kurallarını atlamaz.
- **Ölçümleme (metering).** Yalnızca oyun istemcileri ölçülür (`metered`); panel ücretsizdir. İndirme baytları parça başına, yükleme baytları commit'te eklenir.
- **SQL'den önce UUID denetimi.** Bir istemciden gelen her id `core::is_uuid`'den geçer; o, id'leri yalnız küçük harfle tanır. Atlanırsa kötü bir id `::uuid` dönüşümünde hata fırlatır.
- **Replace sahibi korur.** Bir istemci yalnızca kendi dosyasını değiştirebilir; panel oyunun herhangi bir dosyasını değiştirebilir.
- **Klasörler yalnızca metindir.** Bir dosyanın klasörü bir sütundur; `storage_folders` yalnızca boş klasörleri tutar. Bir klasörü taşımak önekleri `substr` ile yeniden yazar.
- **Inline türler bir güvenlik listesidir.** `shown_inline`'a HTML ya da SVG eklemek, yüklenen betiğin site origin'inde çalışmasına izin verirdi. `Content-Security-Policy: sandbox` ikinci bir korumadır.
- **Tünel satır sonu koruması.** `open_tunnel`, JSON'dan ham header metni kurar. `key`, `token`, `contentType` üzerindeki CR/LF denetimi header enjeksiyonunu engeller; diğer değerler `url_encode`'dan geçer.
- **Migration adları.** Tablolar `020_storage.sql` ve `021_storage_folders.sql` dosyalarından gelir; migration'lar yalnızca eklemelidir (append-only), asla düzenlemeyin.

## Nasıl değiştirilir

1. **Yeni bir JSON çağrısı ekleme (örn. `storage.copy`).** `routes.cpp` içinde metot adını `client_call` içindeki denetime ekleyin ve (sahiplik denetimlerinden sonra) işleyin, sonra `server_call`'a bir dal ekleyin; rotayı `add_routes` içinde `add("/api/storage/copy", "storage.copy")` ile kaydedin. Mantık SQL gerektiriyorsa `storage.hpp` ve `storage.cpp`'ye bir fonksiyon ekleyin. CHANGELOG satırını yazın.
2. **Yeni bir dosya alanı ekleme (örn. bir açıklama).** YENİ bir migration'a sütun ekleyin (`020`'yi asla düzenlemeyin), onu `File`'a, `ANSEKAI_FILE_COLUMNS`'a ve `file_from`'a (aynı sırada), `commit_file` ve `update_file` içindeki `INSERT` ve `UPDATE`'e, `file_json`'a ekleyin ve `open_upload` ile `update_json` içinde ayrıştırın.
3. **Yeni bir ayar ekleme.** Alanı `Settings`'e ekleyin, `parse_settings` içinde aralık denetimiyle okuyun, `change_settings` içinde denetleyip kaydedin ve gereken yerde kullanın. Panel arayüzü ve SDK'lar JSON anahtarını okur.
4. **Yeni bir erişim seviyesi ekleme.** `known_access`'i, `readable`'ı, `list_files` ve `list_folders` içindeki SQL'i (`access <> 'private'` filtreleri) değiştirin ve imzayı düşünün (access imzalanır).
5. **Yeni bir inline türe izin verme.** `shown_inline` içindeki `kShown` dizisine ekleyin (ve dizi boyutunu değiştirin). Yalnızca betik çalıştıramayan türler.
6. **Tünele yeni bir taşıma alanı ekleme.** Anahtarı, sorgu alanlarını kopyalayan `open_tunnel` döngüsüne ekleyin; `open_upload`'ın bunu `request.query_value` ile okuduğundan emin olun.
