# backend-plugins — bölüm 4: Luau sanal makinesi (vm.cpp)

## Bu bölüm nedir

Bu bölüm `backend/src/plugins/vm.cpp` dosyasıdır, sonunda da onun derlediğini tutan küçük `code_cache.cpp` var. Makinenin herkese açık bildirimleri `backend/include/ansekai/plugins/vm.hpp` içinde durur. Plugin'lerin makine dairesidir. Modülün geri kalanı (route'lar, loop'lar, room'lar) buraya bir kod verir ve karşılığında bir sonuç alır.

Önce birkaç terim. **Ansekai** oyun backend'idir. **Game** (oyun), bir müşterinin oyunudur. **Plugin**, bir oyun geliştiricisinin sunucuda kod çalıştırmak için yazdığı küçük bir Luau betiğidir. **Luau**, Ansekai'nin kullandığı Lua lehçesidir (Roblox tarafından yapılmıştır). **Bytecode** (bayt kodu), kaynak kodun derlenmiş halidir; Luau bytecode'u doğrulamaz, bu yüzden bytecode yalnızca aşağıdaki `compile` fonksiyonundan gelmelidir. **Handler** (işleyici), betiğin kaydettiği bir fonksiyondur: `rpc` (bir istemci onu adıyla çağırır), `hook` (`player.signed_in` gibi bir şey olduğunda çalışır) veya `job` (her N saniyede bir çalışır). **Loop** (döngü), adımlar arasında değişkenlerini koruyan ve `start`, `tick`, `stop` evrelerine (phase) sahip olan bir betiktir. **Room** (oda), canlı bir maçtır (oyunculu bir loop); oda kodu ayrıca `join`, `leave`, `message` ve `cheat` olaylarını da dinler. **Home** (ana sunucu), bir oyunun verisine sahip olan sunucudur. **Remote room** (uzak oda), oyunun home sunucusundan farklı bir sunucuda çalışan bir odadır, bu yüzden veri çağrıları home'a kadar gitmek zorundadır. **Player Data** (oyuncu verisi), oyuncu başına anahtar/değer deposudur (`ansekai.data`). **Sandbox** (korumalı alan), dosyalara, ağa ve diğer çalıştırmalara erişemeyen kilitli bir Luau makinesidir. **Kumi** görsel betiklemedir; grafikleri buraya gelmeden önce Luau'ya çevrilir.

Dosya dört iş yapar. Korumalı bir Luau makinesi kurar (`open_machine`) ve ona sunucu API'sini taşıyan `ansekai` adlı bir tablo verir: veri, realtime, storage, cache, rooms, mail, physics, oda kendisi ve kayıt fonksiyonları. Bellek, süre, API çağrısı sayısı, log ve mesaj hacmi üzerinde sınırları uygular. Üç herkese açık giriş noktası sunar: `compile` (kaynaktan bytecode'a), `inspect` (kodun üst kısmını çalıştırıp hangi handler'ları sunduğunu öğrenir) ve `run` (tek bir handler'ı yeni bir makinede çalıştırır). Ayrıca `LoopMachine`'i barındırır; bu, loop'lar ve room'lar için adımlar arasında canlı kalan bir makinedir ve uzak bir odanın handler'ının, odayı durdurmadan home'unu beklemesini sağlayan özel mantığı da içerir.

## Baştan sona nasıl çalışır

```
source text --compile--> bytecode (or an error message)
bytecode --inspect--> run the TOP of the code only -> list of handlers
                      (ansekai.rpc / on / every register them)

one-shot run (rpc, hook, job):
  run(request)
    Context + open_machine  -> new Luau state, libraries, ansekai table, sandbox
    load_code               -> new thread, run the top (registers handlers)
    find "kind:name" in context.references
    call it with (ctx{player, plugin}, params), pcall
    pick the outcome: Failed > TimedOut > DB failed > OOM > Crashed > Done
    read the returned value as JSON (max 64 KB)
    machine closed by ~Machine

loop / room:
  LoopMachine(access, name, bytecode, room)   -> same machine, kept alive
  step(tick) x many                           -> calls "start", "tick", "stop", "join"...
  ~LoopMachine                                -> lua_close

every ansekai.data / realtime / storage / cache / rooms / mail call:
  Lua -> api_call<Function> -> counts calls, runs before_data once,
         calls Function, turns ApiError into a Lua error,
         adds the waiting time back to the deadline
```

Çağıranlar (grep ile kontrol edildi): `plugins/routes.cpp` `compile`, `inspect` ve `run` çağırır. `loops/loops.cpp` `compile` çağırır ve `LoopMachine` oluşturur. `rooms/routes.cpp` `compile` çağırır; o ve `rooms/rooms.cpp` `RoomLink` ile `LoopMachine` oluşturur. Yayımlanmış kod hepsine `plugins::compiled`'dan gelir. `rooms/network.cpp`, uzak odalar için kullanılan iki küçük yerleşik betik (bir köprü ve çağrıları okuyan bir betik) için `compile` ve `run` çağırır.

## Dosyalar

### `backend/src/plugins/vm.cpp` — korumalı Luau makinesi, sunucu API'si ve loop makinesi

Include'lar Luau derleyicisini (`Luau/Compiler.h`), Lua C API'sini (`lua.h`, `lualib.h`) ve API'nin konuştuğu Ansekai modüllerini getirir: data, db, cache, realtime, rooms, storage, game_mail, physics, replica, history ve CPU kullanım ölçümü.

En üstteki takma adlar (alias): `Clock`, `std::chrono::steady_clock`'tur, `json`, `nlohmann::json`'dur ve birkaç `using` satırı `ansekai::plugins` ile `ansekai::db` içinden isimleri getirir.

#### `ANSEKAI_SLOWDOWN` makrosu ve `kSlowdown`
Derleme ThreadSanitizer veya AddressSanitizer kullanıyorsa (`__has_feature` ile tespit edilir), `ANSEKAI_SLOWDOWN` 10'dur, aksi halde 1'dir. `kSlowdown` bu değerin sabit halidir. Tüm süre sınırları bununla çarpılır, çünkü sanitizer derlemeleri kodu kat kat yavaş çalıştırır ve testler aksi halde zaman aşımına uğrar. Normal bir release derlemesinde değeri 1'dir ve hiçbir şeyi değiştirmez.

#### Sabitler (global kapsam)
- `kMaxMemory` 8 MiB: bir plugin çalıştırmasının belleği (Luau ve physics birlikte).
- `kMaxCodeTime` 100 ms: kodun kendisinin kullanabileceği süre (sunucuyu beklemek sayılmaz, bkz. `api_call`).
- `kMaxTotalTime` 5 s: bir çalıştırmanın katı duvar saati sınırı; yalnızca bekleyen bir çalıştırmayı durdurmak içindir.
- `kRunStatement` 3 s ve `kStepStatement` 1 s: bir çalıştırmada ve bir loop ya da oda adımında tek bir veritabanı ifadesi. `kRowWait` 1 s: başka bir çalıştırmanın tuttuğu bir satırı bekleme. Bkz. `run_limits`.
- `kLastWordTime` 5 s ve `kLastWordWait` 4 s: bir `leave` ya da `stop` adımının tamamı ve onun tek bir ifadesi ya da satırı. Bir kez gelirler, sakladıkları yoksa kaybolurdu.
- `kWriteWait` 4,5 s: başka sunucudaki bir odanın yazmalarının bir ifadesi ya da satırı. `kMaxTotalTime`'ın altındadır, satırını bundan geç alan bir yazma zaten geri alınır.
- `kNoHome` ve `kSlowDatabase`: "the home of the game didn't answer" ve "the database took too long" metinleri; `hear_home` cevap vermeyen bir home'u ve yavaş bir veritabanını bunlardan tanır.
- `kMaxApiCalls` 100: plugin çalıştırması başına sunucu API'sine yapılan çağrı sayısı.
- `kMaxLoopMemory` 16 MiB: bir loop durumunu korur, bu yüzden daha fazla bellek alır.
- `kMaxLoopApiCalls` 50: loop adımı başına API çağrısı.
- `kMaxLoopTotalTime` 1 s: tek bir loop adımının duvar saati sınırı.
- `kMaxLogs` 20: çalıştırma başına tutulan log satırı.
- `kMaxLogSize` 500: log satırı başına bayt. `kMaxErrorSize` 2000: bir hatanın loglara ve panele giden baytları.
- `kMaxResultSize` 64 KiB: bir handler'ın döndürebileceği en büyük JSON ve herhangi bir Lua değerini JSON'a okurken kullanılan bütçe.
- `kMaxDepth` 32: tabloları JSON'a çevirirken en derin iç içelik.
- `kMinEverySeconds` 60 ve `kMaxEverySeconds` 30 gün: bir job aralığının sınırları.
- `kMaxRoomMessages` 1000 ve `kMaxRoomBytes` 4 MiB: bir odanın tek adımda gönderebileceği miktar (bir yayın, oyuncu başına bir kez sayılır).
- `kMaxJobs` 64: plugin başına job sayısı (her biri her dakika bir kuyruk yeri alır).
- `kMaxRpcs` 256: plugin başına rpc sayısı, her biri bir satır ve panelde bir satırdır. Kod yayımlanmak için incelenirken sayılır; zaten canlı olan bir sürümde olan kalır.
- `kMaxSafeInteger` 9007199254740992.0 (2^53): tam sayı olan ve bunun altındaki sayılar JSON'da integer olur.
- `kMaxCodeSize` 64: en uzun ad veya fail kodu.
- `kTurnMarker`: tek karakterlik bir değer; adresi, bir handler Player Data üzerindeki sırasını beklerken yield ettiği işarettir.
- `kTurnWrapper`: her Player Data fonksiyonunu saran küçük bir Luau kaynağı (bkz. `wrap_data_calls`): `busy()` doğru olduğu sürece işareti yield eder, sonra gerçek fonksiyonu çağırır.
- `kTurnsInStep` 4: bir adımda kaç sıra bekleyen handler'ın devam edebileceği.
- `kMaxWaitingHandlers` 1024: bir odanın kaç handler'ının aynı anda home'u bekleyebileceği (saniyede 128 tick ile yaklaşık sekiz saniyelik tick); bunun ötesinde bir çağrı yield etmez, home'da eşzamanlı (synchronous) olarak bekler.
- `kHooks`: bir plugin'in dinleyebileceği hook adları: `player.registered`, `player.signed_in` ve `player.verified`.

#### `struct ApiError` (anonim namespace)
Plugin'in koduna yönelik hatalar için bir C++ istisnasıdır (bir `std::runtime_error`). `api_call` onu yakalar ve plugin'in `pcall` ile yakalayabileceği bir Lua hatasına çevirir. Aşağıdaki yardımcılarda her yerde fırlatılır.

#### `struct Context`
Bir makinenin tüm durumudur; Lua callback'lerinden `lua_callbacks(state)->userdata` ile erişilir. Alanlar sade sözlerle: `access` (oyunun erişim kaydı; kodun üst kısmı çalışırken null'dır, veri çağrılarının orada başarısız olmasının nedeni budur), `loop` (loop'lar ve room'lar için true), `room` (varsa `RoomLink`), `before_data` (ilk veri çağrısından önce çalışacak bir callback; böylece veriye hiç dokunmayan bir adım transaction açmaz), `max_api_calls`, `max_memory`, `memory` (Luau'nun şu an tuttuğu bayt), `peak` (Luau ile physics'in tuttuğu en yüksek değer; faturalama için kullanılır), `deadline` ve `give_up` (yumuşak ve sert zaman noktaları), `waited` (sunucu çağrılarında geçen süre), `timed_out`, `database_failed`, `database_problem` (nedeni, oyunun logları için), `waited_for_data` (veritabanı yavaştı ya da uzaktaydı), `inspecting` (kod yayımlanmak üzere), `api_calls`, `room_messages`, `room_bytes`, `failure` (`ansekai.fail`'e verilen kod), `handlers` (üst kısmın kaydettikleri), `references` (handler fonksiyonlarının Lua registry referansları; `rpc:name`, `hook:name`, `job:name` veya `start`, `tick`, `stop`, `join`... gibi anahtarlarla), `realtime` ve `storage` (bir kez tembel (lazy) okunan erişim kayıtları), `logs`, `physics` (dünyaları barındıran ve bellek bütçesini paylaşan bir `physics::Host`) ve uzak odalar için üç alan: `yieldable` (home'u beklemesine izin verilen tek coroutine), `yielded` (beklediği future) ve `data_turn` (Player Data üzerindeki sırayı şu an elinde tutan coroutine).

#### `context_of(state)`
Luau state'inin callback userdata'sında saklanan `Context`'i döndürür. Lua'ya bakan her fonksiyon tarafından kullanılır.

#### `allocate(data, pointer, old_size, new_size)`
`lua_newstate`'e verilen bellek ayırıcıdır (allocator): Luau'nun kullandığı her bayt buradan geçer. `new_size` 0 ise serbest bırakır ve çıkarır. Aksi halde, Luau'nun belleği (eski blok boyutu çıkarılıp yenisi eklendikten sonra) ile physics host'unun baytlarının toplamı `max_memory`'yi aşacaksa reddeder (null döndürür; Luau bunu bellek yetersizliği olarak bildirir). Başarılı olursa `memory` ve `peak` değerlerini günceller. Sonuç: kontrolden çıkmış bir tablo hata alır, tüm sunucu değil.

#### `interrupt(state, garbage_collector)`
Luau bunu her döngüde ve her fonksiyon çağrısında çağırır. Çöp toplayıcı (garbage collector) tarafından çağrıldıysa (değer 0 veya daha büyük) hiçbir şey yapmaz (orada hata fırlatmak güvenli değildir). Aksi halde, zaman `deadline` veya `give_up` noktasını geçmişse `timed_out` işaretini koyar ve "the plugin ran out of time" Lua hatasını fırlatır. `while true do end` döngüsünü durduran budur. `open_machine`'in sonunda kurulur.

#### `valid_name(name)`
Ad en fazla `kMaxCodeSize` uzunluğundaysa ve `ansekai::data::valid_key` kontrolünü geçerse true. rpc ve job adları için kullanılır.

#### `valid_code(code)`
Fail kodu `a-z`, `0-9` veya `_` karakterlerinden oluşan 1 ila 64 karakterse true. `stop_with` tarafından kullanılır.

#### `spend(left, size)`
JSON okumanın bir parçası. Kalan bütçe `left`'ten `size` düşer; sıfırın altına inecekse `ApiError("this value is too big")` fırlatır. Neden: bir tablo aynı tabloyu birçok kez içerebilir, bu yüzden boyut kopyalama sırasında sayılır, sonra değil.

#### `read_table(state, index, depth, left)`
Bir Lua tablosunu JSON'a çevirir. `kMaxDepth`'ten derinse başarısız olur. Her tabloda süreyi sorar (`interrupt`): bir zamanlar büyük olan bir tabloyu dolaşmak, boş olduğunda bile uzun sürer ve aynı tablo bir değerin içinde birçok kez olabilir. `lua_next` ile dolaşır; anahtarlar string veya sayı olmalıdır (sayı anahtarlar metne dönüşür, sondaki `.0` kaldırılır), aksi halde `ApiError("only strings and numbers can be keys")`. Her değer `read_json` ile okunur. Girdi sayısı tablonun uzunluğuna (`lua_objlen`) eşitse JSON dizisi (array), değilse nesne (object) olarak döndürülür. Boş bir tablo boş bir dizi olur (bir kayıt için liste daha güvenli bir tahmindir). Örnek: `{1, 2, 3}` `[1,2,3]` olur, `{a=1}` `{"a":1}` olur.

#### `read_json(state, index, depth, left)` (özyinelemeli biçim)
Bir Lua değerini bütçe harcayarak JSON'a çevirir. nil null olur; boolean'lar; string'ler (boyutlarıyla kopyalanır, bu yüzden her bayt çalışır); sayılar (NaN veya sonsuz "this number can't be saved" hatası fırlatır; 2^53'ün altındaki tam sayı integer, aksi halde double olur); tablolar `read_table`'a gider; vector, x, y ve z'li bir tablo kullanılmasını söyleyen bir mesajla hata fırlatır; fonksiyonlar ve thread'ler "functions and threads can't be saved" hatası fırlatır.

#### `read_json(state, index, limit = kMaxResultSize)` (kısa biçim)
Özyinelemeli biçimi derinlik 0 ve verilen bütçeyle başlatır. API fonksiyonlarının çoğu tarafından kullanılır.

#### `push_json(state, value)`
Ters yön: bir JSON değerini Lua değeri olarak Lua yığınına (stack) iter (boolean'lar, sayılar double olarak, string'ler, diziler 1 tabanlı tablolar olarak, nesneler tablolar olarak, geri kalan her şey nil olarak). Önce yığında yer olup olmadığını kontrol eder.

#### `text_argument(state, index)`
Bir string argümanı okur (string değilse Lua tip hatası fırlatır) ve baytları korunmuş şekilde `std::string` olarak döndürür.

#### `version_argument(state, index)`
Karşılaştır-ve-ayarla (compare-and-set) yazmaları için isteğe bağlı sürüm numarası argümanı. Eksik veya nil ise `nullopt` verir. Aksi halde sayı sonlu olmalı, en az 0 ve en fazla 9e15 olmalıdır; yoksa "a version is a whole number" Lua hatası fırlatılır. `data_set` ve `realtime_set` tarafından kullanılır.

#### `player_argument(state, context, index)`
Bir oyuncu kimliğini okur ve bu oyunda var olduğunu kontrol eder: `SELECT 1 FROM players WHERE id = $1 AND game_id = $2` sorgusu onu bulmalıdır. Metin `db::id`'den geçer ve fonksiyon onu döndürür: kimlik olmayan bir metin, transaction'ı bozan bir PostgreSQL hatası yerine kimseyi bulmaz; büyük harfli bir kimlik, lease'lerin ve odaların oyuncuyu bildiği gibi küçük harflerle devam eder. Aksi halde `ApiError("no such player in this game")`. Neden: bir plugin başka bir oyunun oyuncusuna erişmemelidir. Yan etki: çağrı başına bir veritabanı sorgusu.

#### `key_argument(state, index)`
Bir anahtar adı okur ve `data::valid_key` ile kontrol eder, aksi halde `ApiError("invalid_key_name")`.

#### `check_write(result)`
Bir `data::Write` sonucunu hataya çevirir: `VersionConflict` "version_conflict"a, `TooManyKeys` "too_many_keys"e, `NotANumber` "not_a_number"a, `StorageFull` "storage_full"a, `NoPlayer` "player_not_found"a. `Done` geçer.

#### `data_get(state, context)`
`ansekai.data.get(player, key)`. Saklanan değeri veya nil döndürür. İş parçacığının veritabanı bağlantısı üzerinde `data::get_entry` ile tek bir girdi okur.

#### `data_list(state, context)`
`ansekai.data.list(player)`. O oyuncunun her anahtarını ve değerini içeren bir tablo döndürür.

#### `data_set(state, context)`
`ansekai.data.set(player, key, value, version?)`. Değeri JSON olarak okur, metne döker (dump), `data::storable` değilse veya `data::kMaxValueSize`'dan uzunsa ("value_too_large") reddeder. İsteğe bağlı sürümle `data::set_entry` çağırır ve sonucu kontrol eder. Hiçbir şey döndürmez.

#### `data_delete(state, context)`
`ansekai.data.delete(player, key)`. Bir şey silindiyse true döndürür.

#### `data_increment(state, context)`
`ansekai.data.increment(player, key, amount = 1)`. Miktar sonlu olmalıdır ("invalid_amount"). `data::increment_entry` çağırır ve yeni değeri döndürür.

#### `cache_key(state, context, key_index, player)`
(oyun kimliği, oyuncu kimliği veya boş, ad) üçlüsünden bir `cache::Key` kurar. Null oyuncu tüm oyun anlamına gelir; string oyuncu `player_argument` ile kontrol edilir (o fonksiyonun okuyabilmesi için geçici olarak yığına itilir); başka herhangi bir tip "player must be an id" hatası fırlatır.

#### `options_argument(state, index)`
İsteğe bağlı bir seçenekler tablosunu JSON olarak okur; eksikse boş bir nesne verir; nesne olmayan bir değer "options must be a table" hatası fırlatır.

#### `cache_write(options)`
Seçeneklerden bir `cache::Write` kurar: `tier` (varsayılan "memory", `cache::tier_named` ile aranır), `ttl` (tam sayı saniye, 0 ile `cache::kMaxTtlSeconds` arası), `onlyIfAbsent`. Hatalı tier, negatif veya çok büyük ttl ya da tam sayı olmayan ttl "invalid_options" hatası fırlatır.

#### `check_cache(result)`
`NotANumber` "not_a_number"a, `Full` "cache_full"a, `Failed` "cache_unavailable"a. `Exists` ve `Done` geçer.

#### `cache_get(state, context)`
`ansekai.cache.get(name, player?)`. Değeri veya nil döndürür.

#### `cache_set(state, context)`
`ansekai.cache.set(name, value, options?)`. Seçenekler `player`, `tier`, `ttl`, `onlyIfAbsent` içerebilir. Boyutu kontrol eder (`cache::kMaxValueSize`, "value_too_large"), tier için sahibi `cache::owner_of` ile seçer ve `cache::set` çağırır. Yazıldıysa true, `onlyIfAbsent` istenmiş ve anahtar zaten varsa false döndürür.

#### `parameter_text(value, name)`
Bir mail parametresinin değeri, metin olarak. Tam sayının noktası olmaz, boolean `true` ya da `false` olur. Bir tablo ya da nil "the parameter ... must be a text or a number" fırlatır.

#### `mail_send(state, context)`
`ansekai.mail.send(player, { from, template, language, params, key })`. Bir oyuncuya giden maili `game_mail::place` ile, çalışmanın transaction'ı içinde sıraya koyar. `language`, `tr` gibi bir metindir; verilmezse şablonun ilk dili olur. Başka bir seçenek "mail.send takes from, template, language, params and key" fırlatır. True, true ve `already_sent`, ya da false ve neden olmadığının kelimesini döndürür. Bir mail gidemediğinde hiçbir şeyi bozmaz: sebep oyunun loglarında da durur, aynı satır bir çalışmada bir kez. `no_language` için bu bir uyarıdır ve şablon onu kapatabilir. Kelimeler [game_mail rehberindedir](../backend-game-mail/part-2.md#orderhpp-ve-ordercpp-sunucu-kodunun-bir-maili).

#### `cache_delete(state, context)`
`ansekai.cache.delete(name, player?)`. Silindiyse true döndürür.

#### `cache_increment(state, context)`
`ansekai.cache.increment(name, amount = 1, options?)`. Miktar sonlu olmalıdır. Her zaman Disk tier sahibini kullanır. Yeni değeri döndürür.

#### `room_of(state)`
Context'in `RoomLink`'ini döndürür. Yalnızca bir oda varken kaydedilir, bu yüzden işaretçi geçerlidir.

#### `room_players(state)`
`ansekai.room.players()`. Oyuncu kimliklerinin listesini döndürür.

#### `message_argument(state, index)`
Bir mesajı JSON olarak okur; saklanabilir (storable) olmalı ve en fazla `data::kMaxValueSize` olmalıdır, aksi halde "a message is JSON of 12 KB at most" Lua hatası fırlatılır (sınır `data::kMaxValueSize`'dır, 12 * 1024 bayt; hata metni 12 KB der). Dökülmüş (dump) metni döndürür.

#### `counted_message(state, index, players)`
Bir mesajı `message_argument` ile okur ve adım sayaçlarına ekler: bir mesaj ve `size * max(players, 1)` bayt. `kMaxRoomMessages` veya `kMaxRoomBytes` aşılırsa Lua hatası fırlatılır ("a room sends 1000 messages and 4 MB in one step at most"). Neden: sonsuza kadar gönderen bir adım sunucunun yazma belleğini doldururdu.

#### `room_send(state)`
`ansekai.room.send(player, message)`. Mesajı bir oyuncu için sayar, odadan göndermesini ister; oyuncu orada değilse false döndürür.

#### `room_broadcast(state)`
`ansekai.room.broadcast(message)`. Odadaki oyuncu başına bir kez sayılır.

#### `room_kick(state)`
`ansekai.room.kick(player)`. Odanın oyuncuyu atıp atmadığını döndürür.

#### `room_spectate(state)`
`ansekai.room.spectate(player, on?)`. Bir oyuncunun, ilgi yarıçapı olan bir odanın senkronlanan her nesnesini görmesini sağlar, `false` bunu geri alır (`on` verilmezse true'dur). Oyuncunun orada olup olmadığını döndürür.

#### `room_time(state)`
`ansekai.room.time()`. Oda saati, 1970'ten beri geçen saniye.

#### `room_ping(state)`
`ansekai.room.ping(player)`. Saniye cinsinden gidiş-dönüş süresi veya ilk ping geri gelmeden önce nil.

#### `room_close(state)`
`ansekai.room.close(result?)`. Odayı adımdan sonra sonlandırır; sonuç (varsayılan `"null"`) odanın kaydına gider.

#### `rooms_create(state, context)`
`ansekai.rooms.create(name, options?)`. Seçenekler: `lifetime` (tam sayı saniye, aksi halde "invalid_lifetime"), `data`, `players` (string listesi, aksi halde "players must be a list of ids"), `region`. `rooms::open`'a çalıştırmanın biteceği zamanı verir (`give_up`); böylece başka bir sunucudaki oda, çalıştırmadan uzun beklenmez. `rooms::open` çağırır; başarısızlıkta onun hata metnini fırlatır. Yeni oda kimliğini döndürür. Not: buradaki oyuncu kimlikleri bu fonksiyon tarafından oyuna karşı kontrol edilmez (bu `rooms::open` içinde olur: (belirsiz: bu dosyada görünmüyor)).

#### `rooms_add(state, context)`
`ansekai.rooms.add(room, player)`. Oyuncuyu `player_argument` ile kontrol eder, sonra `rooms::add_player` çağırır. Bir boolean döndürür.

#### `rooms_close(state, context)`
`ansekai.rooms.close(room, result?)`. `rooms::close(game, room, "code", result)` çağırır. Bir boolean döndürür.

#### `rooms_list(state, context)`
`ansekai.rooms.list()`. `rooms::open_rooms` içinden `{id, template, players, region}` tablolarının bir listesini döndürür.

#### `realtime_call(context, method, params)`
Realtime modülünü oyun olarak çağırır. Realtime erişim kaydını bir kez okur (`players::find_access_by_id(..., "realtime")`) ve context içinde önbelleğe alır. `realtime::server_call` çağırır, JSON cevabı ayrıştırır ve durum 400 veya daha büyükse onun hata metniyle `ApiError` fırlatır; `path_not_found` bunun istisnasıdır, normal bir gövde olarak döndürülür.

#### `realtime_get(state, context)`
`ansekai.realtime.get(path)`. Düğümün değerini veya nil döndürür.

#### `realtime_list(state, context)`
`ansekai.realtime.list(path = "")`. Yoldan değere bir tablo döndürür.

#### `realtime_set(state, context)`
`ansekai.realtime.set(path, value, version?)`. Hiçbir şey döndürmez.

#### `realtime_delete(state, context)`
`ansekai.realtime.delete(path)`. Cevapta hata yoksa true döndürür.

#### `storage_call(context, method, params, missing_is_nil)`
Storage için aynı fikir: "storage" erişim kaydını tembel okur, `storage::server_call` çağırır, durum 400 veya daha büyükse fırlatır; `missing_is_nil` true iken `file_not_found` istisnadır.

#### `storage_info(state, context)`
`ansekai.storage.info(id)`. Dosya kaydı veya nil.

#### `storage_list(state, context)`
`ansekai.storage.list(playerId?, after?, folder?)`. İsteğe bağlı string argümanlar `playerId`, `after`, `folder` olur. Cevabı tablo olarak döndürür.

#### `storage_read(state, context)`
`ansekai.storage.read(id)`. Önce bilgiyi alır; yoksa nil; `storage::kMaxReadSize` (1 MiB) üzerindeyse "file_too_large" hatası; sonra `storage::find_file` ve `storage::read_bytes`; bir başarısızlık "storage_failed" hatası fırlatır. Baytları Lua string'i olarak döndürür (bir string her baytı tutabilir).

#### `storage_url(state, context)`
`ansekai.storage.url(id, expiresIn?)`. Saniye varsayılanı `storage::kDefaultUrlSeconds` (bir saat); 1 ile `storage::kMaxUrlSeconds` (bir hafta) arasında ve sonlu olmalıdır, aksi halde Lua hatası. İmzalı URL metnini döndürür.

#### `storage_set_access(state, context)`
`ansekai.storage.setAccess(id, access)`. `storage.update` çağırır. Hiçbir şey döndürmez.

#### `storage_delete(state, context)`
`ansekai.storage.delete(id)`. Cevapta hata yoksa true döndürür; eksik bir dosya bulunamadı sayılır (false).

#### `api_call<Function>(state)` (şablon)
Her sunucu çağrısının sarmalayıcısıdır. Adımlar: `context.access` null ise başarısız olur ("data can only be used inside a handler"; kodun üst kısmında olan budur); çağrıyı sayar ve `max_api_calls` aşılırsa başarısız olur ("too many calls in one run"); veritabanının reddettiği bir çağrıdan sonra hiçbirini başlatmaz ("the database refused a call of this run before"): o çağrının etrafındaki bir `pcall` ne yapmış olursa olsun çalışmadan artık hiçbir şey saklanmaz; `give_up` geçtiyse yeni çağrı başlatmaz ("the plugin ran out of time", `timed_out`); ayarlıysa `before_data`'yı bir kez çalıştırır (ve temizler); `Function`'ı çağırır. `ApiError` metniyle bir Lua hatasına dönüşür. `DatabaseError`, `database_failed` işaretini koyar (böylece koddaki bir `pcall` transaction'ın bozulduğunu gizleyemez) ve "the database refused this" mesajını, transaction'ın limitleri bitirdiyse "the database took too long" mesajını verir; `database_problem` nedeni loglar için saklar, `waited_for_data` veritabanının yavaş ya da uzakta olup olmadığını. Son olarak harcanan süreyi hem `deadline`'a hem `waited`'a ekler, böylece veritabanını beklemek kodun 100 ms'sine sayılmaz.

#### `hear_home(context, answer)`
Home'un cevapladığı bir hataya bakar. Home cevap vermediyse, meşgulse ya da veritabanı yoksa veya çok uzun sürdüyse `context.waited_for_data`'yı ayarlar: başka sunucudaki bir oda bunu çağrısının hatası olarak duyar, ama bu kodunun hatası değildir. `push_answer` ve bekleyen her handler için çağrılır.

#### `push_answer(state, answer)`
Home'dan gelen cevaplar için kullanılır. Cevap, `n` (sayı) ve `values` ("1", "2"... değerlere eşleyen harita) içeren bir nesnedir veya `error` içerir. Bir hata (veya nesne olmayan bir şey) `ApiError` fırlatır. `logs` içindeki satırlar, örneğin bir mailin neden gitmediği, bu çalışmanın loglarına girer; her biri bir kez ve `readable_start` ile kesilerek. Sonra `n` değeri iter (eksik veya null nil olarak) ve `n` döndürür.

#### `home_call(state, context)`
Uzak bir odada veri fonksiyonunun yerine geçer. Modül ve ad, closure'ın iki upvalue'sudur. Tüm argümanları JSON'a okur (bütçe `kMaxResultSize`) ve `room->call_home` çağırır. Kod bekleyebiliyorsa (`context.yieldable == state` ve state yield edilebilirse) çağrı bir future döndürebilir: bu durumda, modül `data` ise ve sırayı kimse tutmuyorsa bu coroutine `data_turn`'ü alır; future'ı `context.yielded` içinde saklar ve `lua_yield` yapar. Aksi halde cevap hemen gelir ve `push_answer` onu iter.

#### `plugin_only(state, context)`
Kod bir loop ise Lua hatası fırlatır ("a loop can't use this, it only has start, tick and stop"). `rpc`, `on`, `every` fonksiyonlarını korur.

#### `add_phase(state, phase)`
`start`, `tick`, `stop` için ortak gövde. Yalnızca loop'lar kullanabilir. Argüman bir fonksiyon olmalıdır; bir evreyi iki kez kaydetmek hata verir ("... is there twice"). `references[phase]` içinde bir registry referansı saklar.

#### `add_start`, `add_tick`, `add_stop`
`ansekai.start(fn)`, `ansekai.tick(fn)`, `ansekai.stop(fn)`: kendi adlarıyla `add_phase` çağırırlar.

#### `add_rpc(state)`
`ansekai.rpc(name, fn, options?)`. Yalnızca plugin. `options.public` true ise çağrıya oturum açmış oyuncu olmadan izin verir. Ad `valid_name` kontrolünü geçmelidir; kod incelenirken en çok `kMaxRpcs` rpc ("a plugin has at most 256 rpcs"). Bir `Handler{"rpc", name, public, 0}` iter ve referansı `rpc:<name>` altında saklar.

#### `add_hook(state)`
`ansekai.on(event, fn)`. Bir odada: olay `join`, `leave`, `message` veya `cheat` olmalı, her biri bir kez, olay adı altında saklanır. Bir plugin'de: olay `kHooks` içinde olmalı, aksi halde "there is no hook with this name"; bir `hook` handler'ı olarak ve `hook:<name>` altında saklanır. Loop'lar reddedilir.

#### `add_job(state)`
`ansekai.every(name, seconds, fn)`. Yalnızca plugin. Ad geçerli; saniye `kMinEverySeconds` ile `kMaxEverySeconds` arasında; en fazla `kMaxJobs` job. Saniyeyle (int'e çevrilmiş) bir `job` handler'ı ve `job:<name>` altında bir referans saklar. (Not: hata metni "every 60 seconds at most and every 30 days at least" der, bu tersine yazılmıştır: gerçek kural en az 60 saniye ve en fazla 30 gündür.)

#### `stop_with(state)`
`ansekai.fail(code)`. Kodu doğrular, `context.failure` içinde saklar, sonra "fail: code" Lua hatasını fırlatır. `failure` çalıştırmada ilk kontrol edildiği için koddaki bir `pcall` bunu başarıya çeviremez.

#### `write_log(state)`
`print` ve `ansekai.log`. Tüm argümanları boşlukla birleştirir (`luaL_tolstring` ile), `kMaxLogSize`'a kadar, ve `logs`'a ekler; 20 satır olunca sonraki çağrılar hiçbir şey yapmaz. Satır oluşturulurken sınırlanır, çünkü Luau büyük bir metni her kopya için bir kez tutar; `readable_start` onu metin yapar.

#### `readable_start(text, most)`
Kodun bir metninin, logların, veritabanlarının ve JSON'ın kabul ettiği başı: metin olmayan için `core::readable`, boyut için `core::start_of`.

#### `add_function(state, name, function)`
Bir C fonksiyonu iter ve onu yığının tepesindeki tablonun alanı olarak ayarlar.

#### `add_api(state, context, module, name, function)`
Veri benzeri bir fonksiyonu kaydeder. Normal bir makinede yalnızca `function`'ı ekler. Uzak bir odada, `module` ve `name` upvalue'larıyla `api_call<home_call>`'ın bir closure'ını ekler, böylece çağrı home'a gider. Bu, `add_api` kullanan her gruba uygulanır (data, realtime, storage, cache, mail, rooms), yalnızca Player Data'ya değil; yalnızca `data` ayrıca sıra sarmalayıcısını da alır.

#### `data_busy(state)`
Player Data sırasını başka bir handler tutuyorsa ve bu state bekleyebilen tek handler ise true döndürür. Sıra sarmalayıcısı tarafından kullanılır.

#### `wrap_data_calls(state)`
Uzak bir oda için: yığının tepesindeki tabloda `get`, `list`, `set`, `delete`, `increment` fonksiyonlarının her birini `kTurnWrapper`'dan yapılmış bir sarmalayıcıyla değiştirir (bir kez derlenir, fonksiyon yerel bir static içinde). Sarmalayıcı, `busy()` true olduğu sürece `kTurnMarker` yield eder, sonra gerçek fonksiyonu çağırır. Neden: bir handler home'da Player Data'yı beklerken, diğer handler'lar araya girip okuma veya yazma yapmamalıdır; yoksa onun yazmasını kaçırabilirler.

#### `open_machine(context)`
Bir makine kurar. Sırayla adımlar: `allocate` ile `lua_newstate` (null ise `bad_alloc` fırlatır); context'i saklar; `luaL_openlibs`; `debug`'ı kaldırır; `print`'i log fonksiyonu yapar; `rpc`, `on`, `every`, `start`, `tick`, `stop`, `fail`, `log` ile `ansekai` tablosunu oluşturur; alt tablolar `data` (5 fonksiyon, uzak odalar için sarılmış, salt okunur), `realtime` (4), `storage` (6), `physics` ve `physics2d` (physics modülü tarafından açılır; o modül bellek sayaçlarına işaretçiler de alır), `cache` (4), `mail` (1), `rooms` (4); ve yalnızca oda kodu için `ansekai.room` (`id`, `data`, `players`, `send`, `broadcast`, `kick`, `spectate`, `close`, `time`, `ping`, ayrıca odanın bir replica'sı varsa `state`, bir world'ü varsa `world`, her zaman `sync`) ve odanın history'si varsa `ansekai.history`. Sonra `lua_setglobal "ansekai"`, `luaL_sandbox` (tüm yerleşik kütüphaneleri ve global'leri kilitler) ve `interrupt`'ı kurar. Makineyi bir `Machine` olarak geri verir, yarıda başarısız olan da kapatılır. Her alt tablo elle salt okunur yapılır, çünkü sandbox yalnızca ilk seviyeyi kilitler.

#### `struct Machine`
Luau state'ini tutar ve yıkıcısında `lua_close` çağırır; böylece makine ne olursa olsun (istisnalar dahil) kapatılır. Taşınabilir, kopyalanamaz. `open_machine`, `inspect`, `run` ve `LoopMachineState` tarafından kullanılır.

#### `error_text(state)`
Kodun fırlattığı şeyin metni, ilk `kMaxErrorSize` (2000) baytı ve her zaman UTF-8 (`readable_start`). Bir sayı metnine döner, başka her değer ve boş bir metin "the code failed" olur: bir hatayı okuyan, boş olanı hata yok sayar. Makinenin belleğini kullanmaz: o dolu olabilir ve bir `pcall` dışında onun hatasını hiçbir şey yakalamazdı.

#### `load_code(state, context, name, bytecode, error)`
Yeni bir thread oluşturur, ona kendi global'lerini verir (`luaL_sandboxthread`), kodun üst kısmı için süre sınırlarını ayarlar (`kMaxCodeTime` ve `kMaxTotalTime`, çarpı `kSlowdown`), bytecode'u `=<name>` chunk adıyla yükler ve üst kısmı `lua_pcall` ile çalıştırır. Yükleme veya çalıştırma hatasında mesajı `error` içine koyar (`error_text`) ve null döndürür; makinenin kodun kendisi için belleği yoksa da öyle ("the code needs more memory than it has"); başarıda thread'i döndürür (handler referansları orada yaşar).

#### `struct WaitingHandler`
Home'unu bekleyen uzak oda handler'ı: `reference` (coroutine'i canlı tutan registry referansı), `coroutine`, `answer` (cevabın paylaşılan future'ı), `api_calls` (şimdiye kadar yaptığı çağrılar; böylece sınır adımlar boyunca geçerli kalır).

#### `struct LoopMachineState`
`LoopMachine`'in arkasındaki özel veri: oyunun erişim kaydı, ad, bir `Context`, ondan sonra `Machine` (yazdığı context gitmeden kapansın diye), ana `thread`, yükleme `error`'ı, `waiting` (home'u bekleyen handler'ların vektörü) ve `turn_waiting` (Player Data sırasını bekleyen handler'ların varış sırasına göre bir deque'si). `LoopMachine::State` bundan türer (pimpl deseni; böylece header'ın Luau include'larına ihtiyacı olmaz).

#### `LoopMachine::LoopMachine(access, name, bytecode, room)`
Loop makinesini kurar. Dinlenen (`core::crashes`) bir oyunun kodu yüklenmez, hata bunu söyler (`crashes::kRests`). Değilse erişimi ve adı saklar, physics'e oyun kimliğini söyler, context'i loop olarak işaretler, odayı, loop belleğini (16 MiB) ve API çağrı sınırını (50) ayarlar, makineyi açar ve kodu yükler. Yüklemeden sonra: üst kısım zaman aşımına uğradıysa hata "the top of the code ran out of time"; yükleme sorunsuzsa, oda yoksa ve `tick` evresi yoksa hata "a loop needs ansekai.tick(function(ctx, seconds) ... end)". Çağıranlar `error()` kontrol eder.

#### `LoopMachine::~LoopMachine()`
Makineyi ve kodun dünyalarını oyunun adına (`crashes::Running`) siler: kodun bozduğu bir şey ancak burada ortaya çıkabilir.

#### `LoopMachine::error()`
Yükleme hatasını döndürür (iyiyse boş).

#### `LoopMachine::has(phase)`
Kod o evreyi kaydettiyse true (`references` içine bakar). Yapıcı tarafından da kullanılır.

#### `LoopMachine::waiting()`
Başka bir sunucudaki bir odanın handler'ları home'u beklerken true: bir cevabı ya da Player Data'daki sıralarını. Tick'i olmayan bir oda bunu sorar (`rooms.cpp` içindeki `Host::work`), böylece onlar için adım atar.

#### `LoopMachine::memory()`
Şu an tutulan bayt: Luau'nunki artı physics'inki. Sahipler tarafından bellek ölçümü için kullanılır.

#### `LoopMachine::step(tick)`
Bir adım çalıştırır. Bir `TickResult` döndürür (outcome, code, error, logs, micros, cpu_micros). Kodun sunmadığı bir evre `Done` döndürür ve bir şey yapmaz; yalnızca home'u bekleyen handler'lar devam eder (`waiting`). Kodun üst kısmı başarısız olduysa çalıştırılacak bir şey yoktur, cevap onun hatasıdır.
1. Context'in adım başına sayaçlarını sıfırlar (deadline = şimdi + `tick.budget` çarpı slowdown, give-up = şimdi + 1 s, bir oyuncunun ya da odanın son sözü olan `leave` ve `stop` için + 5 s (`last_word`), waited, bayraklar, api çağrıları, oda sayaçları, failure, logs) ve `access` ile `before_data`'yı ayarlar.
2. `push_arguments`: handler'ı ve `{room veya loop = id/ad, tick, rate}` biçiminde bir context tablosu iter. `join` veya `leave` için oyuncu kimliğini ekler (2 argüman); `message` veya `cheat` için oyuncuyu ve JSON'dan ayrıştırılmış mesajı ekler (3 argüman); aksi halde `seconds` ekler (2 argüman).
3. `settle` (bir lambda), devam ettirilmiş bir coroutine'i bitirir: bekleyen bir home future'ıyla yield ettiyse `waiting`'e gider; sıra işaretiyle yield ettiyse `turn_waiting`'e gider; başka herhangi bir yield hatadır ("a handler can't yield, only the calls of the server wait"); biten bir handler veri sırasını bırakır; adımın ilk hatası saklanır; registry referansı serbest bırakılır. `resume` (başka bir lambda) bir handler ile devam eder ve `settle` çağırır: bir handler'a verilen şey makinenin belleğini kullanır; hiç kalmadıysa o handler biter, sırasını bırakır ve sonrakiler yine kendi sıralarını alır.
4. Uzak bir oda için: önce cevapları hazır olan handler'ları devam ettirir (cevap değerleriyle veya bir hata cevabı için `lua_resumeerror` ile); sonra, sırayı kimse tutmadığı sürece `turn_waiting` içinden en fazla `kTurnsInStep` handler'ı devam ettirir; sonra bu adımın handler'ını kendi coroutine'inde çalıştırır (yalnızca zaten bekleyen handler sayısı `kMaxWaitingHandlers`'tan azsa yield edebilir). Aksi halde (uzak değilse) düz bir `lua_pcall`'dır.
5. Sonucu şu sırayla seçer: `failure` ayarlı (Failed, kodla), `timed_out` (TimedOut; kodun kendi süresi bütçesini aştıysa hata çalıştığı ve sahip olduğu ms'yi söyler, aşmadıysa kalanı beklemeler almıştır: `waited_for_data` ayarlanır ve hata verisini ne kadar beklediğini söyler), `database_failed` (hata `database_problem`: "the database refused a call" ya da "the database took too long, another run may hold the same data"; `waited_for_data` sonuca geçer; sonuç varsayılan Crashed kalır), `LUA_ERRMEM` (OutOfMemory), diğer hata (hata metni, sonuç varsayılan olarak Crashed; `hear_home` ayarladıysa `waited_for_data`), aksi halde Done. `bad_alloc` OutOfMemory verir; diğer istisnalar bir hata metni verir.
6. `access` ve `before_data`'yı temizler, `micros` (süre eksi beklemeler), `cpu_micros` (`usage::cpu::thread_micros` ile thread CPU süresi) hesaplar ve logları dışarı taşır.

#### `ansekai::plugins::compile(source)`
`Luau::compile` çağırır. Luau bir hatayı, ilk baytı sıfır olan ve mesajın izlediği bytecode döndürerek bildirir; bu fonksiyon bunu `{"", message}`'a çevirir. Başarıda `{bytecode, ""}` döndürür. Hatalı kaynak için asla fırlatmaz. `wrap_data_calls` da `kTurnWrapper`'ı derlemek için bunu kullanır ve `rooms/network.cpp` iki yerleşik betiği için kullanır.

#### `ansekai::plugins::inspect(name, bytecode, game_id, account)`
Dinlenen (`core::crashes`) bir oyunun kodu hata verir ve çalışmaz. Kodun yalnızca üst kısmını, `inspecting` işaretli, erişimsiz (veri çağrıları başarısız olur) yeni bir makinede çalıştırır ve kaydettiği handler'ları döndürür. Hatalar: yükleme hatası; "the top of the code ran out of time"; "the top of the code ran out of memory" (bellek 8 MiB'a ulaştığında); ve iki handler'ın türü ve adı aynıysa "<name> is there twice". `game_id`, üst kısımda yapılan dünyaların oyun için sayılması amacıyla physics'e verilir. Çağıran: kaydederken veya yayınlarken `plugins/routes.cpp`.

#### `ansekai::plugins::run(request)`
Tek bir handler'ı yeni bir makinede çalıştırır; geride hiçbir şey kalmaz. Dinlenen (`core::crashes`) bir oyunun kodu çalışmaz (Crashed). Adımlar: yeni `Context` (physics oyun kimliği ayarlı), makineyi aç, kodu yükle. Yükleme başarısız olduysa: hatayla TimedOut veya Crashed. Kod `kind:name` sunmuyorsa: "the code doesn't offer <name>" ile Crashed. Aksi halde `access`'i ayarlar, handler'ı iki argümanla çağırır: bir context tablosu (verilmişse `player`, `plugin`) ve Lua değeri olarak params; `lua_pcall` ile ve bir sonuç bekleyerek. Sonuç sırası: Failed, TimedOut, veritabanı hatası (Crashed), bellek yetersizliği, diğer hata (mesajla Crashed), aksi halde sonuç `read_json` ile okunur ve dökümü 64 KB'ı aşıyorsa Crashed "the result is too large"; değilse Done. `bad_alloc` OutOfMemory verir; diğer istisnalar Crashed verir. Sonra `micros` (beklemeler çıkarılmış), `cpu_micros`, `byte_seconds` (en yüksek bellek çarpı çalıştırmanın sürdüğü saniye; faturalama için) ve `logs` doldurulur.

#### `ansekai::plugins::run_limits()` / `step_limits(phase)` / `write_limits()`
Bir çalıştırmanın (`kRunStatement`, `kRowWait`), bir adımın (`kStepStatement`, `kRowWait`; `leave` ya da `stop` içinde ikisi de `kLastWordWait`) ve başka sunucudaki bir odanın yazmalarının (ikisi de `kWriteWait`) `db::Limits`'i, çarpı `kSlowdown`. Çağıranlar bunları makinenin çevresinde açtıkları `Transaction`'a verir.

### `backend/src/plugins/code_cache.cpp` — derlenmiş kod önbelleği

#### Sabitler
`kServerCode` 128 MB: bütün oyunların derlenmiş kodu birlikte (bir sürüm birkaç kilobayttır, en çok 320 KB). `kEntryCost` 256: bir kaydın kodunun yanında tuttuğu; o da sayılır, böylece çok sayıda minik sürümün bir bedeli olur.

#### `CodeCache::find(key)`
Mutex altında: anahtarı arar, kaydını listenin başına taşır (`splice`, hiçbir şey kopyalanmaz) ve kodu döndürür. Yoksa `nullptr`.

#### `CodeCache::keep(key, code)`
Bütün limitten büyük kod ya da zaten orada olan bir anahtar için hiçbir şey yapmaz (iki thread aynı sürümü aynı anda derleyebilir). Yenisi sığana kadar listenin sonundan kayıt bırakır, sonra onu başa koyar. `places_`'in anahtarları, adresleri hiç değişmeyen liste kayıtlarının içine bakan view'lardır.

#### `CodeCache::bytes()`
Tuttuğu baytlar; kod, anahtarlar ve `kEntryCost` birlikte. Test kullanır.

#### `ansekai::plugins::compiled(key, source)`
Sunucunun tek `CodeCache`'ini tutar (fonksiyon içi static). Önce ona sorar; yoksa `source`'u çağırır, derler ve sonucu saklar. Sorgu ve derleme kilidin dışında çalışır. Derlenmeyen kod saklanmaz. Anahtarlar: `plugin <id> <sürüm>`, `loop <id> <sürüm>`, `room <şablon> <sürüm>` ve başka bir sunucunun odayla gönderdiği kod için `source <sha256>`.

#### `ansekai::plugins::compile_for(database, game_id, source)`
Bir oyunun sahibinin gönderdiğini oyunun adına (`crashes::Running`) derler. Bu sunucuda dinlenen bir oyunun kodu derlenmez, nedenini hata söyler. Plugin'lerin, loop'ların ve odaların yayımlama ve deneme rotaları çağırır.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kSlowdown` | 1 (sanitizer ile 10) | her süre sınırını çarpar |
| `kMaxMemory` | 8 MiB | bir çalıştırmanın belleği, Luau artı physics |
| `kMaxLoopMemory` | 16 MiB | bir loop veya oda makinesinin belleği |
| `kMaxCodeTime` | 100 ms | bir plugin çalıştırmasının ve her kodun üst kısmının kod süresi |
| `kMaxTotalTime` | 5 s | bir plugin çalıştırmasının duvar saati üst sınırı |
| `kMaxLoopTotalTime` | 1 s | tek bir loop adımının duvar saati üst sınırı |
| `kRunStatement` / `kStepStatement` | 3 s / 1 s | bir çalıştırmanın, bir adımın tek veritabanı ifadesi |
| `kRowWait` | 1 s | başka bir çalıştırmanın tuttuğu satırı bekleme |
| `kLastWordTime` / `kLastWordWait` | 5 s / 4 s | bir `leave` ya da `stop`, onun tek ifadesi ya da satırı |
| `kWriteWait` | 4,5 s | uzak bir odanın yazmalarının bir ifadesi ya da satırı |
| `kMaxApiCalls` | 100 | plugin çalıştırması başına sunucu çağrısı |
| `kMaxLoopApiCalls` | 50 | loop adımı başına sunucu çağrısı |
| `kMaxLogs` / `kMaxLogSize` | 20 / 500 bayt | log satırları ve uzunlukları |
| `kMaxResultSize` | 64 KiB | handler sonucu ve JSON okuma bütçesi |
| `kMaxDepth` | 32 | okurken tablo iç içeliği |
| `kMinEverySeconds` / `kMaxEverySeconds` | 60 / 30 gün | job aralığı |
| `kMaxJobs` | 64 | plugin başına job |
| `kMaxRpcs` | 256 | plugin başına rpc, yayımlanırken sayılır |
| `kServerCode` / `kEntryCost` | 128 MB / 256 bayt | sunucunun derlenmiş kodu, bir kaydın bedeli |
| `kMaxRoomMessages` / `kMaxRoomBytes` | 1000 / 4 MiB | adım başına oda gönderimi |
| `kMaxSafeInteger` | 2^53 | integer olarak okunan tam sayılar için sınır |
| `kMaxCodeSize` | 64 | ad ve fail kodu uzunluğu |
| `kTurnsInStep` | 4 | adım başına devam ettirilen sıra bekleyen handler |
| `kMaxWaitingHandlers` | 1024 | bir odanın home'unu bekleyen handler'ları |
| `kHooks` | `player.registered`, `player.signed_in`, `player.verified` | hook adları |
| mesaj boyutu | `data::kMaxValueSize` (hata metni 12 KB der) | tek bir JSON mesajı |

## Dikkat edilmesi gerekenler

- Bytecode yalnızca `compile`'dan gelmelidir. Luau bytecode'u doğrulamaz; yabancı baytları yüklemek güvenli değildir.
- Kodun üst kısmı `access == nullptr` ile çalışır. Üst kısımdaki her `ansekai.data/realtime/storage/cache/rooms` çağrısı başarısız olur. Yalnızca kayıt yapılır.
- `interrupt` kancası çöp toplama sırasında işlem yapamaz; aşımı bir sonraki kontrol yakalar.
- Sunucu çağrılarında geçen süre `deadline`'a geri eklenir, bu yüzden 100 ms yalnızca kod süresidir. Beklemeyi yalnızca 5 s (plugin) veya 1 s (loop) duvar saati üst sınırları sınırlar.
- Sonuç sırası önemlidir: `ansekai.fail`, zaman aşımı ve veritabanı hatası Lua hata durumundan önce belirlenir, bu yüzden plugin kodundaki bir `pcall` onları gizleyemez. `LoopMachine::step` içinde veritabanı hatası yalnızca bir hata metni koyar (sonuç varsayılan Crashed kalır), `run` içinde açıkça Crashed olarak ayarlanır.
- Veri API alt tabloları elle salt okunur yapılır. Yeni bir alt tablo eklerseniz `lua_setreadonly`'yi kendiniz çağırın, çünkü `luaL_sandbox` yalnızca ilk seviyeyi kilitler.
- `api_call` çağrıları çalıştırma başına sayar; uzak bir handler'ın sayısı `WaitingHandler::api_calls` içinde saklanır, böylece yield etmek onu sıfırlamaz.
- Uzak odalarda yalnızca `context.yieldable` içindeki tek coroutine yield edebilir. Kendi başına yield eden plugin kodu "a handler can't yield..." hatasını alır.
- `data_turn` sıralaması: home'u `data` üzerinde bekleyen ilk handler sırayı tutar; diğerleri `turn_waiting` içinde bekler ve sırayla, adım başına en fazla `kTurnsInStep` olacak şekilde devam ettirilir.
- `kTurnWrapper` bir kez derlenir (fonksiyon yerel bir static) ve her uzak oda makinesi için kullanılır.
- `player_argument` çağrı başına bir veritabanı sorgusu gerektirir.
- `add_job` hata metni aralık sınırlarını tersine söyler (bkz. ilgili girdi).
- `read_json` boş bir Lua tablosunu nesneye değil, boş bir diziye çevirir.
- Bellek, Luau ile physics'i birlikte sayar; `allocate`, `physics->bytes` değerini içerir.
- `Context` ham işaretçiler tutar (`access`, `before_data`, `room`); bunlar adımdan uzun yaşamalıdır. `LoopMachine::step` sonunda `access` ve `before_data`'yı temizler.

## Nasıl değiştirilir

1. Yeni bir sunucu API fonksiyonu eklemek için (örneğin `ansekai.data.exists`): `vm.cpp` içinde diğer `data_*` fonksiyonlarının yanına `int data_exists(lua_State *state, Context &context)` fonksiyonunu yazın, kullanıcı hataları için `ApiError` fırlatın, sonra `open_machine` içinde `data` tablosunda `lua_setreadonly`'den önce `add_api(state, context, "data", "exists", api_call<data_exists>)` ile kaydedin. Bir Player Data fonksiyonuysa `wrap_data_calls` içindeki uzak oda sarmalayıcı listesini ve home'un `call_home` içinde modülü ve adı anlaması gerektiğini unutmayın.
2. Yeni bir API grubu (yeni bir alt tablo) eklemek için: `lua_createtable` ile tabloyu oluşturun, `add_api` ile fonksiyonları ekleyin, `lua_setreadonly(state, -1, 1)` çağırın, sonra `open_machine` içinde `lua_setglobal(state, "ansekai")`'dan önce `lua_setfield(state, -2, "name")` yapın.
3. Yeni bir hook adı eklemek için: onu `kHooks` içine ekleyin ve onu tetikleyen kodun (`plugins/routes.cpp` içindeki `fire`) aynı adı kullanmasını sağlayın.
4. Yeni bir oda olayı eklemek için: `add_hook`'un oda dalındaki izin verilen adları genişletin ve olay bir oyuncu veya mesaj alıyorsa `LoopMachine::step` içinde `push_arguments`'taki iki `tick.phase` kontrolünü genişletin. Rooms modülü, o evreyle `Tick` üretmelidir.
5. Bir sınırı değiştirmek için: `vm.cpp`'nin en üstündeki sabiti düzenleyin. Lua hata mesajlarının metinlerini ve bundan söz eden Docs'u kontrol edin ve plugin testlerini yeniden çalıştırın.
