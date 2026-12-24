# logs mimarisi

Her sembolün ayrıntılı anlatımı: [guide/tr/backend-logs/part-1.md](../../../guide/tr/backend-logs/part-1.md). İngilizcesi: [ARCHITECTURE.md](ARCHITECTURE.md).

Terimler: **Ansekai** oyun backend'idir. **plugin** bir hook'ta veya zamanlayıcıda çalışan Luau scriptidir, **loop** tekrar tekrar çalışan scripttir, **room** bir template'ten yapılan canlı maçtır. **ScyllaDB** isteğe bağlı çoğaltılmış veritabanıdır. `db::Database` PostgreSQL sarmalayıcısıdır.

## Parçalar

Dosyalar: `backend/include/ansekai/logs/logs.hpp` (genel API) ve `backend/src/logs/logs.cpp`.

- Genel: `struct Line {game_id, name, failed, message}`, `write`, `recent`, `sweep`.
- Anonim namespace içinde özel yardımcılar: `day_of`, `table_of`, `name_column`, `iso_time`. `readable`, `core/text.hpp`'den gelir.
- Sabitler: `kKeptLines` = 500, `kShownLines` = 100, `kDaysBack` = 30.
- Sınıf yok, durum yok. Her fonksiyon durumsuzdur.

Çağıranlar: `src/loops/loops.cpp`, `src/plugins/routes.cpp`, `src/rooms/network.cpp`, `src/rooms/rooms.cpp` (yazar); `src/rooms/routes.cpp`, `src/mcp/mcp.cpp` ve ilk üçü (okur); `src/main.cpp` (`sweep`). Şunları çağırır: `ansekai::scylla::enabled`, `ansekai::scylla::query`, `Database::query`.

## Veri akışları

Yazma:
```
çağıran -> write(db, source, lines)
            satırları kopyala; readable(name), readable(message)
            scylla::enabled()?
              evet: her satır için INSERT INTO game_logs (...now()...)  -> bir insert bile başarısızsa false
              hayır: her satır için INSERT INTO <tablo> ... SELECT id ... FROM games WHERE id=$1
                     dokunulan her oyun için: en yeni 500'den eski satırları sil
                     -> true döner
```
Okuma:
```
recent(db, source, game)
   scylla: back = 0..29, 100 satıra kadar: SELECT ... WHERE (game,source,day) LIMIT eksik
   pg    : SELECT ... ORDER BY id DESC LIMIT 100
   -> JSON dizisi [{name, failed, message, at}] en yeni önce
```
Sweep: `main.cpp` tick adımı "old logs" `sweep`'i çağırır; o da `plugin_logs`, `loop_logs`, `room_logs`, `cheat_logs` tablolarından 30 günden eski satırları siler.

## Durum ve nerede durur

- Bu modülde bellekte durum yok. Room'lar bekleyen satırları kendi `logs_` ve `cheats_` vektörlerinde (`rooms.cpp`) tutar ve `write` ile boşaltır.
- ScyllaDB tablosu `game_logs` (`backend/cql/002_logs.cql`): anahtar `((game, source, day), at)`, TTL 30 gün.
- PostgreSQL tabloları `plugin_logs`, `loop_logs`, `room_logs`, `cheat_logs` (migration 015, 016, 038, 156).
- Dosya yok.

## Thread'ler ve kilitler

Modül hiç kilit almaz. Çağıranın verdiği bağlantıyı kullanır (`main.cpp` `db::thread_connection()` verir). Room'lar `write` çağırırken log mutex'ini tutmamalıdır; önce satırları alır (`take_logs`, `take_cheats`), sonra yazar.

## Nasıl bozulur, nasıl toparlanır

- ScyllaDB kapalı: `scylla::query` değer vermez, `write` devam eder ve false döner; satırlar kaybolur. `recent` ilk başarısız okumada durur, elindekini verir.
- PostgreSQL hataları: `database.query` fırlatabilir; çağıranlar try/catch ile sarar. Insert ve kırpma ayrı sorgulardır; çökme sadece kırpmayı geciktirir.
- Kötü baytlar: `readable` değiştirir, bu yüzden bir satır asla reddedilip sonsuza kadar yeniden denenmez.
- Susmuş bir oyunu `sweep` temizler.

## Güvenlik sınırları

- `source` SQL metnine yapıştırılır ama sadece `table_of` ve `name_column` üzerinden; bunlar sabit isim döndürür (bilinmeyen plugin sayılır). Tüm değerler parametre olarak gider. ScyllaDB okumasındaki LIMIT hesaplanmış bir sayıdır.
- `write` çağıranın kim olduğunu veya mesaj boyutunu kontrol etmez; bunu çağıranlar yapar.
- PostgreSQL'de silinmiş oyunun satırları atılır (`FROM games WHERE id`). ScyllaDB'de yazılır ve 30 günde silinir.
- `ansekai::scylla::Uuid`'e verilen `game_id` (belirsiz: bozuk UUID'de ne olur; `scylla.cpp`'ye bakın).

## Performans sınırları

- Okumada 100 satır, PostgreSQL'de oyun ve kaynak başına 500 satır tutulur.
- `write` satır başına bir sorgu, oyun başına bir kırpma sorgusudur.
- ScyllaDB'de `recent`, sessiz bir oyun için en çok 30 ardışık okuma yapar. Sık çalışan yollara koymayın.
- `readable` çöp veride metni 3 kata kadar büyütür.

## Testler

Bu modülün birim test dosyası yok. e2e ile kapsanır: `backend/tests/e2e/server_code.py` (plugin ve loop logları, failed satırlar, kötü baytlar ve yarım harf için yerine koyma işareti, log hız sınırı, dört tablodaki eski satır temizliği) ve `backend/tests/e2e/worlds.py` (oyun silinince cheat_logs'un gitmesi).

## Nasıl eklenir veya değiştirilir

1. Yeni kaynak: sıradaki numarayla yeni migration (`plugin_logs` sütunlarıyla); `table_of`, `name_column` ve `sweep` listesine ekleyin. ScyllaDB'de değişiklik gerekmez.
2. Saklama süresi: `kDaysBack`'i ve yeni bir CQL dosyasında TTL'i değiştirin (`002_logs.cql` düzenlenmez).
3. Sayılar: `kShownLines` veya `kKeptLines`.
4. Satıra yeni alan: `Line`'a ekleyin, yeni migration ve CQL `ALTER`, INSERT, SELECT ve `recent` içindeki JSON'u genişletin, her çağıranda doldurun.
5. Daha sıkı temizleme: `readable`'ı değiştirin; çıktı geçerli UTF-8 ve `\0` içermeyen olarak kalmalı.
6. Var olan migration'ı asla düzenlemeyin.
