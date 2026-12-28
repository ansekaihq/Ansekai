# Mimari: dashboard/costs

Klasörler: `frontend/src/app/dashboard/costs` (sayfa) ve `frontend/src/components/costs` (ekran, bir oyunun ayarlarında da durur). Ayrıntılı notlar: [part-1.md](../../../../../guide/tr/frontend-dashboard-costs/part-1.md). Dizin: [README](../../../../../guide/tr/frontend-dashboard-costs/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

## Parçalar ve nasıl konuştukları

```
page.tsx (sunucu) ----------+
settings/page.tsx (sunucu) -+--> getCosts() --> GET /api/costs
                            v
                        CostsView (tarayıcı) --> CostsPicker (oyunlar, aylar)
                            |                --> CostsPlot   (toplam, sütunlar, kare kare)
                            +-- başka ay seçilince fetch /api/costs?month=
lib/costs.ts: tipler, renkleriyle hizmetler, metinler
```

## Durum ve nerede yaşadığı

- Tek veri sunucunun cevabıdır: bir ayın her oyunu, günü ve hizmeti. Oyun ya da hizmet seçmek hiçbir şey sormaz.
- Tarayıcıda React state: cevap, seçili oyun, kapalı hizmetler, açık liste. Adrese ya da depolamaya hiçbir şey yazılmaz.
- Grafiğin hareketi `CostsPlot` içindedir, bu yüzden liste ve kartlar her karede yeniden çizilmez.

## Hata ve toparlanma

- İlk yüklemede cevap yok: ekran yerine bir satır. Başka ay için cevap yok: eski ay kalır, bir satır nedenini söyler.
- Cevap vermeyen bölge: grafiğin üstünde adıyla ve **Try again** ile.
- Günü olmayan kullanım: grafiğin altında bir satır.
- Ödemeler kapalı: planda kalanın yerinde, hiçbir şeyin tahsil edilmediğini söyleyen bir kart.

## Güvenlik sınırları

Oyunların kime ait olduğuna sunucu karar verir. Sayfa sayıları ve adları metin olarak gösterir ve aydan başka bir şey yollamaz.

## Performans sınırları

Açılan her ay için bir istek, dakikada en çok 60. Grafikte en çok 5 parçalı 31 sütun vardır. Liste altı oyunu ve kalanı için bir düğmeyi gösterir.

## Testler

Sunucu tarafı `backend/tests/e2e/usage.py` içindedir (`test_costs`, `test_costs_nodes`). Sayfanın kendisi için bu depoda test yoktur.

## Nasıl eklenir veya değiştirilir

[part-1.md](../../../../../guide/tr/frontend-dashboard-costs/part-1.md) sonuna bakın.
