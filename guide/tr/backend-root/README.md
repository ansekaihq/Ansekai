# backend-root: derleme dosyaları ve sunucunun giriş noktası

## Bu modül nedir

Ansekai bir oyun backend'idir. Oyunlara hesap, veri, oda, plugin, dosya ve daha fazlasını veren tek bir C++ sunucu programıdır. Bu modül programın "ön kapısıdır". Üç şey içerir:

- `backend/CMakeLists.txt`: her şeyi derleyip bağlayan tarif.
- `backend/cmake/luau-saturate.cmake` ve `backend/cmake/luau-time.cmake`: Luau kütüphanesi için iki küçük yama betiği.
- `backend/cmake/box2d-pairs.cmake`, `backend/cmake/box2d-hits.cmake`: Box2D için iki tane, Jolt için de `backend/cmake/jolt-trees.cmake`.
- `backend/src/main.cpp`: `main()` fonksiyonu. Oyun mantığı yoktur. Ayarları okur, veritabanını açar, tüm HTTP route'larını kaydeder, tüm arka plan thread'lerini başlatır, sonra bekler. Sunucunun nasıl duracağını da o belirler.

Not: plan `include/ansekai/version.hpp` dosyasını sayıyor ama bu dosya yok. Sürüm CMake'ten `ANSEKAI_VERSION` makrosu olarak gelir.

## Bilmen gereken kelimeler

- **Tsunagi**: Ansekai'nin üstünde durduğu io_uring ağ motoru (kardeş klasör `Tsunagi`).
- **Kura**: nesne deposu (kardeş klasör `Kura`). Storage modülünün dosyalarını tutar.
- **main** (sunucu rolü): bir ağın patron sunucusu. Sürümleri imzalar, ana veritabanına sahiptir. **node** ağdaki diğer her sunucudur.
- **home**: bir oyunun yaşadığı sunucu. Diğer sunucular o oyuna home üzerinden ulaşır.
- **room**: oyuncuların canlı bir maçı. **plugin**: geliştiricinin yüklediği Luau betiği (küçük, güvenli bir betik dili). **loop**: sunucuda tekrar tekrar çalışan kod.
- **module**: `src/` altındaki bir özellik klasörü (auth, rooms, storage...).
- **link**: oyun istemcilerinin bağlandığı TCP/UDP sunucusu. **Self packet** bu taşımanın paketidir (burada ayrıntılı değil).
- **Kumi**, **world**, **sync**: başka modüllerin özellikleri; `main.cpp` sadece onları çağırır.

## Nerede durur

```
 systemd (ansekai-backend.service, WatchdogSec=60)
        |  build/ansekai'yi çalıştırır, durdurmak için SIGTERM yollar
        v
   main()  --- çağırır --->  src/ altındaki her modül (auth, db, http, rooms, network, ...)
        ^
        |  şununla derlenir
   CMakeLists.txt --- üretir ---> ansekai_core (main.cpp hariç tüm src/*.cpp)
                                  + tsunagi + kura + Luau + Jolt + Box2D + sistem kütüphaneleri
   tests/  ansekai_core'a bağlanır (kendi main'leri vardır)
```

Projede hiçbir şey `main.cpp`'yi çağırmaz. Onu sadece systemd (veya elle, veya `e2e` testi) başlatır.

## Dosya, içerik, bağlantı

| Dosya | Ne tutar | Nerede okunur |
|---|---|---|
| `backend/CMakeLists.txt` | proje, sürüm, seçenekler, bağımlılıklar, `ansekai_core` ve `ansekai` hedefleri | [part-1](part-1.md#backendcmakeliststxt--derleme-tarifi) |
| `backend/cmake/luau-saturate.cmake` | Luau'daki double'dan int'e çevirmeyi güvenli yapan yama | [part-1](part-1.md#backendcmakeluau-saturatecmake--luau-için-bir-yama) |
| `backend/cmake/luau-time.cmake` | Luau kütüphanesinin uzun döngülerine süreyi sorduran yama | [part-1](part-1.md#backendcmakeluau-timecmake--kütüphane-de-süreye-uyar) |
| `backend/cmake/box2d-pairs.cmake` | çiftlerini alan bir 2B dünyanın aramasını bitiren yama | [part-1](part-1.md#backendcmakebox2d-pairscmake--çiftlerini-almış-bir-dünya) |
| `backend/cmake/box2d-hits.cmake` | hızlı bir 2B cismin bakışını adımın süresiyle bitiren yama | [part-1](part-1.md#backendcmakebox2d-hitscmake--hızlı-bir-cismin-araması-biter) |
| `backend/cmake/jolt-trees.cmake` | Jolt'un ağaçlarını dizilerinin içinde tutan yama | [part-1](part-1.md#backendcmakejolt-treescmake--sığ-kalan-ağaçlar) |
| `backend/src/main.cpp` | başlangıç sırası, route'lar, thread'ler, ticker, durma sırası | [part-1](part-1.md#backendsrcmaincpp--programın-başlangıcı-ve-durması) |
| `main()` | sürecin tüm hayatı | [part-1](part-1.md#int-mainint-argc-char-argv) |
| sabitler ve sınırlar | `kTickPeriod`, `kLastWriteTries`, `kRoomsStopFor`, sürümler | [part-1](part-1.md#ayarlar-sabitler-ve-sınırlar) |
| tuzaklar | değiştirirken neler ısırır | [part-1](part-1.md#isıran-şeyler) |
| tarifler | sürüm artırma, modül ekleme, iş ekleme | [part-1](part-1.md#nasıl-değiştirilir) |

Modülün mimarisi: [../../../backend/ARCHITECTURE.tr.md](../../../backend/ARCHITECTURE.tr.md).

## Ana kavramlar

- `ansekai_core`, `main.cpp` hariç tüm kaynakların statik kütüphanesidir. Testler ona bağlanır.
- Sinyaller `main()` içinde en başta bloklanır. Tek bir özel signal thread'i SIGTERM/SIGINT'i bekler.
- Watchdog thread'i veritabanı işinden önce başlar, böylece yavaş migration "takıldı" sayılmaz.
- Son çalışmanın bıraktıkları (lease'ler, onunla biten odalar) ilk port açılmadan önce okunur.
- İlk port açıldıktan sonra bir hata süreci hemen bitirir, arka plan thread'leri asla join edilmez.
- 5 saniyelik bir ticker sayıları ve logları veritabanına yazar, eski verileri temizler. Dosyaların ve önbelleğin kendi thread'leri vardır.
- Durma = oyunların yeni maili alınmaz, room'lar durur, ticker join edilir, son yazma (tekrar denemeli), uzak veri boşaltılır, yoldaki mailler yazılır, sonra `std::_Exit` (destructor çalışmaz).
- Bağımlılıklar sabitlenmiş SHA256 ile indirilir. Jolt deterministik ve yalnız SSE4.2 ile derlenir.

## Yeni gelen için okuma sırası

1. Bu README.
2. [part-1](part-1.md#baştan-sona-nasıl-çalışır) içinde "Baştan sona nasıl çalışır".
3. part-1'in `CMakeLists.txt` bölümü, yanında dosyayı aç.
4. part-1'in `main()` bölümü, yanında `src/main.cpp` açık.
5. "Isıran şeyler" ve "Nasıl değiştirilir".
6. Thread'ler, durma ve hata davranışı için [ARCHITECTURE.tr.md](../../../backend/ARCHITECTURE.tr.md).
