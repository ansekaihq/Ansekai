# ARCHITECTURE: link (TCP ve UDP üzerinden Self protokolü)

Önce kelimeler. **Ansekai** oyun backend'idir. **Tsunagi** onun üstüne kurulu olduğu io_uring ağ motorudur; baytları taşır. **Session (oturum)** giriş yapmış bir istemcidir. **Game (oyun)** bir müşteri oyunudur; oturumlar bir oyuna aittir. **Room (oda)** maç gibi bir oyuncu grubudur; oda oturumlarının oyun id'si `rooms::kSocketPrefix` ("room:") ile başlar. **Push** sunucunun başlattığı mesajdır. Fonksiyon fonksiyon notlar: [guide/tr/backend-link/part-1.md](../../../guide/tr/backend-link/part-1.md). Dizin: [guide/tr/backend-link/README.md](../../../guide/tr/backend-link/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

## 1. Parçalar ve nasıl konuştukları

```
             +-----------------------------------------------+
HTTPS ------>| players/routes.cpp  link_session              |
(TLS)        |   cipher_from -> SessionTable::create         |
             |   encapsulate -> derive_key (kem.cpp)         |
             +----------------------+------------------------+
                                    | shared_ptr<Session>
                                    v
                         +---------------------+        remove_game()  <- players/stopped.cpp
                         |    SessionTable     |<----------------------- rooms/rooms.cpp
                         |  (mutex, 100000)    |        expire()       <- Server::run içindeki 30 sn zamanlayıcı
                         +----------+----------+
                                    | find(id)  (her pakette)
 TCP/UDP paketleri                  v
 ----------------> +------------------------------------------+
                   | Server::run  (tek tsunagi::Loop thread'i)|
                   | take_packet -> take_route -> take_message|
                   | send_message -> seal -> send_bytes       |
                   +----+------------------------------+------+
                        | submit(lane = game_id)       ^ loop.post(cevap)
                        v                              |
                   core::ThreadPool (8 thread) --> Handler (main.cpp lambda'sı)
                                                     |- rooms::link_message
                                                     '- players::link_call
```

- `cipher.cpp` saf bir fonksiyon çiftidir (`seal`, `open`). Statik bir şifre önbelleği dışında durumu yoktur.
- `kem.cpp` iki saf fonksiyondur (`encapsulate`, `derive_key`).
- `sessions.cpp` tabloyu ve tekrar oynatma penceresini tutar.
- `server.cpp` bütün ağ mantığını tutar. Anonim isim alanındaki her şey `State` üzerinde ve loop thread'inde çalışır.

## 2. Ana veri akışları

### 2.1 Oturum açma (TLS üzerinden, bu modülün ağ kodunda değil)

```
istemci --POST (publicKey isteğe bağlı)--> link_session
   encapsulate(alg, publicKey) -> {ciphertext, secret}
   SessionTable::create(game, cipher, ordered) -> Session{id 16 rastgele, key 32 rastgele}
   key = derive_key(secret, key)         (HKDF-SHA256, salt = TLS anahtarı, info "ansekai link key")
   route, TLS kaynak adresini kanıtlanmış işaretler
istemci <-- sessionId, key, ciphertext, portlar
```
Anahtar kesinleşmeden ve kanıt alanları ayarlanmadan id dışarı çıkmamalıdır.

### 2.2 Bir istek

```
paket = [sürüm 1][oturum id 16][sayaç 8][ seal( tür 1 | mesaj id 4 | JSON ) + etiket 16 ]
TCP: paketin önünde [boyut 4] vardır.

take_packet: boyut tamam? sürüm 1? find(id)? open() (nonce: yön 0, sayaç)? accept_counter()?
             -- herhangi biri başarısız: sessizce at, cevap yok --
take_route:  via/connection/peer/ip'yi hatırla; adresi kanıtla (TCP hemen; UDP probe ile)
take_message:
   bu id için cevap saklı mı? -> tekrar gönder
   çalışıyor mu?              -> yok say
   sırasız                    -> çalıştır
   sıralı: id < next_id       -> yok say (eski)
           id > next_id veya bir şey çalışıyor -> waiting (en fazla 32)
           yoksa çalıştır
run_message: running.insert(id); ThreadPool.submit(lane = game_id, Handler)
   (reddedilirse unut; istemci tekrar yollar)
loop.post -> finish_message: running.erase; next_id = id+1 (sıralıysa);
             send_message(kResponse); responses[id]=cevap (en fazla 64); run_waiting
```

### 2.3 Push

```
realtime hub kanalı(game_id, callback)   (herhangi bir thread)
   callback -> loop.post -> weak_ptr<Session>.lock -> send_message(kPush, id 0, metin)
```
Kanal, oturumun ilk isteğinde açılır (`open_channel`).

### 2.4 Adres kanıtı (UDP)

```
yeni adres -> unproven_in += boyut
ona sadece unproven_out + boyut <= 3 * unproven_in iken yolla
probe yok veya 250 ms geçti -> kProbe(8 rastgele bayt) yolla
istemci aynı 8 baytla kProbeBack yollar -> adres proven_ips'e girer (en fazla 4)
TCP paketi -> hemen kanıtlanır
```

## 3. Durum ve nerede durduğu

| Durum | Nerede | Ne zamana kadar |
|---|---|---|
| `SessionTable::sessions_`, `of_game_` | bellek, `mutex_` arkasında | silinene, `expire` (5 dk sessizlik), `remove_game`, süreç sonuna kadar |
| `Session` alanları (sayaçlar, `waiting`, `responses`, `running`, route, kanıt, `channel`) | bellek, sadece loop thread'i | oturum bitene kadar |
| `State::connections` (TCP) | bellek, sadece loop thread'i | kapanana, sweep'e, süreç sonuna kadar |
| şifre önbelleği (`native` statik dizisi) | bellek, statik | süreç sonu |

Veritabanı yok, dosya yok. Yeniden başlatınca bütün oturum durumu kaybolur; istemciler yeni oturum açar. (unclear: istemcilerin bunu nasıl fark edip yeniden açtığı SDK'larda, burada değil.)

## 4. Thread'ler ve kilitler

- Bir loop thread'i `Server::run`'ı çalıştırır (`main.cpp`'deki `std::jthread` içinde). `State`'in ve tablo dışındaki her `Session` alanının sahibidir.
- `SessionTable`'ın tek bir `std::mutex`'i var. `create`, `find`, `remove_game`, `expire` onu alır. `forget` kilidin tutulduğunu varsayar. `find` bir `shared_ptr` döndürür; kilit bırakılsa da oturum ayakta kalır.
- 8 havuz thread'i `Handler`'ı çalıştırır. `Session`'a ya da `connections`'a dokunmamalıdırlar; cevabı `loop.post` ile döndürürler.
- Hub push callback'i herhangi bir thread'de çalışabilir. Sadece post eder.
- `remove_game` ve `expire` başka thread'lerden (HTTP tarafı, zamanlayıcı) çalışır ve sadece tablo kayıtlarını siler. Loop'un kullandığı oturum `shared_ptr` sayesinde geçerli kalır.
- Havuz sınırları: 8 thread, kuyruk 256, şerit (oyun) başına 64 bekleyen iş.

## 5. Nasıl bozulur ve nasıl toparlar

| Ne ters gider | Ne olur |
|---|---|
| kötü etiket, eski sayaç, bilinmeyen oturum, kötü sürüm, kısa paket | atılır, cevap yok |
| havuz kuyruğu ya da şerit dolu | mesaj unutulur, istemci tekrar yollar |
| çok fazla bekleyen mesaj (32) | atılır, istemci tekrar yollar |
| TCP karşısı okumuyor (`writable()` false) ya da tampon alınamıyor | bağlantı kapatılır |
| TCP çerçevesi 16 KiB'den büyük ya da `pending` 4 + 2*16 KiB'den büyük | bağlantı kapatılır |
| TCP bağlantısı sessiz: 30 sn geçerli paket yok ya da 5 dk sessiz | 10 sn'lik sweep kapatır |
| `listen` ya da `bind` başarısız | `run` fırlatır; `main.cpp` "link server failed" yazar; backend'in geri kalanı çalışır |
| OpenSSL'de bir şifre yok | `native` her şifre için fırlatır |
| `Handler` fırlatır | `ThreadPool` "a job failed" yazar; cevap yok, id `running`'de kalır; sıralı oturumda sonraki mesajlar takılır |
| oturum tablosu dolu | `create` null döner; HTTPS route "meşgul" cevabı verir |
| yeniden başlatma | bütün oturumlar gider |

## 6. Güvenlik sınırları

Güvendikleri: HTTPS route (oturumları o açar, ilk kanıtlanmış adresi o koyar); OpenSSL.

Her pakette denetledikleri: boyut, sürüm, oturum id'si, başlık ve mesaj üstünden AEAD etiketi, sonra tekrar oynatma penceresi (etiketten sonra; sahte paketler sayaç tüketemesin diye). Nonce'ta yön baytı var, iki yön asla aynı nonce'u paylaşmaz. Hata olunca cevap yok, tarayıcılar bir şey öğrenmez. UDP büyütme saldırısı 3 kat kuralı ve probe'larla sınırlanır. Oyun başına 25000 / toplam 100000 oturum sınırı. Anahtar = HKDF(KEM gizlisi, salt TLS anahtarı); bir parçanın kırılması yetmez.

JSON içeriğini `Handler` denetler; çağıranlar `key_for` içine 32 bayt anahtar verir.

## 7. Performans sınırları

- Oturum: toplam 100000, oyun başına 25000.
- Loop: 1024 giriş, her biri 2048 baytlık 1024 alma tamponu (pratik UDP paket sınırı). TCP paketi en çok 16384.
- Havuz: 8 thread, kuyruk 256, şerit 64.
- Oturum başına: 32 bekleyen, 64 saklı cevap, 4 kanıtlı adres, pencere 64.
- Handler'lar dışında her şey tek thread'de, bu yüzden hızlı kalmalı. Şifre getirme (fetch) bir kez yapılır.

## 8. Nasıl test edilir

- `backend/tests/e2e/connections.py`: `test_links` (mühürlü TCP ve UDP linkleri, KEM linki), `test_link_new_address` (adres değişimi ve kanıt), `test_limits`, `test_exclusive_connections`.
- `backend/tests/e2e/clients.py`: protokolü konuşan Python istemcileri (`UdpLink`, `open_link`, `kem_link`, `udp_from`).
- `backend/tests/e2e/security.py`: hiçbir şey yollamayan link bağlantısının kapatıldığı test.
- `backend/tests/e2e/fuzz.py`: link'in TCP ve UDP portlarına gürültü.
- `backend/tests` içinde bu modül için C++ birim testi yok (grep ile bakıldı). (unclear: SDK repolarının kendi testleri olup olmadığı.)

## 9. Nasıl eklenir ya da değiştirilir

1. **Yeni şifre**: `Cipher`'ın sonuna enum değeri ekle (değer `native` içinde dizi indeksidir), `name_of`'u, `native` içindeki dizi boyutunu ve `cipher_from`'u genişlet; ayar değerine players modülünde izin ver; SDK'ları güncelle.
2. **Yeni mesaj türü**: `server.cpp`'ye bir `constexpr` ekle, `take_message` ya da `take_route` içinde işle, `server.hpp` yorumunu ve `SDKs/native` protokol dokümanını güncelle.
3. **Sınır değiştirme**: `sessions.cpp` ya da `server.cpp` başındaki sabitleri düzenle. Pencere 64'ü geçemez (`uint64_t` bit haritası).
4. **Yeni anahtar değişimi algoritması**: `encapsulate` adı çağırandan alır; `algorithm_of`'u ve `src/players/routes.cpp` içindeki doğrulamayı, ayrıca SDK'ları değiştir.
5. **Handler yönlendirmesini değiştirme**: `src/main.cpp` içindeki lambda'yı düzenle.
6. **Sunucudan yeni bir şey gönderme**: `send_message` ve `send_bytes`'ı sadece loop thread'inde kullan; böylece büyütme sınırı ve sayaç doğru kalır.
