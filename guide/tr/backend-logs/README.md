# backend-logs: log tutucu

## Bu modül nedir

**Ansekai** bir oyun backend'idir: oyun stüdyolarının hesap, oda, script ve veri için kullandığı bir sunucu. Oyun geliştiricileri **plugin** (bir hook'ta veya zamanlayıcıda çalışan Luau scripti), **loop** (tekrar tekrar çalışan script) ve **room** (bir oda **template**'inden yapılan canlı maç) yazar. Bu kod bir satır yazdırınca veya çökünce birinin bunu okuyabilmesi gerekir. `backend-logs` bu satırları oyun başına saklayan ve en yenilerini admin paneline ve MCP aracına geri veren küçük modüldür.

Bir header (`logs.hpp`) ve bir kaynak dosyası (`logs.cpp`) var. Üç genel fonksiyon: `write`, `recent`, `sweep`; bir struct: `Line`. Dördüncü bir kaynak olan `cheat`, hile karşıtı raporları saklar (her satır bir JSON metni).

## Sistemde yeri

```
 YAZAN çağıranlar                        OKUYAN çağıranlar
 src/loops/loops.cpp        --\        /-- src/loops/loops.cpp   (panel)
 src/plugins/routes.cpp     ---+      +--- src/plugins/routes.cpp
 src/rooms/network.cpp      ---+      +--- src/rooms/routes.cpp ("room", "cheat")
 src/rooms/rooms.cpp        --/  |    |    src/mcp/mcp.cpp  (uzak MCP)
                                v    |
                         ansekai::logs (write / recent / sweep) <-- src/main.cpp tick: sweep
                                |
              +-----------------+------------------+
              v                                    v
   ansekai::scylla (açıksa ScyllaDB)        db::Database (PostgreSQL, 4 tablo)
```

Sadece iki şeyi çağırır: `ansekai::scylla` (isteğe bağlı çoğaltılmış veritabanı, `game_logs` tablosu) ve `db::Database` (PostgreSQL sarmalayıcısı).

## Dosyalar

| Dosya | Ne tutar | Nerede okunur |
|---|---|---|
| `backend/include/ansekai/logs/logs.hpp` | `Line`, `write`, `recent`, `sweep` | [part-1](part-1.md#backendincludeansekailogslogshpp--herkese-açık-arayüz) |
| `backend/src/logs/logs.cpp` | sabitler, iki depolama yolu | [part-1](part-1.md#backendsrclogslogscpp--gerçekleştirim) |
| sabitler ve sınırlar | `kKeptLines` 500, `kShownLines` 100, `kDaysBack` 30 | [part-1](part-1.md#ayarlar-sabitler-ve-sınırlar) |
| tuzaklar | atomik olmayan kırpma, ScyllaDB kayıpları | [part-1](part-1.md#isıran-şeyler) |
| tarifler | kaynak ekleme, saklama süresi | [part-1](part-1.md#nasıl-değiştirilir) |

Modülün mimarisi: [ARCHITECTURE.tr.md](../../../backend/src/logs/ARCHITECTURE.tr.md).

## Temel kavramlar

- **Source**: `plugin`, `loop`, `room` veya `cheat`. PostgreSQL tablosunu seçer, ScyllaDB'de bir sütundur.
- **İki depolama yolu**: ScyllaDB (30 gün TTL) veya PostgreSQL (oyun ve kaynak başına en yeni 500 satır, ayrıca 30 günlük temizlik).
- **`readable`** (`core/text.cpp` içinde): geçersiz UTF-8 baytlarını ve sıfır baytını yerine koyma işaretiyle değiştirir; böylece veritabanı hiçbir satırı reddetmez.
- `recent` en yeniden eskiye, en çok 100 satır verir.
- Loglar "yardımdır, veri değil": ScyllaDB hata verirse satırlar atılır ve `write` false döner.

## Okuma sırası

1. Bu README.
2. [part-1](part-1.md): önce header, sonra `logs.cpp` baştan sona.
3. Akışlar, kilitler ve tarifler için [ARCHITECTURE.tr.md](../../../backend/src/logs/ARCHITECTURE.tr.md).
