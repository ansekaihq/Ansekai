# backend-link — bölüm 1: TCP ve UDP üzerinden Self protokolü (şifre, anahtar değişimi, oturumlar, sunucu)

## Bu bölüm nedir

Ansekai bir oyun arka ucudur (backend). Bir oyun istemcisi (Godot, Unity, native, web) onunla konuşur. "Link", istemcinin giriş yaptıktan sonra kullandığı hızlı kanaldır. Burada buna **Self protokolü** denir. Ham **TCP** ve **UDP** üzerinden çalışır (HTTP ya da WebSocket değil). **Tsunagi**, Ansekai'nin üzerine kurulduğu io_uring ağ motorudur. Baytları taşır. Baytların üstündeki her şey (paketler, şifreleme, oturumlar, sıralama, yeniden denemeler) bu modülde durur.

Bu modül dört küçük parçadan oluşur:

- `cipher` tek bir paketi şifreler ve çözer (AEAD: şifreleme artı bir doğrulama etiketi, böylece her değişiklik fark edilir).
- `kem` oturum anahtarını güçlendirir. Kuantum sonrası tarzda bir anahtar kapsülleme (KEM, key encapsulation) yapar ve sonucu TLS üzerinden gelen anahtarla karıştırır.
- `sessions` canlı oturumların tablosudur. Bir **oturum** (session), giriş yapmış bir istemcidir: bir id, bir anahtar, bir şifre, sayaçlar ve son ağ adresi.
- `server`, TCP ve UDP portlarını dinleyen, paketleri okuyan, çözen, istemcinin mesajını bir iş parçacığı havuzunda (thread pool) çalıştıran ve cevabı geri gönderen parçadır.

Bir **oturum burada oluşturulmaz**. Oturumu TLS üzerinden bir HTTPS rotası (`src/players/routes.cpp` içindeki `link_session`) oluşturur. Bu rota `SessionTable::create` çağırır, isteğe bağlı olarak `encapsulate` ve `derive_key` çağırır ve oturum id'sini ile anahtarı istemciye döndürür. Bundan sonra istemci TCP/UDP portuna mühürlü (sealed) paketler gönderir ve bu modül onlara hizmet verir.

Aşağıda kullanılan bazı sözcükler:
- **main / node**: Ansekai bir ana sunucu (main) ve isteğe bağlı node sunucuları olarak çalışır. Bu modül oyunculara hizmet veren süreçte çalışır. (belirsiz: main ile node'un link portu bakımından nasıl ayrıldığı; bu bölüm yalnızca `config.link_address`, `tcp_port`, `udp_port` değerlerinin `main.cpp`'den verildiğini gösterir.)
- **room** (oda): maç benzeri bir oyuncu grubu. Bir odanın oturumlarının oyun id'si `rooms::kSocketPrefix` ile başlar; `main.cpp` onların mesajlarını `rooms::link_message`'a yönlendirir. Diğer oturumlar `players::link_call`'a gider.
- **channel** (kanal): `realtime::Channel`, realtime hub'dan alınan bir tutamaç (handle). Herhangi bir iş parçacığındaki herkes bununla bir istemciye metin/bayt gönderebilir.
- **push**: sunucunun kendi başlattığı mesaj (id 0, cevap beklenmez).

## Baştan sona nasıl çalışır

```
Client                      HTTPS (players/routes.cpp)                 link::Server (this module)
  |  POST publicKey (opt.)  ------------------------------>
  |                         encapsulate() -> ciphertext, secret
  |                         SessionTable::create() -> id, random key
  |                         derive_key(secret, key) -> final key
  |  <-- sessionId, key(hex), ciphertext, tcpPort, udpPort
  |
  |  packet = [ver 1][session id 16][counter 8][sealed(kind 1, msg id 4, JSON)]
  |  --------- UDP datagram, or TCP with a 4 byte length in front ------>
  |                                              take_packet: find session, open(), accept_counter()
  |                                              take_route: remember address, prove it (or probe it)
  |                                              take_message: dedupe / order / run
  |                                              run_message -> ThreadPool lane (game|address) -> Handler
  |                                              finish_message -> send_message(kResponse) -> seal() -> send
  |  <------------- packet with the answer (same format, direction byte differs)
```

Adım adım:

1. `Server::run`, bir `tsunagi::Loop`, bir TCP `Listener` ve bir `UdpSocket` oluşturur; ikisi de `options_.address` üzerindedir (portlar seçeneklerden gelir); ayrıca iki zamanlayıcı (timer) kurar. `loop.run()` içinde bloklanır. Tüm sunucu tek bir iş parçacığıdır (loop iş parçacığı).
2. Bir UDP datagramı gelir (ya da TCP baytları). TCP baytları `Connection::pending` içinde toplanır; `take_stream_bytes` onları çerçevelere (frame) böler (4 bayt boyut, sonra paket). İkisi de `take_packet` içinde sona erer.
3. `take_packet`, sürüm baytını ve en küçük boyutu kontrol eder, oturumu 16 baytlık id'siyle `SessionTable::find` içinde arar, sayaçtan nonce'u kurar ve `open()` çağırır. Etiket yanlışsa ya da sayaç daha önce kullanılmışsa (`accept_counter`), paket sessizce atılır ve cevap verilmez.
4. `take_route`, paketin nereden geldiğini kaydeder ve adresin gerçek olduğunu doğrular (aşağıdaki "Adres kanıtı" bölümüne bakın).
5. `take_message`, istek mesajını işler: saklanan bir cevabı yeniden gönderir, zaten çalışan bir mesajı yok sayar ya da sıra kurallarına göre hemen veya sonra çalıştırır.
6. `run_message`, işi `state.blocking` (bir `core::ThreadPool`) içinde, oyunun grubundaki istemci adresinin şeridine (lane) gönderir. Kullanıcının `Handler`'ı orada çalışır. Cevabı `loop.post` ile loop iş parçacığına geri gönderilir; orada `finish_message` onu mühürler, gönderir ve yeniden gönderimler için saklar.
7. Push'lar: `open_channel`, oyun için bir hub kanalı oluşturur. Biri push yaptığında callback, loop iş parçacığına gönderir ve `send_message(kPush, 0, text)` onu yollar.
8. Zamanlayıcılar: her 10 sn'de bir `SessionTable::expire`, 5 dk sessiz kalan ya da 30 sn içinde ilk paketini göndermeyen oturumları ve istemcisi 10 sn hiçbir şey demeyen bir oturumda bekleyen mesajları düşürür. Her 10 sn'de bir tarama; 30 sn içinde hiç geçerli paket göndermemiş, oturumu 30 sn önce başka bir bağlantıya geçmiş ya da 5 dk sessiz kalmış TCP bağlantılarını kapatır.

Paket biçimi (tüm sayılar big endian):
- Paket: sürüm (1 bayt, 1 olmalı), oturum id'si (16), sayaç (8), mühürlü mesaj (şifreli metin artı 16 baytlık etiket).
- İlk 25 bayt (sürüm, id, sayaç) "başlık"tır (header). Açık gönderilirler ama **doğrulanırlar** (AEAD ilişkili verisi olarak kullanılırlar), bu yüzden değiştirmek etiketi bozar.
- Mesaj (çözüldükten sonra): tür (1), mesaj id'si (4), JSON metni.
- Türler: 1 istek, 2 cevap, 3 push, 4 yoklama (probe), 5 yoklama cevabı (probe back).
- TCP, önüne 4 baytlık bir paket boyutu ekler.
- Nonce (12 bayt): ilk bayt yöndür (0 istemciden sunucuya, 1 sunucudan istemciye), sonra sıfır baytlar, sonra 8 baytlık sayaç. İki yön tek bir anahtarı paylaşır, bu yüzden yön baytı nonce'ları birbirinden ayrı tutar.

Adres kanıtı (UDP): herkes bir UDP paketine istediği kaynak adresini yazabilir. Sunucu serbestçe cevap verseydi, bir saldırgan onu başkasının üzerine yığılmaya zorlayabilirdi (yansıma, reflection). Bu yüzden kendini kanıtlamamış bir adres, gönderdiği baytın yalnızca 3 katını alabilir (QUIC gibi). Kendini kanıtlamak için sunucunun ona gönderdiği rastgele 8 baytlık yoklamayı geri göndermesi gerekir. Bir TCP bağlantısı adresini el sıkışmayla (handshake) kanıtlar. Oturumu TLS üzerinden isteyen adres, HTTPS rotası tarafından zaten kanıtlanmış olarak işaretlenir.

## Dosyalar

### `include/ansekai/link/cipher.hpp` — şifre adları ve seal/open API'si

Yalnızca bildirimler içeren başlık. Her şey `ansekai::link` isim alanındadır. `<cstdint>`, `<optional>`, `<string>`, `<string_view>` dosyalarını içerir.

#### `enum class Cipher`
Desteklenen altı şifre: `ChaCha20Poly1305`, `Aes256Gcm`, `Aes128Gcm`, `Aes256GcmSiv`, `Aes128GcmSiv`, `Aria256Gcm`. Yorum, iki GCM-SIV şifresinin tekrarlanan bir nonce'u tolere ettiğini, bu yüzden daha pahalı olduğunu söyler. **Sıra önemlidir**: `cipher.cpp` enum değerini bir dizi indeksi olarak kullanır (`native`). Bu kodu değiştirmeden sırayı değiştirmeyin ya da ortaya bir değer eklemeyin. `Session::cipher`, `cipher_from`, `seal`, `open` ve `network/peers.cpp` (her zaman `ChaCha20Poly1305`) tarafından kullanılır.

#### `kKeySize`, `kNonceSize`, `kTagSize`
Sabitler: 32, 12, 16 (bayt). Anahtar boyutu `SessionTable::create` ve `derive_key` tarafından kullanılır. Nonce boyutu `server.cpp` içindeki `nonce_of` tarafından kullanılır. Etiket boyutu, her mühürlü mesajın sonundaki doğrulama etiketinin uzunluğudur.

#### `cipher_from(name)`
Bir ayar metnini `Cipher`'a çevirir. Burada bildirilir, `cipher.cpp` içinde tanımlanır. `players/routes.cpp` içindeki `link_session`, `access.encryption` ile çağırır. Bilinmeyen metin varsayılanı (ChaCha20-Poly1305) verir.

#### `seal(cipher, key, nonce, header, plain)`
`plain` değerini şifreler, `header` değerini doğrular ve etiketi sona eklenmiş şifreli metni döndürür. Nonce aynı anahtarla asla tekrar etmemelidir. Hata olursa `std::runtime_error` fırlatır.

#### `open(cipher, key, nonce, header, sealed)`
Etiketi kontrol eder ve çözer. Baytlar ya da başlık değiştirilmişse (ya da girdi çok kısaysa) `std::nullopt` döndürür.

### `include/ansekai/link/kem.hpp` — anahtar kapsülleme API'si

#### `struct Encapsulation`
İki string. `ciphertext` istemciye gider (yalnızca onun özel anahtarı açabilir). `secret` sunucuda kalır ve ortak sırdır.

#### `encapsulate(algorithm, public_key)`
Bir açık anahtarın sahibi için bir sır üretir. Anahtar algoritma için geçerli değilse boş döndürür. Çağıran: `players/routes.cpp` içindeki `link_session`.

#### `derive_key(secret, tls_key)`
KEM sırrını TLS üzerinden gelen anahtarla (oturumun rastgele anahtarı) birleştirir. İkisinden yalnızca birini sonradan kırmak oturumu açmaz.

### `include/ansekai/link/server.hpp` — link sunucu sınıfı

`core/thread_pool.hpp`, `link/sessions.hpp`, `realtime/hub.hpp` dosyalarını içerir.

#### `using Handler`
`std::function<std::string(game_id, transport, ip, channel, message)>`. Bir istemcinin mesajını alır ve cevabı döndürür. Loop iş parçacığında değil, **iş parçacığı havuzunda** çalışır, bu yüzden bloklanabilir. `transport` "tcp" ya da "udp" metnidir. `main.cpp` tek bir lambda sağlar: oda oturumlarını (oyun id'si `rooms::kSocketPrefix` ile başlayan) `rooms::link_message`'a, diğerlerini `players::link_call`'a gönderir.

#### `struct Handlers`
Sunucunun backend'in geri kalanından istedikleri: `run`, yukarıdaki `Handler`; `quick(game_id, message)`, sunucunun iş parçacığında, kimsenin beklemediği bir mesajı alır ya da diğerleri gibi çalışması gerekiyorsa hiçbir şey vermez; `turn(game_id, message)`; `refusal(game_id, message)`, yer bulamayan birinin cevabı.

#### `struct ServerOptions`
`address` (varsayılan "127.0.0.1"), `tcp_port` (4001), `udp_port` (4002), `address_limit` (256, bir adresin aynı andaki TCP bağlantıları). `main.cpp` içinde `config.link_address`, `config.tcp_port`, `config.udp_port`, `config.address_limit` değerlerinden gelirler. Aynı TCP ve UDP port numaraları oturum cevabında istemciye gönderilir.

#### `class Server`
Protokolü bir yorumda belgeler (yukarıdaki paket düzeni). Bir UDP istemcisi, cevabı gelene kadar mesajı yeniden gönderir; tekrarlanan bir mesaj yalnızca saklanan cevabı tekrarlar. Sunucu bir push başlatabilir; kaybolan bir push'ı istemci bir revizyon numarası (revision) ile fark eder (bu revizyon mantığı bu modülde değildir).
- Yapıcı `Server(options, sessions, handlers)`.
- `run()`: mevcut iş parçacığında hizmet verir, normalde geri dönmez.
- Özel üyeler: `options_`, `sessions_` (referans, sunucudan uzun yaşamalıdır), `handlers_`, `blocking_` (bir `core::ThreadPool`).

### `include/ansekai/link/sessions.hpp` — Session, SessionTable

`link/cipher.hpp`, `realtime/hub.hpp`, `tsunagi/net/address.hpp` dosyalarını içerir.

#### `enum class Transport { Tcp, Udp }`
Son paketin hangi yoldan geldiği.

#### `enum class Turn { Passes, Follows, Ordered }`
Sıralı bir oturumun mesajının sırada nasıl duracağı: hiçbir şeyi beklemez, önünde duran ve gelmiş olanları bekler ya da ondan önce gönderilen her şeyi bekler.

#### `struct Session`
Bir istemci. Tablo araması dışında her şey link sunucusunun loop iş parçacığında olur, bu yüzden alanlarda kilit yoktur. Alanlar:
- `id` (16 ham bayt), `key` (32 ham bayt), `cipher`, `game_id`, `counts_for` (tabloda ve iş parçacıklarında payını aldığı oyun; bir odanın oturumunun `game_id`'si oda ve oyuncusudur, odanın oyununa sayılır), `address` (tabloda kimin yerini tuttuğu).
- `ordered` (varsayılan true): mesajlar id sırasına göre çalışır (HTTPS rotasındaki "reliable" teslimat).
- `send_counter`: sunucunun kullandığı son sayaç. Gönderilen her paket önce onu artırır.
- `highest`, `seen`: istemci sayaçları için tekrar oynatma penceresi (replay window) durumu (bkz. `accept_counter`).
- `next_id` (1'den başlar): sıralı bir oturumda henüz gelmemiş ilk mesaj.
- `once`: bir odanın oturumu. Hareketleri, girdileri ve pong'ları bir kez gönderilir, kaybolan hiç gelmez. Bir modülün oturumu her şeyi cevabı gelene kadar gönderir.
- `ahead`: eksik bir mesajın arkasından gelenler, sıralar halinde: ilk id, son id ve önlerindekinin ne zamandan beri eksik olduğu.
- `missed`: artık kimsenin beklemediği id aralıkları. Yine de gelen biri çalışır, bir kez.
- `newest_input`: çalışan son girdi, sonradan gelen daha eski biri çalışmaz.
- `looked_after`: önündeki boşluğun süresi dolunca sunucu bekleyenlere kendiliğinden bakar.
- `waiting`: sırası gelmemiş mesajların haritası, her biri `Turn` değeriyle.
- `responses`: istemci tekrar sorarsa diye saklanan cevapların haritası.
- `waiting_bytes`, `response_bytes`: iki haritanın tuttuğu bayt. `held`, tablo üzerinden paylaşılan, bütün oturumların toplamını gösterir.
- `running`: şu anda iş parçacığı havuzunda olan mesajların id'leri.
- `via`, `connection`, `peer`, `ip`: son iyi paketin geldiği yer. Bir istemci yeni oturum açmadan ağ değiştirebilir.
- `proven_ips`, `probe`, `probed`, `unproven_in`, `unproven_out`: yukarıda anlatılan adres kanıtı durumu.
- `channel`: push'ların geldiği hub kanalı; ilk mesajda oluşturulur.
- `last_seen`: bir paket geçtiğinde ayarlanır. Oluşturulma anıyla başlar. `heard`: en az bir paket geçti.

#### `Session::accept_counter(counter)`
Sayacı hatırlayıp true döndürür; daha önce kullanıldıysa ya da çok eskiyse false döndürür. Bkz. `sessions.cpp`.

#### `Session::is_new`, `came`, `wait`, `turn`, `take`, `keep_answer`, `drop_waiting`, `give_up_waiting`, `~Session`
Sırasından önce gelen mesajlar ve tekrar istenebilecek cevaplar; ikisinin de sayı ve bayt sınırı vardır. Yıkıcı, oturumun tuttuğunu ortak toplama geri verir. Bkz. `sessions.cpp`.

#### `class SessionTable`
Tüm oturumların iş parçacığı güvenli tablosu (tek bir mutex). Genel: `create`, `find`, `remove_game`, `expire`. Özel: `forget`, `mutex_`, `sessions_` (id'den shared_ptr'ye), `of_game_` (oyun başına sayı), `of_address_` (adres başına sayı), `held_` (bütün oturumların tuttuğu bayt).

Kullananlar: `main.cpp` (sahibi), `Server`, `players/routes.cpp`, `players/stopped.cpp` (`watch_sessions`), `rooms/rooms.cpp` (`watch_sessions`), `rooms/routes.cpp` (`add_routes`).

### `src/link/cipher.cpp` — OpenSSL AEAD uygulaması

OpenSSL'in EVP arayüzünü kullanır (`<openssl/evp.h>`).

#### `ContextPointer` (anonim isim alanı)
Kendini serbest bırakan, `EVP_CIPHER_CTX` için bir `unique_ptr`.

#### `name_of(cipher)` (anonim)
Enum'u OpenSSL adlarına eşler: "AES-256-GCM", "AES-128-GCM", "AES-256-GCM-SIV", "AES-128-GCM-SIV", "ARIA-256-GCM"; geri kalan her şey (ChaCha) "ChaCha20-Poly1305" verir.

#### `native(cipher)` (anonim)
`EVP_CIPHER*` döndürür. İlk çağrıda statik bir dizi altı şifrenin hepsini `EVP_CIPHER_fetch` ile getirir (getirme yavaştır, bu yüzden bir kez yapılır). **Herhangi** bir şifre eksikse `std::runtime_error("cipher is not available")` fırlatır; böylece statik başlatılmaz ve sonraki her çağrı yine dener (ve fırlatır). İndeks `static_cast<size_t>(cipher)` olduğundan enum sırasına bağlıdır.

#### `key_for(cipher, key)` (anonim)
Oturum anahtarları 32 bayttır; 16 baytlık bir şifre (AES-128) ilk 16'yı kullanır. `key.substr(0, key_length)` yapar; `substr(0, n)` asla fırlatmaz; şifrenin ihtiyacından kısa bir anahtar daha kısa bir görünüm verir ve OpenSSL bunu aşarak okurdu. (belirsiz: hiçbir kod anahtar uzunluğunu kontrol etmez; çağıranlar her zaman 32 bayt verir.) Ayrıca `native` çağırır, bu yüzden bir şifre eksikse fırlatabilir.

#### `bytes(...)` (iki aşırı yükleme, anonim)
Bir `string_view` ya da `string` değerini OpenSSL için `unsigned char*`'a çevirir.

#### `cipher_from(name)`
"aes_256_gcm", "aes_128_gcm", "aes_256_gcm_siv", "aes_128_gcm_siv", "aria_256_gcm" ile eşleşir; "chacha20_poly1305" ya da boş string dahil geri kalan her şey ChaCha20-Poly1305 olur.

#### `seal(...)`
Çıktıyı ayırır (`plain.size() + 16`), anahtar ve nonce ile başlatmayı çalıştırır, başlığı AAD olarak besler (çıktı işaretçisi null), metni şifreler, sonlandırır ve 16 baytlık etiketi `EVP_CTRL_AEAD_GET_TAG` ile sona yazar. Başarısız her adım `std::runtime_error("seal failed")` fırlatır. Yan etkiler: bellek dışında yok. Nonce'un uzunluğu kontrol edilmez (12 bayt olmalıdır).

#### `open(...)`
16 bayttan kısa girdiyi reddeder. Etiketi sondan kopyalar, ayarlar, başlığı besler, çözer, sonra `EVP_DecryptFinal_ex` doğrular. Her başarısızlık `nullopt` döndürür (kötü bir etikette asla fırlatmaz; ama bir şifre eksikse `native()` fırlatabilir). Not: çözme güncellemesi `sealed` verisinden `text_size` bayt okur, bu yüzden etiket kısmı metin olarak çözülmez.

Örnek: `seal(ChaCha, key, nonce, header, "hi")` 18 bayt döndürür. Aynısının `open`'ı "hi" döndürür. `header`'ın bir baytı değişirse `open` `nullopt` döndürür.

### `src/link/kem.cpp` — kapsülleme ve HKDF

OpenSSL'in sağlayıcı (provider) API'sini kullanır (`EVP_PKEY` ve `EVP_KDF`). `link/cipher.hpp` dosyasını yalnızca `kKeySize` için içerir.

#### `kKeyLabel`
"ansekai link key". HKDF "info" metnidir, böylece burada üretilen anahtarlar başka kullanımlarla karıştırılamaz.

#### `bytes(...)` (anonim)
`string_view` değerini `unsigned char*`'a çevirir.

#### `encapsulate(algorithm, public_key)`
Adımlar: adı verilen algoritma için ham açık anahtarı `EVP_PKEY_new_raw_public_key_ex` ile yükler; başarısız olursa `nullopt` döndürür. Bir `EVP_PKEY_CTX` oluşturur, `EVP_PKEY_encapsulate_init` çağırır, çıktı boyutlarını sorar (null tamponlarla ilk çağrı), bu boyutlarda iki string ayırır, doldurmak için yeniden çağırır. Her başarısızlık `nullopt` döndürür. Algoritma adı `players/routes.cpp` içindeki `algorithm_of(access.key_exchange)` üzerinden gelir (gerçek adlar, örneğin hangi ML-KEM, orada belirlenir; bu modülde değil). Günlük (log) yoktur; kötü bir anahtar ile desteklenmeyen bir algoritma çağırana aynı görünür.

#### `derive_key(secret, tls_key)`
SHA256 ile HKDF. Girdi anahtar malzemesi = KEM `secret`, salt = `tls_key` (rastgele oturum anahtarı), info = `kKeyLabel`. Çıktı 32 bayt. KDF başarısız olursa `std::runtime_error("key derivation failed")` fırlatır. Çağıran: `link_session`; ardından `session->key` değerinin üzerine yazar. İstemci kendi tarafında aynı HKDF'yi yapar (bkz. `SDKs/native`; burada kontrol edilmedi). Not: kod görünümlerin `const_cast`'ini alır çünkü OpenSSL parametreleri const olmayan işaretçi ister; onlara yazmaz.

### `src/link/sessions.cpp` — oturum tablosu ve tekrar oynatma penceresi

#### Sabitler
`kIdSize` 16, `kMaxSessions` 200000, `kMaxSessionsOfGame` = 20000 (onda biri; birkaç oyun tabloyu dolduramasın), `kMaxSessionsOfAddress` 512, `kWindow` 64, `kIdleLimit` 5 dakika, `kFirstPacket` 30 sn, `kMaxWaiting` 256, `kMaxWaitingBytes` 64 KB, `kMaxRows` 64, `kMaxMissed` 256, `kMaxAhead` 32, `kEntry` 96, `kMayCome` 350 ms, `kMaxResponses` 64, `kMaxFresh` 320, `kFreshAnswer` 12 sn, `kMaxResponseBytes` 128 KB, `kMaxHeld` 256 MB (bütün oturumlar birlikte), `kWaitForTurn` 10 sn.

#### `random_bytes(size)` (anonim)
`RAND_bytes` ile bir string'e yazar; başarısız olursa `std::runtime_error("random failed")` fırlatır.

#### `Session::accept_counter(counter)`
IPsec/DTLS gibi 64 bitlik kayan bir pencere. `highest` görülen en büyük sayaçtır. `seen` içindeki `n`. bit, "`highest - n` sayacı geldi" demektir. 0. bit `highest`'in kendisidir.
- Yeni en büyük sayaç: `seen`'i uzaklık kadar sola kaydırır (uzaklık 64 ya da daha fazlaysa 0'a sıfırlar), 0. biti ayarlar, `highest`'i saklar. true döndürür.
- Sayaç 0 asla kabul edilmez (sunucu 1'den başlar ve `highest` 0'dan başlar).
- Daha eski sayaç: uzaklık 64 ya da daha fazlaysa ya da biti zaten ayarlıysa reddedilir; aksi halde biti ayarlar ve kabul eder.
Örnek: 1, 2, 5 sayaçları kabul edildikten sonra 3 ve 4 hâlâ bir kez kabul edilir; 2 tekrar reddedilir; 5 eksi 64 sayacı çok eskidir.
Önemli: bu `take_packet` içinde etiket kontrolünden **sonra** çağrılır, böylece bir saldırgan sahte paketlerle sayaçları tüketemez.

#### `Session::~Session()`
Ortak toplamı `waiting_bytes` ve `response_bytes` kadar azaltır.

#### `Session::is_new(id)`
Bu mesaj daha önce gelmedi mi: `next_id`'den başlayan ve `ahead` içinde bir sırada olmayan bir id, ya da `missed` içindeki biri.

#### `Session::came(id, now)`
Bir mesajın geldiğini not eder. Id'yi `missed` aralıklarından çıkarır, `next_id`'yi ilerletir ya da id'yi `ahead` içinde bir sıraya koyar; kapanan bir boşluk iki sırayı birleştirir ve bilinen bir boşluğun içinde başlayan bir sıra o boşluğun zamanını korur. Bir oda oturumunda ya da TCP üzerinde 64'ten fazla sıra en eski boşluğu atlatır, bilerek açılan boşluklar bellek tutmaz.

#### `Session::wait(id, text, turn)`
Bir mesajı sırası gelene kadar saklar. Oturumda 256 mesaj ya da 64 KB, bütün oturumlarda birlikte 256 MB bekliyorsa false döner; her biri metninin yanında 96 bayt sayılır. Yalnızca bütün oturumların belleği doluysa her oturumun bir mesajı yine de bekler: o olmadan kaybolan birinden hiç vazgeçilmezdi. UDP üzerindeki bir modülde yalnızca sıradaki 32 id'ye yer vardır: orada hepsi kaybolan birini bekler ve sonrakilerin tuttuğu yerler onu yavaşlatırdı. Herkesin beklediği eksik mesaja her zaman yer vardır, o olmadan hiçbiri gidemezdi. Aynı id iki kez gelirse bir kez saklanır.

#### `Session::turn(now)`
Sırası gelen mesajın id'si ya da hiçbir şey. Bir oda oturumunda 350 ms'lik bir boşluk atlanır: istemci bir çağrıyı 250 ms sonra yeniden gönderir, o zamana kadar gelmeyen şey bir kez gönderilmiştir. TCP üzerinde hiçbir şey sırasız gelmez, oradaki boşluk hemen atlanır. Bir modülün UDP üzerindeki boşluğu hiç atlanmaz. `Ordered` bir mesaj önünde eksik varken bekler, diğerleri yalnızca önlerinde duran, gelmiş mesajları bekler.

#### `Session::take(id)`
Bir mesajı `waiting` içinden alır ve metnini verir.

#### `Session::skip()` (private)
En eski boşluğu tek bir aralık olarak `missed` içine koyar, en çok 256 tane, ve `next_id`'yi `ahead`'in ilk sırasının arkasına taşır.

#### `Session::drop_waiting()`
`waiting` içindeki her şeyi bırakır. UDP üzerindeki bir modülde hepsi yeniden yeni sayılır ve sırasını korur. Bir odada ve TCP üzerinde çağrılar `missed` içine girer ve yeniden geldiklerinde, geç de olsa çalışır; bir girdi bir daha gelmez.

#### `Session::keep_answer(id, answer)`
Tekrar soran bir istemci için cevabı saklar; sonra 64'ten fazla cevap ya da 12 sn'den genç 320'den fazlası, 128 KB'den fazla bayt varsa ya da bütün oturumlar birlikte 256 MB'dan fazla tutuyorsa en küçük id'lileri siler. Az önce aldığı cevap, ne kadar büyük olursa olsun ve sırasız bir oturumda olabileceği gibi id'si en küçük olsa da, her zaman kalır.

#### `Session::give_up_waiting(now)`
Oturumun çalışan bir mesajı yoksa ve istemcisi 10 sn boyunca hiçbir şey demediyse `drop_waiting` çağırır. `SessionTable::expire` çağırır.

#### `SessionTable::create(game_id, cipher, ordered, ip, counts_for = {})`
Rastgele 16 baytlık id ve rastgele 32 baytlık anahtarla bir `Session` kurar; `address`, `limits::source_of(ip)`'dir. Mutex'i kilitler. Tabloda 200000, oyunda 20000 ya da adreste 512 oturum varsa `nullptr` döndürür; değilse `of_game_` ve `of_address_` içinde sayar. Saydığı oyun `counts_for`'dur, o boşsa `game_id`: `game_id`'si soketinin anahtarı olan bir oda oturumu, odanın oyununa sayılır. HTTPS rotası `nullptr`'ı "busy" cevabına çevirir. Çağıran: isteğinin adresi ve erişiminin oyunuyla `link_session`. Rota, id cevapla birlikte çıkmadan önce adres kanıtı alanlarını ayarlamalıdır.

#### `SessionTable::find(id)`
Kilitler, ham id ile arar (görünümü bir string'e kopyalar), `shared_ptr` ya da null döndürür. `take_packet` tarafından her paket için çağrılır.

#### `SessionTable::remove_game(game_id)`
O oyunun her oturumunu siler ve yerlerini `forget` ile geri verir; hem oyununkini hem adreslerinkini. Başlık, istemcilerin yeni oturum açması gerektiğini ve orada reddedildiklerini söyler. Çağıranlar: `players/stopped.cpp` içindeki `players::stop_clients` (bir oyun durdurulur) ve `rooms/rooms.cpp` içindeki temizlik (zamanı gelen oda soketlerinin anahtarları). TCP bağlantılarını ya da kanalları kapatmaz; oturumlar sadece bulunamaz olur, bu yüzden sonraki paketler atılır.

#### `SessionTable::expire()`
Her oturumda `give_up_waiting` çağırır; sonra `last_seen` değeri 5 dakikadan eski olanları, hiç paketi gelmemişse (`heard`) 30 sn'den eski olanları kaldırır ve sayıları `forget` ile düşürür. `Server::run` içindeki 10 sn'lik zamanlayıcı tarafından çağrılır. Not: `last_seen` yalnızca etiket ve sayaç kontrollerini geçen paketlerde güncellenir.

#### `SessionTable::forget(session)`
Oturumun oyununun (`counts_for`) ve adresinin sayısını düşürür, 0 olan girdiyi siler. Kilit zaten tutulmaktadır.

### `src/link/server.cpp` — TCP/UDP sunucusu

#### Sabitler (dosyanın başı)
Aşağıdaki tabloya bakın. Anonim isim alanı tüm yardımcıları tutar.

#### `struct Connection`
Bir TCP istemcisi: `Stream`, `ip`, `pending` (henüz tam bir çerçeve olmayan baytlar), `opened`, `heard` (geçerli bir oturum paketinin geldiği son zaman; ilkinden önce sıfır), `session` (onu gönderen oturuma zayıf işaretçi) ve `place` (adresin bağlantıları arasındaki yeri).

#### `struct State`
Loop iş parçacığının kullandığı her şey: `loop`, `socket` (UDP), `sessions`, `handler`, `blocking` (iş parçacığı havuzu), `connections` (id'den Connection'a), `next_connection`. `connections`'a yalnızca loop iş parçacığı dokunur.

#### `struct Route`
Bir paketin geldiği yer: `via`, `connection` id'si, `peer` adresi, `ip` metni.

#### `put_number(out, value, size)`
`size` bayt big endian ekler. Sayaçlar (8), mesaj id'leri (4) ve çerçeve boyutları (4) için kullanılır.

#### `read_number(data)`
Big endian baytları bir `uint64_t`'ye okur. Sayaçlar, id'ler, çerçeve boyutları için kullanılır. Uzunluk kontrolü yoktur; çağıranlar 4 ya da 8 bayt verir.

#### `nonce_of(direction, counter)`
12 baytlık bir nonce kurar: sıfır baytlar, 0. bayt yöne ayarlı, sonda 8 sayaç baytı. İstemciden sunucuya `kFromClient` (0), sunucudan istemciye `kFromServer` (1) kullanır.

#### `send_bytes(state, session, packet)`
Bitmiş bir paketi oturumun son rotasında gönderir.
- UDP: adres kanıtlanmamışsa yalnızca `unproven_out + size <= unproven_in * 3` iken izin verilir; aksi halde paket sessizce atılır (kayıp paket gibi; istemcinin yeniden göndermesi tekrar sorar). Loop'tan bir tampon ayırır ve `socket.send_to` ile `session.peer`'e gönderir. Tampon yoksa paket atılır.
- TCP: bağlantıyı bulur; yoksa atar. Ayırma başarısız olursa ya da `stream.writable()` false ise (karşı taraf okumuyor), bağlantı silinir (kapatılır). Aksi halde 4 baytlık boyut artı paketi yazar.

#### `send_message(state, session, kind, id, text)`
Başlığı (sürüm, id, artırılmış `send_counter`), mesajı (tür, id, metin), sunucu yönündeki nonce'u kurar, mühürler ve `send_bytes` çağırır. `seal`'dan fırlatabilir (burada yakalanmaz). Cevaplar, push'lar, yoklamalar için kullanılır.

#### `run_message` (ileri bildirim)
`run_waiting` ve `run_message` birbirini (`finish_message` üzerinden) çağırdığı için gereklidir.

#### `look_later(state)`
`state.later`, içinde bir şeyin eksik bir mesajı beklediği her oda oturumunu bir kez tutar, onsuz devam edeceği zamana göre (`Session::goes_on`). Sıradaki için tek bir zamanlayıcı çalışır ve `run_waiting` çağırır: istemcisi o zamana kadar hiçbir şey demeyebilir.

#### `run_waiting(state, session)`
Sıralı oturumlar için: hiçbir şey çalışmadığı sürece sırası (`turn`) gelen mesajı alır ve `run_message`'a verir, o da arkasındakileri bekletir. Çalışan en yeni girdiden eski bir girdi boş cevabını alır ve çalışmaz: oyuncunun bıraktığı bir tuşu geri getirirdi. Havuzda yer yoksa mesaj yerini korur ve istemcinin bir sonraki paketi yeniden dener. Bir odanın çağrısı eksik bir mesajı bekliyorsa oturum `state.later` içine girer.

#### `finish_message(state, session, id, answer)`
İşleyici (handler) bitince loop iş parçacığında çalışır. Id'yi `running` içinden siler. Cevabı gönderir. Cevabı `keep_answer` ile saklar, ama bir girdinin boş cevabını saklamaz: çoğu çağrıların yerini alırdı. Sonra sıralı bir oturum için `run_waiting` çağırır.

#### `open_channel(state, session)`
`realtime::hub().channel(game_id, callback)` ile oturumun oyunu için bir hub kanalı alır. Callback herhangi bir iş parçacığında çalışabilir: loop iş parçacığına gönderir, o da zayıf işaretçiyi (weak pointer) kilitler ve id 0 ile bir `kPush` yollar. Oturum bu arada serbest bırakıldıysa hiçbir şey olmaz. Metin ve ikili push'ların ikisi de aynı tür olarak gider; callback bool'u yok sayar; istemci (yoruma göre) ikisini ilk bayttan ayırır. Dikkat: `&state` yakalar, bu yüzden loop ve state kanaldan uzun yaşamalıdır (`Server::run` içinde yaşarlar).

#### `run_message(state, session, id, text)`
Id'yi çalışıyor olarak işaretler, oturumda kanal yoksa kanalı açar ve `state.blocking` içine bir iş gönderir: şerit `<counts_for>|<adres>` (adres `limits::source_of` üzerinden), grup `counts_for`'dur; böylece bir odanın oyuncuları oyununun payını paylaşır. İş `Handlers::run`'ı çağırır ve cevabı loop'a geri gönderir; fırlatan bir `Handler` loglanır ve boş cevap verir, oturum sıradaki mesajıyla devam eder. `submit` reddedilirse (kuyruk, şerit ya da grup dolu), id `running` içinden kaldırılır ve false döner: çağıran mesajı saklar ya da reddeder. Yan etki: işleyici işi havuz iş parçacıklarında olur, veritabanına vb. dokunabilir.

#### `take_message(state, session, message)`
Yalnızca istek türünü (1), en az 5 bayt işler. Yoklama cevabı mesajları daha önce `take_route` içinde işlenir. Kontrol sırası:
1. Bu id için saklanmış bir cevap varsa, tekrar gönderir ve döner.
2. Çalışıyorsa yok sayar.
3. Sırasız oturum: hemen çalıştırır.
4. Sıralı: `Handlers::turn` sırada nasıl duracağını söyler. Daha önce gelen biri yeni mesaj değildir, bir hareket ya da girdi boş cevabını yeniden alır. Her şeyi geçen bir mesaj (bir odanın hareketi, ack'i, pong'u) bir çağrı çalışırken bile hemen `Handlers::quick`'e gider. Diğerlerinin hepsi `waiting` içine girer ve `run_waiting` sırası geleni çalıştırır. `waiting` içinde yer bulamayan mesaj, çağrının yeniden geldiği UDP üzerinde atılır, TCP üzerinde `Handlers::refusal`'ın meşgul cevabını alır.
Örnek: sıralı oturum, 1, 3, 2 id'leri gelir. 1 çalışır, 3 bekler; 2, 1 bitene kadar bekler; sonra 2 çalışır, sonra 3.

#### `plain_ip(ip)`
"::ffff:" önekini siler, böylece çift yığınlı (dual stack) soketteki bir v4 istemcisi HTTP üzerindekiyle aynı görünür.

#### `take_route(state, session, route, packet, message)`
Oturumun `via`, `connection`, `peer`, `ip` değerlerini bu paketten günceller (böylece bir istemci ağ değiştirebilir) ve adresin kanıtlanıp kanıtlanmadığına karar verir. Ayrıntılar:
- `moved`, taşıma, bağlantı, ip ya da port değiştiyse true'dur.
- Bir TCP paketi adresi hemen kanıtlar (yerel lambda `prove` onu `proven_ips`'e ekler, en eskiyi atarak en fazla 4 tutar, yoklamayı temizler).
- Kanıtlanmış bir adres erken döner.
- Taşındıysa, kanıtlanmamış sayaçlar ve varsa yoklama sıfırlanır.
- `unproven_in`, paket boyutu kadar artar.
- Bekleyen bir yoklama varsa ve bu mesaj aynı gövdeyle tür 5 ise, adres kanıtlanır.
- Aksi halde, yoklama yoksa ya da sonuncudan beri 250 ms geçtiyse, yeni bir rastgele 8 baytlık yoklama (`auth::random_token`) tür 4 olarak gönderilir. Yoklamanın kendisi `send_bytes` üzerinden çıkar, bu yüzden 3 kat payına tabidir.
Not: yeni rota kanıtlanmadan **önce** saklanır, bu yüzden cevaplar yeni adrese gider (3 katla sınırlı). Eski bir paketi tekrar oynatan bir saldırgan daha önce sayaç penceresi tarafından durdurulur.

#### `take_packet(state, packet, route)`
Kapı. Yalnızca bilinen bir oturumun geçerli paketi için true döndürür. Boyutu (başlık 25 + etiket 16), sürüm 1'i, oturumun bulunmasını, `open`'ın başarılı olmasını ve `accept_counter`'ı kontrol eder. Sonra `last_seen` ve `heard`'ü ayarlar, `take_route` çağırır, oturumu TCP bağlantısına not eder ve `take_message` çağırır. Hiçbir başarısızlıkta cevap vermez, böylece bir port tarayıcı hiçbir şey öğrenmez. Not: `take_message` her tür için çalışır ama istek olmayanları yok sayar; tür 5 yalnızca `take_route` içinde önemlidir.

#### `take_stream_bytes(state, id)`
TCP bağlantısının `pending` verisinden çerçeveleri keser. Her tam çerçeve için: boyut 16 KiB'ı aşıyorsa bağlantıyı kapatır. Çerçeve tam değilse bekler. `take_packet`'i `Transport::Tcp` ile çağırır. Bir işleyici ya da yazma hatası bu çağrı sırasında bağlantıyı kapatabilir, bu yüzden sonra `connections.contains(id)` kontrol eder. Paket geçerliyse `heard` güncellenir. Sonunda tüketilen baytlar `pending` içinden silinir. Bir TCP bağlantısı herhangi bir oturum id'sinin paketlerini taşıyabilir; her oturumun son rotası bu bağlantı olur.

#### `Server::Server(...)`
Seçenekleri, tablo referansını ve işleyiciyi saklar ve iş parçacığı havuzunu kurar: 8 iş parçacığı ve bir `PoolLimits`: kuyruk 1024 (`kBlockingQueue`), bir şerit (bir oyunun bir adresi) için 64, bir grup (bir oyun) için 256 bekleyen iş ve bir grubun çalışan işleri için 4 iş parçacığı. `submit(lane, job)` kuyruk, şerit ya da grup doluysa false döndürür.

#### `Server::run()`
Akışta anlatıldı. Özel noktalar:
- `tsunagi::Loop` seçenekleri: 1024 girdi, 2048 baytlık 1024 tampon. Tampon boyutu aynı zamanda UDP paketleri için pratik bir sınırdır.
- TCP kabul callback'i: hatada `std::cerr`'e yazar ve devam eder. Aksi halde karşı tarafın IP'si (`http::peer_address(fd)`) için, `address_limit` ve `descriptors_for_connections()`'ın yarısı ile kurulmuş yerel bir `core::Places`'ten yer alır, yer yoksa soketi kapanmaya bırakır; sonra yeriyle birlikte bir `Connection` yapar ve `on_recv` ayarlar. Boş okuma ya da hata bağlantıyı siler. `pending` 4 + 2*16 KiB'ı aşarsa bağlantı kapatılır. Aksi halde `take_stream_bytes` çalışır.
- UDP alımı: soket bir hatadan sonra devam eder, log on saniyede bir tanesini söyler; kesilmiş datagramlar yok sayılır; diğerleri `take_packet`'e gider.
- Zamanlayıcılar: her 10 sn'de `expire`, her 10 sn'de `sweep`. Tarama, 30 sn içinde hiç geçerli paket üretmemiş ya da 5 dk boyunca üretmemiş bir bağlantıyı siler. Taşıdığı oturum gittiyse ya da artık başka bir bağlantıdaysa paketsiz 30 sn yeter.
- Loop her şeye sahiptir; `run` loop bitene kadar bloklanır. `main.cpp` onu bir `std::jthread` içinde çalıştırır ve fırlatırsa "link server failed" yazdırır. `listen` ya da `bind` başarısız olursa, istisna iş parçacığını bitirir ve backend'in geri kalanı devam ederken link kapalı kalır.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlam |
|---|---|---|
| `kKeySize` | 32 | Oturum anahtarı baytları |
| `kNonceSize` | 12 | AEAD nonce baytları |
| `kTagSize` | 16 | AEAD etiket baytları |
| `kKeyLabel` (kem.cpp) | "ansekai link key" | HKDF info metni |
| `kIdSize` | 16 | Oturum id baytları (hem sessions.cpp hem server.cpp içinde) |
| `kMaxSessions` | 200000 | Tablodaki toplam oturum |
| `kMaxSessionsOfGame` | 20000 | Oyun başına sınır (onda biri) |
| `kMaxSessionsOfAddress` | 512 | Adres başına sınır, bir IPv6 /64'ü tek adrestir |
| `kWindow` | 64 | İstemci sayaçlarının tekrar oynatma penceresi |
| `kIdleLimit` | 5 dk | İyi paketi olmayan bir oturum kaldırılır |
| `kEntries` | 1024 | io_uring girdileri |
| `kBufferCount` / `kBufferSize` | 1024 / 2048 | Loop alım tamponları |
| `kBlockingThreads` | 8 | İşleyiciler için havuz iş parçacıkları |
| `kBlockingQueue` | 1024 | Havuz kuyruk boyutu; bir oyunun bir adresi için 64'ü, bir oyun için 256'sı |
| Bir oyunun iş parçacıkları | 4 | `kBlockingThreads`'in yarısı |
| `ServerOptions.address_limit` | 256 | Bir adresin aynı andaki TCP bağlantıları |
| `kVersion` | 1 | Paket sürüm baytı |
| `kHeaderSize` | 25 | Sürüm + id + sayaç |
| `kMessageHeaderSize` | 5 | Tür + mesaj id'si |
| `kFrameHeaderSize` | 4 | TCP boyut öneki |
| `kMaxFrame` | 16384 | En büyük TCP paketi |
| `kRequest/kResponse/kPush/kProbe/kProbeBack` | 1/2/3/4/5 | Mesaj türleri |
| `kProbeSize` | 8 | Bir yoklamanın baytları |
| `kUnprovenShare` | 3 | Kanıtlanmamış bir UDP adresi gönderdiğinin 3 katını alır |
| `kProbeAgain` | 250 ms | Yoklamalar arası en az boşluk |
| `kProvenKept` | 4 | Oturum başına tutulan kanıtlanmış adresler |
| `kFromClient/kFromServer` | 0/1 | Nonce yön baytı |
| `kMaxWaiting` / `kMaxWaitingBytes` | 256 / 64 KB | Oturum başına sırasını bekleyen mesajlar |
| `kMaxAhead` | 32 | UDP üzerindeki bir modülün mesajının ne kadar ileride olabileceği |
| `kEntry` | 96 B | Bekleyen bir mesajın metninin yanında sayıldığı bayt |
| `kMaxRows` / `kMaxMissed` | 64 / 256 | Bir oturumun aklında tuttuğu boşluklar ve atlanan id aralıkları |
| `kMayCome` | 350 ms | Bir odanın UDP üzerindeki çağrısının önündeki eksik mesajı ne kadar beklediği |
| `kWaitForTurn` | 10 sn | İstemcisi bu kadar süre sessiz kalırsa bekleyenler gider |
| `kMaxFresh` / `kFreshAnswer` | 320 / 12 sn | Yeniyken tutulan cevaplar: istemci her birini hâlâ isteyebilir |
| `kMaxResponses` / `kMaxResponseBytes` | 64 / 128 KB | Oturum başına yeniden gönderimler için tutulan cevaplar |
| `kMaxHeld` | 256 MB | İkisi birlikte, bütün oturumlar için |
| `kExpirePeriod` | 10 sn | Oturumların ne sıklıkla süresinin doldurulduğu |
| `kSweepEvery` | 10 sn | TCP bağlantılarının ne sıklıkla kontrol edildiği |
| `kFirstPacket` | 30 sn | Bir TCP bağlantısı bu süre içinde geçerli bir paket (server.cpp), bir oturum ilk paketini (sessions.cpp) göndermelidir |
| `kQuiet` | 5 dk | Sessiz TCP bağlantısı kapatılır |
| `ServerOptions` varsayılanları | 127.0.0.1, 4001, 4002 | Gerçek değerler `main.cpp` içinde `core::Config`'den gelir |

Şifre ayar metinleri: `aes_256_gcm`, `aes_128_gcm`, `aes_256_gcm_siv`, `aes_128_gcm_siv`, `aria_256_gcm`; geri kalan her şey ChaCha20-Poly1305'tir.

## Dikkat edilecek tuzaklar

- **Enum sırası bir dizi indeksidir.** `native()`, `Cipher` değeriyle indeksler ve bu sırayla getirir. Yeni şifreleri sona ekleyin ve dizi boyutunu (6) ile `name_of`'u genişletin.
- **Tek bir eksik şifre hepsini bozar.** OpenSSL'de ARIA (ya da bir GCM-SIV) yoksa, `native()` yalnızca o şifre için değil, her şifre için fırlatır.
- **Nonce, anahtar ve yön başına asla tekrar etmemelidir.** Nonce sayaçtır, bu yüzden `send_counter` yalnızca artmalıdır. `send_message` kullanmadan önce artırır. Başka bir iş parçacığından göndermeyin; `Session` içindeki her şey yalnızca loop iş parçacığına aittir.
- **Yalnızca loop iş parçacığı.** `Session` alanlarında (tablo üzerinden olanlar hariç) ve `State::connections` içinde kilit yoktur. İşleyiciler havuzda çalışır ve bunlara dokunmamalıdır; `loop.post` ile geri dönerler. Push callback'i tek iş parçacıkları arası giriştir ve gönderim yapar (post).
- **Sayaç kontrolü etiketten sonra.** `open`'ı `accept_counter`'dan önce tutun, yoksa anahtarı olmayan bir saldırgan pencereyi tüketebilir.
- **Anahtar değişim sırası.** `link_session` içinde anahtar, `create`'ten sonra `derive_key` ile değiştirilir. Bu yalnızca id henüz dışarı çıkmadığı için güvenlidir. Oturumu daha erken yayınlamayın.
- **Hatada cevap yok.** `take_packet` içine hata cevapları eklemeyin; port tarayıcılara ve yansımaya yardım ederler.
- **UDP yükseltme (amplification) koruması.** Kanıtlanmamış bir UDP adresine gönderen her şey (yoklamalar dahil) 3 katla sınırlıdır. Yeni bir gönderici eklerseniz `send_bytes` kullanın.
- **Atılmak, "istemci yeniden dener" demektir.** UDP üzerinde dolu bekleme listesi ve kanıtlanmamış paylar sessizce atar. İstemciler yeniden gönderir; `responses` içindeki saklı cevap bunu güvenli kılar. Yalnızca 64 cevap, son 12 saniyeninkilerden 320, ve 128 KB tutulur, bu yüzden çok eski bir yeniden deneme `running` içinde değilse (sırasız bir oturum için) tekrar çalışabilir. İşleyiciler eski bir id'yi iki kez görmeye karşı güvenli olmalıdır. TCP üzerinde kimse yeniden göndermez, orada dolu bir bekleme listesi `busy` cevabı verir. (belirsiz: istemci tarafındaki tam yeniden deneme penceresi.)
- **Kaybolan bir mesajı kim bekler.** Bir modüle gelen her şey cevabı gelene kadar gönderilir, bu yüzden eksik bir mesajı hiçbir şey geçmez. Bir odanın hareketleri, girdileri ve pong'ları bir kez gönderilir: hareketler ve pong'lar her şeyi geçer, girdiler yalnızca önlerinde duran, gelmiş mesajları bekler, bir çağrı eksik olanı 350 ms bekler, TCP üzerinde hiç beklemez. Bundan geç gelen bir çağrı yine çalışır, bir kez, ama onu beklemeyenlerin arkasından. JSON'da bir girdi çağrı gibi görünür ve onun gibi bekler.
- **Reddedildikten sonra `run_message`.** Sırasız bir oturumda id hiçbir yerde saklanmaz, istemcinin yeniden göndermesi onu sıfırdan çalıştırır, TCP üzerinde istemcinin zaman aşımıyla biter. Sıralı bir oturumda `waiting` içindeki yerini korur ve istemcinin bir sonraki paketi yeniden dener. Bunun için bilerek zamanlayıcı yoktur: iş parçacığı bekleyen bir kalabalık bütün link'lerin iş parçacığını meşgul ederdi ve istemcisi vazgeçtikten sonra çalışan bir çağrı zarar verir.
- **`Handlers::quick` loop iş parçacığında çalışır.** Bütün link'lere tek bir iş parçacığı bakar; bu yüzden yalnızca bir odanın gelen kutusuna not koymak kadar kısa şeyler yapabilir ve veritabanına hiç dokunmaz.
- **`remove_game` hiçbir şeyi kapatmaz.** Yalnızca oturumları unutur.
- **İşleyici istisnaları.** Havuz işi `state.handler`'ın `std::exception`'ını yakalar, "a message over tcp/udp failed" yazar ve boş bir cevap gönderir; böylece `finish_message` her zaman çalışır ve oturum devam eder. İstemci o mesaj için boş cevap alır, yeniden gönderirse aynı saklı cevabı alır.
- **Referans ömürleri.** `Server`, `SessionTable`'a bir referans tutar; `main.cpp` tabloyu sunucudan önce bildirir. Bu sırayı koruyun.
- **`std::cerr` mesajları**: accept ve recv hataları ile başarısız işleyiciler; başka günlükleme yoktur.
- **IPv4 eşlemeli adresler.** `plain_ip` yalnızca rotaya uygulanır; HTTPS rotası kendi `::ffff:` temizliğini yapar. İkisi aynı kalmalıdır, yoksa `proven_ips` eşleşmez.

## Nasıl değiştirilir

1. **Yeni bir şifre ekleme.** `cipher.hpp` içinde enum değerini **sona** ekleyin. `cipher.cpp` içinde OpenSSL adını `name_of`'a ekleyin, `native` içindeki iki `6`'yı büyütün ve `cipher_from` içine bir metin ekleyin. Sonra `access.encryption` doğrulamasının yapıldığı yere (players modülünde; bu bölümde değil) ayar değerini ekleyin. İstemciler de bunu desteklemelidir.
2. **Yeni bir mesaj türü ekleme.** `server.cpp` içinde türlerin yanına bir `constexpr uint8_t k...` ekleyin. Onu `take_message` içinde (istekler için), ya da adresle ilgiliyse `take_route` içinde işleyin. Türü mühürlü mesajın ilk baytında tutun. `server.hpp` içindeki protokol yorumunu ve `SDKs/native/PROTOCOL.md` dosyasını güncelleyin (proje notlarında adı geçer; burada kontrol edilmedi).
3. **Bir sınırı değiştirme** (oturumlar, kuyruk, pencere, zaman aşımları). `sessions.cpp` ya da `server.cpp` başındaki sabitleri düzenleyin (tabloya bakın). Pencere, `uint64_t seen` bit haritasıyla 64'te sınırlıdır; daha büyük bir pencere farklı bir tür ister.
4. **Yeni bir anahtar değişimi algoritması ekleme.** `encapsulate` algoritma adını çağırandan alır, bu yüzden OpenSSL destekliyorsa burada değişiklik gerekmez. `src/players/routes.cpp` içindeki `algorithm_of` ile `access.key_exchange` doğrulamasını ve istemci SDK'larını değiştirin.
5. **İşleyici yönlendirmesini değiştirme.** `src/main.cpp` içindeki `Handlers`'ı düzenleyin (`ansekai::link::Server link(...)` oluşturulan yerde): `run` havuzda, `quick` loop iş parçacığında, `turn` ve `refusal`. İmzaları `server.hpp` içindedir.
