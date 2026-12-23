# ARCHITECTURE: tls modülü

Dosyalar: `backend/include/ansekai/tls/tls.hpp`, `backend/src/tls/tls.cpp`. Fonksiyon fonksiyon detay: [rehber bölüm 1](../../../guide/tr/backend-tls/part-1.md). İndeks: [rehber README](../../../guide/tr/backend-tls/README.md).

Kelimeler: Ansekai = oyun backend'i. Tsunagi = io_uring ağ motoru. TLS = HTTPS şifrelemesi. BIO = OpenSSL bayt tamponu.

## Parçalar

- `Context`: bir `SSL_CTX` sahibi (sunucu metodu, en düşük TLS 1.2, `kGroups`, PEM dosyalarından sertifika zinciri ve anahtar). Kopyalanamaz.
- `Session`: bir `SSL` nesnesi ve iki memory BIO (`in_`, `out_`) sahibi. BIO'ların sahibi SSL nesnesidir. `SSL_set_accept_state` ile sunucu modunda. Kopyalanamaz.

İkisi `Context::native()` ile konuşur, bu sadece `Session` yapıcısında kullanılır.

## Veri akışları

```
okuma:  soket baytları -> Session::feed -> BIO_write(in_) -> SSL_read döngüsü -> düz metin çağıranın tamponuna eklenir
                                              \-> el sıkışma baytları out_ içine düşer
        sonra çağıran: send_raw(Session::output())

yazma:  düz metin -> Session::write -> SSL_write -> out_ -> Session::output() -> send_raw

kapatma: Session::close -> SSL_shutdown (close_notify out_ içine) -> output() -> send_raw -> soket kapanır
```

Çağıran `backend/src/http/server.cpp`: `Server` yapıcısı `Context`'i sadece `options_.tls_certificate` boş değilse `tls_` içine kurar; kabul yolu TLS portundaki her bağlantı için bir `Session` kurar.

## Durum

- Sadece bellekte. Veritabanı yok, tutulan dosya yok. Sertifika ve anahtar dosyaları `Context` yapıcısında bir kez okunur.
- Bağlantı başına: SSL nesnesi ve büyüyebilen iki BIO. `kKeptOutput`'tan (64 KB) büyük bir cevaptan sonra çıkış BIO'su yenilenir; `SSL_MODE_RELEASE_BUFFERS` bekleyen bir bağlantının kayıt tamponlarını bırakır.

## İş parçacıkları ve kilitler

Kilit yok. Sınıf thread-safe değildir. Bir bağlantı tek worker thread'inden kullanılır. `Context` kurulduktan sonra salt okunurdur (OpenSSL referans sayar). OpenSSL hata kuyruğu thread'e özeldir, bu yüzden hata verebilecek çağrılardan sonra her metot kuyruğu temizler.

## Hata ve toparlanma

- Kötü sertifika yolu, biçim, şifreli anahtar, uyuşmayan anahtar: `Context` `SSL_CTX`'i serbest bırakır ve `std::runtime_error` fırlatır; açılış yüksek sesle başarısız olur.
- Hibrit grupları bilmeyen OpenSSL: `std::cerr`'e bir satır yazar, kendi listesini tutar, fırlatmaz.
- `feed` TLS hatasında false döner: çağıran `output()` (alert) gönderir ve bağlantıyı düşürür.
- `write` kısa veya başarısız yazmada false döner: çağıran bağlantıyı düşürür.
- Toparlanacak bir şey yok: bozuk bağlantı basitçe düşürülür.

## Güvenlik sınırları

- Güvenir: operatörün verdiği sertifika ve anahtar dosyalarına.
- Kontrol eder: anahtar sertifikayla eşleşiyor mu (`SSL_CTX_check_private_key`), TLS 1.2 ve üstü, tüm kayıt ayrıştırmayı OpenSSL yapar.
- Yapmaz: istemci sertifikası, ALPN, SNI callback, session ticket ayarı (sadece varsayılanlar; burada HTTP/2 kullanılıp kullanılmadığı belirsiz).
- Kuantum sonrası: hibrit ML-KEM grupları tercih edilir; eski istemciler için klasik gruplar sonda kalır.

## Başarım sınırları

- Okuma ve çıkışı boşaltma için 16 KiB (`kChunkSize`) yığın parçası.
- Giriş ve çıkış tamponları burada sınırlı değildir. Ne kadar okunacağını ve bekleyeni çağıran sınırlar.
- `feed` tek çağrıda birçok kaydı çözebilir.

## Testler

Bu modüle başvuran test dosyası yok (`tls::` ve `tls/tls` için grep ile bakıldı). Sadece HTTPS yolları üzerinden dolaylı test edilir (hangi uçtan uca testlerin olduğu belirsiz).

## Nasıl eklenir veya değiştirilir

1. Anahtar değişim listesi: `kGroups`'u düzenle; klasik grupları sonda tut.
2. TLS 1.3 zorunlu kıl: `Context` yapıcısında `SSL_CTX_set_min_proto_version` argümanını değiştir.
3. Yeni ortak ayar (ALPN, şifre listesi): `SSL_CTX_set_*` çağrısını `Context` yapıcısına ekle; hata verebiliyorsa fırlatmadan önce context'i serbest bırak.
4. Yeni bağlantı metodu: `tls.hpp`'de bildir (OpenSSL tiplerini forward-declare et, OpenSSL include etme), `tls.cpp`'de yaz, hata verebilecek çağrılardan sonra hata kuyruğunu temizle.
5. TLS kullanan yeni sunucu: açılışta bir `Context`, bağlantı başına bir `Session`, `feed -> output -> send` döngüsü.
