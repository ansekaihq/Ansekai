# backend-tls — bölüm 1: TLS sarmalayıcısı (tls.hpp, tls.cpp)

## Bu bölüm nedir

Ansekai oyun backend'idir (ana ve node sunucuları, panel, oyunlar). Tsunagi onun io_uring tabanlı ağ motorudur ve soketlerde ham baytları okur ve yazar. TLS, HTTPS'in kullandığı şifreleme katmanıdır. Bu modül, OpenSSL'in etrafında çok küçük bir sarmalayıcıdır (wrapper) ve HTTP sunucusuna ("https" portu) TLS sağlar; OpenSSL hiçbir zaman bir sokete dokunmaz.

Sarmalayıcıda iki sınıf vardır. `Context`, sertifikayı, özel anahtarı ve her bağlantının paylaştığı ayarları tutar. `Session`, tek bir bağlantının TLS durumudur. Bir `Session` yalnızca baytları baytlara çevirir: ağdan gelen şifreli baytları verirsiniz ve düz baytlar alırsınız, ya da düz baytları verirsiniz ve gönderilecek şifreli baytlar alırsınız. Gerçek gönderme ve alma işini ağ kodu (çağıran taraf) yapar.

OpenSSL "bellek BIO'ları" (memory BIO) kullanılır. BIO, OpenSSL'in bayt tamponudur. Her `Session`'ın bir giriş tamponu (ağdan gelen baytlar buraya girer) ve bir çıkış tamponu (gönderilecek baytlar buradan çıkar) vardır. Modülün io_uring tasarımına uymasının nedeni budur: OpenSSL asla bloklanmaz ve hiçbir dosya tanıtıcısına (file descriptor) sahip olmaz.

## Baştan sona nasıl çalışır

Çağıranlar: yalnızca `backend/src/http/server.cpp` (ve `ansekai/tls/tls.hpp` dosyasını include eden, `tls_` adıyla bir `std::unique_ptr<tls::Context>` tutan `backend/include/ansekai/http/server.hpp` başlığı). WebTransport sunucusunun kendi sertifika kodu vardır ve bu modülü kullanmaz (grep ile bulundu).

```
start-up:  Server builds  Context(cert_file, key_file)   (only if tls_certificate is not empty; throws if bad)
accept:    new TLS connection -> Session(context)         (server/accept mode)
read:      network bytes --> session.feed(cipher, plain)  --> plain text appended to connection.pending
           then send_raw( session.output() )              (handshake replies)
write:     session.write(plain) --> send_raw( session.output() )
close:     session.close() --> send_raw( session.output() )  (close_notify alert)
destroy:   ~Session, later ~Context
```

`server.cpp` içinde: `Server` yapıcısında `Context` yalnızca `options_.tls_certificate` boş değilse oluşturulur (boş değer TLS portunu kapalı tutar); bunun için `std::make_unique<ansekai::tls::Context>(options_.tls_certificate, options_.tls_key)` kullanılır. Kabul (accept) lambdasında, TLS portuna bir bağlantı geldiğinde bir `Session` oluşturulur (düz portta `connection.tls` boş kalır). Okuma yolunda önce `feed` çağrılır, sonra `output()` gönderilir (el sıkışma, düz metin çıkmasa bile bayt üretir). Yanıt başlığı ve gövdesi için `write` kullanılır, kapatmadan önce de `close` çağrılır.

## Dosyalar

### `backend/include/ansekai/tls/tls.hpp` — Context ve Session bildirimleri

Başlık, OpenSSL türlerini (`ssl_ctx_st`, `ssl_st`, `bio_st`) ileri bildirim (forward declaration) ile tanımlar; böylece bu başlığı kullananların OpenSSL başlıklarına ihtiyacı olmaz (projenin include politikası: başlıklar yalnızca ihtiyaç duyduklarını include eder). Yalnızca `<string>` ve `<string_view>` include edilir. Her şey `ansekai::tls` ad alanındadır.

#### `class Context`
Tüm bağlantıların paylaştığı sertifika ve ayarlar. Ham bir `SSL_CTX` sahiplendiği için kopyalanamaz (kopya yapıcı ve kopya atama silinmiştir). Tek bir özel üye tutar: `context_` (bir `ssl_ctx_st *`).

#### `Context::Context(const std::string &certificate, const std::string &private_key)`
Burada bildirilir, .cpp dosyasında tanımlanır. Bir PEM sertifika zincirinin ve bir PEM özel anahtarın dosya yollarını (içeriklerini değil) alır. Başarısızlıkta `std::runtime_error` fırlatır.

#### `Context::~Context()`
OpenSSL bağlamını (context) serbest bırakır.

#### `ssl_ctx_st *Context::native() const`
Ham OpenSSL bağlamını verir; böylece `Session` ondan bir SSL nesnesi kurabilir.

#### `class Session`
Tek bir bağlantının TLS durumu. Kopyalanamaz. Üyeler: `ssl_` (SSL nesnesi), `in_` ve `out_` (iki bellek BIO'su). Yorum, SSL nesnesinin iki BIO'ya da sahip olduğunu söyler; bu yüzden onlar elle hiç serbest bırakılmaz.

#### `explicit Session::Session(const Context &context)`
Paylaşılan bir bağlamdan oturum oluşturur. Bağlam, ondan yapılan her oturumdan daha uzun yaşamalıdır (OpenSSL bağlamı içeride referans sayar, ama proje `Context`'i sunucuda tüm çalışma süresince canlı tutar).

#### `Session::~Session()`
SSL nesnesini serbest bırakır; bu iki BIO'yu da serbest bırakır.

#### `bool Session::feed(std::string_view cipher, std::string &plain)`
Ağdan baytları alır ve çözülmüş metni `plain` içine ekler. Karşı taraf kuralları bozduğunda (TLS hatası) `false` döner. Diğer durumlarda `true` döner; buna "daha fazla bayt gerekli" ve "karşı taraf düzgünce kapattı" durumları da dahildir.

#### `bool Session::write(std::string_view plain)`
Gönderilecek düz metni alır; şifrelenmiş sonuç `output()` içinde bekler.

#### `void Session::close()`
Karşı tarafa bu tarafın işinin bittiğini bildirir; kapatma uyarısı (close alert) `output()` içinde bekler.

#### `std::string Session::output()`
Şu anda ağa gitmesi gereken tüm baytları döndürür ve tamponu boşaltır.

### `backend/src/tls/tls.cpp` — OpenSSL gerçeklemesi

OpenSSL'in `bio.h`, `err.h`, `ssl.h` başlıklarını, ayrıca `<array>`, `<iostream>`, `<stdexcept>` dosyalarını include eder. Ad alanlı sınıflar için `Context` ve `Session` `using` takma adlarını kullanır (projenin dosya düzeyindeki stili).

#### `constexpr std::size_t kChunkSize = 16 * 1024`
OpenSSL'den düz metin okurken ve çıkış BIO'sunu boşaltırken kullanılan geçici yığın (stack) tamponunun boyutu (16 KiB). 16 KiB aynı zamanda en büyük TLS kaydıdır, yani tek bir okuma tek bir kayda sığar.

#### `constexpr std::size_t kKeptOutput = 64 * 1024`
Bir oturumun çıkış tamponunun sonraki cevap için tutabileceği bayt, bkz. `Session::output`.

#### `constexpr const char *kGroups`
Anahtar değişimi gruplarının tercih sırasına göre listesi: `X25519MLKEM768:SecP256r1MLKEM768:SecP384r1MLKEM1024:X25519:secp256r1:secp384r1`. İlk üçü hibrit kuantum sonrası (post-quantum) gruplardır (klasik eğri artı ML-KEM). Kod yorumu nedenini açıklar: bunları bilen bir istemci, bir kuantum bilgisayarın sonradan açamayacağı bir anahtar elde eder ("şimdi topla, sonra çöz", harvest now, decrypt later). Son üçü klasik yedeklerdir; eski istemciler de bağlanabilsin diye vardır.

#### `Context::Context(certificate, private_key)`
Sırasıyla yaptıkları:
1. `SSL_CTX_new(TLS_server_method())` sunucu tarafı bir bağlam oluşturur. Üye başlatma listesinde yapılır. Sonuç null ise `std::runtime_error("tls context failed")` fırlatır.
2. `SSL_CTX_set_min_proto_version(TLS1_2_VERSION)`: TLS 1.0 ve 1.1 reddedilir. TLS 1.2 ve 1.3'e izin verilir. Ardından `SSL_CTX_set_mode(SSL_MODE_RELEASE_BUFFERS)`: bekleyen bir bağlantı kayıt tamponu tutmaz.
3. `SSL_CTX_set1_groups_list(kGroups)`. Bu başarısız olursa (hibrit adları tanımayan bir OpenSSL, yani ML-KEM'li sürümden eski), hata kuyruğunu temizler ve `std::cerr`'e OpenSSL varsayılan listesinin kaldığını söyleyen tek bir satır yazar. Fırlatmaz. Nedeni: günlük, sessizce yalnızca klasik bir anahtar kullanmak yerine bunu söyler.
4. Sertifika zinciri dosyasını ve özel anahtar dosyasını (PEM) yükler, anahtarın ve sertifikanın eşleştiğini denetler (`SSL_CTX_check_private_key`). Herhangi bir adım başarısız olursa bağlamı serbest bırakır ve `std::runtime_error("tls certificate or key can't be used")` fırlatır. Serbest bırakma gereklidir, çünkü fırlatan bir yapıcı için yıkıcı hiç çalışmaz.

Yan etkiler: iki dosya okur, stderr'e yazabilir. Sınır durumlar: yanlış yol, yanlış biçim, şifreli bir anahtar (parola geri çağrısı ayarlanmadığı için başarısız olur), sertifikayla eşleşmeyen bir anahtar. Fırlatma yolunda OpenSSL hata kuyruğu temizlenmez (bunun önemli olup olmadığı belirsiz; çağıranlar istisnanın başlatmayı bitirmesine izin verir).

#### `Context::~Context()`
`SSL_CTX_free`. OpenSSL referans saydığı için güvenlidir.

#### `Context::native() const`
`context_` döndürür.

#### `Session::Session(const Context &context)`
Bağlamdan SSL nesnesini ve iki boş bellek BIO'sunu oluşturur, sonra `SSL_set_bio(ssl_, in_, out_)` iki BIO'yu da SSL nesnesine verir (artık sahibi odur), ardından `SSL_set_accept_state` bu tarafı TLS sunucusu olarak işaretler; böylece el sıkışma istemcinin hello mesajı geldiğinde başlar.
Sınır durum: `SSL_new` ve `BIO_new` dönüş değerleri denetlenmez. Bellek yetersizliğinde bunlar null olur ve sonraki çağrılar çöker (kod bunu ele almaz).

#### `Session::~Session()`
`SSL_free(ssl_)`. İki BIO'yu da serbest bırakır.

#### `bool Session::feed(cipher, plain)`
1. `BIO_write(in_, ...)` ağ baytlarını giriş tamponuna koyar (sonuç denetlenmez).
2. 16 KiB'lık bir yığın parçasına `SSL_read` döngüsü yapar. Pozitif döndüğü sürece `plain` içine ekler ve tekrar döner (tek bir çağrı birkaç kayıt içerebilir).
3. 0 veya daha az döndüğünde `SSL_get_error` okur, hata kuyruğunu temizler ve yalnızca `SSL_ERROR_WANT_READ` (daha fazla bayt gerekli, normal), `SSL_ERROR_WANT_WRITE` (el sıkışma göndermek istiyor; baytlar `output()` içinde) veya `SSL_ERROR_ZERO_RETURN` (karşı taraf close_notify gönderdi) için `true` döndürür. Geri kalan her şey `false` döndürür: kötü el sıkışma, kötü kayıt, protokol hatası vb.
El sıkışma notu: el sıkışma sırasında `SSL_read` düz metin döndürmez ama çıkış tamponunu doldurur; bu yüzden `plain` büyümese bile çağıran `feed` sonrasında her zaman `output()` çağırmalıdır. `server.cpp` tam olarak bunu yapar. `false` durumunda çağıran: sunucu önce `output()` içinde ne varsa gönderir (örneğin bir TLS uyarısı), sonra bağlantıyı "TLS failed" nedeniyle düşürür (`connection.tls->feed` çevresindeki okuma yoluna bakın). Çağıran ayrıca `connection.pending` içinde biriken baytları sınırlar (`kMaxPending` / `kMaxStreamPending`).
Yan etki: giriş tamponu `cipher` boyutu kadar büyür (bu sınıf tarafından sınırlanmaz; çağıran, çağrı başına okuduğunu sınırlar).

#### `bool Session::write(std::string_view plain)`
Boş girdi hemen `true` döndürür (sıfır baytlık `SSL_write`'a izin verilmez). Aksi halde tüm metni `SSL_write` ile yazar, hata kuyruğunu temizler ve yalnızca her bayt kabul edildiyse `true` döndürür. Çıkış büyüyen bir bellek tamponu olduğu için kısmi yazma beklenmez; olursa başarısızlık sayılır. Çağıran (server.cpp, bir bağlantı için bayt gönderen yardımcı), `false` durumunda bağlantıyı "TLS couldn't write" ile düşürür; aksi halde `output()` gönderir. El sıkışma bitmeden yazmak bir sınır durumdur: OpenSSL o zaman hata döndürür ve sonuç `false` olur (belirsiz: sunucunun bu duruma ulaşıp ulaşamadığı; yanıtları yalnızca bir istek okuduktan sonra yazar).

#### `void Session::close()`
`SSL_shutdown` çağırır (close_notify uyarısını kuyruğa alır) ve hataları temizler. Karşı tarafın yanıtını beklemez, yani tek yönlü bir "işim bitti"dir. Çağıran sonra `output()` gönderir ve soketi kapatır.

#### `std::string Session::output()`
Çıkış tamponundan 16 KiB'lık parçalar halinde, hiçbir şey kalmayana kadar (boyut <= 0) `BIO_read` döngüsü yapar ve her şeyi tek bir string olarak döndürür. Gönderilecek bir şey yoksa boş string döndürür. Art arda iki kez çağırmak güvenlidir: ikinci çağrı boş döner. Bir BIO'nun belleği yalnızca büyür; bu yüzden `kKeptOutput`'tan (64 KB) fazlasından sonra oturum yeni, boş bir çıkış BIO'su alır (`SSL_set0_wbio` eskisini serbest bırakır): saatlerce açık kalan bir soket en büyük cevabının boyutunu tutmaz.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kChunkSize` | 16 * 1024 | Düz metin okumak ve çıkışı boşaltmak için yığın tamponu boyutu |
| `kKeptOutput` | 64 * 1024 | Daha büyük bir cevaptan sonra çıkış tamponu yenilenir |
| `SSL_MODE_RELEASE_BUFFERS` | açık | Bekleyen bir bağlantı kayıt tamponu tutmaz |
| `kGroups` | `X25519MLKEM768:SecP256r1MLKEM768:SecP384r1MLKEM1024:X25519:secp256r1:secp384r1` | İzin verilen anahtar değişimi grupları, önce hibrit kuantum sonrası olanlar |
| min protocol | `TLS1_2_VERSION` | Kabul edilen en eski TLS sürümü (en yükseği OpenSSL varsayılanıdır, yani TLS 1.3 çalışır) |
| Context arguments | dosya yolları | HTTP sunucusu seçeneklerinden `options_.tls_certificate` ve `options_.tls_key` |

## Dikkat edilmesi gerekenler

- `Context` PEM metnini değil dosya yollarını alır. Yollar kötüyse yapıcı fırlatır; bu yüzden erken oluşturun ve başlatmanın gürültülü biçimde başarısız olmasına izin verin.
- `feed`'in `true` döndürmesi "düz metin geldi" anlamına gelmez. El sıkışma sırasında boş `plain` ile `true` döner. `feed`, `write` ve `close` sonrasında her zaman `output()` gönderin; aksi halde el sıkışma takılır ve istemci askıda kalır.
- `feed` her TLS hatasında `false` döndürür; çağıran bağlantıyı düşürmelidir. `SSL_ERROR_ZERO_RETURN` ile gelen bir `true`, karşı tarafın nazikçe kapattığı anlamına gelir; sınıf hangi `true` olduğunu söylemez (server.cpp'nin karşı tarafın temiz kapanışını "daha fazla gerekli" durumundan nasıl ayırdığı belirsiz; soketin kapanmasına güvenir).
- OpenSSL hata kuyruğu iş parçacığına (thread) özeldir. Kod, bir bağlantının hataları aynı iş parçacığındaki sonraki çağrıya sızmasın diye her çağrıdan sonra kuyruğu temizler. Yeni metotlarda da bunu sürdürün.
- Bir `Session` iş parçacığı güvenli (thread-safe) değildir. Bir bağlantıyı tek bir işçi iş parçacığından kullanın (sunucu bir bağlantıyı kendi işçisinde tutar).
- Gruplar: ML-KEM'siz bir OpenSSL'de yapıcı yalnızca günlüğe yazar ve varsayılan listeyi korur. Kuantum sonrası anahtar değişimi istiyorsanız yeni bir makinede günlüğü kontrol edin. Bellek notlarına göre desteklenen yapıda tüm 443 trafiği X25519MLKEM768 kullanır.
- `Context`, oturumlar varken canlı kalmalıdır. Sunucu onu `tls_` içinde tutar.
- ALPN yok, SNI geri çağrısı yok, istemci sertifikası denetimi yok, oturum bileti (session ticket) kurulumu yok: yalnızca varsayılanlar (HTTP/2'nin bu yol üzerinden sunulup sunulmadığı belirsiz; burada hiçbir şey yapılandırılmamıştır).
- Tamponlar bu modül tarafından sınırlanmaz. Sınırlar çağıranın işidir.

## Nasıl değiştirilir

1. Anahtar değişimi listesini değiştirmek için: `backend/src/tls/tls.cpp` içindeki `kGroups` değerini düzenleyin. Eski istemciler için klasik grupları sonda tutun ve bilinmeyen adlar için günlük satırını koruyun.
2. En düşük TLS sürümünü 1.3'e yükseltmek için: `Context` yapıcısındaki `SSL_CTX_set_min_proto_version` argümanını değiştirin.
3. Tüm bağlantılar için yeni bir ayar eklemek için (örneğin ALPN veya şifre listesi): `SSL_CTX_set_*` çağrısını `Context` yapıcısı içinde sertifika yüklemeden önce ekleyin (veya sonra, ama fırlatmasız yol bitmeden), ve başarısız olabiliyorsa, sertifika dalının yaptığı gibi fırlatmadan önce bağlamı serbest bırakın.
4. Bağlantı başına bir özellik eklemek için (örneğin anlaşılan protokolü okumak): `tls.hpp` içinde `Session`'a bir metot ekleyin, `tls.cpp` içinde `ssl_` kullanarak gerçekleyin, başarısız olabilecek her OpenSSL çağrısından sonra hata kuyruğunu temizleyin ve OpenSSL'i include etmek yerine yeni OpenSSL türlerini başlıkta ileri bildirimle tanımlayın.
5. Yeni bir sunucuda TLS kullanmak için: başlangıçta bir `Context` oluşturun, kabul edilen her bağlantı için bir `Session` yapın ve `backend/src/http/server.cpp` içinde gösterilen `feed -> output -> send` döngüsünü izleyin.
