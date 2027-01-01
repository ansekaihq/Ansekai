# backend-office: modül dizini

## Bu modül nedir

Bir Ansekai ağının tek bir main'i vardır: hesapların, ödemelerin ve admin tarafının olduğu sunucu. Makinesi kalıcı olarak gittiğinde main, başka bir makinede bir kopyadan geri gelir. `office` modülü bunu güvenli yapar ve main'de neyin değiştiğini kaydeder. Dört soruyu cevaplar:

- **Şu an main hangi makine?** Sahibin kök anahtarıyla imzalanmış, en yüksek numaralı kağıtta adı geçen.
- **Bu main para alabilir, bekleyeni gönderebilir, emir verebilir mi?** Yalnızca diğer sunucular daha yenisini bilmediğini söylediği sürece.
- **Kopya ile eski makinenin sonu arasında ne oldu?** Paddle ve diğer sunucular bilir; main kimseden ücret almadan önce onlara sorar.
- **Biri bir satırı yanlışlıkla değiştirmeden önce içinde ne vardı?** Hesaplarda, planlarda, ödemelerde ve ayarlarda ne değişirse yedi gün kayıtta durur. `ansekai --undo` satırları tek tek geri koyar, o zamandan beri olan her şey yerinde kalır.

Burada geçen kelimeler:
- **numara**: görevin numarası. Main'i hiç kopyadan gelmemiş bir ağda 1'dir, her gelişte artar.
- **kağıt** (paper): numarayı, ağı, main'in adını ve bir açık anahtarı içeren kısa bir metin ve üzerindeki imza.
- **boşluk** (gap): kopya ile eski makinenin sonu arasındaki zaman.
- **tutulan** (held): her şey karşılaştırılana kadar ücretler bekler.
- **satır** (line): kayıtta bir tablo satırının tek bir değişikliği. `i` geldi, `u` değişti, `d` gitti.
- **paket** (batch): yaklaşık bir saniyenin satırları, bir numarayla.
- **zincir** (chain): önceki paketin ve bu paketin satırlarının özeti. Aynı numara ve zincir, aynı geçmiş demektir.
- **gölge** (shadow): bütün satırlardan sonra tablonun nasıl görünmesi gerektiği, özetler halinde. Tablo her gece onunla karşılaştırılır.
- **izin** (word): trigger'ların ne zamana kadar yazabileceği.
- **adım** (step): PostgreSQL'in bir transaction'ı. Aynı adımda giden, birlikte gitmiştir.

## Sistemdeki yeri

Main ve kağıtları:

```
deploy/restore.sh, deploy/paper.sh   (sahibin bilgisayarı)
        |  /etc/ansekai/restoring: restore.json, paper.json, paper.json.sig, paper.key
        v
ansekai --after-restore  ->  restore.cpp  ->  veritabanı ilk başlangıcına hazır
        |
main.cpp: papers::start  ->  diğer sunuculara sorar  ->  kapalı mı? o zaman 503'ten başka bir şey yok
        |
round::run (dakikada bir)  ->  papers::look_around, sonra bekleyen parçalar
        |                          |
        v                          v
billing/catch_up.cpp (Paddle)    POST /api/network/office/holds (node'lar)
```

Değişiklik kaydı:

```
 auth, billing, jams, site, elle psql ...
        |  INSERT, UPDATE, DELETE
        v
 main'in bir tablosu  -- aynı transaction'daki trigger -->  office.log_fresh
                                                                 |  her saniye, office/log.cpp
                                                                 v
                            office.log_lines, office.log_batches, office.log_shadow
                                                                 |
 sunucudaki root:  ansekai --undo, ansekai --forget  <-----------+
```

Kayda giden bir route yoktur. Admin tarafı hiçbir şeyi geri alamaz.

Onu çağıranlar: `main.cpp`, `network/homes.cpp`, `network/network.cpp`, `network/rollouts.cpp`, `billing/billing.cpp`, `billing/catch_up.cpp`, `game_mail/post.cpp`, `site/notify.cpp`, `site/critical.cpp` ve her dosyadan sonra `db/migrations.cpp` (`follow_migration`). Onun çağırdıkları: `auth/crypto`, `network`, `billing`, `site`, `db`.

## Dosyalar

| Dosya | İçinde ne var | Nerede okunur |
|---|---|---|
| `backend/src/office/rules.cpp` | veritabanı ve ağ olmadan her kural | [part-1](part-1.md#rulescpp-kurallar) |
| `backend/src/office/papers.cpp` | kağıtlar, soru ve cevabı, emirlerin anahtarları, veritabanının yanındaki dosya | [part-1](part-1.md#paperscpp-main-kim) |
| `backend/src/office/round.cpp` | bir main'in arayı kapatması, Network sayfasının route'ları | [part-1](part-1.md#roundcpp-arayı-kapatmak) |
| `backend/src/office/restore.cpp` | `ansekai --after-restore` ve `ansekai --gap` | [part-1](part-1.md#restorecpp-komut-satırı) |
| `backend/src/billing/catch_up.cpp` | kopyadan beri Paddle'ın olayları ve ücretleri | [part-1](part-1.md#billingcatch_upcpp-para) |
| `deploy/paper.sh` | bir kağıt yapar ve imzalar | [part-1](part-1.md#deploypapersh) |
| `backend/src/office/tables.cpp` | bütün tabloların listesi ve trigger'ların SQL'i | [part-2](part-2.md#tablescpp--liste) |
| `backend/src/office/keeper.cpp` | kaydın adımları | [part-2](part-2.md#keepercpp--adımlar) |
| `backend/src/office/log.cpp` | thread, `head()`, kendini ne zaman kapattığı | [part-2](part-2.md#logcpp--thread) |
| `backend/src/office/undo.cpp` | `ansekai --undo` ve `ansekai --forget` | [part-2](part-2.md#undocpp--komutlar) |

## Yeni gelen için okuma sırası

1. Bu dosya.
2. [ARCHITECTURE](../../../backend/src/office/ARCHITECTURE.tr.md): akışlar, neyin saklandığı, bir şey yokken ne olduğu.
3. `backend/tests/office_test.cpp`: her kural küçük sayılarla.
4. `tables.cpp`: grupların arasındaki yorumlar bir tablonun neden kayıtta olduğunu ya da olmadığını söyler. Yeni bir tablo oraya bir satır ister.
5. `backend/tests/e2e/office_log.py` içindeki `test_undo` ve `test_undo_harm`: her check cümlesi bu modülün bir sözüdür.
6. Bir fonksiyona ihtiyaç duyunca [part-1](part-1.md) ve [part-2](part-2.md).
