# 1. Ansekai nedir?

Bu sayfanın kaynakları: Ansekai reposunun [README.md](../../../README.md) dosyası, [docs/cluster.md](../../../docs/cluster.md), [docs/rooms.md](../../../docs/rooms.md) ve backend modüllerinin `ARCHITECTURE.md` dosyaları.

## Sorun, mutfak diliyle

Bir arkadaşınla küçük bir oyun yaptığını düşün. Oyun oyuncunun telefonunda çalışıyor. Şunlardan birini isteyene kadar sorun yok:

- Oyuncu **giriş yapsın**, telefon değiştirince ilerlemesi kaybolmasın
- İlerleme telefonun dışında **bir yerde saklansın**
- İki oyuncu aynı anda **birlikte oynasın**
- Oyun **hile yapanı durdursun**: kararı telefon verirse, hacklenmiş bir telefon "karşıdakine vurdum" diye yalan söyleyebilir
- **Skor tablosu**, mağaza, sohbet, oyuncunun yüklediği bir dosya olsun

Bunların hepsi, hep açık duran, senin kontrol ettiğin ve her oyuncunun internetten ulaşabildiği bir bilgisayara ihtiyaç duyar. O bilgisayar ve üstünde çalışan program **backend** (oyunun "arka" kısmı, oyuncuların hiç görmediği kısım) diye anılır. **Sunucu** (server) böyle bir bilgisayar ya da onun üstündeki programdır.

Backend yazmak çok iş: hesaplar, şifreler, veritabanları, güvenlik, odalar, ödemeler, çok oyuncuya ölçeklemek. Birçok oyun yapımcısı bunu yapmak istemez. Hazır birini kiralamak ya da kurmak ister.

**Ansekai o hazır backend'dir.** Restoran benzetmesi: kendi mutfağını kurmak, tencere almak, aşçı tutmak yerine var olan bir mutfağa girersin, tarifini (oyun kurallarını) getirirsin ve pişirmeye başlarsın.

## Ansekai tam olarak nedir?

README'den: "Bir oyun backend'i ve onu işletmek için bir web paneli."

İki büyük program ve yardımcılardan oluşur:

1. **Sunucu**, C++ ile yazılmış. Oyun istemcilerini (telefonlardaki ve bilgisayarlardaki oyunlar) dinler ve işi yapar. Klasör: `Ansekai/backend`.
2. **Panel ve site**, Next.js ile yazılmış (React ile web sitesi yapma aracı). Panel, oyun yapanın oyun oluşturup ayar değiştirdiği web sayfasıdır. Klasör: `Ansekai/frontend`.

Gerçekten ansekai.dev adresinde çalışır ve "herkes kendi sunucularında çalıştırabilir" (README). Yazıldığı sırada koddaki sürüm 1.25.0'dır (`backend/CMakeLists.txt` içinde `project(ansekai VERSION 1.25.0 ...)`).

## Çevresindeki insanlar kimler?

Üç tür insanı bilmek işe yarar, çünkü kod sürekli onlardan söz eder:

| Kişi | Kim | Örnek |
| --- | --- | --- |
| **Admin** | Bir Ansekai kurulumunu işleten kişi (sunucuyu kuran) | ansekai.dev'in sahibi |
| **Geliştirici** (oyun sahibi, "hesap" da denir) | Oyununu bir Ansekai kurulumunda çalıştıran oyun yapımcısı | Inkpop'u yapan kişi |
| **Oyuncu** | Bir geliştiricinin yaptığı oyunu oynayan kişi | Telefonunda Inkpop'ta çizim yapan biri |

Bunlar için üç ayrı giriş sistemi vardır. Adminler ve geliştiriciler panele girer (`auth` modülü, hesaplar, ana veritabanında). Oyuncular oyunun içinde girer (`players` modülü: e-posta ve şifre, Google ya da misafir). İkisini karıştırma. Kod bunları ayrı tutar: bir **geliştirici hesabı** ana veritabanındaki `users` tablosunda bir satırdır, bir **oyuncu** tek bir oyunun satırıdır.

## Bir oyun Ansekai ile neler yapabilir?

README bunu tek cümleyle sayar. Burada parçalara ayrılmış hali var (her parça bir oyunun "modülü"dür, bkz. sözlük). Yanında o işi yapan kodun klasörü yazılı.

| Özellik | Düz kelimelerle | Kod |
| --- | --- | --- |
| Giriş | E-posta ve şifre, Google ya da misafir. Kim olduğunu kanıtlayan token'lar | `backend/src/players` |
| Player Data (Oyuncu Verisi) | Her oyuncu için sunucuda saklanan bir kayıt dosyası | `backend/src/data` |
| Realtime Database (Gerçek Zamanlı Veritabanı) | İstemcilerin canlı izleyebildiği bir değer ağacı (`config/version` gibi): değişince izleyen herkese haber gider | `backend/src/realtime` |
| Plugins (Eklentiler) | Geliştiricinin yazdığı **Luau** dilinde küçük programlar. Bir istemci isteyince, bir olay olunca ya da zamanlayıcıyla sunucuda çalışır | `backend/src/plugins` |
| Loops (Döngüler) | Hayatta kalan ve saniyede sabit sayıda çalışan bir Luau programı (oyunun kalp atışı gibi), örneğin hiç uyumayan bir dünya | `backend/src/loops` |
| Rooms (Odalar) | Canlı bir maç. Oyuncular katılır, sunucu kuralları Luau ile saniyede birçok kez işletir | `backend/src/rooms` |
| Matching (Eşleştirme) | Bekleyen oyuncuları sıraya dizip yeni odalara gruplamak | `backend/src/rooms/matching.cpp` |
| Fizik | Sunucu döngülerde, eklentilerde ve odalarda gerçek fizik simüle edebilir (3B için Jolt, 2B için Box2D) | `backend/src/plugins/physics*.cpp`, [docs/physics.md](../../../docs/physics.md) |
| Worlds ve Sync | Sunucunun oyuncu hareketlerini kontrol etmek için kullandığı bir seviye dosyası, böylece hile yakalanır. Nesneler oyuncular arasında eşlenebilir (AnsekaiSync) | `backend/src/worlds`, [docs/worlds.md](../../../docs/worlds.md) |
| Dosyalar (Storage) | Oyuncular ve oyunlar dosya yükler ve indirir | `backend/src/storage` (Kura kullanır) |
| Cache (Önbellek) | Hızlı geçici depolama, bellekte ve diskte | `backend/src/cache` |
| Mail | Unutulan bir şifre ya da yeni bir e-posta için kodlar ve geliştiricinin tasarladığı mailler, oyunculara geliştiricinin kendi mail adresinden ya da Ansekai'nin oyuna verdiği bir adresten gider | `backend/src/game_mail` |
| Content (İçerik) | Birçok dilde metinler ve uzaktan ayar (oyunun yeni sürümü olmadan değiştirebildiğin ayarlar) | `backend/src/content` |
| Billing, planlar, kullanım | Ücretsiz Solo'nun yanında adminin yaptığı, Studio ve Live gibi planlar, bir oyunun ne kullandığını sayma, fiyatlar | `backend/src/billing`, `usage`, `limits` |
| Çok sunucu | Bir kurulum, birçok bölgede sunuculardan oluşan bir ağ olabilir | `backend/src/network`, [docs/cluster.md](../../../docs/cluster.md) |
| Yapay zeka asistanları | Asistanların paneli kullanabilmesi için `/mcp` adresinde uzak bir MCP ucu; arkasında OAuth 2.1. Yalnızca dokümanlar `/mcp/docs`'ta, herkes için | `backend/src/mcp`, `backend/src/oauth` |

Bir oyun bütün bunlarla "HTTP, WebSocket, WebTransport, TCP ya da UDP üzerinden tek bir SDK ile" konuşur (README). Bu beş kelime, internet üzerinden veri göndermenin beş yoludur. 2. dosya neden bu kadar çok olduğunu açıklar.

## Ansekai ne değildir?

- Oyun motoru değildir. Hiçbir şey çizmez. Onu Unity ve Godot yapar.
- Tsunagi değildir. Ansekai'nin README'si sunucunun "Tsunagi üstünde C++" olduğunu söyler. Tsunagi sadece baytları taşır (ağ ve dosyalar). Oda ya da eklenti nedir bilmez. Odalar, HTTP kuralları, eklentiler ve oyun mantığı Ansekai'dedir (`Tsunagi/src/ARCHITECTURE.md`: "HTTP, rooms, plugins and game logic live there, not here").
- Oyununun grafiğini ya da istemci kodunu çalıştırmaz. Sunucuda sadece Luau ile yazılmış sunucu kodu çalışır.

## Neden bu kadar çok dil?

Projede birkaç dil göreceksin. Bu normal. Her biri uygun olduğu yerde kullanılır:

| Dil | Ne için | Nerede |
| --- | --- | --- |
| C++ (sunucu ve motor için C++23, native SDK için C++20) | Sunucu, motor, nesne deposu, native SDK | `backend`, `Tsunagi`, `Kura`, `SDKs/native` |
| TypeScript / React / Next.js | Panel, site, docs sitesi, web SDK | `frontend`, `Docs`, `SDKs/web` |
| Luau | Sunucuda çalışan oyun kodu (eklenti, döngü, oda) | geliştiriciler yazar; örnek `Inkpop/server` |
| GDScript | Godot oyunları | `Inkpop`, `SDKs/godot/demo` |
| C# | Unity SDK'sı | `SDKs/unity` |
| Python | Uçtan uca testler ve Sasayaki'nin eğitim betikleri | `backend/tests/e2e`, `Sasayaki` |
| Bash | Kurulum ve sürüm betikleri | `deploy` |
| SQL ve CQL | Veritabanları: PostgreSQL (SQL) ve ScyllaDB (CQL) | `backend/migrations`, `backend/cql` |

## Lisanslar

README'den: sunucu, panel ve site AGPL-3.0. SDK'lar ve CLI MIT, yani onları içine koyan oyunlar kendi kodunu kapalı tutabilir. Dokümantasyon metni CC BY 4.0. Tsunagi ve Kura Apache-2.0.

## Sırada ne var?

Parçaların nasıl birleştiğini görmek için [02-big-picture.md](02-big-picture.md) dosyasını oku.
