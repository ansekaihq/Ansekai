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
        -> Transaction: take_place, saved_size, INSERT/UPDATE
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
`100`. Bir oyuncunun bir oyunda en çok 100 anahtarı olabilir. `data.cpp` içindeki `take_place` içinde denetlenir.

#### `enum class Access`
Bir anahtara oyun istemcisinden kimin erişebileceği. `Private` = yalnızca kendi oyuncusu. `Public` = her oyuncu okuyabilir, yalnızca sahibi olan oyuncu yazar. `Server` = kendi oyuncusu okur, hiçbir istemci yazamaz (yalnızca panel ve plugin gibi sunucu tarafı kod yazar). Panel ve sunucu kodu bunu yok sayar.

#### `struct Rules`
Bir oyunun erişim kuralları. Alanlar: `default_access` (başlangıçta `Private`) ve `keys` (istisnalar için anahtar adından `Access`'e bir harita). `access_of(key)` metodu anahtarın özel kuralını ya da varsayılanı döndürür.

#### `Rules::access_of`
`data.cpp` içinde tanımlı. Anahtarı haritada arar; yoksa `default_access` döndürür. Saf (pure) fonksiyondur, yan etkisi yoktur. `routes.cpp` içinde `run_call`, `panel_list`, `panel_set` tarafından çağrılır.

#### `struct Entry`
Saklanan tek bir değer: `key`, `value` (metin olarak JSON), `version` (int64; struct içinde 0 ile başlar ama gerçek satırlar tablo varsayılanından dolayı 1 ile başlar), `updated_at` (`2026-12-21T10:00:00Z` gibi UTC metni).

#### `enum class Write`
Bir yazımın sonucu: `Done`, `VersionConflict` (istemci okuduktan sonra biri yazdı, ya da sürüm 0 istendi ama anahtar var), `TooManyKeys`, `NotANumber` (sayı olmayan değere increment), `StorageFull` (planın bulut kayıtları dolu), `NoPlayer` (oyunun böyle bir oyuncusu yok ya da az önce silindi).

#### Fonksiyon bildirimleri
`valid_key`, `storable`, `known_access`, `parse_rules`, `get_entry`, `list_entries`, `set_entry`, `delete_entry`, `increment_entry`. `data.cpp` başlığı altında tek tek açıklanır.

### `backend/include/ansekai/data/leases.hpp` — lease'lerin herkese açık API'si

İsim alanı `ansekai::data::leases`. Üstteki yorum fikri açıklar: bir oyuncu, oyununun home'undan başka bir sunucudaki room'da oynarken o sunucu oyuncunun verisini tutar, increment'ler ve sürümlerle bellekte okur ve yazar, değişiklikleri sırayla home'a gönderir. Home, veriye kendisi dokunmadan önce onu geri ister. Fonksiyonlar: `before_access`, `forward`, `grant`, `renew`, `write_changes`, `set_caller`, `load`, `forget_stale`, `report`. Ayrıntılar `leases.cpp` altında.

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

#### `line_up(database, game, player)`
Bir transaction içinde bir oyuncunun verisi için sıraya girer: önce oyunun `game_storage` satırını, sonra oyuncunun satırını kilitler, ikisi veritabanına tek bir gidişte. Oyunun böyle bir oyuncusu yoksa false; boş bir id yalnızca oyunun sayıları için sıraya girer, bir dosyanın silinmesi gibi. Oyunun sayıları önce gelir, çünkü `player_data` trigger'ı onları her yazımda değiştirir. Yazan herkes bu sırayı korur (yazımlar, `before_access`, `write_change`, yüklemeler, dosya ve oyuncu silmeleri); böylece bir oyunun iki transaction'ı asla birbirini beklemez: bir oyuncuya, o oyuncu tam kaydederken jeton veren kod sırasını ondan önce ya da sonra alır.

#### `take_place(database, game, player, key)` (özel)
"Bu anahtar yazılabilir mi?" sorusunu yanıtlar. Önce `line_up` çağırır; artık olmayan bir oyuncu `NoPlayer` verir. Böylece aynı oyuncu için iki istek art arda çalışır ve ikisi de son boş yeri alamaz. Sonra tüm anahtarları ve bu anahtara eşit olanları sayar. `Done` yer var demektir: anahtar zaten vardır (üzerine yazma yeni yer almaz) ya da sayı `kMaxKeysPerPlayer` altındadır. Yoksa `TooManyKeys`. Bir transaction içinde çalışmalıdır (yoksa kilit hemen biter). `set_entry` ve `increment_entry` çağırır.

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
3. Bir `Transaction` aç; `take_place`, cevabı `Done` değilse o döner.
4. Eski boyutu oku, sonra üç SQL biçiminden biri: sürüm yok = upsert (ekle ya da güncelle, version + 1); sürüm 0 = yalnızca ekle, çakışmada hiçbir şey yapma ("anahtar var olmamalı"); sürüm N = yalnızca `version = N` olan yerde güncelle.
5. Satır dönmezse `VersionConflict`.
6. `usage::fits_plan(database, game, old_size, new_size)`; false = `StorageFull`. Transaction commit edilmez, geri alınır (`db/database.cpp` içindeki `Transaction` yıkıcısı (destructor), `commit` çağrılmadıysa ROLLBACK verir).
7. Commit, sonra `rooms::watch::data_changed(...)` ile izleyiciler (abone olan room'lar/istemciler) haberdar olur.
`Write` sonucunu döndürür. Yan etkiler: veritabanı yazımı, bir bildirim. Çağıranlar: rotalar, plugin VM'i, `leases::write_changes`.

#### `delete_entry(...)`
Bir anahtarı siler, isteğe bağlı sürüm denetimiyle. Bir satır silindiyse true döner. İletme (forwarding): `[player, key, version-or-null]` ile `"delete"` gönderir; cevap, `answer.values["1"]` değerinin true olması olarak okunur (member cevabının biçimi; `values`'u neyin ürettiği belirsiz). Aksi halde `before_access(true)`, sonra `($4::bigint IS NULL OR version = $4::bigint)` ile tek bir `DELETE ... RETURNING key`. Başarıda `data_changed(..., nullopt)` çağırır. False "yok ya da sürüm eski" demektir, çağıran hangisi olduğunu ayırt edemez. Plan boyutu denetimi yok (silmek yalnızca yer açar) ve açık bir transaction yok (tek bir ifade).

#### `increment_entry(...)`
Saklanan bir sayıya tek bir SQL ifadesiyle bir sayı ekler; böylece iki istemci birbirinin değişikliğini kaybetmez. `amount` bir sayının JSON metnidir. İletme adı `"increment"`. `set_entry` ile aynı akış: `before_access(true)`, Transaction, `take_place`, eski boyut. SQL, yeni bir anahtar için `to_jsonb(amount)` ekler; çakışmada değeri eski sayı + amount yapar, ama yalnızca eski değer bir sayıysa ve toplam bir double'ın tutabileceği bir sayıysa (`ANSEKAI_MAX_NUMBER`, 1.7976931348623157e308): PostgreSQL daha büyüğünü de saklardı, ama JSON okuyan hiçbir şey onu geri alamaz. Yoksa satır dönmez ve sonuç `NotANumber` olur. Sonra plan denetimi, commit, bildirim. Uç durum: eksik bir anahtar, değeri amount olarak oluşturulur.

### `backend/src/data/leases.cpp` — bir oyuncunun verisini başka bir sunucuya ödünç verme

Tek bir `std::mutex` ile korunan bellek içi tabloları tutar; bunlar `data_leases` tablosunda (migration `084_data_leases.sql`) yansıtılır, böylece lease'ler yeniden başlatmadan sonra da yaşar (`load`).

Dosyadaki sabitler: `kLeaseLife` 30 s, `kStaleLife` 1 saat, `kSealedFor` 120 s, `kHomeKeeps` 1 s, `kMemberWait` 2 s, `kChangesWait` 5 s, `kChangeRetry` 5 ms, `kManyKeys` 1000, `kHeardFor` 2 dk, `kTokensAtOnce` 1000, `kShownKey` 100.

#### `class Written` (özel)
Bir lease'in her anahtarı için yazılan son değişikliğin numarası. `of` onu verir, `knows` bir değişikliğin daha önce yazılıp yazılmadığını söyler (numarasız olan yazılmış sayılır), `write` yenisini not eder ve öncekini döndürür, `newest` bütün anahtarların en yükseğidir. Anahtar başınadır, çünkü bir member bir anahtarın yeni değişikliğini bekleyen eskisinin yerine koyar; farklı anahtarların numaraları bu yüzden sırayla gelmez. `kManyKeys` anahtarın üstünde, `kHeardFor` boyunca kimsenin sormadıklarını unutur: saatlerce yeni anahtar yapıp silen bir kod her biri için bir tane biriktirirdi ve hiçbir yolculuk o kadar uzun yolda kalmaz.

#### `struct Lease` (özel)
Tek bir ödünç: `game`, `player`, `node` (member), `token` (ödüncü tanıtan rastgele bir sır), `expires` (steady clock zamanı), `written` (bkz. `Written`: geç gelen eski bir değişiklik atılır) ve `start`: member'ın hangi çalışmasının onu tuttuğu; 1.18'deki bir member için ve veritabanından okunan bir lease için boştur.

#### Global'ler (özel)
`mutex`; `active` ("game|player"den Lease'e harita, iki id de küçük harfle; böylece id nasıl yazılmış olursa olsun bir oyuncu tek girdidir); `by_token` (token'dan o anahtara); `sealed` (geri alınmış token'lar; her biri ne zamana kadar hatırlandığı, oyunu, oyuncusu ve node'u, home'un ondan neleri yazdığı ve lease biterken oyuncunun her anahtarının işaretiyle: ikinci kez gelen bir değişiklik tanınır, home'un dokunmadığı bir anahtarınki yine yazılır, diğer her biri kayıp olarak bildirilir); `loaded_at` (başlangıç anı: ondan önce geri alınan lease'ler bilinmez); `kept` (home'un yakın zamanda geri aldığı oyuncular: `kHomeKeeps` boyunca yeniden ödünç verilmez). Rapor için atomik sayaçlar `granted`, `taken_back`, `taken_without_answer`, `forwarded`, `changes_written`, `changes_lost`. Thread-local'ler `writing_changes` ve `caller`.

#### `key_of(game, player)` (özel)
`game + "|" + player` oluşturur, haritaların anahtarı.

#### `seal(lease, marks)` (özel)
Bir lease'i bellekte bitirir. Çağıran mutex'i tutmalıdır ve `data_leases` satırını mutex'i bıraktıktan sonra siler. Oyuncuyu 1 s için `kept` olarak işaretler, token'ı `written` numaraları ve işaretlerle birlikte 120 s için `sealed` içine taşır, `by_token`'dan çıkarır ve `active`'den siler. `kept` ve `sealed`'in eski girdileri bu arada, en çok saniyede bir temizlenir. Her oyunun her yazımı bu mutex'i bekler, bu yüzden altında hiçbir şey veritabanına sormaz.

#### `list_of(tokens)` (özel)
Token'lar bir PostgreSQL dizisi olarak. Harf ve rakamdan oluşurlar, hiçbir şeyin tırnağa ihtiyacı yoktur.

#### `end_leases(database, tokens, still)` (özel)
Birçok lease'i biner biner bitirir: bütün anahtarlarının işaretlerini tek sorguda okur, sonra mutex altında `still`'in true olduklarını seal eder, sonra satırlarını tek komutla siler. `still`, lease'in hâlâ çağıranın sandığı şey olup olmadığına yeniden bakar, o arada değişmiş olabilir. Çağıranlar: `forward`, `renew`, `forget_stale`.

#### `marks_of(database, game, player)` (özel)
Oyuncunun her anahtarının işareti: sürümü ve son yazım zamanı.

#### `class WritingChanges` (özel)
Thread-local `writing_changes` değerini true yapan ve yıkıcıda eski değeri geri koyan küçük bir RAII koruyucusu. True iken `before_access` ve `forward` hiçbir şey yapmaz. Lease kodunun kendisi satır yazdığında ya da okuduğunda kullanılır (böylece kendi lease'ini geri almaya çalışmaz). Kopyalama silinmiştir.

#### `before_access(database, game, player, write)`
Home, bir oyuncunun verisini okumadan ya da yazmadan önce bunu çağırır. `writing_changes` ise atlar. Yalnızca `write` true ise ya da bir transaction içindeysek bir şey yapar (düz bir okuma home'da olanı alır; çünkü member değişikliklerini birkaç ms'de bir gönderir ve bir çağrı bir thread'i bütün bir yolculuk boyunca bloklardı). Kilit altında lease'i bulur: yoksa döner; lease'in node'u thread'in `caller`'ına eşitse (istek tam da o member'dan geldi) yine döner. Yoksa kilit tutmadan member'a `/api/network/data/take` ile, `release: true` diyerek sorar. Süresi dolmuş bir lease için de sorulur: member'ı, bu sunucu ya da ağ uzaktayken yenileyemedi ve odalarına devam etti. `inline: true` ile member henüz göndermediği değişiklikleri cevabına koyar; bundan önceki bir derleme onları kendi yolculuğuyla gönderir ve home yazdıktan sonra cevap verir. Sonra oyuncu için sıraya girer (çağıranın transaction'ı yoksa kendi transaction'ında) ve bu değişiklikleri yazıp lease'i bitiren `take_over`'ı çağırır. Cevap yoksa: `std::cerr`'e bir uyarı yazar ve `taken_without_answer` sayar (son değişiklikler kaybolabilir); cevap varsa `taken_back` sayar. Lease yalnızca token hâlâ aynıysa ve ancak oyuncu kilitlendikten sonra seal edilir: lease'in satırı transaction bitene kadar kilitli kalır ve oyuncuyu önce alan bir `grant`, mutex'i tutarken o satırı beklerdi. Çağıranlar: `get_entry`, `list_entries`, `set_entry`, `delete_entry`, `increment_entry` ve `grant`.

#### `ask(node, path, body)` (özel)
Bir member'a en çok `kMemberWait` bekleyen bir çağrı. Gossip'in ölü bildiği bir member'a hiç sorulmaz, böylece ölü bir sunucu her oyuncusu için iki saniyeye mal olmaz. Yavaş olana her seferinde sorulur: hâlâ değişiklik tutuyor olabilir ve yavaşlığı, soran çalışmanın tuttuğu satırları onun değişikliklerinin beklemesinden gelebilir.

#### `forward(database, game, player, name, arguments)`
Home'un tek bir yazımını, veriyi tutan member'a gönderir. `writing_changes` iken, transaction içindeyken (daha çok okuyup yazabilir, bu yüzden veri bunun yerine geri alınır), lease yokken, lease süresi dolmuşken ya da tutan kişi caller ise nullopt döner (home bunu kendisi yapmalı). Aksi halde ad (`set`, `delete`, `increment`) ve argümanlarla `/api/network/data/apply` çağırır, 2 s bekler. Member hiç cevap vermediyse (`error().status == 0`) loglar, sayar, lease'i bitirir (`end_leases`) ve nullopt döner; böylece home yazar (member'ın gönderilmemiş değişiklikleri kaybolur). Member çağrıyı almış olabilirse (`may_have_run`) ve yazma iki kez yapılınca aynı kalmıyorsa, yani bir increment ya da sürümlü bir yazmaysa, `http::AnswerLost` fırlatır, client `connection_lost` alır. Başka bir hata varsa ya da cevapta `"answer"` yoksa nullopt döner ve lease kalır. Başarıda `forwarded` sayar ve tüm cevabı döndürür. Uç durum: ağ dışı bir hata olduğunda home `before_access` ile yazar, o da lease'i geri alır.

#### `grant(database, game, player, member, start)`
Oyuncunun verisini bir member'a ödünç verir (member ağ katmanı üzerinden ister). JSON `{token, entries, space}` ya da nullopt döndürür. Adımlar:
1. Oyuncu id'si 36 karakter değilse ya da oyuncu o oyunda değilse reddet.
2. Kilit altında: home onu 1 s'den kısa süre önce geri aldıysa (`kept`) nullopt döndürür (member şimdilik ağı kullanmalıdır). Başka bir member'ın lease'i var mı bakar, süresi dolmuş olan da sayılır.
3. Başka bir member tutuyorsa önce, her transaction'ın dışında, `before_access(..., true)` çağırır (diğer member başka bir thread'de yazar).
4. Bir `Transaction` aç ve yalnızca oyuncu satırını kilitle, oyuncu verisi yazmaz (`FOR UPDATE`): bu, transaction ortasındaki home kodunu bekler.
5. Aynı member'ın aynı `start`'a verilmiş, hâlâ geçerli bir lease'i varsa: onu uzatır (bellek + `UPDATE data_leases`), token'ı, bütün girdileri (`WritingChanges` koruması altında okunur) ve `seq`'i, yani bu lease ile yazılan en yeni değişiklik numarasını döndürür (değişiklikler oyuncu satırını bekler, bu yüzden ikisi birbirine uyar). Bu durumda `space` alanı yoktur. Yeniden başlamış bir member yeni bir lease alır: önceki çalışmasının değişiklikleri hâlâ yolda olabilir ve onların yüksek numaraları şimdiki ilk değişiklikleri eski gösterirdi. Süresi dolmuş bir lease de yeniden verilmez.
6. Biz beklerken başka bir member aldıysa nullopt döndür.
7. `auth::random_token(16)` ile yeni bir token yap. `space` hesapla: sahibin hesap sınırı eksi toplam kullanılan (`usage::account_limit`, `account_totals(...).total()`), en az 0; bu bir tahmindir, çünkü diğer sunucular aynı anda yazar. Tüm girdileri oku.
8. `data_leases`'e `INSERT ... ON CONFLICT (game_id, player_id) DO UPDATE`. Sonra kilit altında oyuncunun eski lease'ini numaraları ve anahtarların işaretleriyle (`marks_of`, satır kilidi altında okunur) `sealed`'e taşı (böylece geç gelen bir değişikliği, o zamandan beri kimsenin yazmadığı bir anahtarda hâlâ sayılır) ve yenisini sakla. Sonra kilit olmadan commit et: oyuncu satırı o ana kadar kilitlidir, veriyi isteyen bir sonraki kişi lease'i bulur. Başarısız bir commit lease'i bellekten yeniden çıkarır. `granted` say.
`rooms/network.cpp` çağırır. Yeni lease'in `written` haritası boştur.

#### `renew(database, member, keep, release)`
Member bunu düzenli çağırır. `release`, bıraktığı token'ların listesidir: kendi lease'lerine ait olanlar biter (`end_leases`). `keep`, hâlâ kullandığı token'ların listesidir: kendi lease'lerine ait olanlar 30 s daha yaşar ve cevapta geri gelir. Bir sunucu ya da ağ uzaktayken süresi dolan bir lease de, bu arada veriye başka kimse ihtiyaç duymadıysa devam eder. Member diğerlerini gitmiş sayar. Her token, kaç kez yazılırsa yazılsın bir kez sayılır, metin olmayan atlanır ve aramalar mutex'i biner biner alır. Satırlar yeni zamanlarını mutex olmadan tek komutta alır; birinin tuttuğu satır dışarıda kalır (`SKIP LOCKED`), onun lease'i bitmek üzeredir ve tablodaki zaman yalnızca yeniden başlatmadan sonra okunur. `rooms/network.cpp` çağırır.

#### `struct Change`, `enum class Outcome`, `version_of`, `written_of` (özel)
`Change`, veritabanına giden tek bir değişikliktir: `token`, `key`, `number`, `value` (boşsa anahtarı siler), `game` ve `player`. `Outcome` bir denemenin nasıl gittiğini söyler: `Written`, `Known` (daha önce yazılmış), `Waits` (oyuncuyu ya da oyunun sayılarını başkası tutuyor), `Closed` (home veriyi geri aldı), `Missing` (oyuncu yok), `Full`, `TooManyKeys`. `mark_of` bir anahtarın şu anki işaretini okur, anahtar yoksa boştur. `written_of`, şu an nerede olursa olsun bir lease'in numaralarını (`Written`) bulur; çağıran mutex'i tutar. `fits`, bir değişikliğin anahtarının iyi ve değerinin oyunun saklayabileceği bir şey olup olmadığını söyler: odalar bunu kendileri denetler, başka bir şey gönderen bir sunucu onunla bir yere varamaz.

`read_change` bir member'ın JSON'ını `Change`'e çevirir, nesne değilse boştur. `apply`, satırları tutan kim olursa olsun değeri `WritingChanges` koruması altında yazar ya da anahtarı siler.

#### `take_over(database, lease_key, token, changes)` (özel)
Oyuncu için sırada olan çağıranın transaction'ında bir lease'in sonu. Anahtarların işaretlerini okur, member'ın cevabıyla gelen değişiklikleri (numarası son yazılandan büyük olanları) yazar ve lease'i önceki işaretlerle bitirir. Aynı değişiklikler member'ın sonraki yolculuğuyla bir kez daha gelir. O zaman nasıl alınacaklarını `after_commit` belirler: transaction kaydedildiyse numaraları ve yeni işaretler not edilir ve `Known` olurlar; geri alındıysa hiçbir şey not edilmemiştir, anahtarların eski işaretleri durur ve her geç değişiklik gibi yazılırlar. Plana sığmayan bir değişiklik yolculuğa bırakılır, odası bunu orada duyar.

#### `write_change(database, change, in_line)` (özel)
Tek bir değişikliği kendi transaction'ında dener. Oyuncunun satırına ve oyunun `game_storage` satırına, yani oyuncu verisinin her yazımının değiştirdiği sayılara ihtiyacı vardır ve birini tutarken ötekini asla beklemez: home'un bir çalışması sayıları tutuyor ve tam bu oyuncuyu almak üzere olabilir, ikisi birbirini beklerdi. İkisini birden alamazsa hiçbir şey tutmaz ve `Waits` verir. Sonraki denemeler `in_line`, yani kalan süre ile gelir: önce, hiçbir şey tutmadan, oyunun sayıları için sıraya girerler; çünkü oyunun her yazımı bunu yapar ve yalnızca boş mu diye bakan biri kalabalık bir oyunda onları hiç alamazdı.

İki satırla birlikte lease'e yeniden bakar. Zaten yazılmış bir numara `Known` olur. Geri alınmış bir lease `Closed` verir; ama home bu anahtara dokunmadıysa (işareti hâlâ lease bittiğindekiyse) ve oyuncunun yeni bir lease'i yoksa değişiklik hâlâ en yeni değerdir ve yazılır, işareti de sonraki geç değişiklik için eskisinin yerini alır. Bir istisna numarayı geri alır, böylece sonraki deneme ya da sonraki yolculuk değişikliği yeniden getirir.

#### `write_changes(database, member, game, changes, gone, failed, wait = 5 s)`
Bir member'ın lease'leriyle yaptığı değişiklikleri uygular. Her değişiklik `{token, key, seq, op, value}` nesnesidir; başka türden alanlar yok sayılır ve uygun olmayan (`fits`) anahtarının başıyla failed listesine girer. Her biri için: mutex altında lease, açık olanlar ve yakında geri alınanlar arasında token ile bulunur. Geri alınmış olanın token'ı `gone` içine girer. Kimsenin bilmediği bir token değişikliği failed listesine "the lease is gone" diye ekler. Başka bir member'ın ya da bu yolculuktan (`game_id`) başka bir oyunun lease'i hiçbir şey açmaz. Yoksa değişiklik geçene kadar `WritingChanges` koruması altında `write_change` denenir, ikinci denemeden sonra sırada ve aralarda 5 ms (`kChangeRetry`) ile; bir deadlock ve fazla uzun süren bir satır yalnızca bir deneme daha demektir. Bir yolculuğun bütün değişiklikleri birlikte `wait` kadar bekler (5 s, bundan önceki yolculuk zaten beklediyse yarım saniye), sonra `http::Busy` fırlatılır: member 503 alır ve yolculuğun tamamını yeniden getirir, yazılmış olan o zaman tanınır. Geçebilecek diğer her hata da (`passes()`) yolculuğu aynı nedenle bitirir. `Closed` dönen bir değişiklik "the game took the data of the player back before this change came" diye eklenir. Reddedilen bir yazım (yer dolu, çok fazla anahtar, oyuncu yok) `failed`'a eklenir; diğer istisnalar `what()` metnini ekler; her biri yazılmış diye not edilir, böylece bir kez söylenir (`never`, `first_time`). Failed listesi bu fonksiyon fırlattığında da doludur ve loglara gider; member `gone`'u alır ve o oyuncuların kopyalarını bırakır. `rooms/network.cpp` çağırır.

#### `set_caller(member)`
Bu thread için, işlenmekte olan isteği hangi member'ın gönderdiğini saklar (hiçbiri için boş metin). `network.cpp` işlemeden önce ayarlar ve sonra temizler. `before_access`/`forward`, lease tutanın kendisinden gelen bir çağrının o member'ı geri çağırmaması gerektiğini böyle bilir.

#### `load(database)`
Başlangıçta, ilk port açılmadan önce: süresi bir saatten uzun süre önce dolmuş `data_leases` satırlarını siler, diğerlerini okur ve `active` ile `by_token`'ı kalan saniyelerle yeniden kurar. Bu sunucu uzaktayken süresi dolan da yüklenir: member'ı odalarına devam etti ve değişikliklerini şimdi getirir. `main.cpp` çağırır. `written` boş başlar; member numaralarını saymaya devam ettiği için gönderdiği hiçbir şey eski görünmez.

#### `forget_stale(database)`
Süresi dolduktan sonra bir saat (`kStaleLife`) boyunca kimsenin yenilemediği lease'leri bitirir (`end_leases`). `rooms/remote_data.cpp` dakikada bir çağırır.

#### `report()`
Son rapordan beri lease'ler hakkında tek bir log satırı döndürür ve sayaçları sıfırlar (`exchange(0)`). Herhangi bir lease cevapsız geri alındıysa ayrıca `site::alerts::tell` ile bir uyarı (alert) gönderir, yazılamayacak kadar geç gelen değişiklikler (`changes_lost`) olduğunda bir tane daha. Hiçbir şey olmadıysa ve hiçbir lease aktif değilse boş metin döndürür. `rooms/remote_data.cpp` içinden periyodik bir döngüde çağrılır.

### `backend/src/data/routes.cpp` — oyuncu verisinin HTTP rotaları

Sabit `kMaxRules = 200`.

#### `access_name(access)` (özel)
`Access`'ten `"public"`, `"server"` ya da `"private"` metnine.

#### `text_field(body, name)` (özel)
Bir JSON nesnesinin metin alanını alır; yoksa ya da metin değilse `""`.

#### `entry_json(entry, access)` (özel)
Entry'den JSON'a: `key`, `value` (ayrıştırılmış), `version`, `updatedAt`, `access` (metin).

#### `read_version(params, version)` (özel)
İsteğe bağlı `version` alanını okur. Yok ya da null: sorun yok, sürüm boş kalır (denetim yok). Negatif olmayan bir tam sayı olmalı, aksi halde false döner. Not: sürüm 0 geçerlidir ve "anahtar var olmamalı" demektir.

#### `write_answer(result, entry, access)` (özel)
Bir `Write` için HTTP cevabını yapar: VersionConflict 409 `version_conflict`, TooManyKeys 403 `too_many_keys`, NotANumber 409 `not_a_number`, StorageFull 403 `storage_full`, NoPlayer 404 `player_not_found`, Done ise `{"entry": {...}}` gövdesini verir.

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
| `kStaleLife` | 1 saat | süresi dolmuş bir lease, veriye başkası ihtiyaç duyana kadar değişiklik almaya devam eder, en çok bu kadar |
| `kSealedFor` | 120 s | geri alınmış bir lease bu kadar hatırlanır |
| `kHomeKeeps` | 1 s | home veriyi geri aldıktan sonra bu kadar çabuk tekrar ödünç verilmez |
| `kMemberWait` | 2 s | bir home isteğinin bir member'ı bekleyeceği en uzun süre |
| `kChangeRetry` | 5 ms | satırları dolu olan bir değişikliğin iki denemesi arasındaki ara |
| modül ayarları JSON'u | `{"defaultAccess": ..., "keys": {...}}` | oyunun `data` modülünde saklanan erişim kuralları |
| hata kodları | `write_answer` ve `run_call`'a bakın | 400/401/403/404/409/413 adları |

## Dikkat edilecek tuzaklar

- `line_up` bir `Transaction` içinde çalışmalıdır, kilitleri onunla biter. Sıra her zaman önce oyunun sayıları (`game_storage`), sonra oyuncudur; oyuncu verisi yazan yeni bir kod onu her şeyden önce çağırır. `grant` yalnızca oyuncuyu kilitler ve bu sırada başka satır beklemez. `write_change` sayılar için hiçbir şey tutmadan sıraya girer ve oyuncuyu yalnızca satırı boşken alır.
- `before_access` lease mutex'i tutulurken asla çağrılmamalıdır: bir ağ çağrısı yapar ve member başka bir thread'de yazar. Kod önce kilidi bırakır. `seal` tersidir: mutex tutulurken çağrılmalıdır. Mutex altında veritabanına asla sormayın, yavaş tek bir satır her oyunun oyuncu verisini bekletirdi. `line_up`, `seal`'den önce gelir, asla sonra değil.
- `WritingChanges`, bir lease için yapılan her yazımı sarmalıdır; yoksa kod, member'ın değişikliklerini yazarken ortasında member'dan veriyi geri vermesini ister.
- `set_entry`/`increment_entry`, iletme argümanları için `json::parse(value)`/`json::parse(amount)` yapar; hatalı JSON metni istisna fırlatır. Rota kodu her zaman dump edilmiş JSON geçirir.
- Bir `StorageFull` ya da başka bir hata `commit` olmadan döner, yani yazım geri alınır. Böyle kalmalı.
- `delete_entry`'nin false dönmesi, anahtarın eksik mi yoksa sürümün eski mi olduğunu söylemez.
- Başka bir oyuncunun private anahtarları bilerek 403 değil 404 cevaplar; `data.get` için böyle bırakın.
- Server erişimi istemcilerin yazmasını engeller, ama sunucu tarafı kod (pluginler, panel) yine yazar.
- Kaybolan değişiklikler: bir member cevap vermezse home veriyi son değişiklikleri olmadan geri alır. Home veriye ihtiyaç duyduktan sonra gelen bir değişiklik de dışarıda kalır. `report()` ikisi için de uyarır ve odanın logu anahtarları yazar.
- Bir oyunun ve oyuncunun id'leri `active`'in anahtarı olmadan önce `db::id`'den geçer. Buraya fonksiyon ekleyen kod da aynısını yapmalıdır.
- `parse_rules` ayarları her çağrıda okur (cache yok), yani bir kural değişikliği bir sonraki istekte uygulanır.
- `forwarded_write` bilinmeyen her member hatasını `TooManyKeys`'e eşler.
- Eski bir migration'ı (`012_player_data.sql`, `014_storage_usage.sql`, `084_data_leases.sql`) asla düzenlemeyin; numaralı yeni bir tane ekleyin.

## Nasıl değiştirilir

1. **Yeni bir istemci işlemi ekleme (örneğin `data.append`)**: SQL fonksiyonunu `data.cpp` içine ekleyin ve `data.hpp` içinde bildirin (`increment_entry`'yi kopyalayın: forward, `before_access(true)`, Transaction, `take_place`, `fits_plan`, commit, `watch::data_changed`). `routes.cpp` içindeki `run_call`'a metod dalını ve `add_routes`'a bir satır ekleyin. Bir member veriyi tutabiliyorsa, aynı adı `/api/network/data/apply` rotasının member tarafına ekleyin (rota `rooms/network.cpp` içindedir ve `rooms::remote_data::apply` çağırır) ve `forwarded_write` / dönüşte ele alın.
2. **Yeni bir erişim düzeyi ekleme**: `data.hpp` içindeki `Access`'e bir değer ekleyin, `access_from`, `known_access`, `access_name` içinde ele alın, sonra `run_call` içinde okuma/yazma davranışına karar verin. Panel ve site arayüzü (Data rules) yeni sözcüğü öğrenmelidir.
3. **Bir sınırı değiştirme**: `data.hpp` içinde `kMaxValueSize` veya `kMaxKeysPerPlayer`'ı, `data.cpp` içinde `kMaxKeySize`/`kMaxValueDepth`'i ya da `routes.cpp` içinde `kMaxRules`'u düzenleyin. `kMaxValueSize` istek boyutunun (16 KB) altında kalmalıdır ve diğer modüller de onu kullanır.
4. **Lease sürelerini değiştirme**: `leases.cpp` başındaki sabitleri düzenleyin. Member'ın `kLeaseLife`'tan daha sık yenilediğinden emin olun (member tarafı `rooms/remote_data.cpp` içindedir).
5. **Yeni bir panel rotası ekleme**: `routes.cpp` içindeki isimsiz isim alanında bir fonksiyon yazın (gövde tabanlı çağrılar için `panel_call` kullanın) ve `add_routes` içinde `router.add(..., RouteMode::Blocking)` ile kaydedin. `CHANGELOG.md` içinde Unreleased altına bir satır ekleyin.
