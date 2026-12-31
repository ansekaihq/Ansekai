# usage: mimari

Sembol sembol ayrıntı: [guide/tr/backend-usage/part-1.md](../../../guide/tr/backend-usage/part-1.md). Dizin: [README](../../../guide/tr/backend-usage/README.md). İngilizcesi: [ARCHITECTURE.md](ARCHITECTURE.md).

## Nedir

Her oyunun ne kadar kullandığını sayan, dolarla fiyatlayan, harcama ve bulut kayıt limitlerini uygulayan modül. Kelimeler: "main" merkez sunucu (fatura, mail); "node" başka bir sunucu; "home" oyunun yaşadığı sunucu; "plugin" istek üzerine çalışan Luau betiği; "loop" zamanlayıcıyla tekrar eden Luau betiği; "room" canlı oyun oturumu.

## Parçalar

Kaynaklar: `backend/src/usage/{cpu,spend,accounts,shared,member_store,brake,costs,usage}.cpp`, başlıklar `backend/include/ansekai/usage/{cpu,spend,shared,member_store,brake,costs,usage}.hpp`.

- `cpu.cpp`: `cpu::Scope`, oyun başına bir saniyelik pencereler.
- `usage.cpp`: `Meter` (bellek sayaçları ve flush), fiyat hesabı (`costs_of`), `month_spend`, `fits_plan`, `GET /api/game/usage` route'u.
- `spend.cpp`: `parse_rules`, `check_limits`, blocked ve stopped kümeleri, `over_limit`, `standing_of`, `rules_of`, `region_multiplier`, aşım maili (`tell_once`).
- `accounts.cpp`: sunucuların birbirine söylediği (`tell`, `learn`, `tell_months`), `account_limit`, `saves_fit`, `account_totals`, `over_plan` ve `share` thread döngüsü.
- `shared.cpp`: sunucuların birbiri için yazdığı satırlar, her biri kendi sunucusunun üye anahtarıyla imzalı (`tell`, `heard`, `from_before`). Onları ScyllaDB'de okur ve yazar ya da ScyllaDB'si olmayan bir ağda `member_store.cpp`'ye verir (`over_main`).
- `member_store.cpp`: aynı satırların main üzerinden yolu. Bir node, main alana kadar kendi satırlarını, bir de main'in ötekilerden verdiklerini tutar; main hepsini PostgreSQL'de tutar, bir sunucunun söylediğine inanmadan önce bakar ve `POST /api/network/usage` route'u ondadır.
- `brake.cpp`: bir sunucunun bir hesap için ne kadar kullanım bildirebileceği; veritabanı ve saat olmadan.
- `costs.cpp`: Costs sayfası. Her oyunun her gün ne kullandığı (`add_day`, `use_of`), hizmet hizmet fiyatı (`services_json`), kimin çalıştırmaları o ayın planının üstünde (`paid_runs`), `GET /api/costs` route'u ve main'in diğer sunuculara sorduğu `GET /api/network/costs`. Fatura bunların hiçbirini okumaz.

Nasıl konuşurlar: diğer modüller `meter().add_*` çağırır -> `Meter`. `share` thread'i `check_limits` çağırır -> `month_spend` (PostgreSQL, `Meter::pending`, ScyllaDB'den `remote_month` okur). `fits_plan` -> `saves_fit` -> `account_limit` (`learn`'ün doldurduğu `elsewhere`'i kullanır).

## Veri akışları

```
çağıranlar (players, plugins, loops, rooms, storage, realtime, cache, content, game_mail)
   | meter().add_read/add_write/add_run/add_tick/add_ticks/add_files/add_mail/add_loop_memory
   v
Meter.games_ (bellek)  <--- hold_flush() okuyucuları: month_spend, game_usage
   | flush(db), main.cpp "usage" tick'i ve kapanışta
   v
PostgreSQL realtime_usage / plugin_usage / loop_usage / storage_usage / mail_usage  (oyun, ay)
           usage_days  (oyun, gün; aynı transaction içinde, odalar loop'lardan ayrı)
```

```
GET /api/costs?month=2026-12  (main, oyunların sahibi)
   use_of(): buradaki oyunların ayları + günleri + pending, hold_flush() altında
   ask_homes(): hesabın oyunu olan her node'a bir çağrı, hepsi aynı anda, t3 "costs" bileti
        -> node'da GET /api/network/costs -> orada use_of() -> sayılar, fiyat yok
   paid_runs(): planın üstündeki çalıştırmalar, bütün oyunlar üzerinden, gün gün
   services_json(): dolar -> oyunlar, günler, hizmetler, cevap vermeyen bölgeler
```

```
share() thread'i, her 2 sn (kSharePeriod); ScyllaDB yoksa her 5 sn'de söyler ve öğrenir (kMainPeriod)
  ScyllaDB bağlı ve node'un adı var mı?
    tell()        -> signed_usage "saves"   (bayt toplamı, her 60 sn hepsini yeniden yaz)
    learn()       -> elsewhere{others, here, servers, fetched}
    tell_months() -> ayın signed_usage satırı (her 30 sn), sonra her şeyin ne zamana kadar söylendiğini yazan bir "told" satırı
    biçim 3'ten önceki üyeler için account_usage, monthly_usage, monthly_compute içinde imzasız kopyalar
  ScyllaDB yok ama ağ var mı?
    tell(), tell_months()  -> member_store: yalnız değişen, bir kez imzalanır
    member_store::round()  -> node'da POST /api/network/usage: satırlar gider, ötekilerinkiler gelir; main'de kendi satırları usage_told'a
    learn()                -> yukarıdaki gibi, yalnız başarılı bir turdan sonra
  her spend_every sn:
    check_limits(db)
       kuralı enforced olan sahipler -> month_spend -> aşım (overage)
       aşım oyun ağırlığına göre paylaştırılır -> blocked / stopped kümeleri
       yeni durdurulan -> loops::stop_game ; yeni blocked/reached -> tell_once (mail, sadece main)
```

```
POST /api/network/usage  (bir üyeden main'e, üyeler arası her çağrı gibi imzalı)
   bir üyenin aynı anda tek çağrısı, dakikada 240 (Turn), 500 satır (kRowsPerCall)
   read_row(): biçim, arayanın anahtarıyla imza, ileride olmayan bir zaman
   take_rows(), üye sıradayken tek transaction'da:
     hesabın o sunucuda oyunu yok             -> atılır, adminler günde bir kez duyar
     brake::look() çok diyor, 1 TB üstü kayıt -> usage_apart, admini bekler
     oradaki satırdan eski                    -> atılır ya da yeni bir zamanla yeniden gelir
     değilse                                  -> usage_told
     "told" (her şeyi ne zamana kadar söyledi)-> yalnız eksik yoksa, ve yalnız şimdiye ait, geri gitmeyen bir an (is_until)
     adı önce taşıyan sunucunun satırları     -> put_aside() ile usage_left'e
   take_regions(): orada yaşayan oyunların room_regions'ı, yalnız ağın bölgeleri
   rows_for(): arayanda oyunu olan hesaplar için öteki sunucuların kayıtları ve bu ayı, bir cevapta bin satır (after)
     satırı şimdi daha azını söylüyorsa bir ayın en büyük sayılarıyla (most)
     "again": main'de, üyenin verdiğini söylediğinden azı var, hepsi bir kez daha gelir
     regions_of(): her şey istendiğinde main'in oradaki oyunlar için bildiği bölgeler de
```

```
veriyi büyüten yazma -> fits_plan(old,new) -> saves_fit -> account_limit
        (taze: plan - others; 15 sn'den eski: here + left / servers)
        -> kayıtlar cache'i iterse cache::make_room
```

## Durum

- Bellek: `Meter::games_` (`mutex_` korur), `spend.cpp` içinde `blocked` ve `stopped` kümeleri (shared mutex), `accounts.cpp` içinde `elsewhere` ve `shared_at` (atomic), `cpu.cpp` içinde pencere haritası ve `thread_local` `Running`.
- PostgreSQL: `realtime_usage`, `plugin_usage`, `loop_usage`, `storage_usage`, `mail_usage`, `usage_days` (13 ay tutulur), `overage_notices`, `users.spend_rules`, `users.storage_bytes`, `file_bytes`.
- ScyllaDB: `signed_usage`; ondan önceki üyeler için `account_usage`, `monthly_usage` ve `monthly_compute`.
- ScyllaDB'si olmayan bir ağda main'in PostgreSQL'i: `usage_told` (her hesap, tür ve sunucunun en yeni satırı, frenin tuttuklarıyla), `usage_apart` (admini bekleyenler), `usage_left` (ayrılan sunucuların ayları). Artık kimsenin ücretlendirmediği aylar silinir. Bir node'da `usage_told`, main'in ona verdiği satırları tutar.
- `member_store.cpp` belleği: kendi satırları ve hangilerinin main'de eksik olduğu, bir node'da ötekilerin satırları (en çok 200000, her 10 dakikada baştan alınır) ve main'le konuşmanın nerede kaldığı. Yeniden başlayan bir node, main cevap verene kadar duyduklarını tablosundan bilir (`remember`); sonra hepsi yeniden söylenir ve duyulur.
- `shared.cpp` belleği: üyelerin anahtarları (10 sn), denetlenmiş imzalar ve her sunucunun en son satırı (her biri en çok 200000).
- Dosya: yok.
- Bellek durumu yeniden başlatmada yeniden kurulur: blocked kümesi sonraki `check_limits`'te, `elsewhere` sonraki `learn`'de.

## Thread'ler ve kilitler

- `share` kendi `std::jthread`'inde, `db::thread_connection()` ile çalışır (`main.cpp` başlatır).
- `Meter::flush_mutex_` her zaman `mutex_`'ten önce alınır. Tersi yasak.
- `month_spend` ve `game_usage`, veritabanını ve `pending()`'i birlikte okurken `hold_flush()` tutar. Böylece bir sayı iki kez ya da hiç görülmez.
- `blocked`/`stopped`: okumada shared kilit (`over_limit` her istemci isteğinde), değiştirirken unique kilit. `loops::stop_game` ve mail kilidin dışında çağrılır.
- `cpu.cpp` pencere haritası için tek mutex kullanır. Scope durumu thread-local'dır.
- `Meter::add_*` thread-safe'tir.

## Hata ve toparlanma

- `Meter::flush` hatası: kalan oyunlar (hata veren dahil) canlı haritaya geri konur ve istisna yeniden fırlatılır. Kullanım kaybolmaz.
- Silinmiş oyun `flush`'ta bir şey eklemez (insert `games`'ten seçer), diğerlerini engellemez.
- ScyllaDB'si olmayan bir ağda main yok: node satırlarını tutar ve son duyduklarıyla sürer. `learn` çalışmaz, 15 sn sonra `account_limit` ona aşağıdaki gibi eşit bir pay verir. Bu sırada başlayan bir node, duyduklarını `usage_told`'dan okur. Main dönünce tur bekleyeni gönderir.
- Main satır kaybetti, bir yedekten sonra olduğu gibi: node'a her şeyin vardığı son söylenen an, main'dekinden yenidir. Main `again` der, node bütün satırlarını gönderir, en çok dakikada bir.
- Bundan önceki bir main 404 der: node dakikada bir sorar. Gossip de sürümünün daha eski olduğunu söylüyorsa, önceden verdikleri bırakılır ve bu arada her hesap bütün planı alır (`Outcome::Alone`). Yanlış bir saat gibi başka bir nedenle gelen 404 hiçbir şeyi değiştirmez.
- Öncekinden azını söyleyen bir sunucu, eski bir kopyası geri geldiğinde olduğu gibi: satırı alınır, main yanında en büyük sayıları da verir (`more_than_told`). Faturada onlar vardır; bu yüzden limitler de onları sayar ve kimse kullandığını geri almaz. Yalnız adminin attığı, sunucu daha azını söyleyince gerçekten gider: o zaman önceki sayılar yeniden geçerlidir (`Thrown`).
- Cevabı kaybolan bir çağrı yeniden gelir: aynı satır yeni bir satır değildir. Saat geri gidince main'dekinden eski zamanlı kalan bir satır yeniden imzalanır.
- ScyllaDB kapalı: `tell` tekrar dener (`written`'a sadece başarıda yazar), `learn` false döner, `shared_at` ilerlemez. 15 sn (`kStaleAfter`) sonra `account_limit` kalan yerin eşit bir kısmını her sunucuya verir. `tell_months` başarısız insert'leri yok sayar, 30 sn'de bir tekrarlar.
- `share` döngüsündeki istisnalar yazdırılır, döngü sürer. `check_limits` ağ olmadan da çalışır. Bakarken silinen hesap atlanır, tur diğerleriyle sürer.
- `parse_rules` asla fırlatmaz; bozuk JSON uygulanmayan kural verir.
- Kümeler her denetimde baştan kurulur; oyun denetim onu listelemeyince blocked'dan çıkar. Durdurulan loop'ları sistem kendisi yeniden başlatmaz.
- `GET /api/costs` sorusuna cevap vermeyen sunucu: bölgesi `silent` içinde durur, oyunları boş gelir, diğerleri tamdır.
- Eski sürümdeki bir sunucu mailleri bilmez: Costs sayfası için yolladığı günde 13 değil 12 sayı vardır, mailleri yok sayılır. Biçim 3'ten önceki üyelerin imzasız tablolarında da mail yoktur.
- `usage_days` yokken kullanılan sadece aylarda vardır: oyunun `undatedDollars` alanı, artık ayrılamayan loop ve odalar için de `mixed`.

## Güvenlik sınırları

- `game_usage` giriş yapmış kullanıcı ister (`auth::request_user`), id'nin UUID olduğunu ve oyunun o kullanıcıya ait olduğunu denetler (`games::find_game`). Yoksa 401 `not_signed_in` veya 404 `game_not_found`.
- `show_costs` giriş yapmış kullanıcı ister ve sadece o hesabın oyunlarını okur, dakikada 60 kez. `member_costs` sadece amacı `costs` olan üye biletine, biletteki hesap için cevap verir. Başka bir sunucunun söylediği sadece onda yaşayan oyunlar için geçerlidir, her sayı sınırlanır (`use_from`).
- Harcama kuralları main'den `users.spend_rules` ile gelir; dikkatli ayrıştırılır (tipler denetlenir, `multiplier` en az 1, `hard` en az `account`). Ayın kredisi ve ücretsiz çalıştırmaları (`runs`) da içindedir: ayın en iyi planı sayılır, bir sunucu ise yalnızca şimdiki planı bilir.
- Aşım maili sadece main'den gider ve hesap/oyun/ay başına bir kez (`overage_notices`).
- ScyllaDB'den gelen veri yalnızca ağın bir üyesi yazdıysa sayılır: her satır, kendi sunucusunun anahtarıyla ağ, hesap, ay, sunucu ve sayılar üzerinde imzalıdır. Sıfırın altında hiçbir şey sayılmaz, yenisinin yerindeki eski bir satır hiçbir şey söylemez, 5 dakikadan fazla gelecekten gelen bir satır da. Çıkmış bir sunucunun ayları faturada kalır, sakladığı artık sayılmaz. İmzasız satırlar yalnızca biçimi 3'ün altında olan üyeler için sayılır; aynı sunucunun en son yazdığı imzalı satırın yerine geçer, hiçbir zaman üstüne eklenmez: ikisi de saydığı her şeyi söyler.
- ScyllaDB olmadan aynı satırlar aynı kurallarla sayılır ve main birini tutmadan önce daha fazlasına bakar: kendi listesine göre hesabın o sunucuda oyunu var mı, saat başına bir dolar hızı (`ANSEKAI_USAGE_DOLLARS_AN_HOUR`, 20), kimsenin saklamadığı bir büyüklük. Bekleyeni zaman tek başına geçirmez, yalnız admin geçirir. Bir kerede ne kadarının gelebileceği, sunucunun her şeyi ne zamana kadar söylediğine bağlıdır; bu yüzden o an son bir saate ait olmalıdır ve hiç geri gitmez. Bir satırın sayıldığı zaman, kendi zamanı ile main'in onu aldığı zamanın erken olanıdır.
- Şimdiki bir üyeye ait bir anahtar, çıkarılmış bir ad altında satır açmaz: o sunucunun yeni bir adı vardır ve aylarını onunla söyler, bir kez sayılırlar.
- Admin onu unuttuktan sonra aynı adla yeniden katılan bir sunucunun veritabanı yenidir ve sıfırdan sayar. `shared::Row`, bir satırın bitmiş bir üyeliğe ait olup olmadığını ve şimdikinin ne zaman başladığını söyler; yenisi bir şey söylediğinde eski satır artık bir şey söylemez. Eskisinin kullandığı faturada kalır (`overage_use`). İmzasız bir satır kendi zamanıyla ölçülür: iki tablodan biri, adı önce taşıyan sunucudan kalmış olabilir. Gossip bir sunucunun sürümünü söyleyene kadar (`known_builds`) hangi satırlarının sayıldığını kimse bilmez, `Told::sure` bunu söyler.
- Oyun limiti aşsa da giriş ve Player Data açık kalır (`players/routes.cpp` `auth` ve `data`'yı atlar).

## Performans sınırları

- Sayma bellekte olur; sadece flush PostgreSQL'e yazar (oyun başına bir transaction). `mail_usage` yalnızca mail atan oyun için yazılır, bunlar azdır.
- `over_limit` bir shared kilit ve küme araması; her istemci isteğinde çalışır.
- `learn` hesapları 100'erli okur (`kAccountsPerQuery`).
- ScyllaDB olmadan yalnız değişen satırlar gider, bir çağrıda ve tek ifadede 500. Bir cevapta son cevaptan beri ve ondan 30 sn öncesinden gelenler vardır (`kReach`).
- `check_limits` her enforced sahip için `month_spend` çağırır (birkaç sorgu). Sıklık: `config.spend_check_seconds` (env `ANSEKAI_SPEND_CHECK_EVERY`, varsayılan 30, en az 1).
- Bulut kayıt limiti sunucular arasında yumuşaktır: bir paylaşım süresi içindeki yazmalar limiti aşabilir.
- `cpu::percent` 100'ü geçebilir (thread'ler toplanır).

## Testler

- `backend/tests/e2e/billing.py` (`ANSEKAI_SPEND_CHECK_EVERY` ayarlar, `plugin_usage` doldurur, aşım limitini ve haftalık ücreti denetler).
- `backend/tests/e2e/network.py` (`test_quotas`: kimsenin olmayan ve çıkarılmış bir sunucunun satırları sayılmaz, bir üyeninkiler sayılır).
- `backend/tests/e2e/usage.py` (`test_costs`: günler, hizmetler, planın çalıştırmaları, silinen oyunlar, bir odanın yanında bir loop; `test_costs_nodes`: başka sunucudaki oyunlar, cevap vermeyen bir sunucu, biletler).
- `backend/tests/e2e/shares.py`: ScyllaDB'si olmayan bir ağ. `test_use_over_main` üç sunucuyla, `test_first_day` eski sürümden güncellenen bir üyeyle, `test_use_that_waited` ödemeler kapalıyken ya da sandbox'ta gelen kullanımla, `test_made_up_use` yanlış ellerdeki bir üyeyle, `test_new_name` adı değişen bir main'le, `test_back_to_before` önceki sürüme dönen bir main'le.
- `backend/tests/billing_test.cpp` (`brakes`): hız, uzakta kalmış bir sunucu, bitmiş bir ay, sonu olmayan sayılar.
- `backend/tests/e2e/security.py` ve `backend/tests/e2e/__main__.py` de dokunur.

## Nasıl eklenir veya değiştirilir

- **Mailin fiyatı:** sadece bizim adreslerimizden gidenler para tutar (`kDollarsPerThousandMails`). Oyunun home'u, main mailin gittiğini söyleyip bu yazıldıktan sonra sayar. Aşım limitini geçen oyunun kodları yine gider ve sayılmaz.
- **Yeni fiyatlı kaynak** (en yenisi `add_mail`, her yeri gösterir): fiyat sabiti; `Traffic`, `Month` (ve `operator+`), `Costs` alanları; `costs_of`; `Meter::add_x`, `flush` içindeki geri koyma bloğu ve upsert; yeni migration (eskisini asla düzenleme); `ANSEKAI_MONTH_*` makroları ve `month_from` birlikte güncellenir; node'lar paylaşacaksa `remote_month` ve `tell_months`; `game_usage` JSON'u.
- **Günlere yeni sayı:** `costs.cpp` içinde `numbers_of`, `parts_of`, `services_json`, hepsi `ANSEKAI_DAY_COLUMNS` ile aynı sırada; yeni migration.
- **Fiyat değiştirmek:** `usage.hpp` içindeki sabiti ve `frontend/src/lib/costs.ts` içinde `factsOf`'taki aynı fiyatın yazısını düzenle. Bir oyunun Home sayfası `prices`'ı kendi route'undan okur ve onu izler.
- **Aşım paylaşımı veya limit davranışı:** `spend.cpp` içinde `check_limits`. Yeni kural alanı: `parse_rules` ve `SpendRules`.
- **Yeni iş için CPU saymak:** işin başında `ansekai::usage::cpu::Scope cpu(game_id);` (oyun bilinmiyorsa boş ver, sonra `charge(game_id)`).
- **Başka modülden olay saymak:** `ansekai::usage::meter().add_*` çağır.
- **Changelog satırı:** `CHANGELOG.md` içinde Unreleased altına ekle.
