# backend-worlds — modül dizini

Fonksiyon fonksiyon ayrıntı: [part-1.md](part-1.md). Sistem düzeyinde bakış: [ARCHITECTURE.tr.md](../../../backend/src/worlds/ARCHITECTURE.tr.md) (İngilizce: [ARCHITECTURE.md](../../../backend/src/worlds/ARCHITECTURE.md)). Bu sayfanın İngilizcesi: [../../en/backend-worlds/README.md](../../en/backend-worlds/README.md).

## Bu modül nedir, sade anlatım

**Ansekai**, C++ ile yazılmış bir oyun backend'idir. **Tsunagi**, onun io_uring tabanlı ağ motorudur. **Kura**, nesne deposudur (dosyaların durduğu yer). **Kumi**, görsel/Luau betik sistemidir. **Game** (oyun), bir geliştiricinin bir projesidir. **Room** (oda), bir oyunun çalışan tek bir maçıdır. **Home**, bir oyunu çalıştıran tek sunucudur. **main**, hesap veritabanı olan merkez sunucudur; **node** filodaki herhangi bir sunucudur. **Plugin**, sunucuda çalışan Luau betiğidir. **Sync** (AnsekaiSync), hareket eden nesneleri oyuncularla sunucu arasında senkron tutan, isteğe bağlı özelliktir.

**World** (dünya), bir seviyenin hareketsiz çarpışma yapısıdır (duvar, zemin, mesh, arazi) ve hareket eden nesnelerin kısa bir listesidir (top, kapı, asansör). `AWLD` ile başlayan tek bir ikili dosyadır. Unity veya Godot'taki bir dışa aktarıcı onu yazar ve yükler, bir oda şablonu onu adıyla seçebilir. O şablonla açılan odalar dünyayı bir Jolt fizik sisteminin içinde alır (Jolt, kullanılan C++ fizik kütüphanesidir). Sunucu bunu oyuncu hareketlerini denetlemek (hile karşıtı cast'ler) ve hareketli nesneleri simüle etmek için kullanır.

Modülün dört işi vardır:

1. Dünya dosyasını okumak, sıkı denetlemek ve yazmak (`file.cpp`).
2. Denetlenmiş dünyayı sunucu başına bir kez Jolt şekillerine çevirip odalar arasında, her oyun ve sunucu için bir bellek limiti içinde paylaştırmak (`shapes.cpp`).
3. Oda başına bir Jolt sistemi çalıştırmak: ışın, şekil cast'i, hareketli nesneler, oyuncular (`room_world.cpp`).
4. Panelin HTTP rotalarını ve dışa aktarıcı yüklemesini sunmak (`routes.cpp`).

## Nerede durur

```
Dışa aktarıcı (Unity/Godot) --> routes.cpp (bilet + yükleme) --> Kura (storage) + veritabanı
Panel (tarayıcı)            --> routes.cpp (list/detail/file/create/save/rename/delete)
rooms/rooms.cpp             --> shapes.cpp shared() --> file.cpp parse() --> Built
rooms/rooms.cpp             --> RoomWorld (oda başına bir tane tutar)
plugins/physics.cpp         --> RoomWorld (Luau API: raycast, cast, nesneler)
rooms/sync.cpp              --> RoomWorld (hile denetimi, nesne sahipliği)
rooms/network.cpp           --> object_name(), kMaxFileSize (uzak home dosyayı sunar)
main.cpp                    --> add_routes()
```

Çağırdıkları: `storage::get_object` / `put_object` (Kura), veritabanı, `games::find_game`, `network::homes::member_ticket` ve `plugins::physics` (Jolt kurulumu ve bellek sayımı).

## Dosya ve bölüm tablosu

| Dosya | Ne tutar | part-1 içinde |
|---|---|---|
| `include/ansekai/worlds/worlds.hpp` | limitler, `ShapeType`, `Body`, `WorldObject`, `World`, `parse`, `write`, `object_name`, `add_routes` | [bölüm](part-1.md#ansekaibackendincludeansekaiworldsworldshpp--dünya-dosyasının-herkese-açık-tipleri-ve-limitleri) |
| `include/ansekai/worlds/shapes.hpp` | `Built`, `build`, `shared`, `add_bodies`, `add_objects`, `total_memory` | [bölüm](part-1.md#ansekaibackendincludeansekaiworldsshapeshpp--bir-dünyanın-paylaşılan-jolt-şekilleri) |
| `include/ansekai/worlds/room_world.hpp` | `CastShape`, `Hit`, `ObjectState`, `RoomWorld` | [bölüm](part-1.md#ansekaibackendincludeansekaiworldsroom_worldhpp--oda-başına-fizik-sistemi) |
| `src/worlds/file.cpp` | sıkı okuyucu, yazıcı, `Reader` | [bölüm](part-1.md#ansekaibackendsrcworldsfilecpp--dünya-dosyasını-okuma-denetleme-ve-yazma) |
| `src/worlds/shapes.cpp` | şekil üretimi, malzeme grupları, önbellek | [bölüm](part-1.md#ansekaibackendsrcworldsshapescpp--jolt-şekillerini-üretme-ve-önbelleğe-alma) |
| `src/worlds/room_world.cpp` | `RoomWorld`, katmanlar, glide, oyuncular | [bölüm](part-1.md#ansekaibackendsrcworldsroom_worldcpp--tek-bir-odanın-jolt-sistemi) |
| `src/worlds/routes.cpp` | panel rotaları, biletler, `keep_upload`, `Upload` | [bölüm](part-1.md#ansekaibackendsrcworldsroutescpp--panel-rotaları-ve-dışa-aktarıcı-yüklemesi) |
| `migrations/150_worlds.sql` | `worlds`, `world_versions` tabloları, çöp tetikleyicisi | (part-1'de yok; ARCHITECTURE.tr.md 4. bölüme bak) |
| tüm limitler | tek tablo | [limitler](part-1.md#ayarlar-sabitler-ve-limitler) |
| tuzaklar | | [dikkat edilmesi gerekenler](part-1.md#dikkat-edilmesi-gereken-tuzaklar) |
| tarifler | | [nasıl değiştirilir](part-1.md#nasıl-değiştirilir) |

## Temel kavramlar

- **`AWLD` dünya dosyası**: başlık, JSON, dolgu, ikili float/indeks verisi. Her büyük dizi bir **Part**'tır (`offset`, `count`).
- **Version (sürüm)**: her kayıt numaralı bir sürümdür; dosyası sha256 özetiyle adlanır ve `worlds/<game>/<hash>` yoluna konur. Aynı baytlar tek dosyayı paylaşır.
- **Kilitli dünya**: motordan gelen (`panel` olmayan) dünya panelde düzenlenemez.
- **Built**: bir sürümün değişmez Jolt şekilleri; bir sunucudaki tüm odalar paylaşır.
- **Hareketli nesne**: bir `key`'i vardır; Dynamic (fizik) veya Kinematic (oda kodu oynatır).
- **Bilet (ticket)**: bir oyunun dünyasını yüklemeye izin veren kısa ömürlü (10 dakika) imzalı kanıt.
- **Paying**: Jolt bellek ayırmalarının doğru sahibe yazılması için bellek sayımı.

## Yeni gelen için okuma sırası

1. Bu sayfa, sonra [part-1.md](part-1.md#bu-bölüm-nedir) içindeki "Bu bölüm nedir" ve "Baştan sona nasıl çalışır".
2. [ARCHITECTURE.tr.md](../../../backend/src/worlds/ARCHITECTURE.tr.md).
3. `worlds.hpp`, sonra `file.cpp` (dosya biçimi).
4. `routes.cpp` (`keep_upload` çekirdektir).
5. `shapes.cpp`, sonra `room_world.cpp`.
6. [Tuzaklar](part-1.md#dikkat-edilmesi-gereken-tuzaklar) ve testler `tests/e2e/worlds.py`, `tests/fuzz/world_fuzz.cpp`.
