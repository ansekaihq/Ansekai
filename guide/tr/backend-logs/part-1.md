# backend-logs — bölüm 1: log tutucu (logs.hpp ve logs.cpp)

## Bu bölüm nedir

Ansekai bir oyun backend'idir (arka uç): oyun stüdyolarının hesaplar, odalar, script'ler ve veri için kullandığı bir sunucu. Geliştiriciler **plugin** (bir hook'ta veya zamanlayıcıda sunucuda çalışan küçük Luau script'leri), **loop** (bir takvime göre tekrar tekrar çalışan script'ler) ve **room** (bir oda **şablonundan** (template) üretilen canlı maç örnekleri) yazar. Bu kodlar `print` çağırdığında ya da çöktüğünde, olanı birinin okuyabilmesi gerekir. Bu modül o yerdir. Oyun başına kısa metin satırlarını saklar ve en yenilerini yönetim paneline geri verir.

Bir satırın oyun kimliği (game id), bir adı (plugin, loop veya oda şablonu adı), bir "failed" bayrağı (kodu durduran bir hataysa true) ve bir mesajı vardır. Modül ayrıca dördüncü bir tür tutar: **cheat** (hile) raporları. Bunlar, hile önleme sisteminin şüpheli bir şey gördüğü odalardan gelen satırlardır. Her cheat satırı, mesajın içinde tek bir JSON metnidir.

İki depolama arka ucu (back end) vardır. **ScyllaDB** (ayrı, çoğaltmalı (replicated) ve isteğe bağlı bir veritabanı) açıksa satırlar oraya gider ve 30 gün sonra kendiliğinden silinir. Açık değilse sunucu satırları kendi PostgreSQL veritabanında (`db::Database` sınıfı), kaynak başına bir tabloda tutar ve elle budar: oyun başına kaynak başına en fazla 500 satır; 30 günden eski her şey bir süpürme (sweep) ile silinir. Satırlar "bir yardımdır, veri değildir": ScyllaDB kapalıysa satırlar atılır ve `write` bunu çağırana `false` ile bildirir.

## Baştan sona nasıl çalışır

```
plugin / loop / room code prints
        |
        v
 caller collects std::vector<Line> in memory (rooms: under a mutex)
        |
        v
 logs::write(database, "plugin"|"loop"|"room"|"cheat", lines)
        |-- clean every name and message with readable()  (only valid UTF-8, no zero byte)
        |-- ScyllaDB on?  -> one INSERT per line into game_logs, partition = (game, source, day)
        |-- ScyllaDB off? -> INSERT into <source>_logs, then keep only the newest 500 per game
        v
 panel / MCP asks logs::recent(database, source, game_id)
        |-- ScyllaDB on?  -> read day by day, today backwards, up to 30 days, up to 100 lines
        |-- ScyllaDB off? -> SELECT ... ORDER BY id DESC LIMIT 100
        v
 JSON array, newest first: {name, failed, message, at}

 main.cpp tick loop (every guest-sweep interval) -> logs::sweep(): delete rows older than 30 days (PostgreSQL only)
```

Çağıranlar (grep ile bulundu): `src/loops/loops.cpp` ("loop" satırlarını yazar, panel için okur), `src/plugins/routes.cpp` ("plugin" satırlarını yazar, "kuyruk doluydu" bildirimi dahil; okur), `src/rooms/network.cpp` ve `src/rooms/rooms.cpp` ("room" ve "cheat" satırlarını yazar; rooms bunları `logs_` ve `cheats_` içinde tutar ve `flush_logs` ile boşaltır), `src/rooms/routes.cpp` ("room" ve "cheat" okur), `src/mcp/mcp.cpp` (uzak MCP aracı için satırları okur) ve `src/main.cpp` (`sweep` çağırır).

## Dosyalar

### `backend/include/ansekai/logs/logs.hpp` — herkese açık arayüz

Başlık dosyası `ansekai/db/database.hpp` (PostgreSQL sarmalayıcısı (wrapper)), `nlohmann/json.hpp` (JSON türü), `<string>` ve `<vector>` dosyalarını içerir. Her şey `ansekai::logs` isim alanında (namespace) bulunur. (`std::string_view` kullanır ama `<string_view>` dosyasını kendisi include etmez; diğer include'lar üzerinden alır.)

#### `struct Line`
Saklanacak tek bir log satırı. Alanlar:
- `game_id` (string): satırın ait olduğu oyunun UUID'si.
- `name` (string): plugin, loop veya oda şablonu adı.
- `failed` (bool, varsayılan false): kodu durduran bir hataysa true.
- `message` (string): metin.
Yukarıda sayılan her yazıcı tarafından kullanılır. Düz bir veri taşıyıcısıdır, yan etkisi yoktur. Örnek: `Line{"d73e...", "welcome_plugin", false, "hello"}`.

#### `bool write(db::Database &database, std::string_view source, const std::vector<Line> &lines)`
Satırları saklar. `source` değeri `"plugin"`, `"loop"`, `"room"` veya `"cheat"` olur. Tüm satırlar tutulduysa true, ScyllaDB bazılarını reddettiyse false döner. PostgreSQL yolunda her zaman true döner. Burada bildirilir, `logs.cpp` içinde tanımlanır. Çağıranlar: loops, plugin route'ları, room network ve rooms kodu. Loops gibi çağıranlar, dönen değeri daha sonra yeniden deneyip denemeyeceklerine karar vermek için kullanır ("Isıran şeyler" bölümüne bakın).

#### `nlohmann::json recent(db::Database &database, std::string_view source, const std::string &game_id)`
Bir oyunun bir kaynaktaki en yeni satırlarını, en yeni başta olacak şekilde JSON dizisi olarak döndürür. Her öğede `name`, `failed`, `message`, `at` (UTC cinsinden ISO zaman) bulunur. En fazla 100 satır.

#### `void sweep(db::Database &database)`
Bu sunucunun 30 günden eski satırlarını dört PostgreSQL tablosundan siler. Gereklidir, çünkü yazdırmayı bırakan bir oyun aksi halde son 500 satırını sonsuza kadar tutardı (500 sınırı yalnızca bir şey yazıldığında uygulanır).

### `backend/src/logs/logs.cpp` — gerçekleştirim

Dosya `using` satırlarıyla (`Database`, `Line`, `json`) başlar, sonra üç sabit gelir, sonra özel yardımcıların bulunduğu isimsiz bir namespace, sonra üç herkese açık fonksiyon.

#### Sabitler `kKeptLines`, `kShownLines`, `kDaysBack`
Aşağıdaki sabitler tablosuna bakın. Dosyaya özeldirler (.cpp içinde global kapsamda `constexpr`).

#### `std::string day_of(std::chrono::system_clock::time_point time)` (özel)
Bir zamanı UTC'de `YYYY-MM-DD` metnine çevirir: tam günlere yuvarlar ve `std::format` ile biçimlendirir. ScyllaDB bölüm anahtarı (partition key) `day` için kullanılır; hem yazarken (bugün) hem okurken (bugün eksi N gün).

#### `std::string_view table_of(std::string_view source)` (özel)
Kaynağı bir PostgreSQL tablosuna eşler: `loop` -> `loop_logs`, `room` -> `room_logs`, `cheat` -> `cheat_logs`, geri kalan her şey (`plugin` dahil) -> `plugin_logs`. Bilinmeyen bir kaynak sessizce plugin anlamına gelir. Sonuç SQL metnine yapıştırılır, bu yüzden her zaman bu sabit adlardan biri olmalıdır (öyledir: girdiyi asla geri yansıtmaz).

#### `std::string_view name_column(std::string_view source)` (özel)
Ad sütunu tabloya göre değişir: loop'lar için `loop_name`, room ve cheat'ler için `template_name`, geri kalan her şey için `plugin`. Gereklidir, çünkü eski tablolar farklı zamanlarda farklı sütun adlarıyla yapılmıştı. (`loop_logs` tablosu bu parçadaki dosyalarda oluşturulmaz; `loop_name` sütunuyla `backend/migrations/016_loops.sql` dosyasından gelir.)

#### `std::size_t letter_size(std::string_view text, std::size_t index)` (özel)
`index` konumundaki baytlara bakar ve oradaki UTF-8 harfinin kaç bayt tuttuğunu (1 ile 4) söyler; baytlar geçerli bir harf değilse 0 döner. Şunları denetler: ilk bayt örüntüsü, yeterli bayt kalıp kalmadığı, sonraki her baytın `10` bitleriyle başlayıp başlamadığı, harfin "overlong" biçimde olup olmadığı (gerekenden fazla baytla kodlanmış, `kSmallest` tablosuyla denetlenir), U+10FFFF üstünde olmadığı ve bir vekil (surrogate) olmadığı (U+D800 ile U+DFFF). Saf bir fonksiyondur, yan etkisi yoktur.

#### `std::string readable(std::string_view text)` (özel)
Her türlü baytı saklamak için güvenli hale getirir. Kod her şeyi yazdırabilir ve bir boyut sınırında kesilen mesaj yarım bir harfle bitebilir. Veritabanları yalnızca sıfır bayt içermeyen UTF-8 metni kabul eder. Tek bir kötü satır reddedilseydi, her boşaltmada yeniden denenir ve arkasındaki satırları tıkardı. Bu yüzden her geçersiz bayt ve her `\0`, Unicode yerine koyma işaretiyle (baytlar `EF BF BD`, soru işaretli elmas olarak görünür) değiştirilir. Metinde `letter_size` ile harf harf ilerler. Örnek: `"ab" 0xC3` baytları (kesik bir harf) `ab` artı bir yerine koyma işareti olur. Not: bir kötü bayt bir işaret verir, bu yüzden uzun bir çöp yığını büyür (1 bayt 3 olur).

#### `std::string iso_time(int64_t milliseconds)` (özel)
Epoch milisaniyesini `YYYY-MM-DDTHH:MM:SSZ` metnine çevirir (yalnızca saniye, milisaniyeler atılır). ScyllaDB yolunda `recent` tarafından kullanılır; orada `toTimestamp(at)` milisaniye döndürür.

#### `bool ansekai::logs::write(Database &database, std::string_view source, const std::vector<Line> &given)`
Adımlar:
1. Satırları kopyala ve her `name` ile `message` üzerinde `readable` çalıştır.
2. `ansekai::scylla::enabled()` ise: bugünün `day` değerini hesapla; her satır için `INSERT INTO game_logs (game, source, day, at, name, failed, message) VALUES (?, ?, ?, now(), ?, ?, ?)` çalıştır; `at` değerini ScyllaDB'nin `now()` fonksiyonu verir (zamana göre sıralanan, zaman tabanlı bir UUID). Oyun kimliği `ansekai::scylla::Uuid` olarak geçirilir. Herhangi bir insert değer döndürmezse (başarısız olursa) `kept` false olur, ama döngü sürer, böylece bir hata sonraki satırları durdurmaz. `kept` döndürülür. `database` argümanı bu yolda kullanılmaz.
3. Aksi halde (PostgreSQL): tek bir insert metni kur: `INSERT INTO <table> (game_id, <namecol>, failed, message) SELECT id, $2, $3, $4 FROM games WHERE id = $1`. `games` tablosundan seçmek, silinmiş bir oyunun hiçbir şey eklememesini sağlar; böylece ölü bir oyunun satırları birikmez (ve foreign key (yabancı anahtar) hata vermez). Her satır bir `database.query` çağrısıdır; `failed` "true"/"false" metni olarak geçirilir.
4. Bu çağrıda satır alan her oyun için bir budama sorgusu çalıştır: o oyunun, en yeniden başlayarak sıralandığında 500. ofsetteki `id` değerinden küçük `id`'li satırlarını sil. Bu, en yeni 500'ü tutar. (Bir oyunun 500 veya daha az satırı varsa alt sorgu hiçbir şey döndürmez, karşılaştırma NULL olur ve hiçbir şey silinmez.)
5. true döndürür.
Yan etkiler: veritabanı veya ScyllaDB yazmaları. `database.query` ne fırlatırsa (throw) onu fırlatabilir (loops gibi çağıranlar bunu try/catch ile sarar). İşlemsel (transactional) değildir: insert'ler ve budama ayrı ifadelerdir.

#### `json ansekai::logs::recent(Database &database, std::string_view source, const std::string &game_id)`
En yeni satırların dizisini kurar.
- ScyllaDB yolu: bugünden geriye doğru, her seferinde bir gün, en fazla `kDaysBack` gün yürü; 100 satır toplanınca dur. Her okuma `SELECT name, failed, message, toTimestamp(at) FROM game_logs WHERE game = ? AND source = ? AND day = ? LIMIT n` şeklindedir; n hâlâ eksik olan sayıdır. Tablo `at DESC` ile kümelendiği (clustered) için her gün en yeni başta gelir ve günler de en yeni başta gider; böylece bütün liste en yeni başta olur. Bir sorgu başarısız olursa (`!rows`) döngü durur ve o ana kadar bulunanlar döndürülür. Sessiz bir oyun için 30'a kadar küçük okuma gerekir. Her satır `{name, failed (text "true"), message, at}` olur; eksik değerler boş metin, eksik zaman "0" olur.
- PostgreSQL yolu: tek bir `SELECT <namecol>, failed, message, to_char(created_at AT TIME ZONE 'UTC', ...) FROM <table> WHERE game_id = $1 ORDER BY id DESC LIMIT $2`. Boolean metin biçiminde `"t"` olarak gelir, bu yüzden `failed` değeri `*row[1] == "t"` ile bulunur. Kod sütunlara doğrudan erişir (`*row[0]`), yani hiçbir zaman NULL olmadıklarına güvenir (tablolar bunları NOT NULL olarak tanımlar).
Çağıranlar: loops (panel), plugin route'ları, room route'ları (iki kez: "room" ve "cheat"), MCP.

#### `void ansekai::logs::sweep(Database &database)`
`plugin`, `loop`, `room`, `cheat` her biri için 30 değeriyle `DELETE FROM <table> WHERE created_at < now() - make_interval(days => $1)` çalıştırır. Her sunucuda çalışır, ScyllaDB açık olanlarda da (o zaman zararsızdır: tablolar boştur ya da kullanılmaz). `src/main.cpp` içindeki periyodik tick'ten, "old logs" adımında, guest sweep ile birlikte ve `tick_step` ile sarılmış olarak çağrılır.

### Bu parçanın dışındaki ilgili dosyalar (yalnızca bağlam için okunur)
- `backend/cql/002_logs.cql`, `game_logs` ScyllaDB tablosunu oluşturur: birincil anahtar `((game, source, day), at)`, `at` azalan sırada `timeuuid`, TTL 2592000 saniye (30 gün) ve bir günlük zaman penceresi sıkıştırması (time-window compaction); böylece tüm günler tek seferde atılır. Yorumu source için "plugin or loop" der, ama kod buraya "room" ve "cheat" de yazar.
- `backend/migrations/015_plugins.sql` (`plugin_logs`), `016_loops.sql` (`loop_logs`), `038_room_logs.sql` (`room_logs`) ve `156_cheat_logs.sql` (`cheat_logs`) PostgreSQL tablolarını tanımlar: `id BIGSERIAL`, `ON DELETE CASCADE` ile `game_id`, ad sütunu, `failed`, `message`, `created_at` ve `(game_id, id DESC)` üzerinde bir indeks.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kKeptLines` | 500 | ScyllaDB'siz bir sunucuda oyun başına kaynak başına tutulan satır sayısı. |
| `kShownLines` | 100 | `recent` fonksiyonunun döndürdüğü en çok satır. |
| `kDaysBack` | 30 | "Yeni" sayılan gün sayısı ve `sweep` fonksiyonunun sildiği yaş; ScyllaDB TTL'i olan 2592000 sn'ye eşittir. |
| yerine koyma işareti | `EF BF BD` baytları | `readable` fonksiyonunun kötü baytların ve sıfır baytların yerine koyduğu şey. |
| `kSmallest` | {0, 0, 0x80, 0x800, 0x10000} | UTF-8 uzunluğu başına izin verilen en küçük kod noktası (overlong biçimleri reddeder). |
| kaynaklar | plugin, loop, room, cheat | `source` değerinin alabileceği değerler; diğerleri plugin tablosuna düşer. |

## Isıran şeyler

- `kDaysBack` içindeki 30 ile `002_logs.cql` içindeki TTL iki ayrı yerdedir; ikisini birlikte değiştirin.
- `write` fonksiyonunun false dönmesi "bazı satırlar ScyllaDB'de kayboldu" demektir. Ne yapılacağına çağıranlar karar verir (loops bir `kept` bayrağı tutar). Bazı çağıranlar sonucu yok sayar (rooms, plugin kuyruk bildirimi).
- Kullanıcı girdisini asla tablo adlarına `source` olarak geçirmeyin: `table_of` ve `name_column` yalnızca sabit metinler döndürdükleri için güvenlidir.
- 500'lük budama yalnızca yazma sırasında olur, bu yüzden sessizleşen bir oyunu temizleyen şey yaş süpürmesidir.
- ScyllaDB'de `LIMIT`, `std::format` ile sorgu metnine gömülür; bu bizim hesapladığımız bir sayıdır, kullanıcı girdisi değildir.
- `readable` baytları değiştirdiğinde metin uzar; mesaj uzunluğu sınırları çağıran tarafından önceden uygulanmalıdır ve biraz aşılabilir.
- Çok ifadeli, atomik olmayan iş: insert ile budama arasında olan bir çökme yalnızca budamayı geciktirir.
- Silinmiş bir oyunun satırları PostgreSQL'de sessizce atılır (`SELECT ... FROM games` hilesi), ama ScyllaDB'de yine de yazılır (denetim yok) ve 30 gün sonra kendiliğinden silinir.
- Sessiz bir oyun için ScyllaDB'de `recent` 30'a kadar sıralı okuma yapar; sık çalışan (hot) bir yolda çağırmayın.
- Rooms satırları bir mutex altında yazar ve tick'ten boşaltır; o kilit tutulurken `write` çağırmayın (`rooms.cpp` kalıbı önce al sonra yaz: `take_logs` / `take_cheats`).

## Nasıl değiştirilir

1. **Yeni bir log kaynağı ekleme (örneğin "job")**: tablosunu yeni bir migration'da ekleyin (eski olanı asla düzenlemeyin; sıradaki numarayı kullanın), `plugin_logs` ile aynı sütunlarla; `logs.cpp` içindeki `table_of` ve `name_column` fonksiyonlarına ekleyin; `sweep` içindeki listeye ekleyin; ScyllaDB yolu değişiklik gerektirmez, çünkü `source` yalnızca bir sütun değeridir. `002_logs.cql` içindeki yorumu, gerekirse yalnızca yeni bir CQL dosyasında güncelleyin.
2. **Satırların ne kadar yaşayacağını değiştirme**: `logs.cpp` içindeki `kDaysBack` değerini ve yeni bir CQL değişikliğinde `default_time_to_live` değerini değiştirin (mevcut dosya bir kez çalıştıktan sonra düzenlenmemelidir).
3. **Panelin gösterdiği ya da bir sunucunun tuttuğu satır sayısını değiştirme**: `kShownLines` veya `kKeptLines` değerini düzenleyin. Panelin ve MCP'nin sonucu olduğu gibi kullandığını unutmayın.
4. **Bir satıra alan ekleme** (örneğin bir seviye): `logs.hpp` içindeki `Line` yapısına ekleyin, yeni bir SQL migration'ında bir sütun ve yeni bir CQL `ALTER` ekleyin, INSERT ifadelerini, SELECT listelerini ve `recent` içinde kurulan JSON'u genişletin, sonra her çağıranda doldurun (`loops.cpp`, `plugins/routes.cpp`, `rooms/network.cpp`, `rooms/rooms.cpp`).
5. **Daha sıkı metin temizliği**: `readable` fonksiyonunu değiştirin (örneğin kontrol karakterlerini de atmak için); çıktının `\0` içermeyen geçerli UTF-8 olması kuralını koruyun.
