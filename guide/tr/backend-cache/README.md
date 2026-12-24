# backend-cache: modül dizini

## Nedir, basitçe

Ansekai, oyunlar için bir backend'dir. Oyun geliştiricisi panelde bir "oyun" oluşturur, oyunun oyuncuları Ansekai sunucusuyla konuşur. Kullanılan kelimeler:

- **main**: merkezi Ansekai sunucusu. **node**: filodaki tek bir sunucu. **home**: bir oyunun çalıştığı yer. Bu önbellek süreç başınadır, yani her node'un kendi önbelleği vardır.
- **Tsunagi**: Ansekai'nin üstüne kurulduğu io_uring ağ motoru. **Kura**: Tsunagi üstündeki nesne deposu.
- **plugin**: sunucuda kum havuzunda (sandbox) çalışan Luau betiği. **room**: birlikte oynayan oyuncu grubu.

`backend-cache` modülü küçük bir **key/value önbelleğidir**. Oyun istemcisi ya da plugin bir isim altına JSON değer yazar, istersen bir yaşam süresi (TTL) verir, sonra geri okur. Sayaçlar, kısa ömürlü token'lar, skor tablosu özetleri için düşünülmüştür.

**Hibrittir**: her key, oyunun seçtiği bir katmanda durur.

- `Memory`: hızlı ve küçük. Hesabın planı node belleğinin bir kısmını garanti eder.
- `Disk`: daha büyük ve yavaş. Bir Kura deposunda durur. Baytları hesabın bulut kayıtlarından (cloud saves) sayılır.

Önbellek yeniden başlatmadan sonra yaşamaz. Veritabanı değil, önbellektir.

## Sistemdeki yeri

```
oyuncular / SDK'lar --HTTP veya soket--> players/routes.cpp --\
                                                               +--> cache::client_call --> cache::get/set/increment/remove
HTTP POST /api/cache/*  ------------> cache/routes.cpp -------/                                |
Luau plugin'leri (plugins/vm.cpp) --------------------------------------------------------------+
panel (/api/game/cache*) --> cache/routes.cpp                                                   v
main.cpp thread --> cache::run                                                    Kura deposu (disk) + bellek tabloları
usage/accounts.cpp --> disk_bytes, make_room       rooms::watch <-- cache_changed
network/homes.cpp, games/routes.cpp --> drop_game        players/players.cpp --> drop_player
```

Çağırdıkları: Kura (`core/disk.hpp` ile), `rooms/watch.hpp` (`cache_changed`), `players/*` (oyuncuyu tanıma), `usage/*` (ölçüm, plan limitleri), `games/*` (modül ayarları), veritabanı (hesabı ve planı bulmak için).

## Dosyalar

| Dosya | İçinde ne var | Nerede |
|---|---|---|
| `backend/include/ansekai/cache/cache.hpp` | limitler, `Tier`, `Key`, `Entry`, `Owner`, `Write`, `Result`, `Usage`, depo fonksiyon bildirimleri | [part-1](part-1.md) (cache.hpp başlığı) |
| `backend/include/ansekai/cache/routes.hpp` | `add_routes`, `owner_of`, `expiry_json`, `client_call` | [part-1](part-1.md) (routes.hpp başlığı) |
| `backend/src/cache/cache.cpp` | depo: tablolar, tahliye, okuma ve yazma yolları, `open`, `run` | [part-1](part-1.md) (cache.cpp başlığı) |
| `backend/src/cache/routes.cpp` | istemci ve panel HTTP rotaları, limit sorgusu | [part-1](part-1.md) (routes.cpp başlığı) |

Her şey tek bir bölüm dosyasında: [part-1.md](part-1.md). Modül tasarımı için [ARCHITECTURE.tr.md](../../../backend/src/cache/ARCHITECTURE.tr.md) dosyasına bak.

## Ana kavramlar

- **Tier**: key başına `Memory` veya `Disk`.
- **Owner**: yazmanın sayıldığı hesap ve plan limitleri.
- **Stripe**: key hash'ine göre 64 mutex; aynı key'e yazmalar sırayla çalışır.
- **Tahliye (eviction)**: yer bitince eski key'ler atılır. Bellekte payını aşan hesapların, iki katmandan birindeki en eski key'i, yoksa yazan hesabın kendi en eskisi; diskte hesabın (ya da oyunun) en eskisi. Bir oyuncunun bir oyunda 1000 key'i olur.
- **Shared key**: player boş, oyun geneli. İstemci okur, yalnız sunucu kodu yazar.
- **Sweep**: kendi thread'i (`run`) süresi dolan key'leri siler, giden key'lerin nesnelerini siler, ara sıra disk deposunu sıkıştırır.
- **Sıralar**: her hesabın, oyunun ve oyuncunun, son kullanılandan başlayan bir key listesi vardır. Birinin en eski key'i kendi listesinin sonundadır, ötekiler ne tutarsa tutsun.

## Yeni gelen için okuma sırası

1. [part-1.md](part-1.md) başı (nedir, akış, veri yapıları).
2. `cache.hpp` bölümü: tipler ve limitler.
3. `routes.cpp` bölümü: çağrı nasıl girer, hangi hatalar çıkar.
4. `cache.cpp` bölümü: `store_value`, `oldest_lent`, `set`, `increment`, `take_out`, `run`.
5. Bölümün sonundaki "Dikkat edilecek tuzaklar" ve "Nasıl değiştirilir".
6. Kilitler, hatalar ve testler için [ARCHITECTURE.tr.md](../../../backend/src/cache/ARCHITECTURE.tr.md).
