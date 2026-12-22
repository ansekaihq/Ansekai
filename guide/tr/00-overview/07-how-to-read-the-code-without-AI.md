# 7. Kodu yapay zeka olmadan nasıl okursun

Bu, bir metin editörü ve sabrı olan biri için bir okuma yoludur. Aşağıdaki satır sayıları gerçek dosyalarda `wc -l` ile ölçüldü, böylece her adımın ne kadar büyük olduğunu bilirsin. Proje her modül için bir **rehber** ve bir **`ARCHITECTURE.md`** tutar, tam da bunun için.

## Yoldan önce yöntem

1. **Önce kelimeleri, sonra resmi, sonra kodu oku.** Her `ARCHITECTURE.md` bir "Words first" paragrafıyla ve parçaların bir ASCII resmiyle başlar. Herhangi bir `.cpp` açmadan önce o ikisini oku.
2. **Kaynaktan önce başlıkları oku.** C++'ta bir başlık dosyası (`.hpp`) bir parçanın neler sunduğunu listeler: adlar, tipler, fonksiyon imzaları. İş `.cpp` içindedir. Sunucunun başlıkları `backend/include/ansekai/<modül>/` içinde, kaynakları `backend/src/<modül>/` içinde. Başlık içindekiler tablosudur.
3. **Bir dosyayı değil bir akışı izle.** Bir istek seç (bu rehberin 3. dosyası) ve her `ARCHITECTURE.md`'nin `Main data flows` bölümünün yaptığı gibi fonksiyonlar boyunca izle.
4. **Testleri örnek olarak kullan.** Bir test bir fonksiyonun nasıl çağrılması gerektiğini ve ne döndürmesi gerektiğini gösterir. `backend/tests/tokens_test.cpp` (115 satır) ve `thread_pool_test.cpp` (91 satır) küçük ve net.
5. **`grep` ile ara.** Bir fonksiyonun nerede kullanıldığını bulmak için: `grep -rn "fonksiyon_adı" backend/src backend/include`. `ARCHITECTURE.md` dosyaları da çağıranları adıyla sayar (plugins olanda "Callers (checked by grep)").
6. **Her modülün neyi BİLMEDİĞİNİ sor.** Mimari dosyalar kimin kimi bildiğini söyler. Örneğin `sync.cpp` rooms'un geri kalanını bilmez; Tsunagi oda nedir bilmez. Kod böyle okunur kalır.
7. **Kodu okurken `part-N.md` rehberini oku.** Her `guide/tr/<modül>/part-N.md` dosyasında her dosya ve fonksiyon için bir madde var. Kaynağın yanında açık tut.
8. **Baştan sona okuma.** `rooms.cpp` 3081 satır, `vm.cpp` 2084. Mimari dosyayı oku, sonra sadece izlediğin fonksiyonu.

## Bu dosyalar için gereken C++, beş satırda

- `namespace ansekai::rooms { ... }` adları gruplar. `ansekai::rooms::open`, rooms grubunun `open` fonksiyonudur.
- `std::unique_ptr` ve `std::shared_ptr` bir nesnenin "akıllı" sahipleridir: son sahip gidince nesne serbest bırakılır. `std::weak_ptr` sahip olmadan bakar.
- `std::jthread` yok edilince kendi kendine katılan ve bir `std::stop_token` (bir "lütfen dur" bayrağı) anlayan bir thread'dir.
- `std::expected<T, E>` ya bir değer ya da bir hata tutan sonuçtur (Kura onu döndürür: "A result is a `std::expected` whose error is a `kura::Error`").
- `std::string_view` başkasının sahip olduğu metne, kopyasız, salt okunur bir penceredir.

Projenin kendi yazım kuralları `Tsunagi/me/STYLE.MD` ve `Kura/me/STYLE.MD` içinde. Kodun görünümünü (adlar, süslü parantezler, yorumlar) onlar açıklar.

## Yol

Her aşama neyi okuyacağını, neden ve ne kadar uzun olduğunu listeler. Sırayla yap. Herhangi bir aşamadan sonra durabilirsin ve elinde yine de bütün bir şey olur.

### Aşama 0: ön kapı (yaklaşık 1 saat)

1. Bu rehberin [01](01-what-is-ansekai.md), [02](02-big-picture.md), [03](03-a-request-from-start-to-finish.md) dosyaları.
2. `Ansekai/README.md` (dosyanın tamamı, kısa).
3. `Ansekai/backend/ARCHITECTURE.md`: başlatma sırası, durdurma sırası, thread listesi.
4. `Ansekai/backend/src/main.cpp` (478 satır). "Sadece bağlar", yani onu okumak sana her modülün giriş noktasını sırayla gösterir. Her çağrıyı anlaman gerekmez, sadece sırayı ve adları fark et.

### Aşama 1: en küçük dosyalar (yaklaşık 2 saat)

Küçük, net, az bağımlılık. Bu sırayla oku.

| Dosya | Satır | Ne öğrenirsin |
| --- | --- | --- |
| `backend/src/kumi/graph.cpp` | 42 | Bir ekranda bütün bir modül: bir JSON grafiği doğrula ve geri oku |
| `backend/src/core/disk.cpp` | 11 | Olabilecek en küçük dosya |
| `backend/src/http/response.cpp` | 91 | Bir HTTP cevabı baytlar olarak nasıl yazılır |
| `backend/src/core/thread_pool.cpp` | 113 | Her "lane" için bir kuyruklu işçi thread'leri havuzu. `tests/thread_pool_test.cpp` (91 satır) ile birlikte oku |
| `backend/src/core/watchdog.cpp` | 119 | Sunucu systemd'ye "yaşıyorum" nasıl der |
| `backend/src/http/router.cpp` | 130 | Route'lar, kapı, iletme fonksiyonu |
| `backend/src/core/config.cpp` | 177 | Ortam değişkenleri ayara nasıl dönüşür |
| `backend/src/http/request.cpp` | 316 | Ham baytlar isteğe nasıl dönüşür: "pure: bytes in, values out" |

Sonra yanında [backend-core](../backend-core/README.md), [backend-http](../backend-http/README.md) ve [backend-kumi](../backend-kumi/README.md) rehberlerini oku.

### Aşama 2: alttaki motor (yaklaşık 3 saat)

Tsunagi'yi aç. Küçük ve her şey `ARCHITECTURE.md`'sinde açıklanmış.

1. `Tsunagi/README.md`: en üstteki yankı sunucusu örneği.
2. `Tsunagi/examples/hello_http/main.cpp` (83 satır): bütün bir HTTP sunucusu.
3. `Tsunagi/src/ARCHITECTURE.md`: **SQE**, **CQE**, **Loop**, **Operation** kelimeleri, üç akış (başlatma, kabul ve alma, durdurma).
4. `Tsunagi/include/tsunagi/core/loop.hpp` (139 satır), sonra `Tsunagi/src/core/loop.cpp` (443 satır).
5. `Tsunagi/src/core/buffer.cpp` (84) ve `timer.cpp` (153).
6. Sonra rehber: [tsunagi-core](../../../../Tsunagi/guide/tr/tsunagi-core/README.md).

Sonra Kura: `Kura/README.md`, `Kura/include/kura/store.hpp` (254 satır, bütün herkese açık API) ve `Kura/src/ARCHITECTURE.md`. `Kura/src/engine.cpp` 2333 satır. Hepsini okuma: mimari dosyayı oku, sonra sadece istediğin kısmı. Rehber: [kura-core](../../../../Kura/guide/tr/kura-core/README.md).

### Aşama 3: bir tam özellik, küçük (yaklaşık 3 saat)

**Oyuncu token'ları ve girişi** seç, çünkü 3. dosya onu izliyor.

1. [backend-players README](../backend-players/README.md) ve `backend/src/players/ARCHITECTURE.md` (1, 2.1, 2.2 bölümleri).
2. `backend/src/players/tokens.cpp` (347 satır) ve testi `backend/tests/tokens_test.cpp` (115 satır).
3. `backend/src/players/routes.cpp` (1008 satır). Sadece `login` ve `refused` kapısını oku. `grep -n "refused\|login" backend/src/players/routes.cpp` ile ara.
4. `backend/src/limits/limits.cpp` (412 satır), kapının kuralları. Rehber: [backend-limits](../backend-limits/README.md).

### Aşama 4: veri ve canlı değerler (yaklaşık 3 saat)

| Oku | Satır |
| --- | --- |
| `backend/src/data/data.cpp` | 372 |
| `backend/src/data/routes.cpp` | 459 |
| `backend/src/realtime/` (`hub.cpp`, `realtime.cpp`, `routes.cpp`) | dosyalara bak |
| Rehberler | [backend-data](../backend-data/README.md), [backend-realtime](../backend-realtime/README.md) |

Uzak odalar hakkında okuyana kadar `data/leases.cpp` (529) dosyasını atla.

### Aşama 5: wire ve link (yaklaşık 4 saat)

| Oku | Satır |
| --- | --- |
| `backend/src/link/ARCHITECTURE.md` | resim, 2.1 - 2.4 akışları |
| `backend/src/link/cipher.cpp` | 158 |
| `backend/src/link/kem.cpp` | 94 |
| `backend/src/link/sessions.cpp` | 154 |
| `backend/src/link/server.cpp` | 559 |
| `backend/src/wire/wire.cpp` | 508 |
| `SDKs/native/PROTOCOL.md` | "TCP and UDP Self" bölümünü `cipher.cpp`'nin yanında oku |

### Aşama 6: geliştirici kodunu çalıştırmak (yaklaşık 5 saat)

1. Önce `Inkpop/server/sketch.luau` (761 satır) ve `lobby.luau` (252 satır) dosyalarını oku: yorumlarıyla Luau'da yazılmış gerçek bir oyun. `ansekai.on("join", ...)`, `message` ve `ansekai.room.broadcast`'in geliştiricinin tarafından nasıl göründüğüne bak.
2. Sonra `backend/src/plugins/ARCHITECTURE.md` (resim ve 2.1 - 2.3 akışları). Luau kodunun neleri çağırabileceğinin başvurusu modül rehberinde: [backend-plugins](../backend-plugins/README.md).
3. `backend/src/plugins/vm.cpp` (2084 satır): önce mimari dosyayı oku, sonra `ansekai.data` ve diğerlerinin nerede açıldığına bak.
4. `backend/src/rooms/matching.cpp` (249 satır): küçük, kendi içinde bütün bir parça (bekleyen oyuncuların sırası).
5. `backend/src/rooms/ARCHITECTURE.md`, sonra `rooms.cpp` (3081 satır) içindeki host'u sadece "Open a room and play" boyunca.
6. `docs/rooms.md`, `docs/physics.md`, `docs/worlds.md`.

### Aşama 7: çok sunucu (yaklaşık 4 saat)

1. `docs/cluster.md` (planın tamamı, main gidince ne olduğu da).
2. `backend/src/network/ARCHITECTURE.md`, sonra `gossip.cpp`, `homes.cpp`, `peers.cpp`, `protocol.cpp`.
3. rooms tarafı: `rooms/network.cpp`, `remote_data.cpp`, `watch.cpp`.

### Aşama 8: SDK'lar (yaklaşık 3 saat)

En küçük tam SDK web olanı.

1. `SDKs/native/PROTOCOL.md`: sözleşme.
2. `SDKs/web/src/index.ts` (30), `errors.ts` (77), `data.ts` (65), `http.ts` (168), `client.ts` (129). Sonra `auth.ts` (209), `realtime.ts` (288), `rooms.ts` (963).
3. `SDKs/native/src/ARCHITECTURE.md`, sonra `include/ansekai/ansekai.h` (C API), sonra `src/client.cpp`.
4. Godot: `SDKs/godot/README.md`, sonra `SDKs/godot/demo/` (küçük çalışan bir oyun). Unity: `SDKs/unity/README.md`, sonra `Runtime/Core`.

### Aşama 9: panel (yaklaşık 3 saat)

1. `frontend/ARCHITECTURE.md`, `server.mjs`, `src/proxy.ts`.
2. Next.js'te `src/app` altındaki her klasör bir URL'dir. `src/app/dashboard/page.tsx` dosyasını aç, sonra bir özellik, örneğin data için `dashboard/games/[gameId]`.
3. `frontend/src/lib/kumi` içindeki Kumi motoru: `graph.ts` (61), `layout.ts` (183), `compile.ts` (454) ve testleri `compile.test.ts`. Testleri `npm test` ile çalıştır. Rehber: [frontend-kumi](../frontend-kumi/README.md).

### Aşama 10: nasıl yollanır ve nasıl test edilir (yaklaşık 2 saat)

1. `deploy/README.md`, `deploy/ARCHITECTURE.md`, `deploy/install.sh`.
2. `backend/tests/ARCHITECTURE.md` ve `backend/tests/e2e/harness.py` (her suite'in kullandığı alet çantası), sonra `rooms.py` gibi bir suite.
3. `.github/scripts/backend-ci.sh`.

## Kaybolunca

| Durum | Ne yapmalı |
| --- | --- |
| Bilmediğin bir kelime | [05-glossary.md](05-glossary.md) |
| Bilmediğin bir dosya | [04-repos-and-folders-map.md](04-repos-and-folders-map.md), "Şunu görmek istersem hangi klasörü açarım" |
| Bilmediğin bir fonksiyon | İlgili `guide/tr/<modül>/part-N.md`: her dosya ve fonksiyon için bir madde var |
| "Bu neden böyle yapılmış?" | Modülün `ARCHITECTURE.md` dosyasındaki `Failure`, `Security boundaries` ve `How to add or change` bölümleri. `docs/cluster.md` gibi planlar seçimlerin nedenlerini verir |
| Bir `ARCHITECTURE.md` içinde "unclear" yazan bir ifade | Yazarlar doğrulayamadıklarını işaretledi. Kodda kontrol et ve belgeyi düzelt |
| CHANGELOG | `Ansekai/CHANGELOG.md` sürüm başına değişiklikleri listeler |

## Bir şeyi değiştirirken kural

Proje kurallarını dosyalarda tutar: Ansekai reposunda `CONTRIBUTING.md` ve `CLA.md`, Tsunagi ve Kura'da `me/STYLE.MD` ve `me/COMMIT.MD`. Kodu değiştirmeden önce onları oku. Ve bir veritabanı kuralı: **zaten yazılmış bir migration'a asla ekleme yapma**, sonraki numarayı ekle (geliştirme sunucusu onu çalıştırmış olabilir).
