# frontend-dashboard-game-loops

English version: [../../en/frontend-dashboard-game-loops/README.md](../../en/frontend-dashboard-game-loops/README.md)

## Bu modül nedir

**Ansekai** bir oyun backend'idir: geliştirici bir **oyun** (tek bir proje) açar, sunucu tarafını Ansekai çalıştırır. Backend, **Tsunagi** (io_uring ağ motoru) üzerine yazılmış bir C++ programıdır. Merkezi sunucuya **main** denir. Oyun işini yapan diğer sunuculara **node** denir.

**Loop**, bir **Luau** kod parçasıdır (Luau küçük bir betik dilidir). Sunucu bunun `tick` fonksiyonunu sabit bir hızda, yani **tick rate** (saniyedeki tick sayısı) ile tekrar tekrar çalıştırır. Loop'lar dünyalar, boss'lar ve kendi kendine hareket eden her şey içindir. Kod, **Kumi** (Ansekai'nin görsel betik sistemi) ile grafik olarak da çizilebilir. Grafik Luau'ya derlenir.

Bu modül loop'ların yalnızca **tarayıcı tarafıdır**. Oyun panelinin iki ekranıdır (Next.js / React, App Router):

- `/dashboard/games/<gameId>/loops`: loop listesi, log konsolu ve "New loop" penceresi.
- `/dashboard/games/<gameId>/loops/<loopId>`: tek bir loop'un düzenleyicisi (kod, publish, start, stop, test, sürümler, silme).

Kod klasörü: [frontend/src/app/dashboard/games/[gameId]/loops](../../../frontend/src/app/dashboard/games/%5BgameId%5D/loops/)

Burada backend mantığı yok. Sayfalar `/api/game/...` altındaki HTTP route'larını çağırır. `next.config.ts` içindeki bir rewrite `/api/:path*` isteklerini backend'e yollar, o yüzden loop'lar için Next.js API dosyası yoktur. Asıl iş `Ansekai/backend/src/loops/loops.cpp` içindedir ([backend-loops](../backend-loops/README.md)).

## Sistemdeki yeri

```
Tarayıcı (geliştirici)
   |  /dashboard/games/<gameId>/loops[/<loopId>] adresini açar
   v
Bu modül (Next.js sayfaları)
   |-- çağırır   getGame()            (@/lib/auth, sunucu tarafı, sadece liste sayfası)
   |-- kullanır  ScriptArea           (../script-area.tsx, kod / Kumi düzenleyicisi)
   |-- kullanır  loopStarter          (@/lib/starter-code)
   |-- kullanır  timeAgo, toneOf      (@/lib/format), ConfirmDialog
   |-- kullanır  game.module.css      (../game.module.css)
   |-- fetch     /api/game/loops, /api/game/loop, /api/game/loops/<eylem>
   v
Backend (main): loops.cpp  ->  Luau loop'larını çalıştırır
```

Bu modülü kim çağırır: kullanıcı iki adresten birini açınca Next.js router'ı. Oyun menüsü (`lib/modules.ts`, `loops` kaydı, `/loops` yolu) listeye bağlanır.

## Dosyalar

| Dosya | Ne içerir | Nerede okunur |
|---|---|---|
| `page.tsx` | Listenin server sayfası: başlık, `getGame` kontrolü, `LoopList` | [part-1](part-1.md#pagetsx--liste-routeunun-server-sayfası) |
| `loop-list.tsx` | `LoopList`: kartlar, start/stop, loglar, "New loop" penceresi, 2 sn yoklama | [part-1](part-1.md#loop-listtsx--loop-listesi-loglar-ve-new-loop-penceresi-client-component) |
| `loop-state.tsx` | `LoopStats`, `LoopSummary`, `LoopPlan` tipleri; `LoopState` rozeti; `monthlyCost`; `megabytes` | [part-1](part-1.md#loop-statetsx--paylaşılan-tipler-ve-küçük-yardımcılar) |
| `[loopId]/page.tsx` | Düzenleyici route'unun server sayfası, `LoopEditor` çizer | [part-1](part-1.md#loopidpagetsx--düzenleyici-routeunun-server-sayfası) |
| `[loopId]/loop-editor.tsx` | `LoopEditor`: save, publish, test, rate, start, stop, rollback, delete | [part-1](part-1.md#loopidloop-editortsx--tek-bir-loopun-düzenleyicisi-client-component) |

Part 1 içindeki diğer bağlantılar: [sabitler ve sınırlar](part-1.md#ayarlar-sabitler-ve-sınırlar), [dikkat edilecekler](part-1.md#dikkat-edilmesi-gerekenler), [nasıl değiştirilir](part-1.md#nasıl-değiştirilir). Mimari görünüm: [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/loops/ARCHITECTURE.tr.md).

## Temel kavramlar

- **Taslak ve yayınlanmış sürüm.** Kaydetmek taslağı saklar. **Publish** numaralı bir sürüm yapar, buna "live version" denir. Yalnızca yayınlanmış loop başlayabilir.
- **Start / stop.** Sunucu live sürümü seçilen tick rate ile çalıştırır. Çalışırken tekrar publish etmek çalışan loop'u yeni koda taşır.
- **Rollback ("Go back").** Eski bir sürümü tekrar live yapar.
- **Plan sınırları.** `maxLoops`, `maxTickRate`, `budgetMs` (tüm loop'ların her saniye paylaştığı kod süresi). Backend'den gelir.
- **Maliyet.** Loop, çalışırken tuttuğu bellek kadar faturalanır. `monthlyCost` baytı, 30 günlük ay için dolar tahminine çevirir.
- **Yoklama (polling).** İki ekran da her 2 saniyede (`refreshMs`) sunucuya sorar; sayılar sayfa yenilenmeden hareket eder.
- **Test çalıştırması.** "Run one tick" gerçek veri üzerinde bir start ve bir tick çalıştırır, sonra her değişikliği geri alır.
- **Hata kodları.** Backend kısa kodlarla cevap verir (`not_published`, ...). Sayfalar bunları bir `problems` tablosuyla metne çevirir. Her dosyanın kendi kopyası var.

## Yeni gelen için okuma sırası

1. Bu README.
2. Genel resim için [part-1: Bu bölüm ne anlatıyor](part-1.md#bu-bölüm-ne-anlatıyor).
3. `loop-state.tsx` (küçük, ortak tipler ve yardımcılar).
4. `page.tsx` sonra `loop-list.tsx` (liste ekranı).
5. `[loopId]/page.tsx` sonra `[loopId]/loop-editor.tsx` (düzenleyici, en büyük dosya).
6. [Dikkat edilecekler](part-1.md#dikkat-edilmesi-gerekenler) ve [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/loops/ARCHITECTURE.tr.md) içindeki tarifler.
