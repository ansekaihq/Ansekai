# backend-wire: modül dizini

## Bu modül nedir

Ansekai bir oyun backend'idir. Oyuncular bir **oda**ya (ortak durumu olan canlı bir maç) girer. **Plugin**, oda için sunucuda çalışan bir Luau betiğidir. Odalar ve oyun istemcileri birbirine mesaj yollar. Mesajlar JSON olabilir ama JSON büyüktür. Bu yüzden Ansekai'de küçük bir **ikili biçim** de var, adı **wire** biçimi. Bu modül onu yazan ve okuyan koddur.

Modül küçük: bir başlık dosyası ve bir kaynak dosyası, ad alanı `ansekai::wire`. Durumu, thread'i, veritabanı, ağı ve dosyası yok. Sadece değerleri bayta, baytları değere çevirir.

Her değer bir baytla başlar: **tag**. Tag değerin türünü söyler: boş, bool, tam sayı, ondalık sayı, metin, liste, harita veya 3B vektör. Tam sayılar **varint** olarak saklanır, yani küçük sayılar az bayt tutar. Bir vektör, tag hariç 12 bayttır.

## Nerede durur

```
 oyun istemcisi <--- bayt ---> rooms.cpp / sync.cpp / replica.cpp ---- kullanır ---> wire (Writer, Reader, to_json)
```

Kim çağırır (grep ile kontrol edildi):
- `backend/src/rooms/rooms.cpp`: olay ve cevap yazar, çağrı ve hareket okur.
- `backend/src/rooms/sync.cpp`: sync paketlerini yazar.
- `backend/src/plugins/replica.cpp`: çoğaltılan oda durumunu yazar ve okur, `kMaxDepth` ve `to_json` kullanır.

Neyi çağırır: sadece standart kütüphane ve `nlohmann::json`. Ansekai içinde başka hiçbir şeyi çağırmaz.

Testler: `backend/tests/rooms_test.cpp` (gidiş-dönüş ve bozuk girdi) ve `backend/tests/fuzz/wire_fuzz.cpp` (fuzzer).

## Dosya haritası

| Dosya | Ne içerir | Nerede okunur |
|---|---|---|
| `backend/include/ansekai/wire/wire.hpp` | `Tag`, `kMaxDepth`, `Writer`, `Reader`, `to_json` ve `utf8` bildirimleri | [part-1.md](part-1.md#dosyalar) (başlık: genel arayüz) |
| `backend/src/wire/wire.cpp` | `kMaxWhole`, `kMaxCount` sınırları; `zigzag`, `unzigzag` yardımcıları; tüm `Writer` ve `Reader` metotları; `to_json`, `utf8` | [part-1.md](part-1.md#dosyalar) (başlık: gerçekleştirme) |

[part-1.md](part-1.md) içinde işe yarayan başlıklar: [bu bölüm nedir](part-1.md#bu-bölüm-nedir), [baştan sona nasıl çalışır](part-1.md#baştan-sona-nasıl-çalışır), [ayarlar ve sınırlar](part-1.md#ayarlar-sabitler-ve-sınırlar), [ısıran noktalar](part-1.md#ısıran-noktalar), [nasıl değiştirilir](part-1.md#nasıl-değiştirilir).

Daha derin tasarım notları: [ARCHITECTURE.tr.md](../../../backend/src/wire/ARCHITECTURE.tr.md).

## Temel kavramlar

- **Tag**: değerin ilk baytı. 0 ile 8 arası.
- **Varint**: tam sayıyı 7 bitlik gruplarla yazar; küçük sayı tek bayt tutar. En fazla 10 bayt.
- **Zigzag**: küçük negatif sayılar da küçük kalsın diye hile (-1 olur 1, 1 olur 2).
- **Harita anahtarı**: tag'i yoktur, sadece varint uzunluk ve bayt vardır.
- **Derinlik sınırı** (`kMaxDepth` = 32) ve **sayı sınırı** (`kMaxCount` = 1.048.576): sunucuyu kötü niyetli istemciden korur.
- **Reader baytlara güvenmez**: bayt kısa veya geçersizse her okuma `false` döner; çağıran paketi atar.
- **`skip` ve `json` farkı**: `skip` UTF-8 kontrol etmez, `json` eder.

## Yeni biri için okuma sırası

1. [part-1.md](part-1.md) içinde "Bu bölüm nedir" ve "Baştan sona nasıl çalışır".
2. Başlık bölümünde `Tag`, sonra `Writer`, sonra `Reader`.
3. Gerçekleştirme bölümünde `Writer::number`, `Reader::json`, `Reader::skip`.
4. "Isıran noktalar".
5. Hata, güvenlik ve test ayrıntıları için [ARCHITECTURE.tr.md](../../../backend/src/wire/ARCHITECTURE.tr.md).
6. Sonra `backend/tests/rooms_test.cpp` içindeki testler.
