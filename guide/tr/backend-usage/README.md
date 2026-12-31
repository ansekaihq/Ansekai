# backend-usage: modül dizini

## Bu modül nedir

Ansekai bir oyun backend'idir. Geliştiriciler oyunlarını buraya koyar, oyuncular oynar. (Tsunagi altındaki io_uring ağ motorudur. Kura nesne deposudur. Kumi görsel/Luau betik sistemidir.) Her oyun kaynak harcar: veritabanı okuma ve yazma, plugin çalıştırma (plugin sunucuda çalışan bir Luau betiğidir), loop (zamanlayıcıyla tekrar tekrar çalışan betik), room (canlı oyun oturumu), dosya, cache ve bizim adreslerimizden giden mailler.

`usage` modülü bu harcamayı sayar, dolara çevirir ve limitleri uygular. Dört işi var:

1. **Meter.** Her oyunun ne kullandığını bellekte sayar, birkaç saniyede bir PostgreSQL'e yazar.
2. **Harcama kuralları ve limitler.** Ayın kullanımını main sunucunun gönderdiği harcama kurallarıyla karşılaştırır. Limiti aşan oyun "blocked" olur. Loop ve room'ları durdurulabilir.
3. **Sunucular arası bulut kayıt limiti.** Sunucular ScyllaDB ya da main üzerinden bir hesabın kaç bayt tuttuğunu birbirine söyler. Böylece her biri planda ne kadar yer kaldığını bilir.
4. **CPU hesabı.** Thread'in gerçek CPU süresini oyun başına ölçer, CPU yüzdesi verir.

Panel için iki HTTP route'u da var: `GET /api/game/usage` bir oyunun kullanımını, faturasını ve ay sonu tahminini, `GET /api/costs` hesabın her oyununun gün gün ve hizmet hizmet ne tuttuğunu verir.

## Sistemdeki yeri

Sözlük: "main" merkez sunucudur (fatura, mail). "node" ek sunucudur. "home" oyunun yaşadığı sunucudur.

- **Çağıranlar:** `players`, `plugins`, `loops`, `rooms`, `storage`, `realtime`, `cache`, `content`, `data`, `game_mail` (kullanımı saymak, `over_limit` sormak veya `fits_plan` sormak için); `billing` (`month_spend`, `standing_of`, `rules_of`, `region_multiplier`); `games` ve `site/observe.cpp`; `main.cpp` (paylaşım thread'ini başlatır, meter'ı flush eder, route'u ekler).
- **Çağırdıkları:** `db` (PostgreSQL), `scylla` (replike veritabanı), `network` (üye anahtarları, gossip), `cache` (disk baytları), `loops` (`stop_game`, canlı loop durumu), `mail` (aşım maili), `metrics`, `auth`, `games`.

## Dosya haritası

| Dosya | Ne tutar | Bölümde nerede |
|---|---|---|
| `include/ansekai/usage/cpu.hpp` | `cpu::Scope`, `thread_micros`, `charge`, `percent` | [cpu.hpp](part-1.md#ansekaibackendincludeansekaiusagecpuhpp--cpu-süresi-sayacının-başlık-dosyası) |
| `include/ansekai/usage/spend.hpp` | `SpendRules`, `Standing`, `over_limit`, `check_limits` | [spend.hpp](part-1.md#ansekaibackendincludeansekaiusagespendhpp--harcama-kuralları-ve-limitlerin-başlık-dosyası) |
| `include/ansekai/usage/usage.hpp` | fiyatlar, `Traffic`, `Meter`, `MonthSpend`, `fits_plan`, `AccountBytes`, `share`, `add_routes` | [usage.hpp](part-1.md#ansekaibackendincludeansekaiusageusagehpp--meter-fiyatlar-bulut-kayıt-limitleri-ve-routeun-başlık-dosyası) |
| `src/usage/cpu.cpp` | oyun başına bir saniyelik CPU pencereleri | [cpu.cpp](part-1.md#ansekaibackendsrcusagecpucpp--cpu-süresi-sayacının-gerçeklemesi) |
| `src/usage/spend.cpp` | kural parser'ı, `check_limits`, blocked/stopped kümeleri, aşım maili | [spend.cpp](part-1.md#ansekaibackendsrcusagespendcpp--kural-parserı-durum-ve-limit-denetleyicisi) |
| `src/usage/accounts.cpp` | kayıt ve aylık toplamların sunucular arasında paylaşımı, planını aşanlar, `share` thread'i | [accounts.cpp](part-1.md#ansekaibackendsrcusageaccountscpp--sunucular-arası-bulut-kayıt-paylaşımı) |
| `src/usage/shared.cpp`, `include/ansekai/usage/shared.hpp` | sunucular arası imzalı satırlar: `tell`, `heard`, `from_before` | [shared.cpp](part-1.md#ansekaibackendsrcusagesharedcpp-ve-sharedhpp--sunucular-arası-imzalı-satırlar) |
| `src/usage/member_store.cpp`, `include/ansekai/usage/member_store.hpp` | ScyllaDB'si olmayan bir ağda aynı satırlar main üzerinden, `POST /api/network/usage`, admini bekleyenler | [member_store.cpp](part-1.md#ansekaibackendsrcusagemember_storecpp-ve-member_storehpp--main-üzerinden-satırlar) |
| `src/usage/brake.cpp`, `include/ansekai/usage/brake.hpp` | bir sunucunun ne kadar kullanım bildirebileceği | [brake.cpp](part-1.md#ansekaibackendsrcusagebrakecpp-ve-brakehpp--bir-sunucunun-ne-kadar-kullanım-bildirebileceği) |
| `src/usage/costs.cpp`, `include/ansekai/usage/costs.hpp` | Costs sayfası: günler, hizmetler, `paid_runs`, `GET /api/costs` | [costs.cpp](part-1.md#ansekaibackendsrcusagecostscpp-ve-costshpp--costs-sayfası) |
| `src/usage/usage.cpp` | `Meter`, fatura hesabı, `month_spend`, `fits_plan`, usage route'u | [usage.cpp](part-1.md#ansekaibackendsrcusageusagecpp--meter-fatura-hesabı-ve-usage-routeu) |

Bölümün diğer kısımları: [nasıl çalışır](part-1.md#baştan-sona-nasıl-çalışır), [ayarlar ve sabitler](part-1.md#ayarlar-sabitler-ve-limitler), [dikkat edilecekler](part-1.md#dikkat-edilmesi-gerekenler), [nasıl değiştirilir](part-1.md#nasıl-değiştirilir). Modülün genel tasarımı [ARCHITECTURE.tr.md](../../../backend/src/usage/ARCHITECTURE.tr.md) dosyasında.

## Ana kavramlar

- **Meter:** oyun başına bellekte sayaçlar, PostgreSQL'e flush edilir.
- **Month spend:** yerel satırlar + henüz yazılmamış sayaçlar + diğer node'ların imzalı toplamları, dolarla fiyatlanmış.
- **Credit / hesap limiti / oyun limiti / hard limit:** plan credit'i öder. Üstü aşımdır, hesap ve oyun başına sınırlanır. Hard limit çalışan loop ve room'ları da durdurur.
- **Blocked / stopped kümesi:** limiti aşan oyunlar ve loop/room'ları durdurulan oyunlar.
- **Yumuşak bulut kayıt limiti:** sunucular birbirinin sayısını birkaç saniyede bir görür, bu yüzden limit biraz aşılabilir.
- **cpu::Scope:** bir oyun için thread CPU süresini sayan RAII nesnesi.

## Yeni başlayan için okuma sırası

1. Yukarıdaki "Bu modül nedir".
2. Bölümün [nasıl çalışır](part-1.md#baştan-sona-nasıl-çalışır) şeması.
3. [usage.hpp](part-1.md#ansekaibackendincludeansekaiusageusagehpp--meter-fiyatlar-bulut-kayıt-limitleri-ve-routeun-başlık-dosyası), sonra [usage.cpp](part-1.md#ansekaibackendsrcusageusagecpp--meter-fatura-hesabı-ve-usage-routeu).
4. [spend.cpp](part-1.md#ansekaibackendsrcusagespendcpp--kural-parserı-durum-ve-limit-denetleyicisi).
5. [accounts.cpp](part-1.md#ansekaibackendsrcusageaccountscpp--sunucular-arası-bulut-kayıt-paylaşımı).
6. [cpu.cpp](part-1.md#ansekaibackendsrcusagecpucpp--cpu-süresi-sayacının-gerçeklemesi).
7. [Dikkat edilecekler](part-1.md#dikkat-edilmesi-gerekenler), sonra [ARCHITECTURE.tr.md](../../../backend/src/usage/ARCHITECTURE.tr.md).
