# frontend-dashboard-costs — bölüm 1: Costs sayfası

## Baştan sona nasıl çalışır

```
GET /dashboard/costs                         GET /dashboard/games/<id>/settings?tab=costs
   AllCosts (sunucu): getCurrentUser + getCosts     GameCosts (sunucu): getCosts
        |  kullanıcı yok: /login, plan unlimited: /dashboard      |
        +-------------------> CostsView <-------------------------+  (only=<id> ile)
                                 |
   ay seç -> fetch /api/costs?month=2026-11 -> yeni cevap eskisinin yerini alır
   oyun seç, hizmet kapat -> istek yok, cevapta her oyun, gün ve hizmet var
```

## Dosyalar

### `Ansekai/frontend/src/app/dashboard/costs/page.tsx`

`AllCosts` kullanıcıyı ve maliyetleri aynı anda sorar. Bütün sınırları kaldıran bir sunucuda gösterecek bir şey yoktur, okuyanı `/dashboard`'a yollar, orada menüde bağlantı da yoktur. Cevap gelmezse maliyetlerin şu an gösterilemediğini söyler. `CostsPage`, yarım saniyeden uzun sürerse "Adding up your games…" yazar, bu da sadece uzaktaki bir sunucuda olur.

### `Ansekai/frontend/src/lib/costs.ts`

- `Costs`, `CostsGame`, `Services`: `GET /api/costs` cevabı. Bir oyunun `days` alanı önce günü, sonra `dated` sırasıyla dolarları tutar.
- `services`: her hizmetin id'si, adı ve rengi. `dated` ilk altısıdır, günü olanlar. `mails`, Ansekai'den alınan bir adresten giden maillerdir, eski sürümdeki bir sunucu onları göndermez. Sıraları sunucunun sırasıdır.
- `costOf`, `sumOf`: bir oyunun bir hizmetinin doları ve toplam.
- `usd`: `$1,234.50`, sıfır olmayıp bir sentten az olan için `< $0.01`.
- `monthName`, `monthOnly`: "December 2026" ve "December", UTC'ye göre.
- `factsOf(services, id)`: bir kartın bir hizmet için gösterdiği: `what`, `dollars`, `used` ve `price`. Fiyatlar burada yazıyla durur: `usage.hpp` ile birlikte değiştirin.

### `Ansekai/frontend/src/components/costs/costs-view.tsx`

`CostsView({ initial, only })` seçili olan her şeyi tutar: cevap (`costs`), oyun (`picked`), kapalı hizmetler (`off`) ve bütün oyunların gösterilip gösterilmediği (`more`). `only` ile bir oyunun ayarlarında durur: başlık, oyun seçici ve geri düğmesi yoktur.

- `look(month)` başka bir ayı sorar. Sadece son soru geçerlidir (`asked`). Olmazsa ekrandaki kalır ve bir satır nedenini söyler.
- `toggle(service)` bir hizmeti grafikte, toplamda ve listede açıp kapatır. Biri hep açık kalır.
- `change(next)` bir oyunu ya da bütün oyunları gösterir. Satırın rozeti kopyalanır, kopya sayfanın üstünde durur ve başlıktaki rozete ya da geri satırına uçar. Uçacağı yer, `data-calm` bütün animasyonları tutarken ölçülür, yani rozetin gerçekten duracağı yerdir. Asılları kopya inene kadar gizlidir. Yolda yeniden basmak uçuşu hemen bitirir. Sisteminden az hareket isteyen kişi değişimi hareketsiz görür.
- `GameUse` bir oyunun kartlarıdır, en çok tutan en başta.
- `place` adın altındaki satırdır: bölge, bölgenin cevap vermediği ya da oyunun silindiği.

Bir oyunun ya da bazı hizmetlerin tahmini, toplamdaki payı kadar bütün tahminden alınır.

### `Ansekai/frontend/src/components/costs/costs-plot.tsx`

`CostsPlot` her gün için bir dolar satırı alır ve ona doğru hareket eder: sütunlar 520 ms boyunca, her biri öncekinden 9 ms sonra büyür ya da küçülür, toplam da birlikte sayar. `shown` son hareketin nerede kaldığını bilir, yenisi oradan başlar. Eksen, yoldaki en yüksek sütunun altında hiç bitmez. Bir sütunun sadece tepesi yuvarlaktır, hizmetlerin arasında boşluk vardır. Bir günün üstüne gelmek ya da dokunmak her hizmetin ne tuttuğunu gösterir.

### `Ansekai/frontend/src/components/costs/costs-picker.tsx`

`CostsPicker`, altında liste açılan bir düğmedir. `find` ile listede arama vardır, Enter ilkini seçer. Ok tuşları gezer, Escape ve dışarıya basmak kapatır.

### Simgeler ve stiller

`costs-icon.tsx` her hizmetin ve düğmelerin simgesini tutar. `costs.module.css` ekranın değil kendi yerinin genişliğine bakar (`@container`), çünkü bir oyunun menüsünün yanında daha az yer vardır.

## Dikkat edilmesi gerekenler

- `change` neyin uçacağını `[data-badge]`, `[data-row]` ve `h2` ile bulur. Bunlar olmadan bir rozet uçmaz.
- Rozetin yazı tipi her yerde aynı olmalı, yoksa kopya gidince zıplar.
- Toplam sayarken listenin üstündeki hiçbir şeyin boyu değişmemeli, uçuş yerinin yanında biter.
- Renkler, bazılarını birbirine benzer gören kişiler için sınandı. Yeni hizmete diğerleriyle birlikte sınanmış bir renk gerekir.

## Nasıl değiştirilir

- **Yeni hizmet:** `lib/costs.ts` içinde `services` ve `Services` (sunucu günlerini yolluyorsa `dated` içinde), `factsOf`, bir simge; sunucuda `costs.cpp` içinde `services_json` ve `days`.
- **Yeni fiyat:** `usage.hpp`'deki sabitle birlikte `factsOf`.
- **Daha çok ay:** `costs.cpp` içinde `kMonths`.
