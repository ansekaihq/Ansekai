# backend-storage: modül dizini

Önce bu sayfayı oku. `storage` modülünün ne olduğunu, kimlerin kullandığını ve bölüm dosyasında nereye bakacağını anlatır. Derin ayrıntı (her fonksiyon) [`part-1.md`](part-1.md) içindedir. Tasarım bakışı (akışlar, kilitler, hata, testler) [`ARCHITECTURE.tr.md`](../../../backend/src/storage/ARCHITECTURE.tr.md) içindedir.

## Bu modül sade bir dille nedir

**Ansekai**, kendi sunucunda barındırabildiğin bir oyun backend'idir. Oyun geliştiricisi web panelinde bir "oyun" oluşturur. O oyunun oyuncuları Ansekai sunucusuyla konuşur. **Tsunagi**, Ansekai'nin altındaki io_uring ağ ve dosya motorudur. **Kura**, Tsunagi üzerine kurulu Ansekai nesne deposudur.

`storage` modülü bir oyunun **dosyalarını** tutar: avatarlar, ekran görüntüleri, seviye dosyaları, oyuncunun ya da geliştiricinin yüklediği her şey. "Oyunun içinde küçük bir Dropbox" gibi düşün.

Bir dosya iki şeydir:

- **Satır**: sahibi kim, adı, boyutu, içerik türü, erişim seviyesi ve klasörü. PostgreSQL'de durur (`storage_files`, `storage_folders`, `storage_trash`).
- **Baytlar**: içeriğin kendisi. `files` adlı tek bir Kura bucket'ında durur. Kura anahtarı (`object`) `<gameId>/<fileId>/<random>` biçimindedir ve kimseye gösterilmez.

Dosyanın **id**'si (bir UUID) baytlar değişse bile dosyayı bütün ömrü boyunca bulur.

Erişim seviyeleri: `private` (sahibi ve panel), `players` (oyunun giriş yapmış herhangi bir oyuncusu), `public` (herkes).

Burada geçen kelimeler: **main** = merkezi Ansekai sunucusu. **node** = oyunları barındıran filonun bir sunucusu. **home** = bir oyunun yaşadığı node (dosyaları da orada durur). **plugin** = bir oyun için sunucuda çalışan Luau betiği. **module** = bir oyunun kendi ayarları olan bir özelliği (storage bunlardan biri). **plan** = oyunun sahibi hesabın aboneliği; dosya boyutunu ve toplam alanı sınırlar. **Kumi** = görsel/Luau betik sistemi.

## Sistemde nerede durur

```
 oyun istemcisi (SDK) --HTTP / WebSocket / WebTransport--> players/routes.cpp ---+
 oyun istemcisi (SDK) --HTTP yükleme/indirme------------> storage rotaları      |
 panel (tarayıcı)     --HTTP /api/game/storage...-------> storage rotaları      |
 plugin (Luau)        --server_call / read_bytes--------> plugins/vm.cpp        |
                                                                                 v
                                   storage::client_call / server_call / open_tunnel
                                                       |
                       +---------------+---------------+------------------+
                       v               v                                  v
                  PostgreSQL        Kura (Tsunagi)                  usage / players / games / auth
```

Kimler çağırır (kodda kontrol edildi):

- `main.cpp`, `storage::open` ve `storage::add_routes` çağırır, `storage::open_tunnel`'ı WebSocket ve WebTransport sunucularına verir, ve kendi thread'inde `storage::run` çalıştırır.
- `players/routes.cpp`, HTTP olmayan bağlantılar için `storage::client_call` ve `storage::file_road` çağırır.
- `plugins/vm.cpp`, `storage::server_call`, `find_file`, `read_bytes` çağırır ve `kMaxReadSize`, `kDefaultUrlSeconds`, `kMaxUrlSeconds` sabitlerini kullanır.
- `worlds/routes.cpp`, `worlds/shapes.cpp` ve `rooms/network.cpp`, `put_object`, `get_object`, `object_size` kullanır.
- `games/games.cpp` de storage tablolarına değinir.

Neyi çağırır: veritabanı katmanını, Kura'yı, `players` (oyun erişimi, oturumlar, token sırrı), `auth` (planlar, rastgele token), `usage` (hesap alanı kontrolü, ölçüm), `site::gate`, `games` (panel için oyun bulma).

## Dosya -> ne tutar -> bağlantı

| Dosya | Ne tutar | Bağlantı |
|---|---|---|
| `include/ansekai/storage/storage.hpp` | sabitler, `Settings`, `File`, `FilePage`, `Folder`, `NewFile`, `Commit`, bildirimler | [part-1](part-1.md#includeansekaistoragestoragehpp--depolama-mantığının-genel-arayüzü) |
| `include/ansekai/storage/routes.hpp` | `add_routes`, `open_tunnel`, `file_road`, `client_call`, `server_call` | [part-1](part-1.md#includeansekaistoragerouteshpp--http-tarafının-genel-arayüzü) |
| `src/storage/storage.cpp` | deponun açılması, disk rezervasyonları, doğrulama, SQL sorguları, imzalı bağlantılar, sweep, veritabanıyla karşılaştırma | [part-1](part-1.md#srcstoragestoragecpp--mantık-depo-rezervasyonlar-doğrulama-sorgular-bağlantılar-süpürme) |
| `src/storage/routes.cpp` | JSON çağrıları, akışlı yükleme ve indirme, panel rotaları, tünel | [part-1](part-1.md#srcstorageroutescpp--http-tarafı) |
| `include/ansekai/storage/objects.hpp`, `src/storage/objects.cpp` | root'un kilitli kopyaları için depodaki her dosya, ve geri dönüşü | [part-1](part-1.md#srcstorageobjectscpp--kilitli-kopyalar-için-her-dosya) |
| sabitler ve sınırlar tablosu | bütün sayılar tek yerde | [part-1](part-1.md#ayarlar-sabitler-ve-sınırlar) |
| dikkat edilecekler | nelere dikkat etmeli | [part-1](part-1.md#dikkat-edilmesi-gerekenler) |
| tarifler | çağrı, alan, ayar nasıl eklenir | [part-1](part-1.md#nasıl-değiştirilir) |

Tek tek girişler: [`commit_file`](part-1.md#commit_filedatabase-file-size-etag-settings-result), [`begin_file`](part-1.md#begin_filedatabase-file), [`reserve`](part-1.md#reservebytes-account-account_used-account_limit-refusal), [`run`](part-1.md#runstop-keep_deleted-check_every), [`list_files`](part-1.md#list_filesdatabase-game_id-owner_id-folder-after-limit-shared_only), [`signature_valid`](part-1.md#signature_validdatabase-file-expires-signature), [`open_tunnel`](part-1.md#storageopen_tunnelhead-peer-secure-context-body_size), [`client_call`](part-1.md#storageclient_callaccess-method-params-token), [`server_call`](part-1.md#storageserver_callaccess-method-params).

## Temel kavramlar

- **Önce baytlar, sonra satır.** Baytlar Kura'ya gider. Güvenle yazıldıktan sonra `commit_file` dosyayı görünür yapar. Yazmadan önce bir `storage_trash` satırı "kimse sahip çıkmazsa bu baytları bir gün sonra sil" der.
- **Çöp ve sweep.** Silinen ya da değiştirilen nesneler ve yarım kalan yüklemeler `storage_trash` içinde bekler. Kendi thread'i birkaç saniyede bir onları siler: silinen bir dosyanın baytlarını iki gün sonra (`ANSEKAI_KEEP_DELETED`), diskte yer azaldıysa daha erken, bir satır onları hâlâ adlandırırken ise asla.
- **Karşılaştırma.** Günde bir kez (`ANSEKAI_FILE_CHECK`) depo veritabanıyla karşılaştırılır. Hiçbir satırın adlandırmadığı baytlar çöpe gider, baytları olmayan dosyalar adminlere söylenir. İkisini farklı yapan, geri konmuş bir yedektir.
- **Rezervasyon.** Yükleme başlamadan önce modül ona disk ve hesap alanı ayırır; böylece çok sayıda yükleme diski birlikte dolduramaz.
- **İmzalı bağlantı.** `sign_url`, başlık gerektirmeden (bir `img` etiketi için) dosya okutan bir bağlantı yapar. Oyunun sırrıyla imzalanır, etag ve erişimi içerir; yeni baytlar ya da yeni erişim eski bağlantıları öldürür.
- **Klasörler metindir.** Klasör, dosyanın bir metin sütunudur; `storage_folders` yalnızca boş klasörleri tutar.
- **Tünel.** `open_tunnel`, sahte bir HTTP başlığı kurarak aynı yükleme ve indirmeyi WebSocket ya da WebTransport üzerinden çalıştırır; böylece tek kontrol takımı her taşımaya yeter.
- **Ayarlar.** Oyun başına: `playerUploads`, `maxFileSize`, `defaultAccess`, `maxFilesPerPlayer`, `fileRoad`. Plan boyutu daha da kısabilir.

## Yeni gelen için okuma sırası

1. Bu sayfa, sonra [`part-1.md`](part-1.md) başındaki "Bu bölüm nedir" ve "Baştan sona nasıl çalışır".
2. `storage.hpp` içindeki veri türleri (`File`, `NewFile`, `Commit`).
3. `begin_file`, `commit_file`, `refuse_file`, `run` (bir dosyanın hayatı).
4. `routes.cpp` içinde `open_upload`, `Upload`, `open_download`, `Download`.
5. `client_call` ve `server_call` (kim ne yapabilir).
6. "Dikkat edilmesi gerekenler" ve "Nasıl değiştirilir".
7. Büyük resim ve testler için [`ARCHITECTURE.tr.md`](../../../backend/src/storage/ARCHITECTURE.tr.md).

İngilizce sürüm: [`../../en/backend-storage/README.md`](../../en/backend-storage/README.md).
