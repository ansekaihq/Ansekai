# frontend-dashboard-costs: modül dizini

## Bu modül nedir

Ansekai bir oyun backend'idir, web paneli `Ansekai/frontend` içindeki bir Next.js uygulamasıdır. Bu modül **Costs** sayfası (`/dashboard/costs`) ve bir oyunun ayarlarındaki **Costs** sekmesidir. İkisi aynı ekranı gösterir: bir ay ne kadar para tuttu, hangi gün, hangi hizmet ve hangi oyun için.

Sadece gösterir. Ne tahsil edildiği Plan ve Balance sayfalarındadır, bkz. [frontend-dashboard-balance](../frontend-dashboard-balance/README.md).

## Dosyalar

| Dosya | Ne tutar | Nerede |
|---|---|---|
| `src/app/dashboard/costs/page.tsx` | sayfa: kim görebilir, sunucunun ilk cevabı | [sayfa](part-1.md#ansekaifrontendsrcappdashboardcostspagetsx) |
| `src/components/costs/costs-view.tsx` | ekran: ne seçili, hizmetler, oyun listesi, bir oyunun kartları, uçan rozet | [ekran](part-1.md#ansekaifrontendsrccomponentscostscosts-viewtsx) |
| `src/components/costs/costs-plot.tsx` | toplam ve sütunlar, nasıl hareket ettikleri | [grafik](part-1.md#ansekaifrontendsrccomponentscostscosts-plottsx) |
| `src/components/costs/costs-picker.tsx` | listeli düğme, oyunlar (aramalı) ve aylar için | [seçici](part-1.md#ansekaifrontendsrccomponentscostscosts-pickertsx) |
| `src/components/costs/costs-icon.tsx`, `costs.module.css` | simgeler ve görünüm | [kalanı](part-1.md#simgeler-ve-stiller) |
| `src/lib/costs.ts` | tipler, hizmetler, metinler | [costs.ts](part-1.md#ansekaifrontendsrclibcoststs) |

Sunucu tarafı `backend/src/usage/costs.cpp` dosyasıdır, bkz. [backend-usage](../backend-usage/README.md). Tasarım: [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/costs/ARCHITECTURE.tr.md).

## Ana kavramlar

- **Hizmet**: Rooms, Plugins, Realtime Database (Cache ve Content de burada sayılır), File downloads, Loops, Mails (yalnızca Ansekai'den alınan bir adresten gidenler, kendi hesabından giden mailler burada para tutmaz). Her biri her yerde kendi rengini korur.
- **Loops and rooms**: ikisi ayrı sayılmadan önceki kullanım. Sadece varsa görünür.
- **Günsüz**: günler sayılmadan önceki kullanım. Toplamın içindedir, sütunu yoktur, grafiğin altındaki bir satır ne kadar olduğunu söyler.
- **Sessiz bölge**: cevap vermeyen sunucu. Sayfa adını yazar ve tekrar denemeyi önerir.
- **Ücretsiz**: bu sunucuda ödemeler kapalı, sayfa hiçbir şeyin tahsil edilmediğini söyler.
