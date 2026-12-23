# storage: mimari

Bu dosya `storage` modülünün nasıl kurulduğunu ve neden öyle kurulduğunu anlatır. Her fonksiyon için [`guide/tr/backend-storage/part-1.md`](../../../guide/tr/backend-storage/part-1.md) dosyasını oku. Modül dizini [`README.md`](../../../guide/tr/backend-storage/README.md) dosyasıdır. Bu dosyanın İngilizce kopyası [`ARCHITECTURE.md`](ARCHITECTURE.md) dosyasıdır.

Önce kelimeler. **Ansekai**, kendi sunucunda barındırılan bir oyun backend'idir. **Tsunagi**, altındaki io_uring ağ ve dosya motorudur. **Kura**, Tsunagi üzerine kurulu nesne deposudur. **Main** merkezi sunucudur. **Node**, oyunları barındıran başka bir sunucudur. **Home**, bir oyunun yaşadığı node'dur. **Plugin**, bir oyun için sunucuda çalışan Luau betiğidir. **Module**, bir oyunun kendi ayarları olan bir özelliğidir. **Panel**, geliştiricinin oyunlarını yönettiği web sitesidir. **Plan**, oyunun sahibi hesabın aboneliğidir.

Modül bir oyunun dosyalarını tutar: satırlar PostgreSQL'de, baytlar Kura'da. Başlıklar `backend/include/ansekai/storage/` içinde, kod `backend/src/storage/` içindedir.

## 1. Parçalar ve nasıl konuşurlar

```
 istemciler (HTTP json)  players/routes.cpp (WS, WT)   plugins/vm.cpp     panel
        |                        |                          |               |
        v                        v                          v               v
  http_call --------> client_call (oyuncu kuralları)    server_call     panel_* işleyicileri
  upload / file ----> open_upload / open_download  <---- open_tunnel (sahte HTTP başlığı)
        |                        |
        +-----------+------------+
                    v
              routes.cpp   (Upload, Download, Hinted, caller_of, readable, parse_range)
                    |
                    v
              storage.cpp  (doğrulama, SQL, rezervasyon, bağlantı, sweep, Kura yardımcıları)
               |        |          |
               v        v          v
          PostgreSQL   Kura     usage / players / auth (plan, token sırrı, saves_fit, ölçüm)

 main.cpp zamanlayıcı --> storage::sweep      main.cpp açılış --> storage::open, add_routes
```

- `storage.cpp` HTTP bilmez. Veritabanını, Kura'yı, disk alanını ve imzaları bilir.
- `routes.cpp` HTTP tarafını ve kimin ne yapabileceği kurallarını taşır. `storage.cpp`'yi çağırır.
- `routes.cpp` ayrıca `players` (oyun erişimi, oturum), `site::gate`, `games` (oyun bulma), `auth` (panel kullanıcısı), `usage` (ölçüm, CPU kapsamı) modüllerine dayanır.

## 2. Ana veri akışları

### Yükleme (HTTP ya da tünel başlığı)

```
 istemci --POST /api/storage/upload--> open_upload
     caller_of -> klasör, tür, oyuncu, durdurulmuş oyun mu (panel)?, replace mi?, ad, erişim, boyut ve plan
     reserve  (disk + hesap alanı)              red: 507 disk_full / 403 storage_full
     begin_file: id + object, INSERT storage_trash (1 gün sonra vadeli)
     -> Upload exchange
 gövde parçaları --> Upload::write --> Kura ObjectWriter     (loop thread'i)
 bitiş           --> Upload::finish --> writer finish --> thread pool --> commit
 commit (thread pool, tek transaction, commit_file):
     [oyuncu satırını kilitle, dosyaları say] -> INSERT ya da UPDATE storage_files
     -> hesap alanı kontrolü (usage::saves_fit) -> oyunun dosya sayısı -> trash satırını DELETE -> COMMIT
 tamam : 200 (replace) ya da 201 (yeni), {file} ile, yükleme baytları ölçülür
 hata  : trash satırı hemen vadeli, 403 storage_full / too_many_files, 404 file_not_found
```

### İndirme

```
 GET /api/storage/file?id=... (&signature, &expires)  ya da tünel başlığı
 open_download: dosyayı bul
     imza varsa: geçerli mi? -> yine de oyun erişimi + check_gate ; geçersiz -> 403 link_expired
     yoksa: caller_of (anahtar/cookie), dosya oyunda, readable
     If-None-Match == etag -> 304 ; Range -> parse_range (bozuksa 416)
 Download::finish -> Kura reader -> başlıklar (200 ya da 206)
 Download::read   -> 256 KiB parçalar -> soket, her parça ölçülür (yalnız istemciler)
```

### JSON çağrıları

```
 POST /api/storage/info|list|url|update|delete -> http_call -> players::request_access + check_gate
   -> client_call(access, "storage.xxx", params, token) -> named() X-Ansekai-Files ekler
 plugin'ler: server_call (oyuncu kuralı yok, oyununun her dosyasını görür)
```

### Sweep

```
 zamanlayıcı (birkaç saniyede bir) -> sweep(db):
   vadesi gelmiş en çok 200 trash satırı -> Kura remove -> satırı DELETE
   her 120. çağrıda -> Kura compact (canlı baytı %50'nin altındaki segmentler)
```

## 3. Durum ve nerede yaşadığı

| Durum | Nerede | Not |
|---|---|---|
| Dosya satırları | PostgreSQL `storage_files` | neyin var olduğunun gerçeği (migration `020_storage.sql`) |
| Boş klasörler | PostgreSQL `storage_folders` | migration `021_storage_folders.sql`; dolu klasörler yalnızca `folder` sütunudur |
| Ölü ya da bekleyen baytlar | PostgreSQL `storage_trash` (`object`, `due_at`) | silme ya da nesne değişiminde bir trigger eski nesneyi ekler |
| Alan sayaçları | `users.file_bytes`, `game_storage.file_bytes` | `count_storage_files` trigger'ı tutar |
| Aylık trafik | `storage_usage` tablosu ve `usage` ölçümü | indirme baytları para eder |
| Dosya baytları | Kura bucket `files`, anahtar `<gameId>/<fileId>/<random>` | diskte `config.storage_path` altında |
| Açık depo ve yolu | süreç globalleri `opened_store`, `opened_path` | `open` bir kez kurar |
| Ayrılmış baytlar | süreç belleği: `reserved_total`, `reserved_of` (hesaba göre) | yeniden başlatınca kaybolur, sorun değil: rezervasyon yalnız yükleme sürerken yaşar |
| Sweep sayacı | `sweep` içinde bir `static int` | ne zaman compact yapılacağını belirler |

Kural: bir dosya yalnızca `storage_files` satırı varsa vardır. Satırı olmayan Kura anahtarı çöptür ve bir trash satırı onu siler.

## 4. Thread'ler ve kilitler

- Ağ loop'u: HTTP exchange'leri, `Upload::write`, `Upload::finish`, `Download::read`, yükleme ve indirmelerin Kura çağrıları.
- Thread pool (`context_.blocking`): `Upload::commit` (`game:<oyun>` grubunda `files:<oyun>` şeridi) ve panel rotalarının (`RouteMode::Blocking`) bütün veritabanı işi. Thread'in kendi veritabanı bağlantısını (`db::thread_connection()`) kullanırlar.
- `read_bytes`, `put_object`, `get_object`, `sweep` thread'in kendi loop'unu (`thread_loop()`) kullanır ve `wait_for` ile bekler. Ağ loop'unda çalışmamalıdır. `object_size` Kura `head`'i doğrudan çağırır.
- `reserved_mutex` rezervasyon sayaçlarını korur. `has_room` dosya sistemine sorarken tutulur, bu yüzden kısa tut.
- `Reservation`, `Upload` içinde `shared_ptr` ile tutulur; yıkıcı alanı mutex altında geri verir.
- Veritabanı kilitleri: `commit_file` önce `SELECT ... FROM players ... FOR UPDATE` yapar; böylece bir oyuncunun iki yüklemesi son yeri birlikte alamaz. Sırayı koru: önce oyuncu satırı, sonra dosyalar. `make_folder` saymadan önce oyunun adı altında sıraya girer (`db::line_up`).
- `Transaction`, `commit()` çağrılmadan kapsamdan çıkarsa geri alır. `commit_file`'ın erken dönüşleri buna güvenir.

## 5. Nasıl bozulur ve nasıl toparlar

| Hata | Ne olur |
|---|---|
| Sunucu yüklemenin ortasında ölür | `storage_trash` satırı (1 gün vadeli) `sweep`'in baytları sonra silmesini sağlar |
| Kura yazması başarısız | `write_failure`: 413 `file_too_large`, 507 `disk_full` ya da 500 `storage_failed`; rezervasyon bırakılır |
| Commit reddedilir ya da exception atar | yeni nesnenin trash satırı hemen vadeli yapılır (elinden geldiğince), 403/404 hata cevabı |
| Bitişte thread pool meşgul | `busy_response`; trash satırı sonra temizler |
| Kura remove başarısız (`NotFound` değil) | `sweep` yazdırır ve durur; satır kalır; sonraki tur dener |
| Kura remove'da `NotFound` | silinmiş sayılır |
| Compaction `Busy` | yok sayılır |
| Diske sorulamıyor | `has_room` evet der; gerçeği yazma söyler |
| Depo açılışta açılamıyor | `open` `std::runtime_error` atar, sunucu başlamaz |
| İndirme sürerken replace | Kura reader baytlarını korur; eski nesne çöpe gider |
| Dosya silme | satır gider; trigger nesneyi hemen vadeli çöpe koyar; `sweep` baytları siler |

## 6. Güvenlik sınırları

Güvenilen: veritabanı, Kura, config, oyunun sırrı. Güvenilmeyen: her HTTP alanı, başlık, sorgu değeri, JSON anahtarı, tünel başlığı ve dosya adları.

Nelere bakılır:

- Oyun kimliği: `X-Ansekai-Key` (ya da `key`), `players::find_access`/`request_access` ile; durdurulmuş oyun, limitler ve adres kuralları `check_gate` ile. İmzalı bağlantı da `check_gate`'ten geçer.
- Oyuncu kimliği: token `session_of` ile (`not_signed_in`, `token_expired`).
- Panel kimliği: `auth::request_user` ve o kullanıcı için `games::find_game`; node, main'in biletini kontrol eder; yanlış home 421 `wrong_home` alır. Kilitli bir oyuna ya da askıdaki bir hesabın oyununa panelden de yeni bir şey girmez (`games::refuse_stopped`).
- Sahiplik: `readable` (başkasının private dosyası yok gibi görünür), update ve delete için `not_your_file`, istemciler yalnız kendi dosyasını replace edebilir.
- Girdi: her SQL `::uuid` dönüşümünden önce `is_uuid`, `valid_name`, `clean_folder`, `valid_content_type`, `known_access`, ayar aralıkları.
- Başlık güvenliği: ad ve içerik türü kontrol karakteri ya da tırnak taşıyamaz; tünel `key`, `token`, `contentType` içinde CR ve LF'yi reddeder, gerisini yüzde-kodlar.
- Cevap güvenliği: `shown_inline` yalnız betik çalıştıramayan türlere izin verir; `Content-Security-Policy: sandbox`, `X-Content-Type-Options: nosniff`, `Referrer-Policy: no-referrer`.
- Bağlantılar: `id.expires.etag.access` verisinin oyunun token sırrıyla HMAC-SHA256'sı, sabit sürede karşılaştırılır (`CRYPTO_memcmp`), en çok 7 gün.
- Listelerde private dosyalar: `shared_only` sayfalamadan önce SQL'de süzer, böylece imleçler bir şey sızdırmaz.
- Nesne adları istemciye hiç gönderilmez.

## 7. Performans sınırları

- İndirme 256 KiB parçalarla okur (`kReadPiece`); yükleme boyutu `min(maxFileSize, plan sınırı)` ile sınırlıdır.
- Listeler: varsayılan sayfa 50, en çok 100; `(created_at, id)` üzerinde keyset sayfalama, `storage_files_game` ve `storage_files_owner` indeksleriyle.
- `list_folders` bir oyunun ya da oyuncunun bütün dosya yollarını tarar (dosyalar ve klasörler üzerinde bir CTE). (unclear: çok çok sayıda dosyası olan bir oyunda nasıl davrandığı; okunan dosyalarda bunun testi yok.)
- `move_folder` ve `delete_folder`, yolun altındaki bütün dosyalar üzerinde tek bir transaction'dır.
- `read_bytes` en çok 1 MiB; `get_object` çağıranın `max_size` değeriyle sınırlı.
- Sweep çağrı başına en çok 200 nesne siler; compaction her 120. sweep'te.
- Disk `min(512 MiB, disk/20)` boş bırakır.
- Oyuncu başına dosya sayısı varsayılan 100, ayar üst sınırı 10000. Bir oyunun 10000 dosyası, ya da daha çoksa planının bulut kaydının her 16 KB'ı için bir dosyası, ve 10000 boş klasörü olabilir: Kura her nesnenin adını bellekte tutar.

## 8. Nasıl test edilir

- [`backend/tests/e2e/storage.py`](../../tests/e2e/storage.py): `test_storage` (ayar varsayılanları, yükleme, replace, erişim, klasörler, bağlantılar, limitler) ve `test_file_tunnels` (HTTP olmayan taşımalarda yükleme ve indirme). Bu dosyada ayrıca `test_cache` var; o storage dosyalarıyla ilgili değil.
- `valid_name`, `clean_folder`, `parse_range` ya da `shown_inline` için birim testleri: (unclear: `backend/tests/*.cpp` içinde bulunamadı).
- e2e çalıştırması canlı sunucu, PostgreSQL ve `psql` ister (test doğrudan SQL yazar).

## 9. Nasıl eklenir ya da değiştirilir

1. **Yeni JSON çağrısı (örn. `storage.copy`).** `routes.cpp` içinde: `client_call`'daki kontrole ve işleyiciye yöntemi ekle, `server_call`'a bir dal ekle, rotayı `add_routes` içinde kaydet. SQL'i `storage.cpp`'ye koy, `storage.hpp`'de bildir. Bir e2e kontrolü ve bir CHANGELOG satırı ekle.
2. **Yeni dosya alanı.** Yeni migration (`020`/`021`'i asla düzenleme). `File`, `ANSEKAI_FILE_COLUMNS` ve `file_from` (aynı sırada), `commit_file`/`update_file` içindeki `INSERT` ve `UPDATE`, `file_json` güncellenir; `open_upload` ve `update_json` içinde okunur.
3. **Yeni ayar.** `Settings` içinde alan, `parse_settings` içinde aralık kontrollü okuma, `change_settings` içinde kontrol ve kaydetme, gereken yerde kullanma. Panel ve SDK'lar JSON anahtarını okur.
4. **Yeni erişim seviyesi.** `known_access`, `readable`, `list_files` ve `list_folders` içindeki `access <> 'private'` süzgeçleri, yeni bir migration'da tablo kontrolü değişir; imzayı da düşün (erişim imzalanır).
5. **Yeni inline tür.** `shown_inline` içindeki `kShown` dizisine ekle (boyutunu düzelt). Yalnız betik çalıştıramayan türler.
6. **Yeni tünel alanı.** `open_tunnel` içinde sorgu alanlarını kopyalayan döngüye anahtarı ekle; `open_upload` içinde `request.query_value` ile oku.
7. **Bayt yazan her yeni yol.** Önce bir `storage_trash` satırı ekle, commit'te sil, hata olunca hemen vadeli yap.
