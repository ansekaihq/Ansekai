# backend-loops: modül indeksi

## Bu modül nedir

Ansekai bir oyun backend'idir. **Loop** (döngü), sunucunun saniyede sabit sayıda kez tekrar tekrar çalıştırdığı bir Luau kod parçasıdır (Luau, oyun kodu için kullanılan küçük betik dilidir; **Kumi** onun görsel halidir, geliştirici metin yazmak yerine graf çizer). Bu sayıya **tick rate** denir. Tek bir çalışma bir **tick**'tir. Örnek: "her saniye günlük görevleri sıfırla".

Bu modül **loop host**'udur. Çalışan her loop'un zamanını tutar, her tick'i küçük bir thread pool'da çalıştırır, bir oyunun ne kadar CPU harcayacağını sınırlar, log satırlarını toplar ve `/api/game/loops` altındaki admin panel route'larını sunar. Tek kaynak dosyası `loops.cpp`, tek genel header'ı `loops.hpp`.

## Sistemde nerede durur

Kullanılan kelimeler: **main** = ana sunucu. **plugin** = sandbox içinde çalışan Luau kodu; loop aynı VM'i kullanır (`plugins::LoopMachine`). **plan** = oyun sahibinin aboneliği (en çok loop, en yüksek tick hızı, CPU bütçesi). **Tsunagi** = HTTP sunucusunun altındaki io_uring ağ motoru. **Kura** = nesne deposu (burada kullanılmaz).

Loops'u kim çağırır:
- Admin paneli, HTTP route'ları üzerinden (`add_routes`).
- `main.cpp`: `add_routes`, açılışta `resume`, periyodik görevde `meter_memory` ve `flush_logs`, sunucu dururken yine `flush_logs`.
- `billing/billing.cpp`, `games/routes.cpp`, `network/homes.cpp`, `site/site.cpp`: `apply_plan`.
- `games/limit.cpp`, `usage/spend.cpp`, `games/routes.cpp`, `network/homes.cpp`: `stop_game`. `network/homes.cpp` ve `site/users.cpp`: `stop_games_of`.
- `usage/usage.cpp`: `live`.

Loops neyi çağırır: `plugins` (Luau derle ve çalıştır, derlenmiş kodun cache'i), `db` (transaction, `loops` ve `loop_versions` tabloları), `players` (oyunun plugin erişimi), `realtime` (mesajları commit'e kadar tut), `usage` (ölçüm, CPU scope, overage limit), `metrics`, `logs` (log satırlarını sakla), `kumi` (graf oku/yaz), `rooms` (`stop_game`), `auth` ve `games` (kim çağırabilir), `core::ThreadPool`, `core::Allowance`.

Oyun istemcileri loop'ları hiç çağırmaz. Etkisini veri ve realtime üzerinden görürler.

## Dosya tablosu

| Dosya | Ne tutar | Nerede okunur |
|---|---|---|
| `backend/include/ansekai/loops/loops.hpp` | Genel API: `add_routes`, `resume`, `apply_plan`, `stop_game`, `stop_games_of`, `Live`, `live`, `meter_memory`, `flush_logs` | [part-1, Dosyalar](part-1.md#dosyalar) |
| `backend/src/loops/loops.cpp` | `Instance`, `Budget`, `Host` (zamanlayıcı, pool işleri, bütçe, loglar), yardımcılar, panel route'ları, genel fonksiyonlar | [part-1, Dosyalar](part-1.md#dosyalar) |
| Sabitler ve limitler | `kMaxSourceSize`, `kMaxLoopsInGame`, `kMaxTickRate`, `kMaxStrikes`, ... | [part-1, Ayarlar](part-1.md#ayarlar-sabitler-ve-limitler) |
| Tuzaklar | busy bayrağı, bütçe, kaçan tick'ler | [part-1, Dikkat edilecek tuzaklar](part-1.md#dikkat-edilecek-tuzaklar) |
| Tarifler | route ekle, limit değiştir, ... | [part-1, Nasıl değiştirilir](part-1.md#nasıl-değiştirilir) |
| Tüm tasarım | diyagramlar, thread'ler, hata, testler | [ARCHITECTURE.tr.md](../../../backend/src/loops/ARCHITECTURE.tr.md) |

Kaynak: [loops.cpp](../../../backend/src/loops/loops.cpp), [loops.hpp](../../../backend/include/ansekai/loops/loops.hpp).

## Temel kavramlar

- **Instance**: bellekte çalışan tek bir loop.
- **Host**: tek motor (fonksiyon içi static); bir zamanlayıcı thread'i ve 4 thread'lik bir pool'u var, bir oyun en çok 2'sini alır.
- **Faz**: "start" (bir kez), "tick" (tekrar tekrar), "stop" (sonda bir kez).
- **Bütçe**: bir oyunun tamamının saniyede harcayabileceği CPU mikrosaniyesi, planından gelir. Bütçe aşılırsa tick atlanır, ertelenmez.
- **Thread'lerdeki zaman**: her oyun için bütçesinin on katı olan bir `core::Allowance`; veritabanı beklemeleri orada sayılır. Aşılırsa tick yine atlanır.
- **Strike**: üst üste çökme; 5 tanesi loop'u durdurur. Bellek bitmesi hemen durdurur.
- **Adım başına transaction**: kod veriye ilk dokunduğunda açılır; başarıda commit, aksi halde geri alınır. Realtime mesajlar commit'e kadar tutulur.
- **Sürümler**: publish `loop_versions` tablosuna satır yazar (son 30 tutulur). Save sadece metni saklar, canlı olmaz.
- **Test**: editördeki metni gerçek veride bir kez çalıştırır ve tüm değişiklikleri geri alır.

## Yeni biri için okuma sırası

1. Bu sayfa.
2. [part-1: baştan sona nasıl çalışır](part-1.md#baştan-sona-nasıl-çalışır).
3. Thread'ler, kilitler ve hata için [ARCHITECTURE.tr.md](../../../backend/src/loops/ARCHITECTURE.tr.md).
4. [part-1: Dosyalar](part-1.md#dosyalar), kaynak sırasıyla, yanında `loops.cpp` açıkken.
5. [Dikkat edilecek tuzaklar](part-1.md#dikkat-edilecek-tuzaklar) ve [Nasıl değiştirilir](part-1.md#nasıl-değiştirilir).
