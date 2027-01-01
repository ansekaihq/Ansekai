# backend-billing — modül dizini

## Bu modül nedir

Ansekai bir oyun backend'idir: stüdyolar ve oyuncular çevrimiçi oyunlarını onunla çalıştırır. Bazı hesaplar bunun için para öder. Billing modülü, parayı alan ve her hesabı doğru planda tutan backend parçasıdır.

Basitçe, billing şu işleri yapar:

1. **Plan** satar (studio, live ve benzerleri). Satışı **Paddle** üzerinden yapar. Paddle ödeme şirketidir. Kartları tutar, faturaları keser, vergileri öder. Ansekai hiçbir zaman kart numarası görmez. Sadece Paddle'ın HTTP API'sini çağırır ve Paddle'ın **webhook**'larını dinler (webhook: bir şey olunca Paddle'ın bize attığı HTTP çağrısı).
2. Paddle söylediğinde ya da admin elle plan verdiğinde veya bitirdiğinde (buna **gift** denir) bir hesabı bir plandan diğerine taşır.
3. **Aşım (overage)** tahsil eder. Aşım, bir oyunun planın içerdiği kredinin üstünde harcadığı paradır. Her hafta, geliştiricinin koyduğu limitlere kadar karttan çekilir.
4. **Bakiye** tutar (top-up: önceden yatırılan para). Solo hesapların kartı yoktur, aşımı bakiyeden öderler. Aboneliği olmayan ücretli bir plan da öyle, örneğin adminin verdiği.
5. Her hesabın **harcama kurallarını** (spend rules) yazar. Yani planın üstünde ne kadar harcayabileceğini. Oyun sunucuları harcamayı doğru yerde durdurabilsin diye.
6. Admin kontrollerini sunar: ödemeleri açma/kapama, Paddle fiyatları ve denemeleriyle planlar, gelir.

Bu kılavuzda geçen kelimeler:

- **main**: hesapları ve hesap veritabanını elinde tutan tek sunucu. Sadece main faturalar.
- **node**: filonun diğer sunucuları. Node hesap tutmaz ve asla faturalamaz.
- **home**: bir oyunun sahibi olan ve odalarına karar veren sunucu. Billing harcama kurallarını yazar, homes'a haber vermek çağıranın işidir.
- **environment (ortam)**: Paddle'ın `sandbox` (deneme parası) ve `production` (gerçek para) diye iki dünyası var. Çoğu tabloda `environment` sütunu vardır, böylece ikisi karışmaz.
- **cent**: bütün para `int64_t` cent olarak tutulur.
- **Tsunagi** io_uring ağ motorudur, **Kura** nesne deposudur, **Kumi** görsel/Luau betik sistemidir. Billing bunların hiçbirini kullanmaz.

## Sistemde nerede durur

```
 tarayıcı (panel) --/api/billing/*-->  +-----------------+  --HTTPS--> Paddle API
 Paddle           --POST webhook--->   |  billing modülü |
 admin sayfaları  --plan ver/bitir---> |  (tahsilatı     |  --SQL--> PostgreSQL
 games/routes.cpp --subscribed,        |   sadece main   |
                    refresh_limits-->  |   yapar)        |  --çağırır--> auth, usage, games, loops,
                                       +-----------------+               network::homes, site (ayarlar,
 main.cpp --configure, add_routes, run                                   alerts, notify, mail)
```

Billing'i kim çağırıyor (grep ile kontrol edildi):

- `backend/src/main.cpp`: `billing::configure`, `billing::add_routes` ve `billing::run` çalıştıran bir `std::jthread`.
- `backend/src/site/users.cpp`: `give_plan`, `cancel_plan`, `kMaxGiftMonths`.
- `backend/src/site/plan_requests.cpp`: `give_plan`, `kMaxGiftMonths`.
- `backend/src/games/routes.cpp`: `subscribed`, `refresh_limits`.
- Tarayıcı (panel ve açılış sayfası), `/api/billing/*`, `/api/admin/payments` ve `/api/admin/plans*` rotaları üzerinden.
- Paddle, `POST /api/billing/paddle` üzerinden.

Billing neyi çağırıyor: Paddle (libcurl), veritabanı (`db::Database`, `db::Transaction`), `auth` (planlar, kripto), `usage` (aylık harcama, durum), `games` ve `loops` (plan değişince limitler), `game_mail::try_again` (bekleyen mailler), `network::homes::push_user` ve `site` modülü (ayarlar, alarmlar, bildirimler, mail, şartlar).

## Dosyalar

| Dosya | Ne tutar | Nerede okunur |
|---|---|---|
| `backend/include/ansekai/billing/billing.hpp` | herkese açık API: `configure`, `enabled`, `subscribed`, `refresh_limits`, `give_plan`, `give_balance`, `cancel_plan`, `add_routes`, `run`, `Gift`, `Cancel`, `kMaxGiftMonths`, `kMinGiftCents`, `kMaxGiftCents` | [bölüm 1](part-1.md#backendincludeansekaibillingbillinghpp--faturalamanın-herkese-açık-yüzü) |
| `backend/include/ansekai/billing/money.hpp` | saf para hesaplarının bildirimleri ve `Outcome` | [bölüm 1](part-1.md#backendincludeansekaibillingmoneyhpp--faturalamanın-hesapları-veritabanı-yok) |
| `backend/include/ansekai/billing/paddle.hpp` | `Answer`, `call`, `call_in`, `problem`, `signed_by_paddle`, `environment` | [bölüm 1](part-1.md#backendincludeansekaibillingpaddlehpp--paddle-http-istemcisi-ve-webhook-kontrolü) |
| `backend/src/billing/billing.cpp` | bütün ödeme motoru: rotalar, webhook, plan mantığı, tahsilatlar, bakiye, kurallar, admin kontrolleri, arka plan döngüsü | [bölüm 2](part-2.md#ansekaibackendsrcbillingbillingcpp--paddle-planları-top-uplar-aşım-tahsilatları-webhook-admin-ödeme-kontrolleri-ve-billing-threadi) |
| `backend/src/billing/money.cpp` | saf aritmetik: `owed_for_month`, `plan_of_month`, `month_range`, `pay_oldest_first`, `charge_outcome`, `counts_since` | [bölüm 3](part-3.md#backendsrcbillingmoneycpp--billing-hesapları-veritabanı-yok) |
| `backend/src/billing/counted.cpp` | hangi kullanımın fiyatı var: `follow`, `measure_all`, `measure_one`, `priced`, `rest` | [bölüm 2](part-2.md) |
| `backend/include/ansekai/billing/steps.hpp`, `backend/src/billing/steps.cpp` | `counted.cpp`nin kuralları, veritabanı olmadan: `step_of`, `count`, `fold`, `renamed` | [bölüm 2](part-2.md) |
| `backend/include/ansekai/billing/use_page.hpp`, `backend/src/billing/use_page.cpp` | Network sayfasında sunuculardaki kullanım ve adminin onun hakkında verdiği karar | [bölüm 2](part-2.md) |
| `backend/src/billing/paddle.cpp` | Paddle için libcurl istemcisi ve webhook imza kontrolü | [bölüm 3](part-3.md#backendsrcbillingpaddlecpp--paddle-http-istemcisi-ve-webhook-imza-kontrolü) |
| `backend/include/ansekai/billing/prices.hpp`, `backend/src/billing/prices.cpp` | planların ne karşılığında satıldığı: Paddle kodları, satılan ve eski, ve env dosyasından alınması | [bölüm 3](part-3.md#backendsrcbillingpricescpp--planların-ne-karşılığında-satıldığı) |
| `backend/include/ansekai/billing/payment_link.hpp`, `backend/src/billing/payment_link.cpp` | Paddle'ın bir ödeme bağlantısının sayfası ne bilebilir | [bölüm 3](part-3.md#backendsrcbillingpayment_linkcpp--bir-ödeme-bağlantısının-sayfası-ne-bilebilir) |
| `backend/include/ansekai/billing/catch_up.hpp`, `backend/src/billing/catch_up.cpp` | bir main'in geldiği kopyadan beri ne ödendiği | [backend-office](../backend-office/part-1.md#billingcatch_upcpp-para) |
| `backend/include/ansekai/billing/plan_routes.hpp`, `backend/src/billing/plan_routes.cpp` | admin tarafının Planlar sayfası ve kritik işlerinin sözleri | [bölüm 3](part-3.md#backendsrcbillingplan_routescpp--admin-tarafının-planlar-sayfası) |
| `backend/src/billing/ARCHITECTURE.tr.md` | parçalar nasıl birleşir, akışlar, durum, thread'ler, hatalar, testler, tarifler | [ARCHITECTURE.tr.md](../../../backend/src/billing/ARCHITECTURE.tr.md) |

Her bölümde ayrıca "Ayarlar, sabitler ve limitler" (bütün sayılar), "Isıran şeyler" (tuzaklar) ve "Nasıl değiştirilir" (tarifler) başlıkları vardır.

## Anahtar kavramlar

- **Üç katman.** `paddle.cpp` Paddle ile konuşur. `money.cpp` veritabanı olmayan saf hesaplardır. `billing.cpp` bunları veritabanıyla birleştiren motordur.
- **Önce transaction, sonra yavaş işler.** Bir olay veritabanını TEK transaction'da değiştirir. Commit'ten sonra yavaş işler gelir: Paddle çağrıları, mail, homes'a haber.
- **Her webhook bir kez alınır.** `billing_events` tablosu olay kimliklerini tutar. Upsert'ler `updated_at` ile korunur. Bakiye kayıtlarında benzersiz `source` vardır.
- **`settle_account`**, bir hesabın hangi planda olması gerektiğini çalışan aboneliklerinden ve gift'lerinden bulur.
- **Harcama kuralları** (`rules_for`, `refresh_rules`) `users.spend_rules` içine yazılır, oyun sunucuları bunu okur.
- **Aşım tahsilatının hayatı**: `add_charge` bir satır yazar, `send_charge` Paddle'a sorar, `charge_outcome` Charged, Refused ya da Unknown der. Unknown `unsure` olur ve sonra `settle_unsure` çözer, çünkü Paddle'da idempotency anahtarı yoktur. İki retten sonra plan üstü kullanım, ödenene kadar durur (`unpaid_of`); geliştirici isteyince `retry_charges` tahsilatı yeniden gönderir.
- **Yeni bir abonelik proof gösterir.** `checkout`, tarayıcıya hesap ve Paddle müşterisi üzerinden bir HMAC verir; `store_subscription` yeni bir aboneliği yalnızca onunla yerleştirir. Proof'u olmayan bir abonelik kimseye plan vermez, admin haberdar olur.
- **Tabanlar (floors).** `overage_floors`, bir ayın sonradan düşürülen bir limit altında planının üstünde kullandığını tutar; böylece borç olarak kalır.
- **Sadece main faturalar.** `run` bir node üzerinde hiçbir şey yapmaz.

## Yeni gelen için okuma sırası

1. Bu dosya, sonra büyük resim için [ARCHITECTURE.tr.md](../../../backend/src/billing/ARCHITECTURE.tr.md).
2. [bölüm 1](part-1.md): üç header. Dışarıya açık yüzü öğrenirsiniz.
3. [bölüm 3](part-3.md): `money.cpp` ve `paddle.cpp` küçük ve saftır. Kuralları ve Paddle sözleşmesini öğretir.
4. [bölüm 2](part-2.md): `billing.cpp`. Önce "Baştan sona nasıl çalışır" kısmını okuyun, sonra `settle_account`, `webhook`, `rules_for`, `pay_from_balance`, `add_charge`, `send_charge`, `run_once`. Admin kısmını ilk başta atlayın.
5. Testler: `backend/tests/billing_test.cpp` ve `backend/tests/e2e/billing.py`.
