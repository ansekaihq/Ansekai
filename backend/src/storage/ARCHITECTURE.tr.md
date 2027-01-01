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
              routes.cpp   (Upload, Download, Hinted, caller_of, readable)
                    |
                    v
              storage.cpp  (doğrulama, SQL, rezervasyon, bağlantı, sweep, Kura yardımcıları)
               |        |          |
               v        v          v
          PostgreSQL   Kura     usage / players / auth (plan, token sırrı, saves_fit, ölçüm)

 main.cpp, kendi thread'i --> storage::run      main.cpp açılış --> storage::open, add_routes

 ansekai-backup (root) --127.0.0.1, bir token ile--> objects.cpp (liste, baytlar) --> Kura
 ansekai --objects, ansekai --put-objects ---------> objects.cpp, sunucu olmadan
```

- `storage.cpp` HTTP bilmez. Veritabanını, Kura'yı, disk alanını ve imzaları bilir.
- `routes.cpp` HTTP tarafını ve kimin ne yapabileceği kurallarını taşır. `storage.cpp`'yi çağırır.
- `objects.cpp` depodaki her dosyayı bu makinenin root'una verir ve geri alır. Kura'yı bilir, oyunları bilmez.
- `routes.cpp` ayrıca `players` (oyun erişimi, oturum), `site::gate`, `games` (oyun bulma), `auth` (panel kullanıcısı), `usage` (ölçüm, CPU kapsamı) modüllerine dayanır.

## 2. Ana veri akışları

### Yükleme (HTTP ya da tünel başlığı)

```
 istemci --POST /api/storage/upload--> open_upload
     caller_of -> klasör, tür, oyuncu, durdurulmuş oyun mu (panel)?, replace mi?, ad, erişim, boyut ve plan
     reserve  (disk + hesap alanı)              red: 507 disk_full / 403 storage_full
     begin_file: id + object, INSERT storage_trash (1 gün sonra vadeli)
     -> Upload exchange
 gövde parçaları --> Upload::write --> baytları ve süreyi sayar --> Kura ObjectWriter   (loop thread'i)
 bitiş           --> Upload::finish --> writer finish --> thread pool --> commit
 commit (thread pool, tek transaction, commit_file):
     data::line_up (oyunun sayıları, oyuncu satırı), dosyaları say -> INSERT ya da UPDATE storage_files
     -> hesap alanı kontrolü (usage::saves_fit) -> oyunun dosya sayısı -> trash satırını DELETE -> COMMIT
 tamam : 200 (replace) ya da 201 (yeni), {file} ile, yükleme baytları ölçülür
 hata  : refuse_file, trash satırı hemen vadeli, 403 storage_full / too_many_files, 404 file_not_found
 meşgul: commit için thread yok (503) ya da veritabanı uzakta (503 database_unavailable): refuse_later, sonraki süpürme yapar
```

Başlığında yazandan fazla bayt getiren gövde 413 `file_too_large` ile, 12 saatten (`kMaxUploadTime`) uzun süren gövde 408 `upload_too_slow` ile biter. İlk beş dakikasından sonra geçen her saniye için 16 KB'tan az getiren de öyle (`kSlowestUpload`, `kUploadGrace`): depo, bir yüklemenin baytlarının çevresinde silinenlerin yerini o bitmeden geri alamaz.

### İndirme

```
 GET /api/storage/file?id=... (&signature, &expires)  ya da tünel başlığı
 open_download: dosyayı bul
     imza varsa: geçerli mi? -> yine de oyun erişimi + check_gate ; geçersiz -> 403 link_expired
     yoksa: caller_of (anahtar/cookie), dosya oyunda, readable
     If-None-Match == etag -> 304 ; Range -> http::parse_range (bozuksa 416)
 Download::finish -> Kura reader -> başlıklar (200 ya da 206)
 Download::read   -> 256 KiB parçalar -> soket, her parça ölçülür (yalnız istemciler)
```

### JSON çağrıları

```
 POST /api/storage/info|list|url|update|delete -> http_call -> players::request_access + check_gate
   -> client_call(access, "storage.xxx", params, token) -> named() X-Ansekai-Files ekler
 plugin'ler: server_call (oyuncu kuralı yok, oyununun her dosyasını görür)
```

### Süpürme ve karşılaştırma

```
 storage::run, kendi thread'inde her 5 saniyede bir:
   sweep:  en çok üç saniye
           bellekte bekleyen reddedilmiş yüklemeler -> refuse_file; boyutu olmayan satırlar onu depodan alır
           ANSEKAI_KEEP_DELETED (iki gün) önce vadesi gelmiş trash satırları, en eskiden başlayarak, 200'er
           take_out, her biri bir transaction: satırı kilitle -> baytları hâlâ adlandıran bir satır var mı? -> Kura remove -> satırı DELETE
           her 12. süpürmede  -> keep_to_share: bir oyunun silinen dosyalarından en çok 2 GB ve 10.000 dosya bekler, önce en eskiler gider
           her 120. süpürmede -> Kura compact (canlı baytı %50'nin altındaki segmentler)
           diskte yer azaldıysa -> yeterince yer açılana kadar en büyükler vaktinden önce gider, sonra hemen compact
   Look:   ANSEKAI_FILE_CHECK (bir gün) başına bir kez, ilki açılıştan 10 dakika sonra, adım başına 1000 ad
           deponun hiçbir satırın adlandırmadığı nesneleri -> çöp; baytları olmayan satırlar -> log ve uyarı
```

### Kilitli bir kopya için dosyalar

```
 ansekai-copies pack: /run/ansekai-copy.token (root:ansekai 640) içine 256 rastgele bit yazar, sonunda dosyayı kaldırır
   GET /objects?bucket=files|site&after=<anahtar>  -> en çok 1000: anahtar, boyut, tür, sha256, account (anahtarın adlandırdığı oyunun sahibi)
   GET /objects/bytes?bucket=&key=                 -> baytlar olduğu gibi
 yeni bir makinede, sunucu olmadan:  ansekai-copies unpack ... | ansekai --put-objects
   bir JSON satırı (bucket, key, type, size, sha256), baytları, sonraki satır
```

Yollar başka herkese 404 cevabı verir: token dosyası yokken, başka bir token'la, TLS üzerinden ya da başka bir adresten. `/api` altında değillerdir, yani Caddy buraya hiç götürmez. `ansekai --objects` depoyu açar ve yalnızca bu ikisini sunar, taşınmak için durdurulmuş bir sunucunun son kopyası için. `--put-objects` aynı hash'le orada olanı geçer ve baytları satırının söylediği olmayan bir dosyayı dışarıda bırakır.

- Silinen baytlar iki gün bekler, böylece bir önceki gecenin veritabanı yedeği onları hâlâ bulur.
- `take_out` bir şey silmeden önce veritabanına sorar (`kNamed`): bir dosyanın ya da bir dünya sürümünün adlandırdığı baytlar, çöpte ne yazarsa yazsın kalır.
- "Yer azaldı", yüklemelerin boş bıraktığı alanın üstünde diskin onda birinden azı kaldı demektir.

## 3. Durum ve nerede yaşadığı

| Durum | Nerede | Not |
|---|---|---|
| Dosya satırları | PostgreSQL `storage_files` | neyin var olduğunun gerçeği (migration `020_storage.sql`) |
| Boş klasörler | PostgreSQL `storage_folders` | migration `021_storage_folders.sql`; dolu klasörler yalnızca `folder` sütunudur |
| Ölü ya da bekleyen baytlar | PostgreSQL `storage_trash` (`object`, `due_at`, `bytes`, `game`) | silme ya da nesne değişiminde trigger'lar eski nesneyi boyutuyla ekler, `game` adından gelir; `-infinity` onları kimsenin görmediğini söyler, beklemezler |
| Alan sayaçları | `users.file_bytes`, `game_storage.file_bytes` | `storage_files_added`, `storage_files_changed` ve `storage_files_removed` trigger'ları tutar, her ifade için bir kez |
| Aylık trafik | `storage_usage` tablosu ve `usage` ölçümü | indirme baytları para eder |
| Dosya baytları | Kura bucket `files`, anahtar `<gameId>/<fileId>/<random>` | diskte `config.storage_path` altında |
| Açık depo ve yolu | süreç globalleri `opened_store`, `opened_path` | `open` bir kez kurar ve süreç bitene kadar klasörü kilitler (`flock`): bir depoda iki program birbirinin üstüne yazardı |
| Depodaki dosyalar için token | `/run/ansekai-copy.token` (`ANSEKAI_COPY_TOKEN`) | root her çalışmada yazar, her istekte yeniden okunur |
| Ayrılmış baytlar | süreç belleği: `reserved_total`, `reserved_of` (hesaba göre) | yeniden başlatınca kaybolur, sorun değil: rezervasyon yalnız yükleme sürerken yaşar |
| Reddedilmiş yüklemeler | süreç belleği: `refused` | yeniden başlatma onları çöpteki, bir gün vadeli satırlarına bırakır |
| Sweep sayacı | `sweep` içinde bir `static int` | ne zaman compact yapılacağını belirler |
| Karşılaştırmanın yeri | `run` içindeki bir `Look` | yeniden başlatınca kaybolur, sonraki baştan başlar |

Kural: bir dosya yalnızca `storage_files` satırı varsa vardır. Satırı olmayan Kura anahtarı çöptür ve bir trash satırı onu siler; trash satırı da olmayana bunu günlük karşılaştırma verir.

## 4. Thread'ler ve kilitler

- Ağ loop'u: HTTP exchange'leri, `Upload::write`, `Upload::finish`, `Download::read`, yükleme ve indirmelerin Kura çağrıları.
- Thread pool (`context_.blocking`): `Upload::commit` (`game:<oyun>` grubunda `files:<oyun>` şeridi) ve panel rotalarının (`RouteMode::Blocking`) bütün veritabanı işi. Thread'in kendi veritabanı bağlantısını (`db::thread_connection()`) kullanırlar.
- `storage::run`'ın kendi thread'i var, `main.cpp` başlatır. Bir compaction uzun sürebilir, başka hiçbir şey onu beklemez.
- `read_bytes`, `put_object`, `get_object` ve süpürme thread'in kendi loop'unu (`thread_loop()`) kullanır ve `wait_for` ile bekler. Ağ loop'unda çalışmamalıdır. `object_size` Kura `head`'i doğrudan çağırır.
- `reserved_mutex` rezervasyon sayaçlarını korur. `has_room` dosya sistemine sorarken tutulur, bu yüzden kısa tut.
- `Reservation`, `Upload` içinde `shared_ptr` ile tutulur; yıkıcı alanı mutex altında geri verir.
- Veritabanı kilitleri: `commit_file`, `delete_file` ve `delete_folder` önce `data::line_up` çağırır (oyunun sayıları, sonra oyuncu satırı); böylece bir oyuncunun iki yüklemesi son yeri birlikte alamaz. Sırayı koru: oyunun sayıları, oyuncu satırı, sonra dosyalar. `make_folder` saymadan önce oyunun adı altında sıraya girer (`db::line_up`).
- `take_out` bir trash satırının kilidini baytları gidene kadar tutar. Aynı baytları yeniden getiren bir yükleme (bir dünya) önce kendi trash satırını yazar; bu yüzden o kilidi bekler ve baytları ondan sonra saklar.
- `Transaction`, `commit()` çağrılmadan kapsamdan çıkarsa geri alır. `commit_file`'ın erken dönüşleri buna güvenir.

## 5. Nasıl bozulur ve nasıl toparlar

| Hata | Ne olur |
|---|---|
| Sunucu yüklemenin ortasında ölür | `storage_trash` satırı (1 gün vadeli) süpürmenin baytları sonra silmesini sağlar |
| Kura yazması başarısız | `write_failure`: 413 `file_too_large`, 507 `disk_full` ya da 500 `storage_failed`; rezervasyon bırakılır |
| Commit reddedilir ya da exception atar | `refuse_file`: trash satırı hemen vadeli olur (elinden geldiğince), 403/404 hata cevabı; dosyayı aslında yapmış bir commit baytlarını korur |
| Commit anında trash satırı yok | `NotFound`: baytları süpürme çoktan aldı, hiçbir dosya onları göstermemeli |
| Bitişte thread pool meşgul | `busy_response`; `refuse_later`, sonraki süpürme baytları bırakır |
| Commit anında veritabanı uzakta | 503 `database_unavailable`; `refuse_later`, baytlar o dönünce gider |
| Kura remove başarısız (`NotFound` değil) | `sweep` yazdırır ve durur; satır kalır; sonraki tur dener |
| Kura remove'da `NotFound` | silinmiş sayılır |
| Compaction `Busy` | yok sayılır |
| Kura açılışta logunda bozuk bir yer buldu | bir log satırı ve bir uyarı; depo okuyabildiğiyle devam eder ve sonraki açılışa kadar compact yapmaz |
| Veritabanının ya da dosyaların yedeği geri konur | karşılaştırma, hiçbir satırın adlandırmadığı baytları çöpe gönderir, altı gün sonra giderler (`ANSEKAI_KEEP_DELETED`'in üç katı), ve baytları olmayan dosyaları adminlere söyler |
| Diske sorulamıyor | `has_room` evet der; gerçeği yazma söyler |
| Depo açılışta açılamıyor, ya da başka bir programda açık | `open` `std::runtime_error` atar, sunucu başlamaz |
| İndirme sürerken replace | Kura reader baytlarını korur; eski nesne çöpe gider |
| Dosya silme | satır gider; trigger nesneyi hemen vadeli çöpe koyar; süpürme baytları iki gün sonra, diskte yer azaldıysa daha erken siler |

## 6. Güvenlik sınırları

Güvenilen: veritabanı, Kura, config, oyunun sırrı. Güvenilmeyen: her HTTP alanı, başlık, sorgu değeri, JSON anahtarı, tünel başlığı, içindeki boyut ve dosya adları.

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
- Nesne adları istemciye hiç gönderilmez, yalnızca bu makinenin root'una (`objects.cpp`).

## 7. Performans sınırları

- İndirme 256 KiB parçalarla okur (`kReadPiece`); yükleme boyutu `min(maxFileSize, plan sınırı)` ile sınırlıdır.
- Listeler: varsayılan sayfa 50, en çok 100; `(created_at, id)` üzerinde keyset sayfalama, `storage_files_game` ve `storage_files_owner` indeksleriyle.
- `list_folders` bir oyunun ya da oyuncunun bütün dosya yollarını tarar (dosyalar ve klasörler üzerinde bir CTE). (unclear: çok çok sayıda dosyası olan bir oyunda nasıl davrandığı; okunan dosyalarda bunun testi yok.)
- `move_folder` ve `delete_folder`, yolun altındaki bütün dosyalar üzerinde tek bir transaction'dır.
- `read_bytes` en çok 1 MiB; `get_object` çağıranın `max_size` değeriyle sınırlı.
- Bir süpürme en çok üç saniye çalışır, karşılaştırmanın bir adımı 1000 ada bakar; compaction her 120. süpürmede.
- Disk `min(512 MiB, disk/20)` boş bırakır.
- Oyuncu başına dosya sayısı varsayılan 100, ayar üst sınırı 10000. Bir hesabın, silinip henüz temizlenmemiş olanlar dahil bu sunucudaki bütün oyunlarında 10000 dosyası ya da daha çoksa planının bulut kaydının her 16 KB'ı için bir dosyası, bir oyunun da 10000 boş klasörü olabilir: Kura her nesnenin adını bellekte tutar.

## 8. Nasıl test edilir

- [`backend/tests/e2e/storage.py`](../../tests/e2e/storage.py): `test_storage` (ayar varsayılanları, yükleme, replace, erişim, klasörler, bağlantılar, limitler) ve `test_file_tunnels` (HTTP olmayan taşımalarda yükleme ve indirme, hiçbir diskte olmayan boyutlar, tek oturumda çok dosya) ve `test_file_check` (hiçbir satırın adlandırmadığı baytlar gider, adlandırılanlar kalır). `faults.py` içinde `test_refused_upload` var: veritabanı baytlarla dosya arasında gider. Testler `ANSEKAI_KEEP_DELETED=0` ve `ANSEKAI_FILE_CHECK=5` ile çalışır. Bu dosyada ayrıca `test_cache` var; o storage dosyalarıyla ilgili değil.
- [`backend/tests/e2e/way_back.py`](../../tests/e2e/way_back.py): `test_files_in_copies`, root'un yolları her yanlış sorma biçimiyle, ve her dosyanın bir pakete giden ve boş bir depoya dönen yolu.
- `valid_name`, `clean_folder` ya da `shown_inline` için birim testleri: (unclear: `backend/tests/*.cpp` içinde bulunamadı).
- e2e çalıştırması canlı sunucu, PostgreSQL ve `psql` ister (test doğrudan SQL yazar).

## 9. Nasıl eklenir ya da değiştirilir

1. **Yeni JSON çağrısı (örn. `storage.copy`).** `routes.cpp` içinde: `client_call`'daki kontrole ve işleyiciye yöntemi ekle, `server_call`'a bir dal ekle, rotayı `add_routes` içinde kaydet. SQL'i `storage.cpp`'ye koy, `storage.hpp`'de bildir. Bir e2e kontrolü ve bir CHANGELOG satırı ekle.
2. **Yeni dosya alanı.** Yeni migration (`020`/`021`'i asla düzenleme). `File`, `ANSEKAI_FILE_COLUMNS` ve `file_from` (aynı sırada), `commit_file`/`update_file` içindeki `INSERT` ve `UPDATE`, `file_json` güncellenir; `open_upload` ve `update_json` içinde okunur.
3. **Yeni ayar.** `Settings` içinde alan, `parse_settings` içinde aralık kontrollü okuma, `change_settings` içinde kontrol ve kaydetme, gereken yerde kullanma. Panel ve SDK'lar JSON anahtarını okur.
4. **Yeni erişim seviyesi.** `known_access`, `readable`, `list_files` ve `list_folders` içindeki `access <> 'private'` süzgeçleri, yeni bir migration'da tablo kontrolü değişir; imzayı da düşün (erişim imzalanır).
5. **Yeni inline tür.** `shown_inline` içindeki `kShown` dizisine ekle (boyutunu düzelt). Yalnız betik çalıştıramayan türler.
6. **Yeni tünel alanı.** `open_tunnel` içinde sorgu alanlarını kopyalayan döngüye anahtarı ekle; `open_upload` içinde `request.query_value` ile oku.
7. **Bayt yazan her yeni yol.** Önce bir `storage_trash` satırı ekle, commit'te sil, hata olunca `-infinity` vadesiyle, veritabanına sorulamayan yerde `refuse_later` ile bırak. Nesnenin adı yeniden gelebiliyorsa trash satırını, baytlar var mı diye bakmadan önce yaz. Yeni biçimli bir adı `kNamed` de bilmeli, yoksa baytları hiç silinmez.
