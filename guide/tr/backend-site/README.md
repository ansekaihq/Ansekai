# backend-site: modül dizini

Önce bu sayfayı oku. `site` modülünün ne olduğunu, kimlerin kullandığını ve hangi soru için hangi bölüm dosyasını açman gerektiğini anlatır. Ayrıntı (her fonksiyon, sabit ve route) iki bölüm dosyasındadır. Tasarım bakışı (akışlar, thread'ler, hata durumları, testler) [`ARCHITECTURE.tr.md`](../../../backend/src/site/ARCHITECTURE.tr.md) dosyasındadır.

## Bu modül nedir, basitçe

**Ansekai**, kendin barındırabileceğin bir oyun arka ucudur: hesaplar, oyunlar, odalar, eklentiler, depolama. **Tsunagi** altındaki io_uring ağ motorudur. `site` modülü, oyunlarla değil Ansekai'nin kendi **web sitesi ve yönetim (admin) tarafıyla** ilgili her şeydir.

Bilmen gereken kelimeler:

- **main**: web sitesi, admin tarafı ve hesap veritabanı olan tek sunucu. Ağın patronudur.
- **node**: ağdaki diğer her sunucu. Oyun çalıştırır ama sitesi yoktur. Gördüklerini main'e söyler.
- **member**: bir main ya da bir node (`network_members` tablosunun bir satırı).
- **admin**: `is_admin` olan hesap. Admin tarafı gizli bir yolun arkasındadır.
- **home**: bir oyunu çalıştıran member.
- **gossip**: member'ların birbirine "yaşıyorum" demesi.
- **gate**: her isteğin önce geçtiği fonksiyon; bu sunucunun isteğe hiç cevap verip vermeyeceğine karar verir.

Modül ne yapar:

- **Site ayarlarının bellekteki kopyasını** (`Settings`) tutar, böylece bir istek veritabanını beklemez.
- **Gate**'i, ilk çalıştırmadaki **kurulum sihirbazını** ve admin ayar route'larını barındırır (`site.cpp`).
- Sunucu sorunlarını **uyarı** olarak admin'lere e-posta, Telegram ve Discord ile gönderir (`alerts.cpp`).
- Tek bir geliştirici hesabının olaylarını (bakiye düşük, yükleme...) o geliştiriciye **bildirim** olarak yollar; bir sohbeti hesaba bağlayan **Telegram botunu** çalıştırır (`notify.cpp`).
- Birinin **şartları kabul ettiğini** kaydeder (`legal.cpp`).
- Admin'in yazdığı, halkın okuduğu **doküman sayfalarını** saklar (`docs.cpp`) ve yapay zekâ asistanları için onlarda arar (`docs_search.cpp`).
- Ana sayfanın **başlığının arkasındaki sahneleri** ve bir adminin onlara eklediği video ve resimleri tutar (`hero.cpp`).
- Ana sayfanın **sayı şeridini** (`numbers.cpp`) ve kesintileri gösteren **durum sayfasını** (`status.cpp`) hesaplar.
- Admin'e bir **gözlem sayfası** (`observe.cpp`), askıya alma/yasaklama/plan hediyesi olan bir **hesap listesi** (`users.cpp`), kayıtlar için bir **bekleme listesi** (`pre_registrations.cpp`), bir **plan isteği** formu (`plan_requests.cpp`) ve SDK mağaza sürümleri ile AWS faturasının olduğu bir **Operations sayfası** (`operations.cpp`) verir.

## Sistemde nerede durur

```
 tarayıcı (ana sayfa, panel, doküman sitesi)   dış izleyiciler     diğer member'lar (node'lar)
          |                                         |                      |
          v                                         v                      v
      HTTP Router  --- site::gate (ilk) ---> bu modülün route'ları <-------+
                                                    |
   +------------------------------------------------+------------------+
   |            |            |             |             |              |
 auth        billing      network       mail          db / scylla    dış dünya:
 (admin_of,  (give_plan,  (gossip,      (uyarı ve     (site_settings, Telegram, Discord,
  token)      cancel,      homes,        bildirim      status_days,    GitHub, npm, Godot,
              notify)      regions)      e-postaları)  docs, ...)      AWS Cost Explorer
```

Onu kim çağırır:

- `src/main.cpp` başlatır: `site::set_second_step_required`, `secrets::configure`, `secrets::seal_stored`, `site::load`, `alerts::configure`, `operations::configure`, `router.set_gate(site::gate)`, bütün `add_*_routes`, sonra `critical::check_routes` ve `router.set_guard(critical::guard)`, ve dört thread (`operations::run`, `alerts::run`, `site::run_status`, `notify::run_telegram`).
- `auth/routes.cpp`: `legal`, `pre_register`, `pre_register_google`, `pre_registration_state`, `turned_away`, `close_request`, `is_local` kullanır.
- `billing/billing.cpp`: `legal`, `notify::tell/clear/settings_of`, `alerts::raise/tell` kullanır.
- Birçok modül `site::settings()` ve `site::load()` çağırır. `storage/routes.cpp` `site::gate` çağırır. `metrics/metrics.cpp` `is_local` kullanır. `rooms/remote_data.cpp` ve `data/leases.cpp` uyarı yükseltir.

O kimi çağırır: `auth` (kullanıcılar, parolalar, `request_user`), `billing` (`give_plan`, `cancel_plan`), `rooms::network` ve `network` (gossip, homes, regions, imzalı çağrılar), `mail`, `db`, `scylla`, `storage` (sahnelerin dosyaları dosya deposundadır), `http` (router, limiter, istek sayaçları, `parse_range`), `games`, `loops`, `players` ve libcurl ile dış dünya.

## Dosyalar, içerik, bağlantılar

| Dosya | Ne tutar | Nerede |
|---|---|---|
| `include/ansekai/site/alerts.hpp` | uyarıların genel yüzü: `configure`, `raise`, `clear`, `tell`, `started`, `stopping`, `run`, `add_routes` | [bölüm 1](part-1.md#includeansekaisitealertshpp--uyarı-modülünün-genel-yüzü) |
| `include/ansekai/site/legal.hpp` | `kTermsVersion`, `accepted_terms`, `record_acceptance` | [bölüm 1](part-1.md#includeansekaisitelegalhpp--şartların-kabulü) |
| `include/ansekai/site/notify.hpp` | olay adı sabitleri, `settings_of`, `tell`, `clear`, `run_telegram`, `add_routes` | [bölüm 1](part-1.md#includeansekaisitenotifyhpp--geliştiriciler-için-bildirimler) |
| `include/ansekai/site/operations.hpp` | Operations'ın `configure`, `run`, `add_routes` | [bölüm 1](part-1.md#includeansekaisiteoperationshpp--operations-admin-sayfası) |
| `include/ansekai/site/site.hpp` | `struct Settings` ve site için bildirilen tüm fonksiyonlar | [bölüm 1](part-1.md#includeansekaisitesitehpp--sunucunun-ayarları-ve-site-apisinin-geri-kalanı) |
| `src/site/legal.cpp` | şart yardımcılarının gövdeleri | [bölüm 1](part-1.md#srcsitelegalcpp--yasal-yardımcıların-gövdeleri) |
| `src/site/observe.cpp` | `GET /api/admin/observe` | [bölüm 1](part-1.md#srcsiteobservecpp--admin-gözlem-sayfası) |
| `src/site/numbers.cpp` | sayı şeridi, `count_numbers`, `admin_games` | [bölüm 1](part-1.md#srcsitenumberscpp--ana-sayfanın-canlı-sayıları) |
| `include/ansekai/site/hero.hpp`, `src/site/hero.cpp` | ana sayfanın başlığının arkasındaki sahneler: `read`, `load`, `shown`, dosyalarının yüklenmesi ve verilmesi | [bölüm 1](part-1.md#includeansekaisiteherohpp-ve-srcsiteherocpp-ana-sayfanın-başlığının-arkasındaki-sahneler) |
| `src/site/docs.cpp` | veritabanındaki doküman sayfaları, sekiz route | [bölüm 1](part-1.md#srcsitedocscpp--veritabanında-saklanan-doküman-sayfaları) |
| `include/ansekai/site/docs_search.hpp`, `src/site/docs_search.cpp` | dokümanlarda arama: `parts_of`, `below`, `Index`, `current` | [bölüm 1](part-1.md#srcsitedocs_searchcpp--dokümanlarda-arama) |
| `src/site/notify.cpp` | geliştirici bildirimleri ve Telegram botu | [bölüm 1](part-1.md#srcsitenotifycpp--bildirimler-ve-telegram-botu) |
| `src/site/alerts.cpp` | sunucu sorunları admin'lere, `/api/health` | [bölüm 1](part-1.md#srcsitealertscpp--sunucuların-sorunları-adminlere) |
| `include/ansekai/site/secrets.hpp`, `src/site/secrets.cpp` | `site_settings` sırlarının, `network_members.secret` ve admin doğrulayıcı sırlarının AES-256-GCM ile kilitlenmesi (`configure`, `seal`, `open`, `seal_alerts`, `open_alerts`, `seal_stored`) ve ondan tek bir amaç için yapılan anahtarlar (`derived`) | [bölüm 1](part-1.md#includeansekaisitesecretshpp-ve-srcsitesecretscpp--sırlar-veritabanında-kilitli) |
| `include/ansekai/site/aws.hpp`, `src/site/aws.cpp` | `Key`, `Call`, `signed_headers`: Signature Version 4 ile imzalanan AWS çağrıları, Cost Explorer ve Amazon SES için | [bölüm 2](part-2.md#includeansekaisiteawshpp-ve-srcsiteawscpp-aws-çağrılarının-imzası) |
| `include/ansekai/site/critical.hpp`, `src/site/critical.cpp` | admin tarafını açmak, sözleriyle birlikte kritik işlerin tablosu ve kodları gelene kadar onları tutan guard: `describe`, `in_quotes`, `check_routes`, `guard`, `locked_state`, `add_routes`, `renew_code` | [bölüm 2](part-2.md#includeansekaisitecriticalhpp-ve-srcsitecriticalcpp-admin-tarafının-kapısı) |
| `src/site/operations.cpp` | mağaza sürümleri, AWS maliyetleri, sunucu listesi | [bölüm 2](part-2.md#srcsiteoperationscpp--operations-sayfası-mağaza-sürümleri-aws-maliyetleri-sunucular) |
| `src/site/plan_requests.cpp` | hesaplar yöneticiden plan ister | [bölüm 2](part-2.md#srcsiteplan_requestscpp--hesaplar-yöneticiden-plan-ister) |
| `src/site/pre_registrations.cpp` | kayıt bekleme listesi | [bölüm 2](part-2.md#srcsitepre_registrationscpp--bekleme-listesi) |
| `src/site/site.cpp` | bellekteki ayarlar, gate, kurulum sihirbazı, admin ayarları | [bölüm 2](part-2.md#srcsitesitecpp--bellekteki-ayarlar-gate-kurulum-ve-yönetici-ayarları) |
| `src/site/status.cpp` | durum sayfası ve dakikalık kontrol | [bölüm 2](part-2.md#srcsitestatuscpp--durum-sayfası-ve-dakikalık-kontrol) |
| `src/site/users.cpp` | hesap listesi, askıya alma, hediye, plan iptali | [bölüm 2](part-2.md#srcsiteuserscpp--yönetici-tarafında-hesaplar) |

Bölüm 1'de ayrıca: [ayarlar, sabitler ve sınırlar](part-1.md#ayarlar-sabitler-ve-sınırlar), [ısıran şeyler](part-1.md#isıran-şeyler-dikkat-edilecekler), [nasıl değiştirilir](part-1.md#nasıl-değiştirilir). Bölüm 2'de de aynı üçü var: [sınırlar](part-2.md#ayarlar-sabitler-ve-sınırlar), [ısıran şeyler](part-2.md#isıran-şeyler), [nasıl değiştirilir](part-2.md#nasıl-değiştirilir).

Bu modülde CSS dosyası yoktur.

## Temel kavramlar

- **Ayarların bellek kopyası.** `site_settings` tablosunda tek satır var. `site::load(database)` onu bir `shared_ptr<const Settings>` içine kopyalar. Okuyanlar `site::settings()` çağırır. Tabloya yazdıktan sonra mutlaka `load` çağırmalısın.
- **Gizli admin yolu.** Admin route'ları, istek `X-Ansekai-Admin` başlığında gizli yolu taşımıyorsa ve kullanıcı admin değilse 404 döner (asla 401/403 değil). Kontrol `admin_of(request)` ile yapılır. İkinci adımı olmayan admin, TOTP kurana kadar yine 404 alır; kurulum route'ları için onu yine içeri alan tek kontrol `admin_before_second_step`'tir.
- **Açık admin tarafı.** `admin_of` ayrıca bu oturumun admin tarafını açmış olmasını ister: parola, uygulamanın bir kodu ve postayla gelen bir kodla, 8 saatliğine. O zamana kadar neyin verileceğini söyleyen `GET /api/admin/state` dışında her yer 404'tür.
- **Kritik işler.** `critical.cpp` içindeki tek bir tablo admin tarafının her POST route'unu içerir. Kritik olan üçünü yeniden sorar ve kodu yalnız bu isteği açar.
- **Gate.** `site::gate` router'a bağlıdır. Hiçbir handler çalışmadan önce flood limitini, siteler arası çerez engelini, node kurallarını ve "özel site" kurallarını uygular.
- **Local.** Bir istek ancak loopback'ten geliyorsa ve frontend kendi gizli anahtarıyla kendini kanıtladıysa "local"dir (`is_local`). Kurulum sihirbazı buna, `ANSEKAI_SETUP_TOKEN` ayarlıysa `install.sh`'ın kurulum koduna da ihtiyaç duyar.
- **Uyarının yaşam döngüsü.** `raise` (başlar), `clear` (biter), `tell` (bir kez). Node'lar bunları main'e yollar; main admin'lere hemen, sonra 30 dakikada bir, bitince bir kez söyler.
- **Bildirim kanalları.** Her geliştirici her olay için e-posta ve Telegram seçer (`balance_low`, `spend_fast`, `topup`, `regions_stopped`, `game_stopped`). `once` ile `clear` birlikte, durum bitene kadar olayı susturur.
- **Sahne.** Ana sayfanın başlığının arkasındaki bir resim ve videosu. Liste `site_settings.hero` içindedir; eklenenlerin dosyaları `hero_files` satırlarıdır, baytları `site` bucket'ındadır.
- **Durum dakikaları.** Main her bölgeyi dakikada bir kontrol eder ve `status_days` ile `incidents` tablolarına yazar.
- **Bloklayan route'lar.** Çoğu handler `RouteMode::Blocking`'dir: veritabanı ve curl kullanabilir.

## Yeni gelen için okuma sırası

1. Bu sayfa.
2. [`ARCHITECTURE.tr.md`](../../../backend/src/site/ARCHITECTURE.tr.md): parçaları ve akışları görmek için.
3. [Bölüm 2](part-2.md), `site.cpp` kısmı: ayarlar, `admin_of`, `gate`. Diğer her şey bunlara dayanır.
4. [Bölüm 1](part-1.md), `site.hpp` (`Settings` struct'ı) ve `alerts.cpp`.
5. [Bölüm 1](part-1.md), `notify.cpp`, `docs.cpp`, `docs_search.cpp`, `numbers.cpp`, `hero.cpp`, `observe.cpp`, `legal.cpp`.
6. [Bölüm 2](part-2.md), `status.cpp`, `users.cpp`, `pre_registrations.cpp`, `plan_requests.cpp`.
7. [Bölüm 2](part-2.md), en son `operations.cpp`; en uzunu ve en ayrık olanı.
8. Bir şeyi değiştirmeden önce iki bölümün "ısıran şeyler" ve "nasıl değiştirilir" kısımları.
