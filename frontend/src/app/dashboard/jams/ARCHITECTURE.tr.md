# Web uygulamasında game jam'ler: mimari

Ayrıntılı belgeler: [guide/tr/frontend-jams](../../../../../guide/tr/frontend-jams/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md). Sunucu tarafı: [backend/src/jams](../../../../../backend/src/jams/ARCHITECTURE.tr.md).

## Nedir

Bu sunucunun desteklediği game jam'lerin ekranları. Bu klasörde panelin sayfası vardır, diğer parçalar kendi türlerinin yanındadır: `app/jam/[slug]`, `components/site/jam-cards.tsx`, `components/jams`, `app/[admin]/jam*.tsx`, `app/dashboard/plans/plan-jams.tsx`.

## Veri akışı

```
ana sayfa          -> fetchShownJams -> GET /api/jams/shown -> JamCards -> /jam/<ad>
/jam/<ad>?code=    -> proxy.ts (böyle bir jam yoksa 404) -> GET /api/jam -> kayıt ya da giriş, dönüş yolu tutulur
/dashboard/jams    -> GET /api/jams -> JamsView -> itch.io ve geri -> POST /api/jams/join -> router.refresh()
yeni oyun          -> user.jamPlaces -> JamChoice -> jam ile POST /api/games
oyunun ayarları    -> GET /api/game (jam'i, hesabın jam'leri) -> JamChoice -> POST /api/jams/game
admin              -> jamServer.ask -> /api/admin/jams/* ; logo, jam kaydedildikten sonra resim olarak gider
```

## Durum

- Önemli olan her şeyi sunucu bilir. Tarayıcı sadece hangi şeridin ya da jam'in açık olduğunu, ne yazıldığını ve seçilip kaydedilmemiş olanı tutar.
- `sessionStorage`: girişten sonraki dönüş yolu ve itch.io açıkken yazılmış kod.
- Panelin her ekranı `bfcacheId` ile anahtarlanır, geri gelen bir sayfa taze cevaplarla başlar.

## Resimler

`public/jams/` içinde yirmi tane, renkleriyle `lib/jam-scenes.ts` içinde listeli. Admin id ile seçer, sunucu sadece id'yi tutar. Artık kimsenin bilmediği bir id, jam'in adına göre bir resme düşer.

## Güvenlik sınırları

- Bir jam'in kodu hiçbir sayfada çizilmez. Adreste gelir, kayda ya da katılmaya devam eder.
- Girişten sonra `safeReturn` sadece temiz adı ve kodu olan bir jam'e gider.
- Adresinde kod olan bir sayfa arama motorlarında listelenmez.
- Logo admin'in bir resmidir, sadece `img` olarak çizilir.

## Nasıl eklenir ya da değiştirilir

- **Başka bir resim:** üç dosya, `jamScenes` içinde bir satır, şeride, sayfaya ve çekmeceye bir bakış.
- **Başka bir limit:** `JamLimits`, `gains`, `landing.ts` içinde bir metin (iki dilde), `jam-editor.tsx` içinde bir alan ve sunucu.
- **Ana sayfada başka bir sıra:** `app/page.tsx` içindeki bölüm ve `lib/landing.ts` içindeki `sectionOrder`.
