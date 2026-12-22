# backend-data — bölüm 1: oyuncu veri deposu, kiralar (lease) ve HTTP rotaları

## Bu bölüm nedir

Ansekai bir oyun backend'idir. Her oyunun ihtiyaç duyduğu şeylerden biri, her oyuncu için küçük veriler tutacak bir yerdir: bir skor, bir envanter, ayarlar. Bu bölüm o yerdir. "Oyuncu verisi" (player data) veya "bulut kayıtları" (cloud saves) diye anılır. Her veri parçası bir **anahtar** (key; `coins` gibi kısa bir ad) ve bir **değerden** (value; herhangi bir JSON) oluşur ve bir oyunun tek bir oyuncusuna aittir. Her değerin, her yazımda artan bir **sürüm numarası** (version) vardır. Sürüm, istemcinin "bunu yalnızca ben okuduktan sonra kimse yazmadıysa yaz" demesini sağlar.

Bölümün üç katmanı vardır. `data.cpp` PostgreSQL ile konuşur (`player_data` tablosu) ve anahtarlar, değerler ve erişim için kuralları tutar. `routes.cpp` HTTP yüzüdür: oyun istemcileri için rotalar (`/api/data/...`) ve panel için rotalar (`/api/game/data...`; oyun sahibi verileri burada düzenler). `leases.cpp` özel bir durumu yönetir: bir oyuncu, oyunun **home**'undan (veritabanına sahip ana sunucu) farklı bir sunucuda (**node**) çalışan bir **room** içindeyse (canlı bir maç), o node oyuncunun verisini ödünç alabilir ("lease"), bellekte üzerinde çalışabilir ve değişiklikleri geri gönderebilir. Home, veriye kendisi dokunmadan önce veriyi geri almak zorundadır.

Burada kullanılan sözcükler: **home** = veritabanı veriyi tutan sunucu. **node / member** = filoda (fleet) room çalıştıran başka bir sunucu. **lease** = tek bir oyuncunun verisinin bir member'a süreli ödünç verilmesi. **room** = canlı bir maç. **module** = bir oyunun özellik anahtarı; "data" bir modüldür ve ayarları erişim kurallarını tutar. **panel** = oyun sahibinin oturum açtığı web yönetim arayüzü. **plan** = abonelik boyutu; bir kullanıcının ne kadar kaydedebileceğini sınırlar.

## Baştan sona nasıl çalışır

Normal istemci yazımı (lease yok):

```
game client --POST /api/data/set--> http_call (routes.cpp)
   -> request_access (API key) -> check_gate -> client_call
   -> session_player (player token) -> run_call
   -> rules (parse_rules) + key/value checks
   -> set_entry (data.cpp)
        -> leases::forward   (nobody holds it: nullopt)
        -> leases::before_access(write=true)
        -> Transaction: has_room, saved_size, INSERT/UPDATE
        -> usage::fits_plan  (else StorageFull, rollback)
        -> commit, rooms::watch::data_changed
   <- JSON {"entry": {...}}
```

Lease ile:

```
room on node B wants the data
  node B --> network.cpp --> leases::grant   (home lends: token + all entries)
  node B renews every few seconds --> leases::renew
  node B sends its changes in order --> leases::write_changes -> set_entry/delete_entry
home code wants to read/write that player:
  read alone      -> before_access does nothing (takes what the home has)
  write / in tx   -> before_access calls node B "/api/network/data/take",
                     node B sends its last changes, the lease is sealed
  single write    -> forward() sends the write to node B, which answers as the home would
```

Panel akışı: oturum açmış sahip `/api/game/data*` rotalarını çağırır; kod kullanıcının oyunun sahibi olduğunu ve oyuncunun o oyuna ait olduğunu denetler, sonra aynı `set_entry` / `delete_entry` / `list_entries` fonksiyonlarını çağırır; erişim kuralları yok sayılır (kurallar yalnızca istemciler içindir).

## Dosyalar

### `backend/include/ansekai/data/data.hpp` — veri deposunun herkese açık API'si

`data.cpp` için başlık dosyası (header). Her şey `ansekai::data` isim alanındadır (namespace). Yalnızca veritabanı başlığını ve `json_fwd`'yi içerir (politika: başlıklar yalnızca ihtiyaç duyduklarını include eder).

#### `kMaxValueSize`
`12 * 1024` bayt. Tek bir değerin en büyük JSON metni. Yorum satırı, bir isteğin 16 KB olduğunu ve bunun isteğin geri kalanı için yer bıraktığını söyler. Rotalar, pluginler (`plugins/vm.cpp`), room'lar (`rooms/rooms.cpp`, `rooms/routes.cpp`, `rooms/remote_data.cpp`) tarafından genel bir "küçük JSON" sınırı olarak kullanılır.

#### `kMaxKeysPerPlayer`
`100`. Bir oyuncunun bir oyunda en çok 100 anahtarı olabilir. `data.cpp` içindeki `has_room` içinde denetlenir.

#### `enum class Access`
Bir anahtara oyun istemcisinden kimin erişebileceği. `Private` = yalnızca kendi oyuncusu. `Public` = her oyuncu okuyabilir, yalnızca sahibi olan oyuncu yazar. `Server` = kendi oyuncusu okur, hiçbir istemci yazamaz (yalnızca panel ve plugin gibi sunucu tarafı kod yazar). Panel ve sunucu kodu bunu yok sayar.

#### `struct Rules`
Bir oyunun erişim kuralları. Alanlar: `default_access` (başlangıçta `Private`) ve `keys` (istisnalar için anahtar adından `Access`'e bir harita). `access_of(key)` metodu anahtarın özel kuralını ya da varsayılanı döndürür.

#### `Rules::access_of`
`data.cpp` içinde tanımlı. Anahtarı haritada arar; yoksa `default_access` döndürür. Saf (pure) fonksiyondur, yan etkisi yoktur. `routes.cpp` içinde `run_call`, `panel_list`, `panel_set` tarafından çağrılır.

#### `struct Entry`
Saklanan tek bir değer: `key`, `value` (metin olarak JSON), `version` (int64; struct içinde 0 ile başlar ama gerçek satırlar tablo varsayılanından dolayı 1 ile başlar), `updated_at` (`2026-12-21T10:00:00Z` gibi UTC metni).

#### `enum class Write`
Bir yazımın sonucu: `Done`, `VersionConflict` (istemci okuduktan sonra biri yazdı, ya da sürüm 0 istendi ama anahtar var), `TooManyKeys`, `NotANumber` (sayı olmayan değere increment), `StorageFull` (planın bulut kayıtları dolu).

#### Fonksiyon bildirimleri
`valid_key`, `storable`, `known_access`, `parse_rules`, `get_entry`, `list_entries`, `set_entry`, `delete_entry`, `increment_entry`. `data.cpp` başlığı altında tek tek açıklanır.

### `backend/include/ansekai/data/leases.hpp` — lease'lerin herkese açık API'si

İsim alanı `ansekai::data::leases`. Üstteki yorum fikri açıklar: bir oyuncu, oyununun home'undan başka bir sunucudaki room'da oynarken o sunucu oyuncunun verisini tutar, increment'ler ve sürümlerle bellekte okur ve yazar, değişiklikleri sırayla home'a gönderir. Home, veriye kendisi dokunmadan önce onu geri ister. Fonksiyonlar: `before_access`, `forward`, `grant`, `renew`, `write_changes`, `set_caller`, `load`, `report`. Ayrıntılar `leases.cpp` altında.

### `backend/include/ansekai/data/routes.hpp` — HTTP rotalarının herkese açık API'si

İsim alanı `ansekai::data`. `add_routes(http::Router &)` ve `client_call(...)` bildirir. İmza `http::Response` ve `players::GameAccess` kullandığı için router ve players başlıklarını include eder.

### `backend/src/data/data.cpp` — oyuncu verisi için veritabanı işlemleri

SQL burada. Yerel sabitler `kMaxKeySize` (128) ve `kMaxValueDepth` (32), ayrıca `ANSEKAI_ENTRY_COLUMNS` makrosu. Yardımcılar isimsiz bir isim alanında (anonymous namespace) durur.

#### `ANSEKAI_ENTRY_COLUMNS` (makro)
Her sorgunun sabit sırayla döndürdüğü sütunların metni: `key`, `value::text`, `version` ve UTC ISO metni olarak biçimlenmiş `updated_at` (`YYYY-MM-DDTHH24:MI:SSZ`). Sorgulara metin birleştirmesiyle yapıştırılır (`"SELECT " ANSEKAI_ENTRY_COLUMNS " FROM ..."`). `entry_from` bu sıraya bağlıdır.

#### `entry_from(row)` (özel)
Bir veritabanı satırını `Entry`'ye çevirir. Dört sütunu indekse göre alır ve sürümü `std::stoll` ile dönüştürür. İsteğe bağlı (optional) değerleri denetlemeden açar, yani NULL gelirse çöker; sütunlar tasarım gereği NOT NULL'dır (belirsiz: tablo tanımı, `012_player_data.sql` migration adı dışında burada okunmadı).

#### `access_from(name)` (özel)
Metinden `Access`'e: `"public"` Public, `"server"` Server verir, geri kalan her şey Private verir. Yani bilinmeyen bir sözcük güvenlidir: özel (private) kabul edilir.

#### `has_room(database, game, player, key)` (özel)
"Bu anahtar 100 anahtarı aşmadan yazılabilir mi?" sorusunu yanıtlar. Önce `SELECT 1 FROM players WHERE id = $1 FOR UPDATE` çalıştırır; bu oyuncunun satırını kilitler. Böylece aynı oyuncu için iki istek art arda çalışır ve ikisi de son boş yeri alamaz. Sonra tüm anahtarları ve bu anahtara eşit olanları sayar. Anahtar zaten varsa (üzerine yazma yeni yer almaz) ya da sayı `kMaxKeysPerPlayer` altındaysa true döner. Bir transaction içinde çalışmalıdır (yoksa kilit hemen biter). `set_entry` ve `increment_entry` çağırır.

#### `saved_size(...)` (özel)
Bir anahtarın saklanan boyutunu verir: `octet_length(key) + octet_length(value::text)`, anahtar yoksa 0. Yorum, bunun "tetikleyici (trigger) ile aynı şekilde" saydığını söyler (depolama kullanımını tutan veritabanı trigger'ı `count_player_data`, migration 014). Plan denetimi için "eski boyut" olarak kullanılır.

#### `size_of(entry)` (özel)
Bir `Entry`'nin boyutu: anahtar uzunluğu artı değer metni uzunluğu. Plan denetimi için "yeni boyut".

#### `forwarded_write(forwarded, key, entry)` (özel)
Bir member'ın (veriyi tutan) cevabını `Write`'a çevirir. `answer.error` doluysa: `"version_conflict"` VersionConflict, `"not_a_number"` NotANumber, diğer her hata TooManyKeys verir (hepsini toplayan bir durum; member'dan gelen bir depolama-dolu hatası da TooManyKeys olarak görünür, member'ların bunu gönderip gönderemediği belirsiz). Başarıda `entry`'yi doldurur: anahtar, member cevabının üst düzeyinden okunan `value` ve `version` (`answer` alanından değil; sürüm yoksa varsayılan 1) ve şimdiki zaman (saniyeye yuvarlanmış, `%FT%TZ` biçiminde). Buradaki `updated_at` veritabanının değil home'un saatiyle üretilir. `set_entry` ve `increment_entry` çağırır.

#### `Rules::access_of`
Başlığa bakın. Gerçekleme bir harita aramasıdır.

#### `valid_key(key)`
Bu iyi bir anahtar adı mı? Boş değil, en çok 128 bayt ve her karakter harf, rakam, `_`, `-`, `.` veya `:` olmalı. Rotalar, pluginler, loop'lar, cache, room'lar tarafından kullanılır (kendi adları için de yeniden kullanırlar). Örnek: `coins` iyi, `my key` kötü, `a/b` kötü.

#### `storable(value, depth)`
PostgreSQL bu JSON'u saklayabilir mi? Saklayamamasının iki nedeni olabilir: PostgreSQL `jsonb` metinlerde ve anahtarlarda sıfır karakterini `\0` reddeder ve çok derin bir değer işlenirken yığın (stack) harcar. Bu yüzden derinlik 32'yi aşarsa, ya da herhangi bir metin veya nesne anahtarı `\0` içeriyorsa özyinelemeli olarak false döner. Her yazma yolundan önce çağrılır (rotalar, pluginler, room'lar, cache, realtime). Örnek: 40 derin iç içe `{"a":[[[...]]]}` false verir.

#### `known_access(name)`
Yalnızca `"private"`, `"public"`, `"server"` için true. `change_rules` (routes.cpp) tarafından hatalı kural adlarını reddetmek için kullanılır.

#### `parse_rules(settings)`
Modül ayarları metnini (JSON) `Rules`'a okur. Ayrıştırılamazsa ya da nesne değilse varsayılan kuralları döndürür (her şey private). `defaultAccess` (bir metin; not: `value.value("defaultAccess","private")` metin değilse hata fırlatır; bunun olup olamayacağı belirsiz, çünkü `change_rules` her zaman metin yazar, ama elle düzenlenmiş bir ayar bunu bozabilir) ve `keys` (ad'dan erişim metnine nesne; metin olmayan girdiler atlanır) okunur. `run_call` ve panel fonksiyonları tarafından her istekte çağrılır.

#### `get_entry(...)`
Tek bir anahtarı okur. Önce `leases::before_access(..., false)` (tek başına bir okuma, transaction içinde değilse özel bir şey yapmaz). Sonra SELECT. Yoksa `nullopt` döner. `run_call` (data.get) ve Luau plugin VM'i tarafından çağrılır.

#### `list_entries(...)`
Bir oyuncunun tüm anahtarlarını anahtara göre sıralı okur. Aynı `before_access(false)`. Rotalar, plugin VM'i ve `leases::grant` (tüm veriyi bir member'a göndermek için) tarafından kullanılır.

#### `set_entry(...)`
Bir değer yazar. Parametreler: game, player, key, value (JSON metni), isteğe bağlı sürüm ve bir çıkış parametresi `entry`. Adımlar:
1. `[player, key, value, (version)]` argüman listesini kur ve `leases::forward`'a `"set"` adıyla sor. Bir member veriyi tutuyorsa o cevap verir ve `forwarded_write` çevirir. Not: burada `json::parse(value)` çağrılır, yani `value` geçerli JSON metni olmalıdır.
2. Aksi halde `before_access(true)`, bir lease varsa veriyi member'dan geri alır.
3. Bir `Transaction` aç; `has_room` değilse `TooManyKeys`.
4. Eski boyutu oku, sonra üç SQL biçiminden biri: sürüm yok = upsert (ekle ya da güncelle, version + 1); sürüm 0 = yalnızca ekle, çakışmada hiçbir şey yapma ("anahtar var olmamalı"); sürüm N = yalnızca `version = N` olan yerde güncelle.
5. Satır dönmezse `VersionConflict`.
6. `usage::fits_plan(database, game, old_size, new_size)`; false = `StorageFull`. Transaction commit edilmez, geri alınır (`db/database.cpp` içindeki `Transaction` yıkıcısı (destructor), `commit` çağrılmadıysa ROLLBACK verir).
7. Commit, sonra `rooms::watch::data_changed(...)` ile izleyiciler (abone olan room'lar/istemciler) haberdar olur.
`Write` sonucunu döndürür. Yan etkiler: veritabanı yazımı, bir bildirim. Çağıranlar: rotalar, plugin VM'i, `leases::write_changes`.

#### `delete_entry(...)`
Bir anahtarı siler, isteğe bağlı sürüm denetimiyle. Bir satır silindiyse true döner. İletme (forwarding): `[player, key, version-or-null]` ile `"delete"` gönderir; cevap, `answer.values["1"]` değerinin true olması olarak okunur (member cevabının biçimi; `values`'u neyin ürettiği belirsiz). Aksi halde `before_access(true)`, sonra `($4::bigint IS NULL OR version = $4::bigint)` ile tek bir `DELETE ... RETURNING key`. Başarıda `data_changed(..., nullopt)` çağırır. False "yok ya da sürüm eski" demektir, çağıran hangisi olduğunu ayırt edemez. Plan boyutu denetimi yok (silmek yalnızca yer açar) ve açık bir transaction yok (tek bir ifade).

#### `increment_entry(...)`
Saklanan bir sayıya tek bir SQL ifadesiyle bir sayı ekler; böylece iki istemci birbirinin değişikliğini kaybetmez. `amount` bir sayının JSON metnidir. İletme adı `"increment"`. `set_entry` ile aynı akış: `before_access(true)`, Transaction, `has_room`, eski boyut. SQL, yeni bir anahtar için `to_jsonb(amount)` ekler; çakışmada değeri eski sayı + amount yapar, ama yalnızca `WHERE jsonb_typeof(value) = 'number'` ise. Mevcut değer sayı değilse satır dönmez ve sonuç `NotANumber` olur. Sonra plan denetimi, commit, bildirim. Uç durum: eksik bir anahtar, değeri amount olarak oluşturulur.

### `backend/src/data/leases.cpp` — bir oyuncunun verisini başka bir sunucuya ödünç verme

Tek bir `std::mutex` ile korunan bellek içi tabloları tutar; bunlar `data_leases` tablosunda (migration `084_data_leases.sql`) yansıtılır, böylece lease'ler yeniden başlatmadan sonra da yaşar (`load`).

Dosyadaki sabitler: `kLeaseLife` 30 s, `kSealedFor` 120 s, `kHomeKeeps` 1 s, `kMemberWait` 2 s.

#### `struct Lease` (özel)
Tek bir ödünç: `game`, `player`, `node` (member), `token` (ödüncü tanıtan rastgele bir sır), `expires` (steady clock zamanı) ve `written` (anahtardan yazılan son değişiklik numarasına bir harita; böylece geç gelen eski bir değişiklik atılır).

#### Global'ler (özel)
`mutex`; `active` ("game|player"dan Lease'e harita); `by_token` (token'dan o anahtara); `sealed` (geri alınmış token'lar, bir son kullanma süresiyle; geri alınmış bir lease'in geç değişiklikleri hata olarak bildirilmek yerine sessizce atılır); `kept` (home'un yakın zamanda geri aldığı oyuncular: `kHomeKeeps` süresince tekrar ödünç verilmezler). Rapor için atomik sayaçlar `granted`, `taken_back`, `taken_without_answer`, `forwarded`, `changes_written`. Thread-local'lar `writing_changes` ve `caller`.

#### `key_of(game, player)` (özel)
`game + "|" + player` oluşturur, haritaların anahtarı.

#### `seal(database, lease)` (özel)
Bir lease'i bitirir. Çağıran mutex'i tutmalıdır. Oyuncuyu 1 s için `kept` olarak işaretler (ve eski `kept` girdilerini düşürür), token'ı 120 s için `sealed` içine yazar, `by_token`'dan çıkarır, `data_leases` satırını siler (mutex tutulurken bir veritabanı sorgusu) ve `active`'den siler. Son olarak süresi dolmuş `sealed` girdilerini temizler.

#### `hold_player(database, player)` (özel)
Bir transaction içindeysek (`database.transaction_depth > 0`) oyuncunun satırını kilitler (`FOR UPDATE`). `grant` da o satırı beklediği için, home kodunda bir okuma ile ardından gelen yazma arasında hiçbir member veriyi alamaz. Transaction dışında hiçbir şey yapmaz.

#### `class WritingChanges` (özel)
Thread-local `writing_changes` değerini true yapan ve yıkıcıda eski değeri geri koyan küçük bir RAII koruyucusu. True iken `before_access` ve `forward` hiçbir şey yapmaz. Lease kodunun kendisi satır yazdığında ya da okuduğunda kullanılır (böylece kendi lease'ini geri almaya çalışmaz). Kopyalama silinmiştir.

#### `before_access(database, game, player, write)`
Home, bir oyuncunun verisini okumadan ya da yazmadan önce çağırır. `writing_changes` ise atlar. Yalnızca `write` true ise ya da bir transaction içindeysek çalışır (düz bir okuma home'da olanı alır, çünkü member değişiklikleri her birkaç milisaniyede bir gönderir ve bir çağrı bir thread'i tam bir gidiş-dönüş boyunca bloklardı). Kilit altında lease'i bulur: yoksa return; süresi dolmuşsa `seal` ve return; lease'in node'u thread'in `caller`'ına eşitse (istek tam o member'dan geldiyse) return ve lease korunur. Aksi halde, hiçbir kilit tutmadan, member'ı `/api/network/data/take` adresinde `release: true` ile çağırır ve en çok `kMemberWait` (2 s) bekler. Member, bekleyen değişikliklerini başka bir thread'de home'a gönderir ve home onları yazdıktan sonra cevap verir. Cevap yoksa: `std::cerr`'e bir uyarı yazdırır ve `taken_without_answer` sayar (son değişiklikler kaybolabilir); cevap varsa `taken_back` sayar. Sonra lease'i seal eder (yalnızca token hâlâ eşleşiyorsa) ve `hold_player` çağırır. Çağıranlar: `get_entry`, `list_entries`, `set_entry`, `delete_entry`, `increment_entry` ve `grant`.

#### `forward(database, game, player, name, arguments)`
Home'un tek bir yazımını, veriyi tutan member'a gönderir. `writing_changes` iken, transaction içindeyken (daha çok okuyup yazabilir, bu yüzden veri bunun yerine geri alınır), lease yokken, lease süresi dolmuşken ya da tutan kişi caller ise nullopt döner (home bunu kendisi yapmalı). Aksi halde ad (`set`, `delete`, `increment`) ve argümanlarla `/api/network/data/apply` çağırır, 2 s bekler. Member hiç cevap vermediyse (`error().status == 0`) loglar, sayar, lease'i seal eder ve nullopt döner; böylece home yazar (member'ın gönderilmemiş değişiklikleri kaybolur). Başka bir hata varsa ya da cevapta `"answer"` yoksa nullopt döner ve lease kalır. Başarıda `forwarded` sayar ve tüm cevabı döndürür. Uç durum: ağ dışı bir hata olduğunda home `before_access` ile yazar, o da lease'i geri alır.

#### `grant(database, game, player, member)`
Oyuncunun verisini bir member'a ödünç verir (member ağ katmanı üzerinden ister). JSON `{token, entries, space}` ya da nullopt döndürür. Adımlar:
1. Oyuncu id'si 36 karakter değilse ya da oyuncu o oyunda değilse reddet.
2. Kilit altında: home onu 1 s'den kısa süre önce geri aldıysa (`kept`) nullopt döndür (member şimdilik ağı kullanmalı). Başka bir member'ın canlı bir lease tutup tutmadığını öğren.
3. Başka bir member tutuyorsa, önce hiçbir transaction dışında `before_access(..., true)` çağır (diğer member başka bir thread'de yazar).
4. Bir `Transaction` aç ve oyuncu satırını kilitle (`FOR UPDATE`): bu, transaction ortasındaki home kodunu bekler.
5. Aynı member'ın zaten canlı bir lease'i varsa: uzat (bellek + `UPDATE data_leases`), token'ı ve tüm girdileri döndür (bir `WritingChanges` koruyucusu altında okunur). Bu durumda `space` alanı yoktur.
6. Biz beklerken başka bir member aldıysa nullopt döndür.
7. `auth::random_token(16)` ile yeni bir token yap. `space` hesapla: sahibin hesap sınırı eksi toplam kullanılan (`usage::account_limit`, `account_totals(...).total()`), en az 0; bu bir tahmindir, çünkü diğer sunucular aynı anda yazar. Tüm girdileri oku.
8. Kilit altında: `data_leases` içine `INSERT ... ON CONFLICT (game_id, player_id) DO UPDATE`, eski bellek içi lease varsa değiştir, yenisini sakla, commit, `granted` say.
`rooms/network.cpp` tarafından çağrılır. Not: yeni lease'in `written` haritası boştur.

#### `renew(database, member, keep, release)`
Member bunu düzenli olarak çağırır. `release`, vazgeçtiği token'ların bir listesidir: o member'ın lease'iyse `seal` edilir. `keep`, hâlâ kullandığı token'ların bir listesidir: hâlâ o member'ınsa ve süresi dolmadıysa 30 s uzatılır (bellek ve veritabanı) ve döndürülen diziye eklenir. Hâlâ geçerli olan token'ları döndürür; member diğerlerini yok olmuş sayar. Diziler dışındaki girdiler boş sayılır; metin olmayan token'lar atlanır. Tüm çağrı mutex'i tutar. `rooms/network.cpp` tarafından çağrılır.

#### `write_changes(database, member, game, changes)`
Bir member'ın lease'leri altında yaptığı değişiklikleri uygular. Her değişiklik `{token, key, seq, op, value}` biçiminde bir nesnedir. Her biri için: mutex altında lease token'a göre bulunur. Bulunmazsa: token yakın zamanda seal edilmediyse `failed` listesine `{"key", "error": "the lease is gone"}` eklenir; seal edildiyse sessizce atlanır (home zaten daha yeni bir şey yazdı). Bulunursa, bu member'a ve bu gidişin oyununa ait olmalı (`game_id`; böylece başka bir oyunun eski bir lease'i hiçbir şey açmaz), süresi dolmamış olmalı ve `seq`, o anahtar için yazılan sonuncudan büyük olmalıdır; aksi halde atlanır. Sonra `seq` saklanır ve bir `WritingChanges` koruyucusu altında yazılır: `op == "delete"` `delete_entry` çağırır; aksi halde değer metniyle (yoksa `"null"`) `set_entry`, sürümsüz. Başarısız bir yazım (depolama dolu, çok fazla anahtar) `failed`'e bir öğe ekler; istisnalar `what()` değerlerini ekler. Loglar için `failed` dizisini döndürür. Değişiklik numarası yazımdan önce saklanır, yani başarısız bir yazım tekrar denenmez. `rooms/network.cpp` tarafından çağrılır.

#### `set_caller(member)`
Bu thread için, işlenmekte olan isteği hangi member'ın gönderdiğini saklar (hiçbiri için boş metin). `network.cpp` işlemeden önce ayarlar ve sonra temizler. `before_access`/`forward`, lease tutanın kendisinden gelen bir çağrının o member'ı geri çağırmaması gerektiğini böyle bilir.

#### `load(database)`
Başlangıçta: `data_leases` içindeki süresi dolmamış her satırı okur ve kalan saniyelerle `active` ve `by_token`'ı yeniden kurar. `main.cpp` içinden çağrılır. `written` boş başlar, yani değişiklik numaraları yeniden başlar (bir member'ın eski `seq` numaraları atılabilir ya da yeniden kabul edilebilir; home yeniden başlatmasından sonra member'ın nasıl davrandığı belirsiz).

#### `report()`
Son rapordan beri lease'ler hakkında tek bir log satırı döndürür ve sayaçları sıfırlar (`exchange(0)`). Herhangi bir lease cevapsız geri alındıysa ayrıca `site::alerts::tell` ile bir uyarı (alert) gönderir. Hiçbir şey olmadıysa ve hiçbir lease aktif değilse boş metin döndürür. `rooms/remote_data.cpp` içinden periyodik bir döngüde çağrılır.

### `backend/src/data/routes.cpp` — oyuncu verisinin HTTP rotaları

Sabit `kMaxRules = 200`.

#### `access_name(access)` (özel)
`Access`'ten `"public"`, `"server"` ya da `"private"` metnine.

#### `is_uuid(text)` (özel)
Metin 36 karakterse, 8, 13, 18, 23. konumlarda tire ve diğer yerlerde onaltılık rakamlar varsa true. Yalnızca biçime bakar.

#### `text_field(body, name)` (özel)
Bir JSON nesnesinin metin alanını alır; yoksa ya da metin değilse `""`.

#### `entry_json(entry, access)` (özel)
Entry'den JSON'a: `key`, `value` (ayrıştırılmış), `version`, `updatedAt`, `access` (metin).

#### `read_version(params, version)` (özel)
İsteğe bağlı `version` alanını okur. Yok ya da null: sorun yok, sürüm boş kalır (denetim yok). Negatif olmayan bir tam sayı olmalı, aksi halde false döner. Not: sürüm 0 geçerlidir ve "anahtar var olmamalı" demektir.

#### `write_answer(result, entry, access)` (özel)
Bir `Write` için HTTP cevabını yapar: VersionConflict 409 `version_conflict`, TooManyKeys 403 `too_many_keys`, NotANumber 409 `not_a_number`, StorageFull 403 `storage_full`, Done ise `{"entry": {...}}` gövdesini verir.

#### `run_call(access, player, method, params)` (özel)
Oyuncu oturum açtıktan sonra bir istemci çağrısının çekirdeği. Kuralları `access.settings` içinden yükler. Bir `playerId` parametresi başka bir oyuncuyu adlandırabilir (UUID olmalı, aksi halde 400 `invalid_player`); caller ise `own` true olur.
- `data.list`: sahibin girdilerini listeler; diğerleri yalnızca Public anahtarları görür, oyuncu kendisininkilerin hepsini görür. `{"entries": [...]}` döndürür.
- Sonra anahtar `valid_key`'i geçmeli (aksi halde 400 `invalid_key_name`).
- `data.get`: own ya da Public ise girdiyi döndürür; başkasının private anahtarı, eksik bir anahtarla aynı 404 `key_not_found` cevabını verir (varlığı gizler).
- Geri kalan her şey `own` ister (aksi halde 403 `not_your_data`), Server olmayan bir anahtar ister (aksi halde 403 `read_only_key`) ve geçerli bir sürüm ister (400 `invalid_version`).
- `data.set`: `storable` olan bir `value` ister (400 `invalid_value`), dump boyutu en çok `kMaxValueSize` (413 `value_too_large`), sonra `set_entry`.
- `data.delete`: `delete_entry`; başarısızlık, sürüm gönderildiyse 409 `version_conflict`, aksi halde 404 `key_not_found` verir. Başarı gövdesi `{}`.
- `data.increment`: `by` parametresi bir sayı olmalı (400 `invalid_amount`), sonra `increment_entry`.
- Başka her şey: 404 `unknown_method`.
Not: değer burada 100 anahtar sayısına karşı denetlenmez; o `set_entry` içindedir.

#### `http_call(request, method)` (özel)
Bir istemci HTTP rotasının girişi. JSON gövdeyi ayrıştırır, JSON içerik türü (`auth::is_json`) ve bir nesne ister (aksi halde 400 `invalid_request`). `players::request_access(request, "data")` oyun API anahtarını ve `data` modülünün açık olduğunu denetler (aksi halde 401 `invalid_key`). `check_gate` isteği durdurabilir (örneğin bir gate/limit; tam olarak ne olduğu belirsiz). Sonra `client_call`. Cevaplar cevabı etiketleyen `players::name_protocol` üzerinden geçer (ne eklediği belirsiz).

#### `panel_call(request, run)` (özel)
Panel yazımları için ortak kod. JSON nesne gövdesi, oturum açmış bir kullanıcı (401 `not_signed_in`), kullanıcının sahip olduğu bir `gameId` (`games::find_game`, aksi halde 404 `game_not_found`) ve o oyunda var olan bir `playerId` (404 `player_not_found`) ister. Sonra oyunun data ayarlarından ayrıştırılan kurallarla `run(game, player, rules, body)` çağırır.

#### `panel_list(request)` (özel)
GET `/api/game/data?id=<game>&playerId=<player>`. `panel_call` ile aynı denetimler, ama sorgu değerlerinden. Her girdiyi erişimiyle döndürür (süzme yok).

#### `panel_set(request)` (özel)
Panel yazımı. Anahtarı (400 `invalid_key_name`), değeri ve sürümü birlikte (`storable`, `read_version`; herhangi bir hata 400 `invalid_value` verir, burada `invalid_version` yoktur) ve boyutu (413 `value_too_large`) doğrular, sonra isteğe bağlı sürümle `set_entry`. Erişim kurallarını yok sayar (bir Server anahtarı yazılabilir).

#### `panel_delete(request)` (özel)
Panel silmesi: sürümsüz `delete_entry`; false 404 `key_not_found` verir. Anahtar adı burada `valid_key` ile denetlenmez (garip bir ad hiçbir şey bulmaz).

#### `change_rules(request)` (özel)
POST `/api/game/data/rules`. Oturum açmış bir kullanıcı, bilinen bir erişim olan `defaultAccess`, en çok 200 girdili bir nesne olan `keys` ister; her anahtar adı geçerli, her erişim bilinen olmalı (aksi halde 400 `invalid_rules`). `{defaultAccess, keys}` değerini `games::set_module_settings` ile `"data"` modülünün ayarları olarak saklar; oyun id'si UUID değilse ya da çağrı başarısız olursa 404 `game_not_found`. Tüm kural kümesini değiştirir.

#### `ansekai::data::client_call(access, method, params, token)`
Herkese açık. Oyuncuyu token'dan `players::session_player` ile bulur: Missing 401 `not_signed_in`, Expired 401 `token_expired`, Active `run_call`'a devam eder. Ayrıca `players/routes.cpp` içinden de çağrılır (`reply(client_call(...))` satırı); yani aynı çağrılar yalnızca HTTP üzerinden değil, diğer bağlantı türleri üzerinden de çalışır ("her bağlantı burada biter").

#### `ansekai::data::add_routes(router)`
Rotaları kaydeder, `main.cpp` içinden çağrılır. İstemci rotaları (POST, `players::add_client_route` ile): `/api/data/get`, `/api/data/list`, `/api/data/set`, `/api/data/delete`, `/api/data/increment`; her biri kendi metod adına bağlıdır. Panel rotaları (`RouteMode::Blocking`, yani veritabanında bir thread'i bloklayabilirler): GET `/api/game/data`, POST `/api/game/data/set`, `/api/game/data/delete`, `/api/game/data/rules`.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kMaxValueSize` | 12 KB | bir anahtarın en büyük JSON değer metni (diğer modüller de küçük-JSON sınırı olarak yeniden kullanır) |
| `kMaxKeysPerPlayer` | 100 | bir oyunda oyuncu başına anahtar |
| `kMaxKeySize` (data.cpp) | 128 | en uzun anahtar adı |
| `kMaxValueDepth` (data.cpp) | 32 | saklanan bir değerin en derin iç içe geçmesi |
| `kMaxRules` (routes.cpp) | 200 | tek bir kural güncellemesindeki en çok anahtar başı kural |
| `kLeaseLife` | 30 s | bir lease son yenilemeden sonra bu kadar yaşar |
| `kSealedFor` | 120 s | geri alınmış bir lease'in geç değişiklikleri bu süre boyunca sessizce atılır |
| `kHomeKeeps` | 1 s | home veriyi geri aldıktan sonra bu kadar çabuk tekrar ödünç verilmez |
| `kMemberWait` | 2 s | bir home isteğinin bir member'ı bekleyeceği en uzun süre |
| modül ayarları JSON'u | `{"defaultAccess": ..., "keys": {...}}` | oyunun `data` modülünde saklanan erişim kuralları |
| hata kodları | `write_answer` ve `run_call`'a bakın | 400/401/403/404/409/413 adları |

## Dikkat edilecek tuzaklar

- `has_room` oyuncu satırını `FOR UPDATE` ile kilitler; `Transaction` içinde çağrılmalıdır. `hold_player` ve `grant` aynı satırı bilerek kilitler. Bu kilitleri başka bir sırayla almayın.
- `before_access` asla lease mutex'i tutulurken çağrılmamalıdır: bir ağ çağrısı yapar ve member başka bir thread'de yazar. Kod önce kilidi açar. `seal` bunun tersidir: mutex tutulurken çağrılmalıdır (ve altında bir veritabanı sorgusu çalıştırır).
- `WritingChanges`, bir lease için yapılan her yazımı sarmalıdır; yoksa kod, member'ın değişikliklerini yazarken ortasında member'dan veriyi geri vermesini ister.
- `set_entry`/`increment_entry`, iletme argümanları için `json::parse(value)`/`json::parse(amount)` yapar; hatalı JSON metni istisna fırlatır. Rota kodu her zaman dump edilmiş JSON geçirir.
- Bir `StorageFull` ya da başka bir hata `commit` olmadan döner, yani yazım geri alınır. Böyle kalmalı.
- `delete_entry`'nin false dönmesi, anahtarın eksik mi yoksa sürümün eski mi olduğunu söylemez.
- Başka bir oyuncunun private anahtarları bilerek 403 değil 404 cevaplar; `data.get` için böyle bırakın.
- Server erişimi istemcilerin yazmasını engeller, ama sunucu tarafı kod (pluginler, panel) yine yazar.
- Kaybolan değişiklikler: bir member cevap vermezse home veriyi son değişiklikleri olmadan geri alır. `report()` içinde bir uyarı vardır.
- `parse_rules` ayarları her çağrıda okur (cache yok), yani bir kural değişikliği bir sonraki istekte uygulanır.
- `forwarded_write` bilinmeyen her member hatasını `TooManyKeys`'e eşler.
- Eski bir migration'ı (`012_player_data.sql`, `014_storage_usage.sql`, `084_data_leases.sql`) asla düzenlemeyin; numaralı yeni bir tane ekleyin.

## Nasıl değiştirilir

1. **Yeni bir istemci işlemi ekleme (örneğin `data.append`)**: SQL fonksiyonunu `data.cpp` içine ekleyin ve `data.hpp` içinde bildirin (`increment_entry`'yi kopyalayın: forward, `before_access(true)`, Transaction, `has_room`, `fits_plan`, commit, `watch::data_changed`). `routes.cpp` içindeki `run_call`'a metod dalını ve `add_routes`'a bir satır ekleyin. Bir member veriyi tutabiliyorsa, aynı adı `/api/network/data/apply` rotasının member tarafına ekleyin (rota `rooms/network.cpp` içindedir ve `rooms::remote_data::apply` çağırır) ve `forwarded_write` / dönüşte ele alın.
2. **Yeni bir erişim düzeyi ekleme**: `data.hpp` içindeki `Access`'e bir değer ekleyin, `access_from`, `known_access`, `access_name` içinde ele alın, sonra `run_call` içinde okuma/yazma davranışına karar verin. Panel ve site arayüzü (Data rules) yeni sözcüğü öğrenmelidir.
3. **Bir sınırı değiştirme**: `data.hpp` içinde `kMaxValueSize` veya `kMaxKeysPerPlayer`'ı, `data.cpp` içinde `kMaxKeySize`/`kMaxValueDepth`'i ya da `routes.cpp` içinde `kMaxRules`'u düzenleyin. `kMaxValueSize` istek boyutunun (16 KB) altında kalmalıdır ve diğer modüller de onu kullanır.
4. **Lease sürelerini değiştirme**: `leases.cpp` başındaki sabitleri düzenleyin. Member'ın `kLeaseLife`'tan daha sık yenilediğinden emin olun (member tarafı `rooms/remote_data.cpp` içindedir).
5. **Yeni bir panel rotası ekleme**: `routes.cpp` içindeki isimsiz isim alanında bir fonksiyon yazın (gövde tabanlı çağrılar için `panel_call` kullanın) ve `add_routes` içinde `router.add(..., RouteMode::Blocking)` ile kaydedin. `CHANGELOG.md` içinde Unreleased altına bir satır ekleyin.
