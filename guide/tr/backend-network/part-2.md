# backend-network — bölüm 2: network.cpp, peers.cpp, protocol.cpp

## Bu bölüm nedir

Ansekai bir oyun arka ucudur (game backend). Bir Ansekai kurulumu bir **sunucudur** (server). Birçok sunucu tek bir **ağ** (network) olarak birlikte çalışabilir. Bir ağın içinde iki rol vardır. **Main**, ağın sahibi olan tek sunucudur: ağı o kurmuştur, imzalama anahtarı onda durur ve "üye kartlarını" imzalayan tek sunucu odur. **Node**, main'in ağına katılmış diğer her sunucudur. Her sunucuya **üye** (member) denir. Her üyenin bir **adı** (`eu-1.example.com` gibi bir alan adı) ve bir **bölgesi** (`Europe` gibi bir etiket) vardır. **Home**, bir oyunun yaşadığı üyedir; **room**, canlı bir oyun oturumudur; **Self packet**, **plugin**, **loop** ve **world** ise Ansekai'nin burada anlatılmayan diğer parçalarıdır. Tsunagi, Ansekai'nin üzerine kurulduğu io_uring ağ motorudur; Kura nesne deposudur (object store) (ikisi de burada konu değil, `peers.cpp` içinde yalnızca Tsunagi'nin olay döngüsü kullanılır).

Bu bölümde üç dosya vardır. `network.cpp` "üyelik" kodudur: yeni bir sunucunun bir ağa nasıl katıldığı, main'in her üye için sertifikayı (imzalı üye kartı) nasıl imzaladığı, anahtarların nasıl yenilendiği, bir üyenin nasıl çıkarıldığı, her sunucunun hangi veritabanlarına ulaştığı ve `/api/network` ile `/api/admin/network` altındaki yönetici rotaları. `protocol.cpp` çok küçüktür: sunucular farklı sürümlerle çalışırken birbirleriyle konuşmak için kullandıkları "biçim numarasını" (protokol sürümü) tutar. `peers.cpp` üyeler arasındaki hızlı yoldur: her çağrı için yeni bir HTTPS isteği yapmak yerine her üyeye bir TCP bağlantısı (şifreyle mühürlenmiş) ya da bir QUIC bağlantısı açık tutar ve çok sayıda çağrıyı bunun üzerinden gönderir. Bu yol çalışmazsa çağıran taraf düz HTTP'ye geri döner (fallback).

İlgili başlık dosyaları `backend/include/ansekai/network/` içindeki `network.hpp`, `peers.hpp` ve `protocol.hpp` dosyalarıdır. Modülün diğer dosyaları (`gossip`, `homes`, `updating`, `releases`, `rollouts`, `quic_client`) başka bölümlerde anlatılır; burada yalnızca bu dosyalar onları kullandığında adları geçer.

## Baştan sona nasıl çalışır

Bir ağa katılma, adım adım:

```
admin (Network page)                                     main
--------------------                                     ----
"Add a server" ---POST /api/admin/network/invite-------> admin_invite(): keeps the hash of a secret, answers the join code once

new server (node)
-----------------
setup_node / start: parse_invite() reads the code (network, secret, key of the main, address of the main)
  join_main ------POST /api/network/join---------------> join()
                                                           checks code, name, region, format
                                                           certify() signs a card, the code is used up
            <--------------------------------------------- certificate, gossipKey, ticketKey, memberSecret, networkSecret, scylla, members
  the answer has to be signed with the key in the code
  store_join: save everything, set setup_done
  gossip and peers now run
every minute: refresh_key ---POST /api/network/key-----> key_for_member() (memberSecret and a signature of the member key)
```

1. Main, kurulum sayfasıyla oluşturulur. `create()` ağ kimliğini (id), ağ sırrını (secret), gossip anahtarını, main'in bilet imzalama çiftini ve main'in kendi üye çiftini üretir, sonra kendi sertifikasını imzalar.
2. Admin yeni bir node için bir **katılım kodu** yapar (metin olarak `ansekai-join:<id>:<secret>:<main'in anahtarı>:<main'in adresi>`); kod bir kez ve bir saat geçerlidir. Node'a bu kod ve kendi adı verilir. `setup_node()` (kurulum sayfasından) ya da `start()` (`.env` değerlerinden) `join_main()` çağırır; o da main'in `/api/network/join` adresine istek gönderir.
3. Yalnızca main kabul eder. `join()` adı, bölgeyi, protokol biçimini ve adın alınıp alınmadığını kontrol eder, tek bir transaction içinde kodu kullanılmış yapıp üye satırını kaydeder, bir sertifika imzalar, `gossip::admit` çağırır ve admine haber verir. Cevap, yeni node'un ihtiyaç duyduğu her şeyi taşır.
4. Node cevabı çok dikkatli denetler (`join_main`, `store_join`): yalnızca kodla gelen anahtara güvenir, `site_settings` ile `network_members` içine kaydeder.
5. Bundan sonra her dakika node'un bakım döngüsü (`homes.cpp` içinde) `refresh_key()` (main'den en yeni gossip anahtarını, çıkarılan ve unutulan üyeleri, ScyllaDB girişini, sertifikayı ve transport'u ister) ile `write_members()` (güvenlik duvarı için üye adreslerini bir dosyaya yazar) çağırır.
6. Üyeler birbiriyle konuşurken `homes::call_member` (`homes.cpp` içinde) ve `rooms/network.cpp`, `peers::call()` çağırır. O da ağın transport'unu (`http`, `tcp` ya da `quic`) kullanır. TCP'de iki üye imzalı bir hello yapar, ortak bir anahtar üretir ve sonra mühürlenmiş frame'ler gönderir. Bir şey ters giderse `call()` boş döner ve çağıran HTTP kullanır.

Biçim numarası: her sunucu okuyabildiği biçim aralığını yayınlar (`kOldest` ile `kNewest` arası). `protocol::sending()`, yaşayan her üyenin okuyabildiği en yeni biçimdir. Şu anda bu sürüm 2 ve 3'ü okur; her üye geçince ağ 3 ile konuşur.

## Dosyalar

### `backend/include/ansekai/network/protocol.hpp` ve `backend/src/network/protocol.cpp` — sunucudan sunucuya mesajların biçim numarası

Farklı sürümlerdeki sunucular yine de birbirini anlamalıdır. Gönderdikleri her şeyin (gossip paketleri, çağrılar, biletler, sertifikalar) bir biçim numarası vardır. Bir değişiklik iki sürüm sürer: birinci sürüm yeni biçimi okur ama hâlâ eskisini gönderir; ikinci sürüm, herkes okuyabildiğinde yeniyi gönderir; daha sonraki bir sürüm eskiyi okumayı bırakır. Bu dosya bu kuralı kodda tutar.

#### `namespace ansekai::network::protocol`
Aşağıdaki her şey burada yaşar.

#### `kOldest` (sabit, değeri 2)
Bu sürümün hâlâ okuduğu en eski biçim. Biçim 2'de her üye gossip'i, çağrılarını ve bağlantılarının hello'sunu kendi anahtarıyla imzalar. Yalnızca gossip anahtarı artık hiçbir şeyi açmaz. `readable`, `overlaps`, `sending`, `network.cpp` içindeki `protocol_json`, gossip ve `site.cpp` tarafından kullanılır.

#### `kNewest` (sabit, değeri 3)
Bu sürümün okuduğu ve gönderebildiği en yeni biçim. `overlaps`, `sending` ve `admin_network` tarafından kullanılır. Biçim 3 hatta aynı görünür: imzalı bir çağrı alıcısını söyler ve bir kez geçerlidir (`rooms/network.cpp`), bir üye de ScyllaDB'ye yazdığını imzalar (`usage/shared.cpp`).

#### `kHeader` (sabit, `"X-Ansekai-Protocol"`)
Bir çağrının biçim numarasını taşıyan HTTP başlığı (header) adı. `network.cpp` içindeki `post_json` ve `homes.cpp` ekler; `site.cpp` okur; `of()` ayrıştırır.

#### `readable(int format)` (constexpr)
`kOldest <= format <= kNewest` ise true döner. Çağıranlar: `join`, `shares_format`, `peers.cpp` (eski hello'ya hâlâ izin var mı: `readable(1)`), `rooms/network.cpp`, `gossip.cpp`, `site.cpp`. Bugün `readable(1)` false'tur, dolayısıyla eski tarz her yol (yalnızca gossip anahtarlı hello, anahtarsız üye) kapalıdır.

#### `overlaps(int oldest, int newest)` (constexpr)
`[oldest, newest]` aralığı bu sürümle en az bir biçimi paylaşıyorsa true. `network.cpp` içindeki `shares_format` tarafından kullanılır.

#### `sending()` — `protocol.cpp` içinde
Göndermek için kullanılacak biçimi döndürür. `kNewest` ile başlar, sonra `"dead"` olmayan her üyenin gossip sağlığına (health) bakar ve bunların arasındaki en küçük `newest` değerine iner (0 bildiren üye biçim 1 sayılır). `kOldest`'in altına hiç inmez. Yani tek bir eski üye, güncellenene kadar herkesi geride tutar. Yan etki: gossip sağlık haritasını kopyalar (gossip içindeki bir kilit). Çağıranlar: `post_json`, `homes.cpp`, `admin_network`, `observe.cpp`.

#### `of(const http::Request &request)` — `protocol.cpp` içinde
Bir isteğin `X-Ansekai-Protocol` başlığını okur. Başlık yoksa çağrı, biçimlerin numarası olmadığı zamandan gelmiştir, bu yüzden 1 döner. Başlık sayı değilse 0 döner (0 hiçbir zaman okunabilir değildir). `std::from_chars` kullanır. Çağıran: `site.cpp` (biçimi okunabilir olmayan bir ağ çağrısını reddeder).

#### `software()` — `protocol.cpp` içinde
Bu sunucunun yapı (build) metnini döndürür: `ANSEKAI_VERSION` (derleme zamanı makrosu) ve sürümden (release) kurulmuş bir sunucuda ardından `" · release <n>"`. Numara, bir mutex altında her 10 saniyede bir (`kReadEvery`) yeniden okunur: main, burada çalışan sürüme kurulum olmadan yeni bir numara verebilir (`release.sh` içindeki `renumber`) ve gossip o zaman yenisini söyler. Kopya döndürür, her thread çağırabilir.

#### `read_release(const std::string &state_path)` — `protocol.cpp` içinde
Bu programın sürümünün nerede olduğunu aklında tutar ve numarasını ilk kez okur. `folder_of_release` sürecin kendi yolunu (`/proc/self/exe`) alır: `<release>/src/Ansekai/backend/build/ansekai` içinde sürümün klasörü beş adım yukarıdadır ve içinde bir `version` dosyası varsa sayılır. `current` bağlantısına bakılmaz, o sırada başka bir sürümü gösteriyor olabilir. Sonra `running_release` o klasördeki `manifest.json` dosyasının `sequence` değerini alır; klasörü daha eski bir `release.sh` açtıysa orada manifest yoktur ve aynı version'ı adlandırdığı sürece `<state_path>/manifest.json` sayılır. Böylece önceki sürüme dönen bir sunucu, en son ne kurulmuş olursa olsun çalıştırdığını söyler. Kaynaktan derlenen bir sunucuda ikisi de yoktur ve düz sürümü korur. `main.cpp` içinden `config.release_state_path` ile bir kez çağrılır.

#### `release_of(std::string_view software)` — `protocol.cpp` içinde
Bir sunucunun yapısı için söylediği metinde `kReleaseMark` (`" · release "`) işaretinin ardındaki numara; kaynaktan derlenmiş ya da henüz duyulmamış biri için -1. `rollouts.cpp` ve `releases.cpp` kullanır.

#### `is_older(software, than)` — `protocol.cpp` içinde
Bir yapının ötekinden eski sürümde olup olmadığı, ikisinin de ilk boşluktan önceki sayılarına göre. Hiçbir şey söylemeyen ya da sürüm olmayan bir şey söyleyen eski sayılmaz. Sayılmayan kullanım uyarıları ve main'i geri dönen bir node kullanır.

#### anonim `release_folder`, `release_state`, `software_text`, `read_at`
Sürümün klasörü, `release.sh`'nin durum klasörü, `software()` fonksiyonunun döndürdüğü metin ve ne zaman okunduğu; hepsi `mutex` altında.

### `backend/include/ansekai/network/network.hpp` — network.cpp'nin dış yüzü

Aşağıda `network.cpp` altında listelenen fonksiyonları bildirir. Projenin include kuralının istediği gibi yalnızca config, database, router ve json dosyalarını include eder.

### `backend/src/network/network.cpp` — üyelik, sertifikalar, anahtarlar ve yönetici rotaları

Bu dosya beş iş yapar. (1) Katılma: admin bir kod yapar ve yeni bir sunucu ağa onunla girer. (2) Sertifikalar: main her üye için "bu ad, bu rol, bu bölge, bu açık anahtar" diyen bir kart imzalar. (3) Anahtarın ömrü: gossip anahtarı, ağ sırrı, çıkarılan ve unutulan üyeler itilir (push) ve çekilir (pull). (4) Veritabanları: her sunucunun hangilerine ulaştığı ve ScyllaDB girişi. (5) Katılma protokolü ve yönetici ağ sayfası için HTTP rotaları.

Tüm rotalar `RouteMode::Blocking` kullanır; bu, router'ın onları bir worker thread üzerinde çalıştırdığı anlamına gelir, yani veritabanını ve ağı serbestçe kullanabilirler.

Dosyanın başında özel sabitler ve yardımcılardan oluşan anonim bir namespace tanımlanır. Public fonksiyonlar bundan sonra tanımlanır ve ikinci bir anonim namespace (`members_file`, `addresses_of`) ortada yer alır.

#### Sabitler (dosyanın başı)
- `kKeyPrefix` = `"ansekai-net:"`: bir ağ anahtarının başlangıcı. Anahtar `ansekai-net:<id>:<secret>` biçimindedir. Üyeler bir sürüm isterken onu gösterir, kimseyi ağa almaz.
- `kInvitePrefix` = `"ansekai-join:"`: bir katılım kodunun başlangıcı.
- `kInviteBytes` = 32: bir kodun sırrı 32 rastgele bayttır, 64 hex harf.
- `kInviteLife` = `"1 hour"`: bir kodun ne kadar geçerli olduğu.
- `kMaxInvites` = 20: aynı anda sunucusunu bekleyebilen kodlar.
- `kMaxLogin` = 200: ScyllaDB kullanıcısının ya da şifresinin harfleri.
- `kIdBytes` = 6: id 6 rastgele bayttır, yani 12 hex harf.
- `kSecretBytes` = 24: sır 24 bayttır, 48 hex harf.
- `kGossipKeyBytes` = 32: gossip anahtarı 32 bayttır, 64 hex harf.
- `kMaxRegion` = 40: en uzun bölge metni.
- `kTicketKeySize` = 64: hex olarak bir Ed25519 açık anahtarı 64 harftir.
- `kMemberSecretBytes` = 32: üye başına sır 32 bayttır, 64 hex harf.
- `kCertificatePrefix` = `"ansekai-member"`: her imzalı sertifika metninin ilk satırı; başka bir şey için yapılmış bir imza sertifika olarak yeniden kullanılamaz.
- `kMaxProofAge` = 60 saniye: bir "kanıtın" (zamanlı HMAC) en fazla ne kadar eski olabileceği.
- `kDefaultRegion` = `"Default"`.
- `kMaxName` = 253: en uzun alan adı.
- `kTimeoutSeconds` = 10: `post_json` için curl zaman aşımı.
- `kLookupTimeout` = 3 saniye: `write_members`'ın tüm üyeler için ad sunucusuna birlikte verdiği süre.
- `kKeepAddress` = 10 dakika: bir adın artık göstermediği adres bu kadar daha açık kalır; bazı adlar adreslerini sırayla verir.
- `kKeepAnswered` = 24 saat: bir üyenin cevap verdiği adresin, adı başka yere götürürken ne kadar açık kalacağı.
- `kMaxAnswered` = 4, `kMaxAddresses` = 8: bir üyenin hatırlanan adresleri ve adından dosyaya giren adresler. `ansekai-firewall` çok uzun bir dosyayı yok sayar, bu yüzden kimse onu dolduramamalı.

#### `struct Key { id, secret }` (özel)
Ayrıştırılmış bir ağ anahtarı. `parse_key` döndürür.

#### `forgotten`, `is_forgotten(key)`, `load_forgotten(database)` (özel)
Adminin unuttuğu üyelerin açık anahtarları, bellekte ve bir mutex altında. `load_forgotten` onları başlangıçta ve her değişiklikten sonra `network_forgotten` tablosundan okur. `certified` her sertifikaya burada bakar; böylece yeniden serbest kalmış bir adın eski kartı hiçbir şeyi açmaz. `usage/shared.cpp` aynı tabloyu böyle bir üyenin imzaladığı aylar için okur.

#### `struct Invite { network, secret, ticket_key, main }` (özel)
Ayrıştırılmış bir katılım kodu: ağ id'si, bir kez geçerli olan sır, main'in imzaladığı açık anahtar ve main'in adresi. Anahtar, cevap veren sunucudan değil adminden gelir; bu yüzden yeni üyenin bütün güveninin köküdür.

#### `hex(text, size)` (özel)
`text` tam olarak `size` karakter içeriyorsa ve hepsi `0-9a-f` ise (yalnızca küçük harf) true. Id'leri, sırları ve açık anahtarları denetlemek için kullanılır.

#### `parse_key(text)` (özel)
`ansekai-net:<12 hex>:<48 hex>` alır ve bir `Key` döndürür; önek, iki nokta ya da hex biçimleri yanlışsa boş döner. Çağıran: `is_network_key`.

#### `invite_text(invite)` (özel)
Dört parçadan bir katılım kodunun metnini kurar. `admin_invite` kullanır; kodun tamamı yalnızca orada bulunur.

#### `same(left, right)` (özel)
Eşit uzunluğu denetledikten sonra iki metni sabit zamanda (`CRYPTO_memcmp`) karşılaştırır. Her sır için `==` yerine bunu kullanın; böylece zamanlama sırrı sızdıramaz.

#### `text_field(body, name)` (özel)
Bir JSON nesnesinden metin alanı okur; alan yoksa ya da metin değilse `""` döner. İstek gövdelerini güvenle okumak için her yerde kullanılır.

#### `protocol_json()` (özel)
Bu sürümün `{"software", "oldest", "newest"}` değerlerini döndürür. İki taraf biçimleri karşılaştırabilsin diye katılma isteklerine ve cevaplarına konur.

#### `shares_format(body)` (özel)
`body["protocol"]` değerini (`oldest`, `newest`) okur. Karşı taraf bir şey söylemezse `1..1` sayılır (numaralardan önceki zaman) ve sınama `readable(1)` olur. Aksi halde `protocol::overlaps` çağırır. `join` ve `join_main` içinde kullanılır.

#### `no_shared_format()` (özel)
HTTP 426 cevabını `{"error":"protocol_unsupported","protocol":{...}}` olarak kurar.

#### `valid_name(name)` (özel)
Bir sunucunun adresi ve fazlası değil: isteğe bağlı bir `http://` ya da `https://`, bir ana bilgisayar adı ve isteğe bağlı 1-5 haneli bir port. Ana bilgisayar adı bir harf ya da rakamla başlar ve yalnızca harf, rakam, `.` ve `-` içerir; bir IPv6 adresi köşeli parantez içinde durur. Şemadan sonra en fazla 253 karakter. Addan önceki bir kullanıcı ya da porttan sonraki bir yol onu geçersiz yapar, çünkü sunucuların betikleri ondan adres kurar. Adın güvenli olup olmadığını söylemez; o iş `allowed_address` içindedir.

#### `parse_invite(text)` (özel)
`ansekai-join:<12 hex>:<64 hex>:<64 hex>:<adres>` metnini bir `Invite` olarak okur; bir parçanın biçimi yanlışsa ya da adres `valid_name` değilse boş döner. Çağıranlar: `start`, `setup_node`.

#### `trim_name(name)` (özel)
Sondaki eğik çizgileri ve boşlukları, sonra baştaki boşlukları ve sekmeleri siler. Tamamen boş bir metin için `""` döner. `clean_region` tarafından da kullanılır.

#### `own_name(config)` (özel)
Bu sunucu bir ağ kurarken kullandığı ad: `config.node_name`, boşsa `config.public_url`; kırpılır; baştaki `https://` silinir. `create` tarafından kullanılır.

#### `members_json(database)` (özel)
`network_members` tablosunu rol, katılma zamanı, ad sırasıyla okur ve ad, rol, `joinedAt` (UTC ISO metni), `gossipPort`, `region` ve ayrıştırılmış `certificate` içeren bir JSON dizisi döndürür. `join` (cevap) ve `admin_network` içinde kullanılır.

#### `port_field(body, name)` (özel)
En fazla 65535 olan işaretsiz bir tamsayıyı `uint16_t` olarak okur, aksi halde 0. `gossipPort` için kullanılır.

#### `post_json(url, body)` (özel)
Gövde `http::collect` üzerinden okunur; 32 MiB'ı aşan bir cevap cevap sayılmaz. libcurl ile JSON gönderir ve `{status, body}` döndürür; status `0` hiçbir şeyin cevap vermediği anlamına gelir (curl hatası). `Content-Type`, protokol başlığı (`protocol::sending()`), 10 saniyelik zaman aşımı ve `CURLOPT_NOSIGNAL` (thread'lerde gerekli) ayarlar. Çağıran thread'i bloke eder. TLS ayarlarını kendisi DENETLEMEZ: curl'ün varsayılanlarını kullanır, yani HTTPS normal şekilde denetlenir. Çağıranlar: `join_main`, `refresh_key`.

#### `join_main(invite, name, region, gossip_port, own)` (özel)
`std::expected<json, Response>` döndürür. Katılma isteğini kodun söylediği main'e gönderir: ağ id'si, kodun sırrı, ad, bölge, gossip portu, protokol aralığı ve bu sunucunun yeni üye açık anahtarı. Cevabı yalnızca bunların HEPSİ doğruysa kabul eder: status 200; cevaptaki `network` kodunkiyle aynı; bir üye dizisi var; gossip anahtarı 64 hex harf; bilet anahtarı koddaki anahtara eşit; sertifika bu anahtarla bu ad, `node` rolü ve bu bölge için `certified(...)`; sertifikadaki üye anahtarı kendi açık anahtarımıza eşit; ve üye sırrı 64 harf. Başka bir anahtarla imzalanmış bir cevap, hangi adresten gelirse gelsin başkasındandır. Biçimi örtüşmeyen iyi bir cevap 426 `protocol_unsupported` verir.
Main'in bir reddi (400, 403, 409, 426) `error` değeriyle aynen iletilir, örneğin `wrong_join_code` ya da `name_taken`. Başka her şey (ağ kapalı, 5xx, main'den olmayan bir cevap) 502 `main_unreachable` verir. Her biri `std::cerr`'e bir satır yazar.

#### `take_scylla(database, answer)` (özel)
Main'in bir cevabındaki ya da ittiği ScyllaDB girişini `site_settings` içine kaydeder; şifre `site::secrets::seal` ile kilitlenir. `scylla` nesnesi olmayan bir cevap hiçbir şeyi değiştirmez. Çağıranlar: `store_join`, `node_rekey`, `refresh_key`.

#### `store_join(database, invite, name, region, language, answer, own)` (özel)
Başarılı bir katılmayı tek bir transaction içinde kaydeder. Tek `site_settings` satırını `WHERE setup_done = false` ile günceller: `setup_done`, rol `node`, dil, ağ id'si ve sırrı, node adı, gossip anahtarı, bölge, bilet açık anahtarı, sertifika, üye sırrı ve üye anahtar çiftini ayarlar. Hiçbir satır güncellenmediyse (kurulum zaten bitmiş) false döner ve transaction yıkıcı (destructor) tarafından geri alınır. Sonra cevaptaki her üyeyi `network_members` içine ekler, ama YALNIZCA ad geçerliyse, rol `main` ya da `node` ise ve üyenin sertifikası main'in bilet anahtarıyla imzalanmışsa. Listenin imzalı olmayan bir satırı kimseyi eklemez. Ağ sırrını ve ScyllaDB girişini de saklar (`take_scylla`). Commit eder, sonra `site::load` önbellekteki ayarları tazeler ve `scylla::login_changed` bu girişle bağlanır. Çağıranlar: `start`, `setup_node`.

#### ileri bildirimler (forward declarations) `push_keys`, `proof_of`, `now_seconds` (özel)
Tanımlarından yukarıdaki fonksiyonlar kullandığı için önceden bildirilir; aynı namespace içinde daha sonra tanımlanırlar.

#### `scylla_json(settings)` (özel)
ScyllaDB girişi `{user, password}` olarak; onu alabilecek bir üye için: `join` ve `key_for_member` cevaplarında ve `push_keys` içinde.

#### `member_key_text(text)` (özel)
Metin 64 harflik hex ise true; bir Ed25519 açık anahtarının biçimi. `certified` tarafından da kullanılır.

#### `join(request, config)` (özel rota işleyicisi, `POST /api/network/join`)
Katılım kodu gösteren yeni bir node'u kabul eder. Adımlar:
1. Sunucunun bitmiş kurulumu ya da ağı yoksa: 404.
2. Bir **node** üzerinde: 404 `not_the_main`. Kod doğrudan main'e gider, yoldaki bir node onu kendine saklayabilirdi.
3. Gövde JSON (`auth::is_json`) ve bir nesne olmalıdır, yoksa 400 `invalid_request`.
4. `invite` bir kodun sırrının biçiminde ve `network` bu ağ olmalıdır, yoksa 403 `wrong_join_code`. Ağ anahtarı burada hiçbir şeyi açmaz. Sonra kod hash'iyle aranır: olmayan, kullanılmış, süresi geçmiş ya da başka bir ad için olan bir kod aynı 403'ü verir. Aşağıdaki cevapları, örneğin hangi adların alındığını, yalnızca iyi bir kodu olan duyar.
5. Ad geçerli (400 `invalid_name`) ve izinli olmalıdır (`allowed_address`, yoksa 400 `insecure_name`).
6. Biçim denetimi `shares_format`, yoksa 426.
7. Bölge: boş ise `Default`, değilse `clean_region`; geçersizse 400 `invalid_region`.
8. `network_removed` içindeki bir ad 409 `name_removed` verir.
9. `memberKey` 64 hex harf olmalıdır, yoksa 400 `invalid_member_key`: her üye kendi anahtarıyla imzalar. `takesGames`, yani sunucuda yeni oyun açılıp açılmayacağı, bir evet ya da hayırdır (yoksa 400 `invalid_request`); bu sorudan önceki bir sunucu kabul eder.
10. `network_members` içinde zaten olan bir ad 409 `name_taken` verir. Bir üyenin adı kendisinindir; temiz olarak geri dönen bir sunucu, admin eskisini unuttuktan sonra alınır. Orada sırrı olmayan biri hiç kabul edilmemiştir: onu gossip getirmiştir, bu main'in geldiği kopyadan sonra katılmış bir sunucu gibi, ve katılabilir.
11. Bir sertifika imzalar (`certify`, main'in `ticket_private` anahtarıyla) ve yeni rastgele bir üye sırrı üretir.
12. Tek bir transaction içinde: kod kullanılmış olur (`network_invites` üzerinde, hash'iyle yalnızca kullanılmamış, süresi geçmemiş ve bu ad için olan kodu bulan bir UPDATE; yoksa 403 `wrong_join_code`) ve üye eklenir (başkası daha hızlıysa 409 `name_taken`). Tek kodla gelen iki sunucu burada birbirini bekler; başarısız olan bir katılma kodu geçerli bırakır. Üye sırrı kilitli saklanır (`site::secrets::seal`), `signs_keys` baştan true olur.
13. `gossip::admit(...)` üyeyi gossip'e hemen bildirir ve admin, adı ve bölgesiyle "A server joined the network" bildirimini alır.
14. Cevap: ağ id'si, gossip anahtarı, bilet açık anahtarı, sertifika, üye sırrı, ağ sırrı, ScyllaDB girişi, saklandığı hâliyle `takesGames`, protokol aralığı ve üye listesi.
Cevap gizli materyaldir; yalnızca bir kod gösteren sunucuya, HTTPS üzerinden gider (bkz. `allowed_address`).

#### `transports_json()` (özel)
http, tcp ve quic için `peers::counts` değerlerinden `{calls, fellBack, averageUs}` döndürür. `admin_network` tarafından kullanılır.

#### `admin_network(request)` (özel rota işleyicisi, `GET /api/admin/network`)
Yalnızca yönetici (`site::admin_of`, değilse sayfayı gizlemek için 404 `not_found`). Ağ sayfasının verisini kurar: her üye için status, lastSeen, software, protokol aralığı, peer portu, güncelleme bilgisi (son tarih ve room'lar) `signs` (sertifikasında üye anahtarı olup olmadığı), `takesGames` ve orada kaç oyunun yaşadığını söyleyen `games`. Status gossip sağlığından gelir; bu sunucu kendini `alive` işaretler ve kendi yazılımını, protokol aralığını ve güncelleme durumunu doldurur. Gossip'in duymadığı bir üye `"unknown"` olur. Göndermeden önce her girdiden `gossipPort` ve `certificate` alanlarını çıkarır. En üst seviyede ağ id'si, `invites` (hâlâ geçerli olan katılım kodları: `id` olarak hash'in ilk 16 harfi, kimin için oldukları ve ne zaman bittikleri; kodun kendisi yalnızca bir kez gösterilir), bu sunucunun adı ve bölgesi, gönderilen `format`, `newestFormat`, mevcut `transport` ayarı ve `transports` sayaçları vardır.

#### `admin_invite(request)` (özel rota işleyicisi, `POST /api/admin/network/invite`)
Yalnızca yönetici, main üzerinde (409 `not_the_main`). Gövde `{name}`; boşsa kod herhangi bir sunucu içindir. Bir ad geçerli olmalı (400 `invalid_name`), çıkarılmış olmamalı (409 `name_removed`) ve alınmış olmamalıdır (409 `name_taken`). 7 günden önce biten kodlar silinir; `kMaxInvites` kod açıkken 409 `too_many_codes` cevaplar. Rastgele bir sır üretir, `network_invites` içinde ad ve bir saat sonraki bitişle birlikte yalnızca SHA-256'sını saklar ve 201 `{code, name, expiresAt}` cevaplar. Kod bir daha okunamaz.

`again: true` ile ad, ağda olan bir node'unki olabilir: içine biri girmiş ve kopyadan anahtarsız geri gelmiş olan (`restore.sh node --sign-out`). Üye anahtarı `network_forgotten` içine gider, sırrı boşaltılır ve iki ortak anahtar yenilenir (`forget_key`, `new_keys`, `after_out`; önce üyenin satırı, sonra ayarlar, böylece o satırı beklemek başka kimseyi durdurmaz); eskileri kimdeyse kod kullanılmadan önce dışarıdadır. Satırı ve oyunları kalır, katıldığında adminin false yaptığı `takes_games` de false kalır.

#### `admin_uninvite(request)` (özel rota işleyicisi, `POST /api/admin/network/uninvite`)
Yalnızca yönetici. Gövde `{id}`, `invites` içindeki id. Kullanılmamış kodu siler, artık hiçbir şeyi açmaz. Olmayan ya da kullanılmış bir kod için 404 `code_not_found`.

#### `databases_here()` (özel)
Bu sunucunun kendisi hakkında söylediği: `{postgres, scylla, scyllaProblem, rests}`. PostgreSQL'e `SELECT 1` ile, ScyllaDB'ye `scylla::probe()` ile sorulur; küme ayarlanmamışsa `scylla` null'dur. `scyllaProblem`, kümenin en son söylediğidir (`scylla::problem`). `rests`, `rests_here`'dan gelir.

#### `rests_here()`, `rests_of(state)`, `name_rests(database, rests)` (özel)
Kodu bu sunucuda dinlenen oyunlar ve hesaplar (`core::crashes::rests`), en çok `kMostRests` tane, `{game, account, until}` olarak. `rests_of` bir node'un cevabından yalnızca bu biçimde olanı alır. `name_rests` oyunun adını ya da hesabın e-postasını ekler.

#### `node_databases(request)` (özel rota işleyicisi, `GET /api/network/databases`)
Main bir node'a veritabanlarını sorar. `node_rekey` ile aynı bilet kuralı, yoksa 404. `databases_here()` cevaplar.

#### `admin_databases(request)` (özel rota işleyicisi, `GET /api/admin/network/databases`)
Yalnızca yönetici. Her node'a aynı anda sorar (`homes::call_member` ve 60 saniyelik bir biletle `std::async`) ve kendi veritabanlarına bakar. `{members, scylla}` cevaplar: `members` her adı durumuna eşler; cevap vermeyen ya da bu rotası olmayan bir sürüm çalıştıran node için null'dur ve bir node'dan yalnızca doğru türdeki alanlar alınır, bir sorunun metni bütün bir harfte 200 bayta kesilir. `scylla`, burada bir küme ayarlı olup olmadığını, sayfada yazılan kullanıcıyı ve bir şifre saklanıp saklanmadığını söyler, şifreyi asla söylemez.

#### `lift_here(body)`, `admin_lift(request)`, `node_lift(request)` (özel, `POST /api/admin/network/lift`, `POST /api/network/lift`)
Yönetici, bir sunucunun bitmesinin suçunun bir oyunda ya da hesapta olmadığını gördü. Gövde `{member, game, account}`, son ikisinden biri. Bu sunucu için `core::crashes::lift` çağırır, başka biri için gövdeyi `lift` için bir üye biletiyle gönderir. Orada dinlenmiyorsa 404 `rest_not_found`, kimsenin taşımadığı bir ad için `member_not_found`.

#### `admin_scylla(request)` (özel rota işleyicisi, `POST /api/admin/network/scylla`)
Yalnızca yönetici. Gövde `{user, password}`, her biri en fazla `kMaxLogin` harf; kullanıcısız bir şifre 400 `invalid_login` verir. Boş bir kullanıcı girişi kaldırır, şifresiz bir kullanıcı oradaki şifreyi korur. Girişi şifre kilitli olarak kaydeder, ayarları yeniden yükler, `scylla::login_changed` çağırır ve `push_keys` ile node'lara verir.

#### `admin_transport(request)` (özel rota işleyicisi, `POST /api/admin/network/transport`)
Yalnızca yönetici. Gövde `{"transport": "http|tcp|quic"}` JSON ve geçerli bir ad olmalıdır, yoksa 400 `invalid_transport`. `site_settings` içine `peer_transport` yazar ve ayarları yeniden yükler (bu da `peers::set_transport` çağırır). Node'lar bunu bir sonraki `refresh_key` çalıştırışlarında öğrenir. Not: bu sunucunun main olup olmadığını denetlemez (belirsiz: bir node'un yöneticisi bunu ayarlayabilir, ama bir sonraki `refresh_key` onu main'in değeriyle ezer).

#### `admin_games(request)` (özel rota işleyicisi, `POST /api/admin/network/games`)
Yalnızca yönetici, main üzerinde (409 `not_the_main`), kritik. Gövde `{name, takes}`: ağın bir sunucusu (404 `member_not_found`) ve bir evet ya da hayır. Yalnızca `homes::place`'in okuduğu `network_members.takes_games` sütununu yazar. Güncelleme, o anda bu sunucuya yazılan bir oyunu bekler (`homes::hold`); cevaptan sonra hiçbiri gelmez. Gossip bu sütuna asla dokunmaz.

#### `admin_setup(request)` (özel rota işleyicisi, `POST /api/admin/setup`)
Yalnızca yönetici. Kurulum sayfasının sorduklarını, yönetici hesabı hariç, değiştirir: `language` (`en` ya da `tr`), `public` (bool), `landing` (bool), `region` ve `name`. Tüm denetimler herhangi bir yazmadan önce yapılır (400 `invalid_request`, `invalid_region`, `invalid_name`). Tek bir transaction içinde: ad değiştiyse ve `network_members` içinde başka herhangi bir üye varsa 409 `name_locked` döner (ad yalnızca tek başınayken değiştirilebilir); aksi halde `billing::counted::rename` açık ayların kullanımını yeni ada götürür, böylece hiçbiri yeni görünmez; satırı yeniden adlandırır ve bu home'a (ya da `''`) sahip oyunları yeni ada taşır. Sonra `site_settings`'i, üyenin bölgesini ve burada home'lanmış oyunların bölgesini günceller. Commit ve `site::load` sonrasında `certify_members` çağırır, çünkü yeni bir ad ya da bölge yeni bir sertifika ister. `{}` döndürür.

#### `keys_text(network, name, time)` (özel)
Bir üyenin main'den anahtarları isterken kendi anahtarıyla imzaladığı metin: `"network-keys\n<network>\n<name>\n<time>"`. `key_for_member` ve `refresh_key` tarafından kullanılır.

#### `proof_of(secret, network, name, time)` (özel)
`"<network>\n<name>\n<time>"` metninin, üye sırrı anahtar olarak kullanılan HMAC-SHA256 değeri, küçük harfli hex olarak. Bir üyenin "ben o üyeyim" demek için gönderdiği "kanıt" budur: sırrı yalnızca main ve üye bilir. `key_for_member` ve `refresh_key` tarafından kullanılır.

#### `now_seconds()` (özel)
Saniye cinsinden Unix zamanı. (`peers.cpp` içinde kendi kopyası vardır.)

#### `forgotten_keys(database)` (özel)
Adminin unuttuğu üyelerin `{name, key}` JSON dizisi, en eskisi başta. Anahtarlarla birlikte node'lara gider.

#### `removed_names(database)` (özel)
`network_removed` içindeki tüm adların JSON dizisi, en eski çıkarılan başta.

#### `take_out(database, name)` (özel)
Bir üyeyi `network_members`'tan `network_removed`'a taşır. Sertifikasının açık anahtarı orada saklanır: kullanımını onunla imzalamıştır ve burada olduğu ayların kullanımı faturada kalır (`usage/shared.cpp`). Çağıranlar: `take_key`, `admin_remove`.

#### `take_key(database, gossip_key, network_secret, removed, forgotten)` (özel)
Bir node main'den gelen yeni anahtarları tek bir transaction içinde kaydeder: gossip anahtarı (`site::secrets::seal` ile kilitli); ağ sırrı (yalnızca tam olarak 48 harfse, çünkü eski bir main hiç göndermezdi); çıkarılan her ad için `take_out` ve `gossip::forget`; ve unutulan her anahtar `network_forgotten` içine girer, o adın üye satırı yalnızca hâlâ bu anahtara sahipse silinir: ad altındaki yeni bir sunucunun başka bir anahtarı vardır. Sonra commit, `load_forgotten` ve `site::load`; unutulan adlar gossip'ten ancak ondan sonra çıkar ve bağlantılarını kaybeder: anahtarları unutulmuş sayılmadan önce başka bir sunucunun haberi onları geri getirirdi. Çağıranlar: `node_rekey` ve `refresh_key`. Node, sürüm (release) istemek için kullandığından ağ sırrını saklar.

#### `node_rekey(request)` (özel rota işleyicisi, `POST /api/network/rekey`)
Main yeni anahtarları bir node'a iter. Yalnızca bu sunucu bir node ise ve istekte `user == "-"` ve `game == "-"` olan geçerli bir bilet (`homes::read_ticket`) varsa ("üyeden üyeye" bileti) kabul eder. Aksi halde 404. Gövdede 64 harflik bir `gossipKey` ve bir `removed` dizisi gerekir, yoksa 400; `networkSecret` isteğe bağlıdır (eski bir main göndermez; 48 harf değilse `take_key` yok sayar), `forgotten` ve `scylla` da öyle. `take_scylla`, `take_key` ve `scylla::login_changed` çağırır. `{}` döndürür.

#### `node_update(request)` (özel rota işleyicisi, `POST /api/network/update`)
Main bu node'un güncelleme son tarihini kaydırır. `node_rekey` ile aynı bilet kuralı. Gövdede tamsayı `deadline` gerekir. `updating::set_deadline` çağırır; aktif bir güncelleme yoksa 409 `not_updating` döner.

#### `key_for_member(request)` (özel rota işleyicisi, `POST /api/network/key`)
Bir node main'den anahtarları ister. Yalnızca main (aksi halde 404). Gövde: `name`, `time`, `proof`, `signature` (üye anahtarının `keys_text` üzerindeki imzası), isteğe bağlı `memberKey` ve `keySignature`. Adımlar: çıkarılmış bir ad 403 `removed` alır; üye satırı boş olmayan bir sırla var olmalı, zaman 60 saniye içinde olmalı ve kanıt eşleşmelidir (saklı sır `proof_of`'tan önce `site::secrets::open` ile açılır), yoksa 403 `wrong_proof`. Sır tek başına yetmez: bu soruyu bir kez imzalamış bir üye (`network_members` içindeki `signs_keys`, her yeni üyede true) hep imzalamak zorundadır, yoksa 403 `wrong_proof`. Üye, saklı olandan farklı yeni bir `memberKey` gönderirse: zaten bir anahtar saklıysa onunla imzalanmış olmalıdır (aksi halde 403 `key_signature`); sonra main yeni bir sertifika imzalar ve anahtarı ile sertifikayı saklar. (Üye anahtarlarından önceki bir üye bu şekilde yükseltilir.) Cevap: `gossipKey`, `networkSecret`, `removed`, `forgotten`, `scylla`, `peerTransport` ve `certificate`. Yeni bir `peerTransport`, node'lara bu cevap yoluyla ulaşır.

#### `push_keys(database)` (özel)
Main, her node'u (`role = 'node'`) `/api/network/rekey` adresinden gossip anahtarı, ağ sırrı, çıkarılan ve unutulan üyeler ve ScyllaDB girişiyle çağırır; `homes::call_member` ve 60 saniyelik bir üye bileti kullanır. Cevap vermeyen bir node için yalnızca bir log satırı yazılır; anahtarları bir dakika içinde `refresh_key` ile kendisi alır. Her node'u tek tek çağırırken bloke olur.

#### `admin_update(request)` (özel rota işleyicisi, `POST /api/admin/network/update`)
Yalnızca yönetici. (Not: üzerindeki iki yorum satırı "The admin takes a member out" ile başlar; bu `admin_remove`'a aittir, yorum yanlış yerdedir.) Gövde: `name` ve tamsayı `deadline`. Ad bu sunucuysa `updating::set_deadline` doğrudan çağrılır (güncelleme yoksa 409 `not_updating`). Ad `network_members` içinde değilse: 404 `member_not_found`. Aksi halde o üyenin `/api/network/update` adresini çağırır: cevap yoksa 502 `member_unreachable`; status 200 ise `{}`; 409 `not_updating` olarak iletilir; başka her status 502 `member_failed` verir.

#### `admin_remove(request)` (özel rota işleyicisi, `POST /api/admin/network/remove`)
Yalnızca yönetici. Bir üyeyi çıkarır. `name` boş olmamalı ve bu sunucu olmamalıdır (400 `invalid_name`); üye var olmalıdır (404 `member_not_found`). `forget: true` seçeneği adı yeniden serbest bırakır (diski kaybolup temiz olarak dönen bir sunucu için). `forget` ile, üye hâlâ silinmemiş oyunlara sahipse çağrı 409 `member_has_games` ve bir `games` sayısıyla başarısız olur. Tek bir transaction içinde: `forget` olmadan `take_out` (ad bir daha asla kabul edilmez); `forget` ile üyenin anahtarı `network_forgotten` içine girer ve satır silinir (ad serbesttir, eski anahtar hiçbir şeyi açmaz); ve HEM `gossip_key` HEM DE `network_secret` değerlerini yeni rastgele olanlarla değiştirir (çıkarılan üye ikisini de biliyordu). Commit sonrası: `load_forgotten`, ayarların yeniden yüklenmesi ve `homes::load_members` (bundan sonra ona hiçbir şey gönderilmez ve kimse oraya yönlendirilmez); `forget` için `gossip::drop(name)`, aksi halde `gossip::forget(name)`; `peers::drop(name)` ona giden bağlantıları bırakır; `push_keys`. Çıkarılan adı ve kaç oyuna home olduğunu döndürür (`games` sayısı silinmiş oyunları da içerir, çünkü o sorguda `deleted_at` filtresi yoktur).

#### `admin_renew(request)` (özel rota işleyicisi, `POST /api/admin/network/renew`)
Yalnızca yönetici, main üzerinde (409 `not_the_main`). Her üyenin paylaştığı anahtarları yeniler: gossip anahtarı ve sürümlerin istendiği ağ sırrı. Birinin bir sunucuya girmesinden sonrası içindir. `site::load`, sonra `push_keys`; uzakta olan bir node onları kendisi ister. Mevcut üyeler kalır. `{}` döndürür.

#### `url_of(name)` — public
Ad `://` içeriyorsa olduğu gibi kullanılır, yoksa önüne `https://` konur. Her yerde kullanılır: üyelere çağrılar, yönlendirmeler (redirect), QUIC istemcisi (sertifikanın denetlenip denetlenmeyeceğine karar vermek için).

#### ikinci anonim namespace: `members_file`, `addresses_seen`, `host_of(name)`, `lines_of(text)`
`members_file`, `configure` tarafından ayarlanan yoldur. `addresses_seen` her üye için görüldüğü adresleri ve zamanlarını tutar; onu yalnızca bakım döngüsü kullanır. `host_of` bir üye adından host'u alır (şema, yol, port ve IPv6 köşeli parantezleri gider). `lines_of` bir metnin satırlarını boşlar ve yorumlar olmadan verir.

#### `configure(config)` — public
`config.members_path` değerini hatırlar. Başlangıçta `main.cpp` tarafından çağrılır.

#### `plain_ip(ip)`, `trim_answered(answered, now)`, `answered_text(answered, gossip_key)`, `answered_from(text, gossip_key, now)` — public
Bir üyenin bir ping'e imzalı olarak nereden cevap verdiği, `network_members.addresses` içinde saklandığı hâliyle: `{"key": <gossip anahtarının hash'inden 16 harf>, "at": {<ip>: <saniye>}}`. `trim_answered` bir günden eskiyi ve gelecekten olanı atar, en yeni dördünü tutar. `answered_from`, işaret başka bir anahtarınsa hiçbir şey vermez: anahtar, çıkarılan her sunucuyla değişir, bu yüzden onun uydurmuş olabileceği hiçbir şey sonradan sayılmaz. IP olmayan dışarıda kalır; bunlar root için bir dosyanın satırları olur.

#### `answering_elsewhere(answered, found)` — public
Ad şu anda başka bir yere götürse de açık kalan adresler, örneğin main'in önünde bir sayfa dururken. Son cevap adın götürdüğü yerden geldiği sürece hiçbiri (gossip yalnızca üyenin bulunduğu yeri yazar): başka her adres ya ayrıldığı ya da birinin paketlerini aktardığı bir adrestir.

#### `open_addresses(seen, found, listed, now)` — public
Bir üyenin dosyada kalan adresleri. `found`, ad sunucusunun verdiğidir: cevap vermediyse hiçbir şey, adın adresi yoksa boş bir liste. Bulunan adresler zamanıyla `seen` içine yazılır; `kKeepAddress` boyunca görülmeyenler ve en yeni `kMaxAddresses` dışındakiler gider. Cevap yokken `seen` içindeki her şey kalır: ad sunucusu çalışmıyor diye bir üye ağdan ayrılmış olmaz. Hiçbir şey görülmemişse ve cevap da yoksa (süreç yeni başladı), dosyada önceden duran tüm adresler (`listed`) kalır, biri bu üyenin olabilir. `tests/members_test.cpp` içinde test edilir.

#### `write_members(database)` — public
Her satırda bir IP adresi olan bir dosya yazar (dosyayı kimin yazdığını ve kimin okuduğunu söyleyen, `#` ile başlayan bir ilk yorum satırından sonra); bu, diğer HER üyenin adresleridir ve root olarak çalışan `ansekai-firewall`'un gossip ve üye portlarını açması içindir. Yol ayarlanmamışsa ya da ağ yoksa hiçbir şey yapmaz. Bütün adlar `sockets::lookup` ile aynı anda sorulur ve `kLookupTimeout` süresini paylaşır; bir üyenin hangi adreslerinin kalacağına `open_addresses` ve `answering_elsewhere` karar verir. Önceki dosya yalnızca hakkında başka hiçbir şey bilinmeyen bir üye için yardımcı olur. Yeni metin dosyayla aynıysa hiçbir şey yapmaz (dosya zamanı değişmez). Aksi halde `<path>.part` yazar ve dosyanın üzerine `rename` eder; böylece root bir dosyanın yarısını hiç okumaz. `homes.cpp` içindeki bakım döngüsü tarafından her dakika çağrılır. Yazma hatası sessizce yok sayılır.

#### `clean_region(text)` — public
Kırpar, sonra yalnızca ASCII harf/rakam, boşluk, `-_.()` ve 127'nin üstündeki herhangi bir bayttan (`ü` gibi UTF-8 harfler) oluşan 1..40 karakteri kabul eder. Geçersizse `""` döner. Not: UTF-8'in düzgün biçimlendirilmiş olup olmadığını denetlemez.

#### `certify(private_key, name, role, region, key = "", before = null)` — public
Sertifika JSON metnini üretir. İmzalanan metin `ansekai-member\n<name>\n<role>\n<region>\n<issued>` biçimindedir. Alanlar: name, role, region, issued (Unix saniyesi), signature. Bir üye `key` verilirse ayrıca `key` ve `keySignature` ekler (aynı metin artı `\n<key>` üzerinde imza). İkinci imza anahtarı üyeye bağlar; üye anahtarlarından önceki sürümler yalnızca ilkini denetler. `before`, üyenin önceki sertifikasıdır: yenisi ondan en az bir saniye sonradır, main'in saati bu arada geri alınmış olsa bile; çünkü üyeler yalnızca bildiklerinden sonra imzalanmış bir sertifikayı alır. Çağıranlar: `create`, `join`, `key_for_member`, `certify_members`.

#### `certificate_key(certificate)` — public
Bir sertifika JSON nesnesinin `key` metni ya da `""`. Hiçbir şeyi doğrulamaz; yalnızca `certified` sonrasında kullanın.

#### `certified(certificate, name, role, region, public_key)` — public
Bir sertifikanın tam olarak bu ad, rol ve bölge için main'in gerçek kartı olduğunu denetler: tüm alanlar eşleşir ve doğru türdedir (herhangi bir üyeden gelebilir; yanlış bir tür onu sertifika olmaktan çıkarır, hiçbir zaman hata üretmez), `issued` bir tamsayıdır, açık anahtar boş değildir, imza doğrulanır (`auth::verify_signature`). Bir `key` varsa 64 hex harf olmalı ve `keySignature` değeri de doğrulanmalıdır; kimsenin imzalamadığı bir anahtar tüm sertifikayı geçersiz kılar ("anahtarsız bir sertifika" sayılmaz); adminin unuttuğu bir üyenin anahtarı da öyle (`is_forgotten`). Çağıranlar: `join_main`, `store_join`, `certify_members`, `refresh_key`, `gossip.cpp`.

#### `member_key(name)` — public
Bu sunucunun bildiği şekliyle üye açık anahtarı. Önce gossip sağlığından (hızlı, veritabanı yok); gossip adı bilmiyorsa (başlamamış ya da bilinmiyor) `network_members` içindeki sertifikadan. Hiçbiri yoksa `""` döner; bu "bu üye hâlâ üye anahtarlarından önceki gibi konuşuyor" anlamına gelir.

#### `known_member(name)` — public
Gossip sağlığı adı içeriyorsa ya da `network_members` içinde varsa true. `rooms/network.cpp` tarafından bir çağrıya güvenmeden önce kullanılır.

#### `allowed_address(name, config)` — public
`config.insecure_network` ise true (geliştiricinin `ANSEKAI_INSECURE_NETWORK=true` ayarı). Aksi halde adda `://` olmamalı, `[` ile başlamamalı ve ana bilgisayarı (`:` öncesi) en az iki etiketten (noktayla ayrılmış) oluşmalıdır; her biri harf/rakam/tireden oluşan 1..63 karakter olmalı, `-` ile başlayıp bitmemeli ve en az bir etiket bir harf içermelidir (böylece `1.2.3.4` gibi çıplak bir IP reddedilir). Adın ardından bir port olabilir. Neden: üyeler kalıcı olarak kendi alt alan adlarıyla bilinir; bir IP el değiştirebilir.

#### `certify_members(database)` — public
Main üzerinde: `network_members` içindeki tüm satırlar üzerinde döner; saklı sertifika satırın adı, rolü ve bölgesi için (main'in bilet açık anahtarıyla) geçerli değilse ya da anahtarı satırın `member_key` değerinden farklıysa yenisini imzalar ve kaydeder. Satır bu sunucuysa `site_settings.certificate` değerini de günceller. Sonra `site::load`. `admin_setup` sonrasında ve `start` içinden çağrılır (böylece sertifikalardan önceki bir ağ onları alır).

#### `refresh_key(database)` — public
Bir node üzerinde (node değilse, üye sırrı yoksa ya da `network_members` içinde main yoksa atlar): ad, zaman, kanıt, üye açık anahtarı ve bu anahtarla `keys_text` üzerindeki imzasını main'in `/api/network/key` adresine gönderir. 403 `removed`, "the main took this server out of the network" yazdırır ve durur. Başka her hata sessizce döner (main kapalı olabilir; sonraki dakika tekrar dene). Başarıda: çıkarılan adları ve unutulan anahtarları zaten sahip olmadıklarına göre süzer; gossip anahtarı, ağ sırrı ya da listelerden biri değiştiyse `take_key` çağırır. ScyllaDB girişi değiştiyse onu kaydeder (`take_scylla`), ayarları yeniden yükler ve `scylla::login_changed` çağırır. Main bu node için `certified` olan ve node'un kendi anahtarını taşıyan yeni bir sertifika gönderdiyse (sertifikanın içindeki bölgeyi kullanarak, çünkü yeniden adlandırılmış bir bölge main tarafından henüz bilinmeyebilir) sertifikayı `site_settings` ve `network_members` içine kaydeder. Son olarak değişen bir `peerTransport` değerini kopyalar. Çağıran: `homes.cpp` içindeki bakım döngüsü.

#### `start(database, config)` — public
Ayarlar yüklendikten sonra başlangıçta çalışır. Önce unutulan anahtarları okur (`load_forgotten`).
- Kurulumu yapılmış ama ağı olmayan bir main (ağlardan önceki zamandan): bir transaction içinde `create` ile bir tane kurar.
- Bir ağ varsa (herhangi bir rol): eksik şeyleri onarır ve doldurur — boşsa gossip anahtarı; main üzerinde, boşsa bilet imzalama çifti; boşsa üye anahtar çifti; main üzerinde kendi `member_key` satırı; boşsa bölge (`.env`'den ya da `Default`); bu üyenin gossip portu, status `alive` ve bölge; home'u olmayan oyunlara bu sunucu home olur; ve main üzerinde `certify_members`. Döner.
- Kurulum bitmemişse ve `.env` bir katılım kodu içeriyorsa (`config.network_key`): kodu okur ve adı doğrular (hata olursa bir ipucu yazdırır ve döner: "it waits for its setup"), ad ve main için `allowed_address` denetler, `join_main` ile katılır ve başarıda `store_join` yapıp `joined network <id> as <name>` yazdırır. Katılamayan bir sunucu yine de başlar; kurulum sayfası yeniden deneyebilir.
Çağıran: `main.cpp`.

#### `create(database, config, region, takes_games)` — public
Bir main'in ağını kurar. Kurulum transaction'ı içinde çalışmalıdır. Adı seçer (`own_name`), bölgeyi temizler (boşsa `config.region`, sonra `Default`), iki Ed25519 çifti üretir (bilet çifti, kendi üye çifti) ve `site_settings` tablosunu `WHERE network_id = ''` ile günceller: rastgele id, sır, gossip anahtarı, bölge ve anahtarlar. Kendi sertifikasını `main` rolüyle imzalar, saklar, `network_members` içindeki satırını ekler/günceller ve home'u boş olan oyunları bu sunucuya ve bölgeye taşır. `takes_games` kurulumda verilen cevaptır. Çağıranlar: `start` (eski main'ler) ve `site.cpp` (yeni bir main'in kurulumu).

#### `setup_node(body, config)` — public
Kurulum sayfasının "bir ağa katıl" yolu. `code` değerini (400 `invalid_code`), adı (`invalid_name`), adın ve main'in güvenli olduğunu (`insecure_name`) ve bölgeyi (`invalid_region`) doğrular; bir üye çifti üretir; `join_main` çağırır (hata cevabını olduğu gibi döndürür); isteğin `language` değeriyle `store_join` yapar; hiçbir şey güncellenmediyse (kurulum zaten bitmiş) 404 döner. Başarıda ağ id'si, ad, üyeler ve `takesGames` ile 201 döner: kurulum hayır dediği hâlde true olması, main'in bu sorudan önceki bir sürümde olduğunu ve yeni oyunları yine de burada açtığını söyler; sayfa bunu yazar. Çağıran: `site.cpp`.

#### `is_network_key(text)` — public
Metin bir anahtar olarak ayrıştırılıyorsa, bu sunucunun bir ağ id'si varsa ve anahtar bu ağın id'si ve sırrıyla sabit zamanda eşleşiyorsa true. `releases.cpp` tarafından sürüm indirmelerini korumak için kullanılır; ağ anahtarının açtığı tek şey budur.

#### `add_routes(router, config)` — public
On sekiz rotayı kaydeder (hepsi `Blocking`): `POST /api/network/join`, `POST /api/network/key`, `POST /api/network/rekey`, `POST /api/network/update`, `GET /api/network/databases`, `POST /api/network/lift`, `POST /api/admin/network/lift`, `POST /api/admin/network/remove`, `POST /api/admin/network/update`, `GET /api/admin/network`, `POST /api/admin/network/invite`, `POST /api/admin/network/uninvite`, `POST /api/admin/network/renew`, `GET /api/admin/network/databases`, `POST /api/admin/network/scylla`, `POST /api/admin/network/transport`, `POST /api/admin/network/games`, `POST /api/admin/setup`. `join` lambda'sı `config` değerini referansla yakalar, bu yüzden config router'dan uzun yaşamalıdır. Çağıran: `main.cpp`.

### `backend/include/ansekai/network/peers.hpp` — peers.cpp'nin dış yüzü

`Transport`, `Answer`, `Headers`, `Counts` ve aşağıdaki fonksiyonları bildirir.

### `backend/src/network/peers.cpp` — üyeler arasındaki hızlı yol

Fikir: her seferinde yeni bir HTTPS isteği yapmak yerine her üye için bir bağlantıyı açık tutmak ve çok sayıda çağrıyı onun üzerinden yan yana göndermek. Bir çağrı, olacağı HTTP isteğinin kendisidir, imzası ve bileti ile birlikte, bu yüzden rotalar farkı anlayamaz. Bir şey ters giderse `call()` boş döner ve çağıran normal HTTP çağrısını yapar.

Üç transport vardır: `Http` (burada ele alınmaz: `call()` hemen boş döner), `Tcp` (bir TCP bağlantısı, ChaCha20-Poly1305 ile mühürlü) ve `Quic` (bir QUIC bağlantısı, her çağrı kendi stream'inde; istemci `quic_client.cpp` içinde, sunucu tarafı `webtransport/server.cpp` içindedir).

TCP tel biçimi (wire format). Çağıranın hello'su: sihirli değer (magic, `AKP2`), 1 baytlık ad uzunluğu, ad, 8 bayt zaman, 16 harflik nonce, 64 harflik X25519 açık anahtarı (hex), 128 harflik imza (hex). Cevaplayanın welcome'u: magic, nonce, 64 harflik açık anahtar, 128 harflik imza. Sonra frame'ler: 4 bayt boyut (big-endian), sonra 4 baytlık bir çağrı id'si ve istek (ya da cevap) baytlarını tutan mühürlü bir blok. Gönderme ve alma anahtarları gossip anahtarı artı iki nonce artı X25519 ortak sırrından üretilir; böylece yalnızca gossip anahtarına sahip biri bunu okuyamaz ve bir üye başka bir üyeymiş gibi davranamaz. Eski biçim (`AKP1`: yalnızca gossip anahtarının HMAC'i) kodda hâlâ durur ama `readable(1)` false olduğunda (bugün) reddedilir.

QUIC'te baytları TLS mühürler ve her çağrı kendi hello'suyla başlar: 1 baytlık ad uzunluğu, ad, 128 harflik imza (hex). İmza; ağ, ad ve yalnızca bu TLS bağlantısının iki ucunun dışa verebildiği gizli bir değer üzerindedir, yani başka bir bağlantıda işe yaramaz.

`Missed`, bir çağrının neden cevapsız kaldığını söyler: `Unsent` (üye onun tamamını hiç almadı, HTTP üstlenir) ya da `Unanswered` (orada çalışmış olabilir; bu yüzden yalnızca iki kez çalışabilen bir çağrı HTTP'den de gider).

#### Sabitler
- `kMagic` = `"AKP1"`: eski hello (yalnızca gossip anahtarı).
- `kSignedMagic` = `"AKP2"`: anahtar değişimli imzalı hello.
- `kNonceSize` = 16, `kMacSize` = 32 (hex MAC bu yüzden 64 harf), `kExchangeSize` = 64, `kSignatureSize` = 128.
- `kMaxFrame` = 32 MiB: en büyük frame (bir çağrı panel dosyaları taşıyabilir).
- `kHandshakeLife` = 60 saniye: hello zamanının şimdiden ne kadar farklı olabileceği.
- `kConnectTimeout` = 3 saniye: bağlanma ve hello zaman aşımı.
- `kRestAfterFailure` = 10 saniye: başarısız olan bir üye bu süre boyunca atlanır (HTTP kullanılır).
- `kServerThreads` = 8, `kServerQueue` = 4096: gelen çağrıları çalıştıran havuz (pool). `kThreadsOfMember` = 6: bir üyenin aynı anda kullandığı thread; kuyruğun çeyreği de bir üyeye kadardır.
- `kHelloLife` = 5 saniye: hello demeyen bir bağlantı kapatılır.
- `kMaxStrangers` = 256: hello'yu henüz bitirmemiş en fazla bağlantı sayısı; fazlası accept sırasında bırakılır.
- `kMaxOfMember` = 16: bir üyenin aynı anda sahip olduğu bağlantı; normal bir üyenin bir ya da iki tane olur.
- `kMaxUnread` = 64 MiB: bir üyenin okumadığı cevaplar; bunu aşınca bağlantısı kapanır.

#### `current_transport` (özel atomic)
Ağın transport'u, `Tcp` ile başlar. `site::load` bunu ayarlardaki `peer_transport` değerinden ayarlar.

#### `struct Counter` ve `counters` (özel)
Her transport için atomic `calls`, `fell_back` ve `micros` (3 elemanlı dizi, indeks = enum değeri).

#### `put_u32`, `take_u32`, `put_text`, `take_text` (özel)
Küçük ikili (binary) yardımcılar. `put_u32` 4 baytı big-endian olarak ekler. `take_u32` 4 bayt okur ve konumu ilerletir; 4'ten az kaldıysa false döner. `put_text` 4 baytlık bir uzunluk artı baytları yazar. `take_text` onu geri okur ve kalandan büyük bir uzunluğu reddeder. Örnek: `put_text(out, "GET")` `00 00 00 03 'G' 'E' 'T'` ekler.

#### `direction_key(gossip_key, label, nonces)` (özel)
`label + nonces` üzerinde gossip anahtarıyla HMAC-SHA256 hesaplar, sonra hex'i 32 ham bayta çevirir. Farklı etiketler (`peer-request`, `peer-answer`) her yön için farklı anahtarlar verir, böylece bir yönün trafiği diğerinde tekrar oynatılamaz (replay).

#### `nonce_of(counter)` (özel)
Son 8 baytında sayaç olan, sıfırlardan oluşan bir şifre nonce'u (boyut `link::kNonceSize`) kurar. Her yön frame'leri 0'dan sayar, bu yüzden bir nonce asla yeniden kullanılmaz ve düşürülen ya da sırası bozulan bir frame şifre çözmeyi bozar.

#### `now_seconds()` (özel)
Saniye cinsinden Unix zamanı.

#### `hello_mac`, `welcome_mac` (özel)
Eski (biçim 1) hello ve welcome'un gossip anahtarı üzerindeki HMAC'leri. Yalnızca eski yolda kullanılır.

#### `signed_hello`, `signed_welcome` (özel)
Her tarafın imzaladığı metni birebir kurar. Hello metni ağ id'sini, çağıranın adını, zamanı, nonce'u ve değişim anahtarını içerir. Welcome metni ağ id'sini, cevaplayanın adını, iki nonce'u ve iki değişim anahtarını içerir, böylece aradaki hiç kimse bir anahtarı değiştiremez.

#### `known_key(member)` (özel)
Üyenin açık imzalama anahtarı, yalnızca gossip sağlığından (hiçbir zaman veritabanından değil, çünkü olay döngüsü veritabanını bekleyemez). Bilinmiyorsa `""`.

#### `peer_address(member, transport)` (özel)
Nereye gönderileceği: üyenin adındaki ana bilgisayar (şema, yol ve port ayıklanır; `[ipv6]` işlenir) ve gossip'in duyduğu peer portu. Gossip üyeyi bilmiyorsa, portu 0 ise ya da status'u `dead` ise boştur. Üye `kNamedFormat`'ın (3) altında bir format konuşuyorsa QUIC için de boştur: bir QUIC çağrısının başındaki selamı bilmez ve HTTP alır.

#### `encode_request(method, target, headers, body, content_type)` — namespace `peers`, başlıkta değil
Bir isteği paketler: method, target (sorgulu yol), content type, başlık sayısı, her başlık, gövde.

#### `encode_answer(response)`
Status (4 bayt), content type, gövdeyi paketler.

#### `decode_answer(data)`
Tersi; bayt kısa ya da bozuksa boş döner.

#### `struct Taken`, `take_request(data, peer, taken)`, `run_request(router, request)`
`take_request` bir çağrının baytlarını bir `Taken`'a çözer; `request`'inin gösterdiği metinler onundur. Bozuk biçim ya da 64'ten fazla başlık için false. `Content-Type` ve `Content-Length` başlıklarını ekler, hedefi `?` işaretinden böler, `request.secure = true` ayarlar (mühürlü ya da QUIC üzerinden geldi) ve `request.peer` değerini çağıranın IP'si yapar. `run_request` onu HTTP sunucusunun yapacağı gibi router üzerinden çalıştırır. Rota bir `Stream` rotasıysa 501 `peer_unsupported` döndürür (çağıran bunun üzerine HTTP kullanır). Aksi halde `router.handle`. TCP için bir havuz thread'inde çalışır, bu yüzden rotalar veritabanını kullanabilir. `answer_request` tarafından kullanılır.

#### Soketler
Bu dosyadaki her soket beklemesi `sockets.cpp` içindedir ve biteceği bir zamanı vardır.

#### `class TcpLink` (özel)
Bir üyeye tek bir TCP bağlantısının istemci tarafı. Birçok thread aynı anda çağırabilir; cevapları bir okuyucu thread okur.
- Constructor üye adını, ana bilgisayarı ve portu alır. Destructor kapatır, okuyucu thread'i join eder ve tanımlayıcıyı ancak ondan sonra kapatır: hâlâ yazan bir thread bağlantıyı elinde tutar ve kapatılmış bir soketin numarası başka birinin olabilir.
- `open(until)`: bir gossip anahtarı gerekir. Bağlanmanın ve bütün hello'nun süresi o zamana, en çok 3 saniyeye kadardır; baytların tek tek gelmesi bunu uzatmaz. Yalnızca bu sunucunun bir üye özel anahtarı varsa, diğer üyenin anahtarını gossip'ten biliyorsa ve kendi sertifikası kendi açık anahtarını taşıyorsa "imzalar" (AKP2 biçimini kullanır). Bunlar yoksa `readable(1)` (bugün false) olmadıkça reddeder, yani çağrı HTTP'ye gider. Ad uzunluğu bir bayta yazılır, bu yüzden 255 karakterden uzun bir node adı `open()` işlevini başarısız kılar. Hello'yu gönderir, sabit uzunluktaki welcome'u okur, magic'i denetler, sonra karşı tarafın imzasını diğer üyenin anahtarıyla `signed_welcome` üzerinde doğrular; hatalar bağlantıyı kapatır. Sonra `send_key_` ve `receive_key_` değerlerini türetir, bağlantıyı açık olarak işaretler ve okuyucu thread'i başlatır. Başarıda true döner.
- `alive()`: atomic `open_` bayrağını kilitsiz okur.
- `call(request, until)`: `writing_`'i alır (süreli bir mutex: yavaş bir yazanın arkasındakiler yalnızca kendi çağrılarının süresi kadar bekler), çağrıya bir id verir ve promise'ini `mutex_` altında `waiting_` içinde saklar, `id + request` değerini ChaCha20-Poly1305 ve sıradaki gönderme sayacıyla mühürler, frame'i `sockets::write_all` ile yazar. Tamamı çıkmayan bir frame bağlantıyı bitirir ve çağrı `Unsent` olur. Sonra cevabı aynı zamana kadar bekler; gelmezse çağrı `Unanswered` olur.
- `close()`: `mutex_`'i alır ve `fail_locked` çağırır.
- `fail_locked()` (özel): kapalı olarak işaretler, soketi `shutdown` eder (okuyucuyu ve yazanı uyandırır) ve bekleyen her çağrıyı bitirir.
- `read_answers()` (özel, okuyucu thread): frame okuyarak döner. 32 MiB'yi aşan boyut, okuma hatası, başarısız şifre çözme ya da kötü bir id döngüyü bitirir. Bilinen bir id için promise'i çözülmüş cevapla ayarlar. Döngüden sonra bağlantıyı kapatır.
- İki kilit, her zaman bu sırayla: sayaç ve giden baytlar için `writing_`, kimin beklediği için `mutex_`. Ağ yavaşken kimse `mutex_`'i tutmaz, bu yüzden bir yazma takılıyken cevaplar gelmeyi sürdürür.

#### `struct Links` ve `links()` (özel)
Bir mutex ve üç map içeren tek bir global nesne: TCP bağlantıları, QUIC istemcileri ve üye başına "şu zamana kadar dinleniyor" zamanları.

#### `tcp_link(member, host, port, until)` (özel)
Kilit altında: üye dinleniyorsa (resting) null döner; canlı bir bağlantı varsa onu döner; yoksa yeni bir `TcpLink` yapar ve map'e koyar. Kilidin dışında eski bağlantıyı bırakır ve `open(until)` çağırır (kilidi tutmaması gereken yavaş işlemler). Open başarısız olursa üye 10 saniye dinlenir ve bu bağlantı map'ten çıkar. İki thread aynı anda açabilir; ikisi de çalışır ve sonraki map'te kalır.

#### `signed_quic(network, name, secret)` (özel)
Bir üyenin QUIC'te imzaladığı metin: `peer-quic`, ağın id'si, adı ve bağlantının gizli değerinin SHA-256'sı.

#### `quic_hello(secret)` (özel)
Bu sunucunun çağrılarının başını yapar: adının boyutu, adı ve `sign(member_private, signed_quic(...))`. Üye anahtarı ya da adı yoksa veya ad 255 baytı aşıyorsa boş döner; istemci o zaman vazgeçer ve çağrılar HTTP'den gider. Her `quic::Client`'ın `Hello`'su budur.

#### `quic_link(member, host, port)` (özel)
QUIC için aynı fikir, ama yalnızca `quic::Client` nesnesini oluşturur (kendi başına bağlanır). İstemci sertifikayı yalnızca üyenin URL'si `https://` ile başlıyorsa denetler.

#### `let_go(member, rests)` (özel)
Bir üyenin TCP ve QUIC bağlantılarını map'ten çıkarır; `rests` true ise onu 10 saniye dinleniyor olarak işaretler. Bağlantılar kilit bırakıldıktan sonra biter: biten bir istemci thread'ini bekler ve diğer üyelere giden çağrılar onunla birlikte beklemez.

#### `struct Incoming` (özel)
Sunucu tarafında kabul edilen bir TCP bağlantısı: stream, peer IP'si, hello dedikten sonra üyenin adı `member` ve imzaladığı `key`, ayrıştırılmamış baytlar `pending`, ne zaman açıldığı, hello'nun bitip bitmediği, iki anahtar ve iki sayaç.

#### `struct TcpServer` (özel)
Olay döngüsünü, router'ı, bir thread havuzunu (8 thread, kuyruk 4096, bir üye için en çok 1024 bekleyen iş ve 6 thread) ve id'ye göre bir bağlantı map'ini tutar. `connections` map'ine yalnızca döngü thread'i dokunur.

#### `send_frame(server, id, plain)` (özel)
Bir bağlantıya tek bir frame mühürleyip yazar (döngü thread'inde). Bağlantı gitmişse döner. Bir buffer ayrılamazsa ya da okumayan bir üye için `kMaxUnread` bayttan fazlası bekliyorsa bağlantıyı siler.

#### `take_hello(server, id, connection)` (özel)
Şimdiye kadar toplanan hello baytlarını ayrıştırır. Eksikse daha fazla bayt için bekler (true döner). false dönüşü "bu bağlantıyı kapat" demektir. Kurallar: `readable(1)` olmadıkça imzalı magic gerekir; bir gossip anahtarı var olmalıdır; zaman 60 saniye içinde olmalıdır; imzalı hello için çağıranın anahtarı gossip'ten bilinmeli, `signed_hello` üzerindeki imzası doğrulanmalı ve bir anahtar değişimi çalışmalıdır. İmzalı bir welcome ile cevap verir ve anahtarları türetir (sunucuda yönlerin yer değiştirdiğine dikkat edin). Eski hello için üyenin anahtarının olmamasını şart koşar (anahtarı olan bir üye zayıf hello'yu kullanamaz) ve doğru bir MAC ister. Zaten `kMaxOfMember` bağlantısı olan bir üye yenisini alamaz. Başarıda hello baytlarını `pending` içinden siler, adı `member`, anahtarı `key` içinde tutar, `ready` ayarlar ve welcome'u yazar. `id` parametresi kullanılmaz.

#### `take_frames(server, id, connection)` (özel)
`pending` içindeki tüm tam frame'leri okur. Çok büyük bir boyut false döndürür. Her frame bir sonraki alma sayacıyla çözülür; şifre çözme hatası ya da eksik id false döndürür (kapat). İstek sonra thread havuzuna, üyesinin şeridine gider; worker cevabı `answer_request` ile üretir ve mühürlü cevabı `loop.post` ile döngü thread'ine geri gönderir. Havuz doluysa hemen `busy_response` gönderir ve bağlantı kaybolmuşsa false döner.

#### `answer_request(router, request, peer)` — public
`take_request`, `run_request`, sonra `encode_answer`; istek olmayan baytlar 400 `bad_request` verir. Cevap `unheard` ise boştur: çağıran o zaman hiçbir şey göndermez. Yanında giden 64 baytla (çağrının numarası ve etiket) `kMaxFrame`'e sığmayan bir cevap 507 `answer_too_large` olur: karşı taraf fazlasını almaz, daha büyük bir frame bağlantıyı ve üzerindeki her çağrıyı bitirirdi. `take_frames` ve `webtransport/server.cpp` içindeki QUIC sunucusu çağırır.

#### `busy_answer(router, request, peer)` — public
Dolu havuzun almadığı bir çağrı için kodlanmış `busy_response`. `router.unheard`, üyesinin hiçbir şey duymamasının daha iyi olduğunu söylüyorsa boştur.

#### `serve_quic(address, port, certificate, key, router)` — public
`rooms = false`, `peers = &router` ve bir `member` denetimiyle bir `webtransport::Server` başlatır ve çağıran thread üzerinde çalıştırır (sonsuza dek bloke eder). `member`, adın anahtarını gossip'te arar (`known_key`) ve `signed_quic` üzerindeki imzayı doğrular; o anahtarı döndürür; bilinen anahtarı olmayan bir ad ya da yanlış bir imza boş metin alır. `member_keys` her üyenin şimdiki anahtarını verir; sunucu onunla, çıkarılan ya da anahtarını değiştiren üyelerin bağlantılarını kapatır. `main.cpp` içinde bir thread'den çağrılır.

#### `name_of(transport)` / `transport_from(name)` — public
Enum ile `"http"`, `"tcp"`, `"quic"` arasında dönüştürür. `transport_from` başka her şey için boş döner; yönetici girdisini ve main'in cevaplarını doğrulamak için kullanılır.

#### `transport()` / `set_transport(transport)` — public
Atomic mevcut transport'u okur ve yazar.

#### `counts(transport)` — public
Çağrıları, geri dönülen çağrıları ve ortalama mikrosaniyeyi döndürür (`micros / calls`, çağrı yoksa 0). Not: `micros` yalnızca başarılı çağrılar için eklenir, ama tüm çağrılara bölünür, bu yüzden başarısız çağrılar ortalamayı aşağı çeker.

#### `drop(member)` — public
Bir üyeye giden bağlantıları dinlendirmeden bırakır. Bir üye çıkarıldığında ya da unutulduğunda `network.cpp` çağırır.

#### `call(member, method, target, headers, body, content_type, timeout = 15 s)` — public
`std::expected<Answer, Missed>` döndürür. Transport `Http` ise bir çağrı sayar ve `Unsent` döner. Aksi halde: adresi arar (yoksa: bir geri dönüş sayar, `Unsent`); isteği kodlar; bir TCP bağlantısı (ya da QUIC istemcisi) alır ve gönderir. Süre her şey için tektir: üyeyi bulmak, bağlanmak, bağlantıyı beklemek, yazmak ve cevap. Gövdesinde `peer_unsupported` bulunan bir 501 geri dönüş sayılır ve `Unsent` olur; cevap yoksa bir geri dönüş sayar, bağlantıları bırakır ve üye dinlenir. Üyeyi dinlenirken bulan bir çağrı dinlenmeyi uzatmaz, böylece yoğun bir üye on saniye sonra transport'a geri döner. Başarıda geçen süreyi ekler. Çağıranlar: `homes::call_member` (`homes.cpp`) ve `rooms/network.cpp`.

#### `serve_tcp(address, port, router)` — public
Çağıran thread üzerinde bir Tsunagi olay döngüsü çalıştırır (1024 giriş, her biri 16 KiB'lık 1024 buffer) (bloke eder). Dinler ve kabul edilen her bağlantı için: 256 ya da daha fazla bağlantı hello demediyse reddeder; peer IP'siyle bir `Incoming` oluşturur; alınan baytları `pending` içine ekler (EOF, hata ya da 32 MiB + 8'den fazlasında kapatır), sonra `take_hello` ya da `take_frames` çalıştırır. Kabul edilen her soket `sockets::watch` alır. Bir saniyelik bir zamanlayıcı, hello'yu 5 saniyede tamamlamayan bağlantıları ve gossip'in artık tanımadığı ya da şimdi başka bir anahtarla imzalayan bir üyenin bağlantılarını kapatır. `members call on tcp <address>:<port>` yazdırır. Çağıran: `main.cpp` içinde bir thread'de, yalnızca `config.peer_port` 0 değilse (aynı kural `serve_quic` için de geçerli; 0 üyeleri yalnızca HTTP'de bırakır).

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `protocol::kOldest` / `kNewest` | 2 / 3 | bu sürümün okuduğu sunucudan sunucuya biçim aralığı |
| `protocol::kHeader` | `X-Ansekai-Protocol` | bir çağrının biçimini taşıyan başlık |
| `kKeyPrefix` | `ansekai-net:` | bir ağ anahtarının başlangıcı |
| `kInvitePrefix` / `kInviteBytes` | `ansekai-join:` / 32 | bir katılım kodunun başlangıcı / sırrının rastgele baytları |
| `kInviteLife` / `kMaxInvites` | 1 saat / 20 | bir kodun geçerli olduğu süre / aynı anda açık kodlar |
| `kMaxLogin` | 200 | ScyllaDB kullanıcısının ya da şifresinin harfleri |
| `kIdBytes` / `kSecretBytes` / `kGossipKeyBytes` / `kMemberSecretBytes` | 6 / 24 / 32 / 32 | id, sır, gossip anahtarı, üye sırrının rastgele baytları (hex bunun iki katıdır) |
| `kTicketKeySize` | 64 | bir Ed25519 açık anahtarının hex harfleri |
| `kMaxRegion` / `kMaxName` | 40 / 253 | en uzun bölge / ad |
| `kMaxProofAge` | 60 s | anahtarları isteyen sorunun ne kadar eski olabileceği |
| `kTimeoutSeconds` | 10 | `post_json` için curl zaman aşımı |
| `kCertificatePrefix` | `ansekai-member` | imzalı sertifika metninin ilk satırı |
| `kDefaultRegion` | `Default` | hiçbiri verilmediğinde bölge |
| `kMagic` / `kSignedMagic` | `AKP1` / `AKP2` | eski / imzalı TCP hello |
| `kMaxFrame` | 32 MiB | en büyük TCP frame |
| `kHandshakeLife` | 60 s | bir hello'da izin verilen saat farkı |
| `kConnectTimeout` | 3 s | bağlanma ve hello bekleme |
| `kRestAfterFailure` | 10 s | başarısız bir üye bu süre HTTP alır |
| `kServerThreads` / `kServerQueue` | 8 / 4096 | gelen TCP çağrıları için havuz |
| `kThreadsOfMember` | 6 | bir üyenin aynı anda kullandığı thread, kuyruğun çeyreğiyle |
| `kHelloLife` | 5 s | hello son tarihi |
| `kMaxStrangers` | 256 | hello demeyen bağlantılar |
| `kMaxOfMember` / `kMaxUnread` | 16 / 64 MiB | bir üyenin bağlantıları / okumadan bırakabileceği cevaplar |
| `kLookupTimeout` / `kKeepAddress` | 3 s / 10 dk | `write_members`'ın ad sunucusu süresi / eski bir adresin açık kalma süresi |
| `kKeepAnswered` | 24 saat | cevap verdiği bir adres açık kalır |
| `kMaxAnswered` / `kMaxAddresses` | 4 / 8 | bir üyenin hatırlananları / adından dosyaya girenler |
| `peers::call` varsayılan çağrı zaman aşımı | 15 s | çağıran vermediğinde |
| Kullanılan Config alanları | `members_path`, `node_name`, `public_url`, `region`, `network_key`, `gossip_port`, `insecure_network`, `release_state_path`, `peer_port`, `gossip_address`, `tls_certificate`, `tls_key` | config modülüne bakın |
| Kullanılan ayar sütunları | `setup_done`, `role`, `network_id`, `network_secret`, `node_name`, `gossip_key`, `region`, `ticket_private`, `ticket_public`, `certificate`, `member_secret`, `member_private`, `member_public`, `peer_transport`, `scylla_user`, `scylla_password`, `language`, `public`, `landing` | `site_settings` içinde | (`network_secret`, `gossip_key`, `ticket_private`, `member_secret`, `member_private` ve `scylla_password` `network.cpp` içinde `site::secrets::seal` ile yazılır ve `site::load` ile açılır; `network_members` içindeki `secret` de main'de aynı şekilde kilitlenir; site rehberine bak.)
| Kullanılan tablolar | `network_members`, `network_removed`, `network_forgotten`, `network_invites`, `games` | |

## Isıran şeyler (dikkat edilecekler)

- `admin_update` üzerindeki, bir üyenin çıkarılmasını anlatan yorum `admin_remove`'dan kalmadır; güvenmeyin.
- Sırları karşılaştırmak için asla `==` kullanmayın; `same` (network.cpp) ya da `auth::same_text` (peers.cpp) kullanın.
- `join` yalnızca main üzerinde cevap verir, bir node 404 `not_the_main` der.
- `join` içinde kodu kullanmak ve üyeyi eklemek tek bir transaction'dır. İkisini birlikte tutun: başarısız bir katılma kodu geçerli bırakmalı, tek bir kod asla iki üye yapmamalıdır.
- Koddaki anahtar, yeni bir üyenin güveninin köküdür. `join_main` bilet anahtarını onunla karşılaştırmadan cevabın hiçbir parçası sayılmaz.
- `store_join` ve `take_key` bir `Transaction` nesnesi kullanır; `commit()` öncesi dönerseniz geri alınır. `site_settings` değiştikten sonra `site::load(database)` çağrılmalıdır, yoksa önbellekteki ayarlar eski kalır (ve `peers::set_transport` güncellenmez).
- `read_release` başlangıçta bir kez çalışır: ondan önce `software()` sürüm (release) numarası olmadan version'ı verir.
- `sending()` her seferinde tüm gossip sağlık haritasını kopyalar; sıkı bir döngüde çağırmayın.
- Tsunagi döngüsünün yaptığı hiçbir şey (`take_hello`, `take_frames`, `send_frame`) veritabanına dokunmamalıdır; `known_key` bu yüzden yalnızca gossip okur. Rotalar, veritabanını kullanabilen havuz thread'inde çalışır.
- `TcpLink::call` içinde frame, sayacı da koruyan `writing_` altında mühürlenir ve yazılır. Mühürleme ve yazma birlikte kalmalıdır, yoksa frame'ler yanlış nonce alır ve bağlantı ölür. `writing_`'i `mutex_`'ten önce al ve `mutex_`'i tutarken asla yazma.
- Hello'nun anahtar kuralları asimetriktir: anahtarı olan bir üye imzalı hello'yu KULLANMAK ZORUNDADIR; eski hello onun için reddedilir. Bugün `readable(1)` false olduğundan eski hello herkes için reddedilir.
- `Transport::Http` ile `call()` her zaman `Unsent` döner; HTTP kısmı çağırandadır.
- `Unanswered` olan bir çağrı karşı tarafta çalışmış olabilir. Yalnızca zararı yoksa yeniden gönder.
- TCP/QUIC üzerinden bir stream rotası 501 `peer_unsupported` döndürür; çağıranlar HTTP'ye geri dönmelidir.
- `admin_remove` ve `admin_renew` hem gossip anahtarını hem ağ sırrını yeniler; çevrimdışı bir node onları daha sonra `refresh_key` ile öğrenir ve sürümler o andan sonra yeni ağ anahtarıyla istenir.
- `take_scylla` yalnızca satırı yazar. Ardından `site::load` ve `scylla::login_changed` çağırın, yoksa sunucu eski girişle devam eder.
- `allowed_address`, `insecure_network` true olmadıkça IP adreslerini reddeder; `127.0.0.1` üzerindeki bir test kurulumu `ANSEKAI_INSECURE_NETWORK=true` gerektirir.
- `write_members` ad sunucusuna her üyeyi aynı anda sorar ve en çok 3 saniye bekler. Bir istek yolunda değil, bakım döngüsünde çalışır.
- `members_json`, `gossip_port` üzerinde `std::stoi` kullanır; sütun tamsayıdır, bu yüzden güvenlidir.

## Nasıl değiştirilir

1. **Yeni bir üyeden üyeye rota ekleme** (örneğin `/api/network/ping`): `network.cpp` içindeki anonim namespace'e bir işleyici yazın. Yalnızca üyeler çağırabilsin diye bilet denetimini `node_rekey` içinden kopyalayın (`homes::read_ticket`, `user == "-"`, `game == "-"`). `add_routes` içinde `RouteMode::Blocking` ile kaydedin. Başka bir üyeden `homes::call_member(...)` ile çağırın; bu `peers::call` kullanır ve HTTP'ye kendiliğinden geri döner.
2. **Yeni bir yönetici eylemi ekleme**: `network.cpp` içinde `if (!site::admin_of(request)) return error_response(404, "not_found");` ile başlayan bir işleyici, sonra `add_routes` içinde `POST /api/admin/network/<action>` kaydı. Anahtarları değiştiriyorsa `site::load(database)` ve `push_keys(database)` ile bitirin.
3. **Yeni bir transport ekleme**: `peers.hpp` içindeki `Transport` enum'una bir değer ekleyin, `name_of`, `transport_from` ve `transports_json` içindeki döngüyü (network.cpp) genişletin, `peers.cpp` içindeki `counters` dizisini büyütün ve `peers::call` içine bir dal ekleyin. Yönetici sayfasının seçim listesini ve `admin_transport` içindeki doğrulamayı güncelleyin.
4. **Protokol biçimini değiştirme** (iki sürüm kuralı): birinci sürümde yalnızca `kNewest` değerini yükseltin (bu sürüm yeni biçimi okur, herhangi bir üye daha düşük bir `newest` bildirdiği sürece `sending()` hâlâ eskisini verir). İkinci sürümde, eski biçimi okumayı bırakmak istediğinizde yalnızca `kOldest` değerini yükseltin. Eski kod yollarını `take_hello` gibi `protocol::readable(old_number)` ile koruyun. Gossip (`gossip.cpp`) ve `site.cpp` de biçimleri denetler.
5. **Sertifikaya alan ekleme**: `certify` ve `certified` fonksiyonlarını birlikte değiştirin, eski imzalı metni değiştirmeden tutun (eski sürümler ilk imzayı doğrular) ve yeni alanı `keySignature` gibi yeni bir ikinci seviye imzayla imzalayın. Sonra eski kartlar yeniden imzalansın diye `certify_members` fonksiyonunu güncelleyin.
