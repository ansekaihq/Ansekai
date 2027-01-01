# backend-migrations: modül indeksi

## Bu modül nedir

Ansekai bu projenin oyun backend'i (hesaplar, oyunlar, modüller, room'lar, faturalama, bir docs sitesi). Verisini iki veritabanında tutar:

- **PostgreSQL** neredeyse her şeyi tutar.
- **ScyllaDB** (Cassandra uyumlu bir veritabanı) birçok sunucunun yazdığı kullanım sayılarını ve logları tutar.

Bu modül C++ mantığı değil. Bu veritabanlarının şeklini kuran ve değiştiren numaralı SQL ve CQL dosyalarının listesi, bir de bunları sunucu açılırken uygulayan iki küçük çalıştırıcı:

- `ansekai::db::run_migrations`, `backend/src/db/migrations.cpp` içinde (PostgreSQL, klasör `backend/migrations`).
- `apply_schema`, `backend/src/scylla/scylla.cpp` içinde (ScyllaDB, klasör `backend/cql`).

**Migration**, numaralı tek bir `.sql` dosyasıdır, örneğin `128_content.sql`. Her veritabanında bir kez, dosya adı sırasıyla çalışır. Bunların yaklaşık üçte biri şemayı hiç değiştirmez. Docs sitesinin sayfalarını düzenler, çünkü docs `docs` tablosunda yaşar.

Bu modülde geçen kelimeler: **main** sunucu ağının sahibi olan tek sunucu; **node** bir main'e katılmış sunucu; **home** bir oyunu ömrü boyunca tutan sunucu; oyunun **module**'ü Player Data ya da Files gibi bir özellik; **room** kısa ömürlü sunucu tarafı maç; **plugin** ve **loop** sunucunun çalıştırdığı Luau kodu; **Kumi** Luau üreten görsel editör; **Kura** nesne deposu; **Tsunagi** io_uring ağ motoru.

## Sistemin neresinde durur

```
main.cpp (açılış)
   |-- ansekai::db::run_migrations(thread_connection(), ".../migrations")   -> PostgreSQL
   |-- ansekai::scylla::start(config, ".../cql")  -> arka plan thread'i -> apply_schema -> ScyllaDB
   v
diğer tüm modüller (auth, billing, rooms, storage, content, worlds, network ...)
   bu dosyaların yaptığı tabloları okur ve yazar
```

- Kim çağırır: yalnızca `backend/src/main.cpp`, açılışta bir kez. `deploy/release.sh` `migrations`, `cql` ve `mail` klasörlerini release paketine kopyalar.
- Neyi çağırır: `Database::query` ve `Database::execute` (PostgreSQL) ile Cassandra sürücüsü (Scylla).
- Kim buna bağlı: bütün modüller. Kodun kullandığı bir sütun mutlaka bir migration'da olmalı.

## Dosya ve bölüm tablosu

Yollar bu klasöre göredir. Her migration'ın "Dosyalar" başlığı altında bölüm dosyasında kısa bir girişi vardır.

| Dosya ya da grup | Ne tutar | Nerede |
| --- | --- | --- |
| `backend/cql/001_usage.cql` ile `004_signed.cql` | Scylla tabloları: node başına kullanım, oyun logları, compute kullanımı, imzalı kullanım | [bölüm 1, Dosyalar](part-1.md#dosyalar) |
| `001` ile `014` | Hesaplar, oyunlar, oyun modülleri, taşıma ayarları, token'lar, Player Data, Realtime Database, depolama sayaçları | [bölüm 1, Dosyalar](part-1.md#dosyalar) |
| `015` ile `022` | Plugin'ler, loop'lar, özel bağlantı, Files (Storage), plugin ayarları | [bölüm 1, Dosyalar](part-1.md#dosyalar) |
| `023` ile `036` | Site ayarları, main/node ağı, gossip, bölgeler, ticket'lar, sertifikalar, silinen oyunlar, misafirler | [bölüm 1, Dosyalar](part-1.md#dosyalar) |
| `037` ile `041` | Room'lar, room logları, room bağlantıları, room ağı, davetler | [bölüm 1, Dosyalar](part-1.md#dosyalar) |
| `042` ile `077` (çoğu `*_docs.sql`) | Docs tablosu, ön kayıt, posta kutusu, WebTransport, durum sayfası, Ansekai'ye yeniden adlandırma, Kumi, e-posta kodları, deploy anahtarları | [bölüm 1, Dosyalar](part-1.md#dosyalar) |
| `078` ile `101`, `116` ile `127` | Faturalama (Paddle), aşım, bakiye, bildirimler, gelir, OAuth, ikinci faktör, metrikler, operasyonlar, plan istekleri | [bölüm 1, Dosyalar](part-1.md#dosyalar) |
| `102` ile `115` | SDK varsayılanları, misafir temizliği, rollout'lar, Google oyuncuları, docs | [bölüm 1, Dosyalar](part-1.md#dosyalar) |
| `128` ile `134` | Content modülü (metinler, config, sürümler, bundle'lar) ve docs'u | [bölüm 2, Dosyalar](part-2.md#dosyalar) |
| `135` ile `138` | Üye başına anahtarlar, üyeyi unutma, room home | [bölüm 2, Dosyalar](part-2.md#dosyalar) |
| `139` ile `144` | Plan geçmişi, deneme süreleri, fiyatlar, Content depolama sayımı, giriş cihazları | [bölüm 2, Dosyalar](part-2.md#dosyalar) |
| `145` ile `149`, `154`, `162` ile `164` | Docs ve SDK etiketi güncellemeleri | [bölüm 2, Dosyalar](part-2.md#dosyalar) |
| `165`, `166` | OAuth programlarının yönlendirme adresleri, e-postanın kodu, mail sırası, kullanılmış Google token'ları | [bölüm 2, Dosyalar](part-2.md#dosyalar) |
| `167` ile `170` | Temizlenmiş oyunlardan kalanlar, docs'taki limitler, bağlantıların ömrü ve bir oyunun sunucudaki zamanı | [bölüm 2, Dosyalar](part-2.md#dosyalar) |
| `171` | Bir oda şablonunda senkronlanan prefab'ların şekli ve hızı | [bölüm 2, Dosyalar](part-2.md#dosyalar) |
| `172` | Bir ayın, sonradan düşürülen bir limit altında planın üstünde kullandığı | [bölüm 2, Dosyalar](part-2.md#dosyalar) |
| `173`, `174` | Katılım kodları, unutulan anahtarlar, ScyllaDB girişi, ağın docs sayfaları | [bölüm 2, Dosyalar](part-2.md#dosyalar) |
| `175` | Bir sunucunun ayakta olduğunu söylediği sayı | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `176` | Silinen dosyalar, büyük toplamlar, home'u uzakta olan odalar ve sunucular arası çağrılar hakkındaki sayfalar | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `177` | İfade başına sayaçlar, çöpte boyutlar | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `178` | Bir hesabı açan her şeyi bitiren tek numara | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `179` | Ödemeler kapalıyken kullanım ücretsizdir | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `180`, `181`, `182` | Kodun açtığı ya da başka yerde çalışan odalar, sınırlar ve cache'in payları hakkındaki sayfalar | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `183` | Saklanan kullanımın bir sunucunun hangi üyeliğine ait olduğu | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `184` | Başka yerdeki odaların hangi yazmalarının ve kullanımının yapılmış olduğu | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `185` | Bir oyunun sayılan dosyaları | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `186` | Dinlenen kod ve bir hesabın dosyaları hakkındaki sayfalar | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `187` | Belgelerin hangi Unity paketini kurduğu | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `188` ile `194` | Oyunların mail hesapları, mailleri, kodları, şablonları, tercihleri ve linkleri | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `195` | Landing başlığının arkasındaki sahneler | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `196` | Belgelerde Mail, kodlar ve yeni çağrılar hakkındaki sayfalar | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `197` | Bir oyunun kodlu maillerinin nasıl göründüğü | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `198` | Mail hakkındaki sayfa: diller, editör, kodların görünümü ve ayarlardaki adresler | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `199` | Mail hakkındaki sayfa: QR kodlar, yazı tipleri ve bir URL'den gelen ya da yüksekliği olan resimler | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `200` | Gün gün kullanım, odalar loop'lardan ayrı | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `201` | Planlar sayfası: Costs sayfası | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `202` | Game jam'ler, üyeleri ve itch.io hesapları | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `203` | Planlar ve admin tarafı sayfaları: game jam'ler | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `204` | Admin tarafı: itch.io okunamadığında elle yazılan jam | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `205` | Plan ve admin sayfaları: bir jam'e tek giriş yolu kod | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `206` | Oyun mailleri için bizim adreslerimiz: adlar, gidenler, test kişileri, sınırlar, bir oyunun kullanımındaki mailler ve bir oyuncunun e-postasını kimin kanıtladığı | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `207` | Bir game jam'in katılımcılarına hediyeler, bir hediyenin kaynağı, kimsenin ödemediği bakiye | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `208` | Yapay zekâ asistanları sayfası: hesapsız, MCP üzerinden dokümanlar | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `209` | Plan ve admin sayfaları: hediyeler, linkle kaydolan hemen içeride | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `210` | Mail, plan, admin ve ayar sayfaları: Ansekai adresleri | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `211` | Planların tablosu, içinde Solo, Studio ve Live ile | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `212` | Bir oturumun açık admin tarafı, kritik işlerin biletleri, bir adminin yanlış denemeleri | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `213` | Her aboneliğin ne ödediği | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `214` | Admin tarafı, planlar ve ayarlar sayfaları: Planlar sayfası, kodlar, Paddle fiyatları | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `215` | Planının denemesi kapalıyken başlayan ücretsiz denemeler | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `216` | ScyllaDB'si olmayan bir ağda hesapların her sunucuda ne kullandığı, admini bekleyenler, bir sunucunun ne zamandan beri sayıldığı | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `217` | Birçok sunucu, ayarlar, planlar ve admin tarafı sayfaları: bütün sunuculardaki kullanım | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `218` | Hangi sunucuların yeni oyun kabul ettiği ve bir üyenin nereden cevap verdiği | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `219` | Birçok sunucu, ayarlar, kurulum ve admin tarafı sayfaları: yeni oyunlar, ödeme bağlantıları, kilitli kopyalar | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `220` | `office` şeması: kağıtlar, bir main'in geri yüklemeden sonra kapattığı ara | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `221` | Bir ücretin görev numarası | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `222` | Değişiklik kaydının tabloları, `office` şeması | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `223` | Bir hesabın geldiği bağlantının etiketi | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `224` | Başka bir makineye geldikten sonra bunun bir sunucunun hangi ömrü olduğu | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `225` | Birçok sunucu, kurulum ve ayarlar sayfaları: kilitli kopyalardaki dosyalar, geri gelmek, taşınmak | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `226` | Birçok sunucu ve admin tarafı sayfaları: main hangi makine, geri yüklemeden sonra | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `227` | Admin tarafı ve ayarlar sayfaları: bir hatayı geri almak, hesapların nereden geldiği | [Bölüm-2, Dosyalar](part-2.md#dosyalar) |
| `146`, `150` ile `152`, `156`, `157` | Room bitiş bayrağı, world'ler, room world'leri, kick şüphesi, hile logları, ilgi yarıçapı | [bölüm 2, Dosyalar](part-2.md#dosyalar) |
| Sabitler ve sınırlar | İzin verilen değerler (tick hızları, token günleri, kick şüphesi...) | [bölüm 1](part-1.md#ayarlar-sabitler-ve-limitler), [bölüm 2](part-2.md#ayarlar-sabitler-ve-sınırlar) |
| Tuzaklar | Yazılmış bir migration'ı düzenleyince ne bozulur | [bölüm 1](part-1.md#dikkat-edilecekler), [bölüm 2](part-2.md#isıran-şeyler) |
| Tarifler | Yeni tablo, docs değişikliği, Scylla tablosu, CHECK genişletme | [bölüm 1](part-1.md#nasıl-değiştirilir), [bölüm 2](part-2.md#nasıl-değiştirilir) |
| Bütün modülün tasarımı | Akışlar, kilitler, hata, testler | [ARCHITECTURE.tr.md](../../../backend/migrations/ARCHITECTURE.tr.md) |

Not: bölüm 1 başlığı "001 ile 127", bölüm 2 "128 ile 227". `backend/migrations` klasöründe 001 ile 227 arası dosyalar var. Bölüm 1 bazı yerlerde migration'ları grup halinde yazar (örneğin `096`/`098`, `104` ile `107`); numarayı grup başlığında arayın.

## Temel kavramlar

- **Bir dosya, bir transaction.** Bir dosya ya tamamen çalışır ya hiç çalışmaz.
- **Uygulananlar listesi.** `schema_migrations` tablosu (name, applied_at) hangi dosyaların çalıştığını söyler. Onu çalıştırıcı yapar, hiçbir dosya yapmaz.
- **Sadece ekleme.** Yazılmış bir migration'ı asla düzenleme. Dev sunucu onu çalıştırmış olabilir. Sıradaki numarayı kullan.
- **Docs veridir.** `*_docs.sql` dosyaları `docs` satırlarını `replace` ile değiştirir; admin metni elle değiştirdiyse replace sessizce hiçbir şey yapmaz.
- **Trigger'lar sayaçları doğru tutar.** Bir oyunun ve sahibinin depolama baytlarını C++ kodu değil trigger'lar tutar (014, 020, 143, 177).
- **Scylla farklı.** Uygulananlar listesi yok. Her ifade `IF NOT EXISTS` der ve her açılışta çalışır.

## Yeni gelen için okuma sırası

1. Bu dosya.
2. [ARCHITECTURE.tr.md](../../../backend/migrations/ARCHITECTURE.tr.md): çalıştırıcı, kilit, hata ve tarifler.
3. [Bölüm 1 "Baştan sona nasıl çalışır"](part-1.md#baştan-sona-nasıl-çalışır) ve ["Dikkat edilecekler"](part-1.md#dikkat-edilecekler).
4. Bölüm 1 "Dosyalar" içinde `001` ile `041` (çekirdek tablolar: hesaplar, oyunlar, modüller, plugin'ler, room'lar).
5. Bölüm 2 "Dosyalar", en yeni özellikler için (Content, world'ler, faturalama düzeltmeleri).
6. Gerçek `backend/src/db/migrations.cpp` dosyasını oku; kısadır.

İngilizce sürüm: [../../en/backend-migrations/README.md](../../en/backend-migrations/README.md)
