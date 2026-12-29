# usage: mimari

Sembol sembol ayrıntı: [guide/tr/backend-usage/part-1.md](../../../guide/tr/backend-usage/part-1.md). Dizin: [README](../../../guide/tr/backend-usage/README.md). İngilizcesi: [ARCHITECTURE.md](ARCHITECTURE.md).

## Nedir

Her oyunun ne kadar kullandığını sayan, dolarla fiyatlayan, harcama ve bulut kayıt limitlerini uygulayan modül. Kelimeler: "main" merkez sunucu (fatura, mail); "node" başka bir sunucu; "home" oyunun yaşadığı sunucu; "plugin" istek üzerine çalışan Luau betiği; "loop" zamanlayıcıyla tekrar eden Luau betiği; "room" canlı oyun oturumu.

## Parçalar

Kaynaklar: `backend/src/usage/{cpu,spend,accounts,shared,costs,usage}.cpp`, başlıklar `backend/include/ansekai/usage/{cpu,spend,shared,costs,usage}.hpp`.

- `cpu.cpp`: `cpu::Scope`, oyun başına bir saniyelik pencereler.
- `usage.cpp`: `Meter` (bellek sayaçları ve flush), fiyat hesabı (`costs_of`), `month_spend`, `fits_plan`, `GET /api/game/usage` route'u.
- `spend.cpp`: `parse_rules`, `check_limits`, blocked ve stopped kümeleri, `over_limit`, `standing_of`, `rules_of`, `region_multiplier`, aşım maili (`tell_once`).
- `accounts.cpp`: ScyllaDB paylaşımı (`tell`, `learn`, `tell_months`), `account_limit`, `saves_fit`, `account_totals` ve `share` thread döngüsü.
- `shared.cpp`: sunucuların birbiri için yazdığı satırlar, her biri kendi sunucusunun üye anahtarıyla imzalı (`tell`, `heard`, `from_before`).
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
share() thread'i, her 2 sn (kSharePeriod)
  ScyllaDB bağlı ve node'un adı var mı?
    tell()        -> signed_usage "saves"   (bayt toplamı, her 60 sn hepsini yeniden yaz)
    learn()       -> elsewhere{others, here, servers, fetched}
    tell_months() -> ayın signed_usage satırı (her 30 sn), sonra her şeyin ne zamana kadar söylendiğini yazan bir "told" satırı
    biçim 3'ten önceki üyeler için account_usage, monthly_usage, monthly_compute içinde imzasız kopyalar
  her spend_every sn:
    check_limits(db)
       kuralı enforced olan sahipler -> month_spend -> aşım (overage)
       aşım oyun ağırlığına göre paylaştırılır -> blocked / stopped kümeleri
       yeni durdurulan -> loops::stop_game ; yeni blocked/reached -> tell_once (mail, sadece main)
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
- Admin onu unuttuktan sonra aynı adla yeniden katılan bir sunucunun veritabanı yenidir ve sıfırdan sayar. `shared::Row`, bir satırın bitmiş bir üyeliğe ait olup olmadığını ve şimdikinin ne zaman başladığını söyler; yenisi bir şey söylediğinde eski satır artık bir şey söylemez. Eskisinin kullandığı faturada kalır (`overage_use`). İmzasız bir satır kendi zamanıyla ölçülür: iki tablodan biri, adı önce taşıyan sunucudan kalmış olabilir. Gossip bir sunucunun sürümünü söyleyene kadar (`known_builds`) hangi satırlarının sayıldığını kimse bilmez, `Told::sure` bunu söyler.
- Oyun limiti aşsa da giriş ve Player Data açık kalır (`players/routes.cpp` `auth` ve `data`'yı atlar).

## Performans sınırları

- Sayma bellekte olur; sadece flush PostgreSQL'e yazar (oyun başına bir transaction). `mail_usage` yalnızca mail atan oyun için yazılır, bunlar azdır.
- `over_limit` bir shared kilit ve küme araması; her istemci isteğinde çalışır.
- `learn` hesapları 100'erli okur (`kAccountsPerQuery`).
- `check_limits` her enforced sahip için `month_spend` çağırır (birkaç sorgu). Sıklık: `config.spend_check_seconds` (env `ANSEKAI_SPEND_CHECK_EVERY`, varsayılan 30, en az 1).
- Bulut kayıt limiti sunucular arasında yumuşaktır: bir paylaşım süresi içindeki yazmalar limiti aşabilir.
- `cpu::percent` 100'ü geçebilir (thread'ler toplanır).

## Testler

- `backend/tests/e2e/billing.py` (`ANSEKAI_SPEND_CHECK_EVERY` ayarlar, `plugin_usage` doldurur, aşım limitini ve haftalık ücreti denetler).
- `backend/tests/e2e/network.py` (`test_quotas`: kimsenin olmayan ve çıkarılmış bir sunucunun satırları sayılmaz, bir üyeninkiler sayılır).
- `backend/tests/e2e/usage.py` (`test_costs`: günler, hizmetler, planın çalıştırmaları, silinen oyunlar, bir odanın yanında bir loop; `test_costs_nodes`: başka sunucudaki oyunlar, cevap vermeyen bir sunucu, biletler).
- `backend/tests/e2e/security.py` ve `backend/tests/e2e/__main__.py` de dokunur.
- Bu modül için birim test dosyası bulunmadı (belirsiz: `tests/e2e` dışında yok).

## Nasıl eklenir veya değiştirilir

- **Mailin fiyatı:** sadece bizim adreslerimizden gidenler para tutar (`kDollarsPerThousandMails`). Oyunun home'u, main mailin gittiğini söyleyip bu yazıldıktan sonra sayar. Aşım limitini geçen oyunun kodları yine gider ve sayılmaz.
- **Yeni fiyatlı kaynak** (en yenisi `add_mail`, her yeri gösterir): fiyat sabiti; `Traffic`, `Month` (ve `operator+`), `Costs` alanları; `costs_of`; `Meter::add_x`, `flush` içindeki geri koyma bloğu ve upsert; yeni migration (eskisini asla düzenleme); `ANSEKAI_MONTH_*` makroları ve `month_from` birlikte güncellenir; node'lar paylaşacaksa `remote_month` ve `tell_months`; `game_usage` JSON'u.
- **Günlere yeni sayı:** `costs.cpp` içinde `numbers_of`, `parts_of`, `services_json`, hepsi `ANSEKAI_DAY_COLUMNS` ile aynı sırada; yeni migration.
- **Fiyat değiştirmek:** `usage.hpp` içindeki sabiti ve `frontend/src/lib/costs.ts` içinde `factsOf`'taki aynı fiyatın yazısını düzenle. Bir oyunun Home sayfası `prices`'ı kendi route'undan okur ve onu izler.
- **Aşım paylaşımı veya limit davranışı:** `spend.cpp` içinde `check_limits`. Yeni kural alanı: `parse_rules` ve `SpendRules`.
- **Yeni iş için CPU saymak:** işin başında `ansekai::usage::cpu::Scope cpu(game_id);` (oyun bilinmiyorsa boş ver, sonra `charge(game_id)`).
- **Başka modülden olay saymak:** `ansekai::usage::meter().add_*` çağır.
- **Changelog satırı:** `CHANGELOG.md` içinde Unreleased altına ekle.
