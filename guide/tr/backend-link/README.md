# backend-link: modül dizini

## Bu modül nedir

Ansekai bir oyun backend'idir. Bir oyun istemcisi (Godot, Unity, native C++, web) önce HTTPS ile giriş yapar. Oyun sürerken sunucuyla konuşmak için hızlı bir kanala ihtiyacı olur. Bu modül o kanaldır. Dokümanlarda buna **link**, üstündeki protokole **Self protokolü** denir.

Self protokolü ham **TCP** ve ham **UDP** üzerinde çalışır. HTTP değildir, WebSocket de değildir. **Tsunagi**, Ansekai'nin altındaki io_uring ağ motorudur. Sadece baytları taşır. Baytların üstündeki her şey burada durur: paket biçimi, şifreleme, tekrar oynatma koruması, oturumlar, mesaj sırası, yeniden denemeler, adres kanıtı.

Modül dört küçük parçadan oluşur:

- `cipher`: bir paketi mühürler (şifreler ve etiket ekler) ya da açar (etiketi denetler ve çözer).
- `kem`: anahtar kapsülleme (gizli bir değeri paylaşmanın kuantum sonrası tarzı bir yolu) ve bu gizli değeri TLS anahtarıyla karıştıran bir fonksiyon.
- `sessions`: canlı oturumların tablosu (bir oturum, giriş yapmış bir istemcidir).
- `server`: paketleri okuyan, istemcinin mesajını çalıştıran ve cevabı gönderen TCP ve UDP dinleyicisi.

## Sistemde nerede durur

```
 oyun istemcisi ---HTTPS/TLS---> players/routes.cpp (link_session)
      |                            |  cipher_from, SessionTable::create,
      |                            |  encapsulate, derive_key çağırır
      |                            v
      |                      link::SessionTable  <--- players/stopped.cpp, rooms/rooms.cpp (remove_game)
      |                            ^
      +--mühürlü paketler--> link::Server (TCP + UDP) --Handler--> main.cpp lambda'sı
                                                                     |-- rooms::link_message  (oda oturumları)
                                                                     '-- players::link_call   (diğerleri)
```

Kim çağırır:
- `src/main.cpp` `SessionTable`'ın sahibidir, `Server`'ı kurar, kendi `std::jthread`'inde çalıştırır ve `Handler`'ı verir.
- `src/players/routes.cpp` oturumları TLS üzerinden açar.
- `src/players/stopped.cpp` ve `src/rooms/rooms.cpp` bir oyunun oturumlarını siler.
- `src/network/peers.cpp` kendi paketleri için ChaCha20-Poly1305 ile `seal` ve `open` kullanır.
- `src/rooms/routes.cpp` de tabloyu alır.

Neyi çağırır: OpenSSL (EVP şifreleri, EVP KEM, HKDF), `tsunagi` (loop, dinleyici, UDP soketi), `core::ThreadPool`, push kanalları için `realtime::hub()`, probe'lar için `auth::random_token`, istemci IP'si için `http::peer_address`.

## Dosya, içerik, bağlantı

| Dosya | Ne tutar | Nerede |
|---|---|---|
| `include/ansekai/link/cipher.hpp` | `Cipher` enum'u, boyut sabitleri, `cipher_from`, `seal`, `open` bildirimleri | [part-1](part-1.md#includeansekailinkcipherhpp--şifre-adları-ve-sealopen-apisi) |
| `include/ansekai/link/kem.hpp` | `Encapsulation`, `encapsulate`, `derive_key` bildirimleri | [part-1](part-1.md#includeansekailinkkemhpp--anahtar-kapsülleme-apisi) |
| `include/ansekai/link/server.hpp` | `Handler`, `ServerOptions`, `Server`, paket düzeni yorumu | [part-1](part-1.md#includeansekailinkserverhpp--link-sunucu-sınıfı) |
| `include/ansekai/link/sessions.hpp` | `Transport`, `Session`, `SessionTable` | [part-1](part-1.md#includeansekailinksessionshpp--session-sessiontable) |
| `src/link/cipher.cpp` | OpenSSL AEAD kodu | [part-1](part-1.md#srclinkciphercpp--openssl-aead-uygulaması) |
| `src/link/kem.cpp` | KEM kapsülleme ve HKDF | [part-1](part-1.md#srclinkkemcpp--kapsülleme-ve-hkdf) |
| `src/link/sessions.cpp` | oturum tablosu, tekrar oynatma penceresi, sınırlar | [part-1](part-1.md#srclinksessionscpp--oturum-tablosu-ve-tekrar-oynatma-penceresi) |
| `src/link/server.cpp` | TCP/UDP sunucusu, sıralama, adres kanıtı | [part-1](part-1.md#srclinkservercpp--tcpudp-sunucusu) |
| tüm sabitler | değer ve sınırların tek tablosu | [part-1](part-1.md#ayarlar-sabitler-ve-sınırlar) |
| tuzaklar ve tarifler | dikkat edilecekler, nasıl değiştirilir | [tuzaklar](part-1.md#dikkat-edilecek-tuzaklar), [nasıl değiştirilir](part-1.md#nasıl-değiştirilir) |

Daha derin tasarım (parçalar, akışlar, kilitler, hatalar, testler) [ARCHITECTURE.tr.md](../../../backend/src/link/ARCHITECTURE.tr.md) içindedir.

## Temel kavramlar

- **Session (oturum)**: giriş yapmış bir istemci. 16 baytlık bir id'si, 32 baytlık bir anahtarı, bir şifresi, sayaçları ve son konuştuğu adresi vardır. HTTPS üzerinden açılır, bu modülün kendi ağ koduyla açılmaz.
- **AEAD**: şifreleme artı etiket. Baytlarda ya da başlıkta yapılan her değişiklik anlaşılır.
- **Sayaç ve nonce**: her paketin bir sayacı vardır. Nonce, yön baytı ve sayaçtan yapılır; böylece bir anahtar için asla tekrar etmez.
- **Tekrar oynatma penceresi**: 64 sayaçlık kayan pencere (`Session::accept_counter`). Tekrar eden sayaç atılır.
- **KEM**: anahtar kapsülleme. İstemci bir açık anahtar yollar, sunucu sadece istemcinin açabileceği bir gizli değer üretir. `derive_key` bunu TLS anahtarıyla karıştırır; biri kırılsa yetmez.
- **Mesaj türleri**: 1 istek, 2 cevap, 3 push, 4 probe, 5 probe cevabı.
- **Sıralı oturum**: mesajlar id sırasıyla çalışır; erken gelenler bekler (en fazla 256 tane ve 64 KB, UDP üzerindeki bir modülde sıradaki 32). Bir odada kaybolan bir hareketi ya da girdiyi hiçbir şey uzun süre beklemez.
- **Saklanan cevaplar**: son 64 cevap (128 KB) tutulur; tekrar gelen bir istek sadece cevabı yineletir.
- **Paylar**: bir oyunun, odalarının oturumlarıyla birlikte (`counts_for`), oturum tablosunun onda biri ve havuzun iş parçacıklarının yarısı, bir adresin 512 oturumu ve 256 TCP bağlantısı olabilir.
- **Adres kanıtı**: kanıtlanmamış bir UDP adresi, yolladığının en fazla 3 katını alabilir; sunucu başkasını boğmak için kullanılamaz. Probe adresi kanıtlar.
- **Push**: sunucunun başlattığı mesaj (id 0, cevap yok). `realtime::Channel` ile gelir.
- **Handler**: bir mesajı thread havuzunda çalıştıran fonksiyon (`main.cpp`'den gelir).

## Yeni gelen için okuma sırası

1. [part-1](part-1.md#bu-bölüm-nedir) içindeki "Bu bölüm nedir" ve "Baştan sona nasıl çalışır".
2. `Session` ve `SessionTable` (önce sessions.hpp, sonra sessions.cpp).
3. `cipher` (kısa), sonra `kem`.
4. `server.cpp`'de `take_packet`'ten `take_message`'a kadar, sonra `run_message` ve `finish_message`.
5. [Dikkat edilecek tuzaklar](part-1.md#dikkat-edilecek-tuzaklar).
6. Bütün resim için [ARCHITECTURE.tr.md](../../../backend/src/link/ARCHITECTURE.tr.md).

İngilizce sürüm: [../../en/backend-link/README.md](../../en/backend-link/README.md).
