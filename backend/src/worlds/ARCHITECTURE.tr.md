# backend-worlds — mimari

English version: [ARCHITECTURE.md](ARCHITECTURE.md). Fonksiyon fonksiyon okuma yardımı: [../../../guide/tr/backend-worlds/README.md](../../../guide/tr/backend-worlds/README.md) ve [part-1.md](../../../guide/tr/backend-worlds/part-1.md).

**Ansekai**, C++ ile yazılmış bir oyun backend'idir. **Tsunagi**, io_uring tabanlı ağ motorudur. **Kura**, nesne deposudur. **main** = hesap veritabanı olan merkez sunucu, **node** = filodaki diğer sunucular, **home** = bir oyunu çalıştıran node, **room** = çalışan tek bir maç, **plugin** = Luau sunucu betiği, **Sync** = isteğe bağlı AnsekaiSync özelliği. **World** (dünya), bir seviyenin hareketsiz çarpışma yapısı ile birkaç hareketli nesnedir; tek bir `AWLD` dosyasındadır. Jolt, C++ fizik kütüphanesidir.

## 1. Parçalar ve birbirleriyle konuşmaları

```
 dışa aktarıcı / panel
      |  HTTP
      v
 routes.cpp --parse/build--> file.cpp (parse, write, object_name)
      |   \--build/shared--> shapes.cpp (Built, önbellek) --kullanır--> plugins::physics (Jolt başlatma, Host/Paying)
      |   \--put/get--> storage (Kura) ; veritabanı (worlds, world_versions, storage_trash)
      v
 rooms.cpp --shared(game,hash)--> shapes.cpp --> Built (paylaşılan, salt okunur)
      |
      +--make_unique--> RoomWorld (room_world.cpp) <-- plugins/physics.cpp (Luau)
                                                   <-- rooms/sync.cpp (hile denetimi, sahiplik)
```

- `worlds.hpp`: limitler, tipler, `parse`, `write`, `object_name`, `add_routes`.
- `shapes.hpp`: `Built` (opak), `build`, `shared`, `add_bodies`, `add_objects`, `total_memory`.
- `room_world.hpp`: `RoomWorld`, `CastShape`, `Hit`, `ObjectState` (Jolt, pimpl `State` arkasında gizli).
- `rooms/network.cpp`, node'lar arasında dünya dosyasını sunmak ve almak için `object_name` ve `kMaxFileSize` kullanır.

## 2. Ana veri akışları

Dışa aktarıcıdan yükleme:

```
Dışa aktarıcı --POST /api/worlds/ticket--> main: upload_ticket()
         <-- {url, ticket, maxSize} (url boş = bu sunucu home)
Dışa aktarıcı --POST <home>/api/worlds/upload?name&engine, X-Ansekai-Ticket--> open_upload()
   bilet, name, engine, boyut, <=4 yükleme ve oyunun tek yüklemesi denetimi  -> Upload (baytları toplar)
   Upload::finish() -> blocking havuz (worlds:<oyun> şeridi, game:<oyun> grubu) -> keep()
   keep_upload(): oyun durdu mu? 423/403 -> saatte 120? 429 -> sha256 özeti
      yeni özet? -> storage::reserve: boş disk (507), oyun baytı <= 512 MB (413)
      parse -> build (400 invalid_world)
      storage_trash satırı (1 gün sonra) -> baytlar bu boyutta depoda mı? yoksa put_object
      add_version, bir transaction (oyun satırı FOR UPDATE): dünya satırı / sürüm numarası / world_versions satırı
        / çöp satırını sil / eski sürümleri buda
   -> 201 {world, version} veya {unchanged:true}
```

Panelden kayıt: `save_world` base64'ü çözer (en çok 512 KB) ve `keep_upload(..., "panel", ...)` çağırır.

Oda açılışı:

```
rooms.cpp: dünya özeti belli ve node home ise
  -> shared(game, hash)
       kilit: `made` içinde canlı varsa onu ver : `making` future'ını bekle : promise kaydet
       üretici: bayt (fetch() veya storage::get_object) -> sha256 == hash? -> parse -> build
       keep(): oyun burada 256 MB'ın, sunucu toplamının altında mı? -> `made` (zayıf) ve `kept` (son 8)
       promise'i tamamla
  -> RoomWorld(Built): Jolt sistemi, add_bodies, add_objects, OptimizeBroadPhase
oda döngüsü: step(seconds), cast/raycast/touching/hold/let_go/place/move_to/put_player...
```

## 3. Durum ve nerede durduğu

| Durum | Nerede | Ömrü |
|---|---|---|
| `worlds`, `world_versions` satırları | veritabanı (`migrations/150_worlds.sql`) | kalıcı |
| dünya dosyası `worlds/<game>/<hash>` | Kura | son sürüm silinince çöp süpürmesine kadar |
| `storage_trash` satırı | veritabanı | yükleme sırasında geçici koruma; ayrıca `world_file_gone` tetikleyicisi yazar |
| `Built` şekilleri | süreç belleği, önbellek (`made` zayıf, `kept` 8 güçlü) | bir oda kullanırken, artı son 8 |
| `RoomWorld::State` | süreç belleği, odaya ait | oda ömrü |
| yerel bilet anahtarı | süreç belleği (`local_key`) | yeniden başlatmaya kadar |
| `uploads` (yüklemesi süren oyunlar) | bellekte `uploads_mutex` altında bir küme | yükleme süresince |
| bir oyunun bir saatteki yüklemeleri | `keep_upload` içinde `static limits::Limiter` | yeniden başlatınca kaybolur |
| bir yüklemenin ayrılmış baytları | `storage::Reservation` | sürüm satırını alana kadar |

## 4. Veritabanı

Tek migration: `150_worlds.sql`. `worlds` (oyun ve ad başına benzersiz, engine `panel`/`unity`/`godot`, `version` = en yeni), `world_versions` (hash, size, bodies, triangles, source JSON; birincil anahtar dünya ve sürüm), `(game_id, hash)` indeksi ve son sürüm satırı silinince dosyayı `storage_trash`'e gönderen `world_file_gone` fonksiyonu/tetikleyicisi. Migration'lar yalnızca eklenir: değişiklik yeni numara ister.

## 5. Thread'ler ve kilitler

- JSON rotaları thread havuzunda `RouteMode::Blocking` olarak çalışır (veritabanı kullanırlar).
- Yükleme: baytlar ağ döngüsüne gelir; `finish`, `keep()`'i blocking havuza, `game:<oyun>` grubunun `worlds:<oyun>` şeridine verir; bir oyunun yüklemeleri tek sırada bekler ve oyununun thread payından gider. Cevap döngüye geri gönderilir. Havuz reddederse meşgul cevabı döner.
- `keep_upload` ve `create_world`, 20 dünya limitini ve sürüm numaralarını doğru tutmak için oyun satırını kilitler (`FOR UPDATE`).
- Şekil önbelleği: üç haritanın çevresinde tek mutex. Üretim kilidin dışında, aynı anda iki thread'de yapılır (`kBuildsAtOnce`, bir semaphore); bekleyenler paylaşılan future kullanır.
- `Built` değişmezdir ve birçok oda thread'i aynı anda okur.
- `RoomWorld` kilitsizdir (kilitsiz Jolt arayüzleri) ve yalnızca kendi odasının thread'inden kullanılmalıdır.
- Bellek sayımı: Jolt ayırmalarının çevresindeki `Paying` kapsamı, odanın `Host`'una (paylaşılan şekiller için `worlds_host()`) yazar. `host`, `State`'in ilk üyesidir, bu yüzden en son yok edilir.

## 6. Nasıl bozulur, nasıl toparlanır

- Bozuk dosya: `parse` veya `build` hatası, 400 `invalid_world`; hiçbir şey saklanmaz.
- Yükleme sırasında çökme: `storage_trash` satırı (1 gün sonra) `put_object`'ten önce yazıldığı için artık dosya sonra süpürülür.
- Süpürme eski bir sürümün baytlarını çıkarırken aynı dosya yeniden gelir: yükleme çöp satırını bekler, depoya sorar ve baytları yeniden getirir. Bir sürüm baytları olmadan asla satırını almaz.
- `put_object` başarısız: 500 `storage_failed`.
- Oda açılırken dosya yok veya bozuk: `shared` hata döner (varsayılan "the file of the world is missing"); hatalar önbelleğe alınmaz; oda başlamaz (`world_unavailable`).
- Bir odanın adımı en çok 200 ms sürer (`kMaxStepTime`), sonra temaslarının kalanı atlanır ve `late()` bunu söyler. Üst üste beş tanesi odayı "the world of the room takes too long to move" ile bitirir.
- Şekiller çok büyük: `kMaxShapeMemory` hatası; `std::bad_alloc`, "its shapes don't fit in memory" olur.
- Oda açılırken bellek kalmadı: önce hiçbir odanın tutmadığı sürümler gider; oyunun açık odaları 256 MB tutuyorsa ya da sunucu toplamına ulaştıysa oda `world_unavailable` alır, nedeni sunucunun logundadır.
- Bilet alındıktan sonra oyun kilitlendi ya da hesabı askıya alındı: 423 `game_locked` ya da 403 `account_suspended`, dosyaya bakılmaz.
- `keep()` içindeki istisnalar 500 `server_error` olur.
- Aynı baytlar yine yüklenirse: `{unchanged: true}`.

## 7. Güvenlik sınırları

- Dışa aktarıcıya hiç güvenmez: bilet denetlenir (HMAC, süre, amaç), sonra dosyanın tamamı yeniden parse ve build edilir.
- Biletler: yerel `world.<user>.<game>.<until>.<hmac>` veya amacı `world_upload` olan member bileti; böylece bir deploy key'e panel bileti verilmez.
- Panel rotaları `panel_game` kullanır: giriş yapılmış, UUID, oyunun sahibi; değilse 404 (başka oyunları belli etmez).
- Dosya denetimleri: her sayı sonlu ve aralıkta, `[]` yerine `find`, taşmaya dayanıklı part sınırları, body, boyut ve ad limitleri, ayrıca bütün gövdelerin üçgen, köşe, hull noktası ve örneklerinin toplam limitleri; bunlar verileri okunmadan önce sayılır.
- Saklanan dosya sha256 ile adreslenir; `shared` özeti yeniden denetler.
- Kilitli (motor) dünyalar panelden kaydedilemez; panel dünyaları dışa aktarımı reddeder.

## 8. Performans limitleri

32 MB dosya, 16384 body, 256 nesne; bütün body'lerde 2.000.000 üçgen, 6.000.000 köşe, 1.000.000 hull noktası ve 16,8 milyon örnek; oyun başına 20 dünya ve 512 MB, sunucu başına aynı anda 4, bir oyunun 1 yüklemesi, bir oyunun saatte 120 yüklemesi, 30 sürüm saklanır; sürüm başına ve bir sunucuda oyun başına 256 MB şekil belleği, bütün oyunlar için birlikte 4 GB ya da makinenin dörtte biri, aynı anda 2 üretim, 8 built sürüm bellekte tutulur. Mesh'ler (friction, restitution) çiftine göre birleştirilir, böylece binlerce mesh az sayıda body olur. Bir oda hareketsiz body sayısı + 256 yer ayırır. `step` süreyi 0,25 sn'ye kırpar ve 1 ile 4 çarpışma adımı kullanır. Tam tablo: [part-1.md](../../../guide/tr/backend-worlds/part-1.md#ayarlar-sabitler-ve-limitler).

## 9. Nasıl test edilir

- `backend/tests/e2e/worlds.py`: `test_worlds` (rotalar, biletler, denetimler, limitler, kilitli oyunlar ve askıdaki hesaplar, deploy key'ler, silme) ve `test_room_worlds` (şablonlar, odalar, dünyaya ulaşan plugin, purge); yardımcılar `world_file`, `world_file_with_objects`, `upload_raw`, `every_shape`, `upload_world`, `arena`.
- `backend/tests/code_test.cpp`: tek bir yerde 12.000 şekli olan bir sahne adımını zamanında bitirir ve geç kalır, küçük bir sahne hiç kalmaz.
- `backend/tests/fuzz/world_fuzz.cpp`: kabul edilen dosya toplamların içinde kalmalı, `kMaxShapeMemory` içinde şekil üretmeli ya da mesajla hata vermeli, ve `parse(write(w))` aynı sonucu vermeli. `write`'ı çağıran tek yerdir.
- `backend/tests/e2e/network.py`, uzak home'dan dünya almaya dokunur.

## 10. Nasıl eklenir / değiştirilir

1. Yeni şekil tipi: `ShapeType` (worlds.hpp), `Body` alanları, `shape_type` ve `type_name`, `read_body` ve `body_json` (file.cpp), `convex_shape` (shapes.cpp); hareket edemiyorsa `read_object` içinde reddet; eski dosyalar yanlış okunacaksa `kFormat`'ı artır. e2e testteki `every_shape`'e ve fuzzer'a ekle.
2. Limit değiştirme: sabiti düzenle (`worlds.hpp`, `file.cpp` veya `routes.cpp` başı); `list_worlds` herkese açık limitleri panele gönderir.
3. Yeni rota: `routes.cpp` içinde fonksiyon, `panel_game` kullan, `add_routes` içinde `RouteMode::Blocking` ile kaydet.
4. Yeni fizik sorgusu: `room_world.hpp`'de bildir, en başta `Paying` ile yaz, `plugins/physics.cpp` veya `rooms/sync.cpp`'den çağır.
5. Yeni motor: `known_engine`'e ekle ve `worlds` tablosundaki `engine` CHECK'ini yeni bir migration ile genişlet (şu anki CHECK yalnızca `panel`, `unity`, `godot` kabul eder).
6. Tablo değişikliği: yeni migration, `150_worlds.sql` asla düzenlenmez. CHANGELOG satırı ekle.
