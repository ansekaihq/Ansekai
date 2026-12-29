# backend-jams: modül dizini

## Bu modül nedir

Ansekai bir oyun backend'idir. Bu modül, sahibinin **game jam**'lere destek olmasını sağlar: birine katılan, bitene kadar bir oyunluk fazladan yer alır ve o yerdeki oyun jam'in limitlerini alır. Örneğin ücretsiz planda beş loop ve saniyede 32 tick'lik odalar. Planın kendisi değişmez. Admin jam'leri panelden ekler ve değiştirir, tek bir jam için koda hiçbir şey yazılmaz.

Sözlük: "main" hesapların olduğu sunucudur, "node" başka bir bölgede oyunları çalıştırır. "Loop" zamanlayıcılı bir betik, "room" (oda) canlı oyun oturumudur. itch.io, pek çok jam'in yapıldığı sitedir.

## Dosyalar

| Dosya | Ne tutar | Nerede |
|---|---|---|
| `include/ansekai/jams/jams.hpp`, `src/jams/jams.cpp` | yerler, planın üstündeki limitler, `settle`, main'in thread'i | [jams](part-1.md#limitler-ve-yerler) |
| `include/ansekai/jams/codes.hpp` | bir jam'in kodu ve linkteki adı | [kodlar](part-1.md#kodlar) |
| `include/ansekai/jams/gifts.hpp`, `src/jams/gifts.cpp` | bir jam'in katılımcılarına hediyeler: plan ya da bakiye, ve nasıl dağıtıldıkları | [hediyeler](part-1.md#hediyeler) |
| `include/ansekai/jams/itch.hpp`, `src/jams/itch.cpp` | itch.io'ya sorulanlar | [itch](part-1.md#itchio) |
| `src/jams/routes.cpp` | route'lar | [route'lar](part-1.md#routelar) |

Tasarım: [ARCHITECTURE.tr.md](../../../backend/src/jams/ARCHITECTURE.tr.md). Tablolar: [backend-migrations](../backend-migrations/README.md) içinde `202_jams.sql` ve `207_jam_gifts.sql`.

## Ana kavramlar

- **Yer**: hesabın içinde olduğu, süren her jam bir oyunluk bir yer verir. Hangi oyun olacağına sahibi karar verir, açarken ya da sonra oyunun ayarlarında. O oyun plana sayılmaz.
- **Ek limitler**: `games.extra_limits`, bir oyunun jam'inin eklediği ve bittiği saniye. Odalar ve loop'lar planla bunun yüksek olanını alır. Birden çok jam'in limitleri asla birleşmez.
- **Settle**: her oyunun alması gerekeni elindekiyle karşılaştır, sadece farkı yaz.
- **Giriş yolu**: jam'in kodu. Düzenleyenin jam'in sayfasına koyduğu linkin içindedir, en çok kaç kişinin gireceğini yer sayısı söyler. Onunla yeni hesap açan hemen jam'dedir, hesabı olan Join'e basar.
- **Hediye**: bir jam'in katılımcılarına birkaç aylık plan ya da bakiye. İstek onu yazar, thread dağıtır, her hediye ve hesap için bir kaynak da kimsenin iki kez almamasını sağlar.
