# frontend-dashboard-game-data: Player Data sayfası

## Bu modül nedir

Ansekai bir oyun backend'idir. Oyun sahibi oyununu bir web panelinden (Next.js ve React ile yazılmış "dashboard") yönetir. Bir oyunun açılıp kapanan özellikleri vardır, bunlara modül denir (auth, data, realtime, plugins, storage, cache, content). Bu modül `data` modülünün sayfasıdır: **Player Data**, adres `/dashboard/games/<gameId>/data`.

Player Data, oyuncu başına küçük JSON değerleri tutar. Her değer bir metin adıyla (key) saklanır, örneğin key `gold`, değer `250`. Sayfa sahibine şunları yaptırır:

- oyunun oyuncularını görmek (aranabilir, sayfada 25 kişi) ve birini seçmek;
- seçilen oyuncunun key'lerini görmek, süzmek, birini açıp düzenlemek veya silmek, yeni key eklemek;
- modül ayarlarını açmak. Orada fazladan bir "Keys" sekmesi var: hangi key'i kimin okuyup yazabileceğini (`private`, `public`, `server`) belirler.

Sadece üç küçük dosyadır. Ağır işleri yapan parçalar (düzenleme penceresi `ValueEditor`, kural editörü `AccessRules`, ayar çekmecesi `ModuleSettings`) bir üst klasördedir ve başka sayfalarla ortaktır.

## Sistemde nerede durur

```
Next.js router --> page.tsx (sunucu) --> getGame()  (@/lib/auth)
                      |-- DataSettings (istemci) --> ModuleSettings, AccessRules (../)
                      '-- DataBrowser  (istemci) --> ValueEditor (../)
                                  |
                                  v   tarayıcıdan fetch
                   backend (C++): /api/game/players, /api/game/data(/set|/delete|/rules)
```

- Kim çağırır: sadece Next.js (`page.tsx`'i o sunar); `page.tsx` de iki istemci bileşenini çağırır.
- Neyi çağırır: sunucuda `getGame`; tarayıcıdan backend HTTP route'ları; kardeş bileşenler `ValueEditor`, `AccessRules`, `ModuleSettings`; `@/components/ui` içinden `Arrow` ve `Empty`; `@/lib/format` ve `@/lib/modules` yardımcıları.

## Dosyalar

| Dosya | Ne tutar | Ayrıntı nerede |
|---|---|---|
| `page.tsx` | Sunucu route'u: oyunu yükler, yoksa yönlendirir, başlık, ayarlar ve tarayıcıyı çizer | [metadata](part-1.md#export-const-metadata), [Data](part-1.md#async-function-data-params--özel), [DataPage](part-1.md#export-default-function-datapage-params-) |
| `data-browser.tsx` | Oyuncu listesi, key tablosu, arama beklemesi, veri çekme, editör bağlantısı | [Player](part-1.md#type-player), [Page](part-1.md#type-page), [Entry](part-1.md#export-type-entry), [searchDelayMs](part-1.md#const-searchdelayms--250), [accessStyle](part-1.md#const-accessstyle), [Search](part-1.md#function-search-label-value-onchange-), [DataBrowser](part-1.md#export-function-databrowser-gameid-) |
| `data-settings.tsx` | Fazladan "Keys" sekmesi olan ayar düğmesi | [props](part-1.md#type-datasettingsprops), [DataSettings](part-1.md#export-function-datasettings-gameid-config-websdk-) |
| `ARCHITECTURE.tr.md` | Parçalar nasıl konuşur, akışlar, hatalar, tarifler | [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/data/ARCHITECTURE.tr.md) |

Bu klasörde CSS dosyası ve test dosyası yoktur. Stiller `../game.module.css` içinden gelir.

## Temel kavramlar

- **Modül**: oyunun bir özellik anahtarı. Bu sayfa `data` içindir.
- **Key / entry**: bir oyuncu için saklanan ad ve JSON değeri. Bir entry'de ayrıca `version` (eski yazmayı yakalamak için), `updatedAt` ve `access` vardır.
- **Access**: `private` (sadece oyuncu okur ve yazar), `public` (herkes okur, sadece sahibi oyuncu yazar), `server` (oyuncu sadece okur; altın, rütbe gibi hile yapılabilecek şeyler için). Bu kurallar sadece oyun istemcileri için geçerlidir. Panel ve sunucu kodu (plugin) her şeye ulaşır.
- **Sunucu bileşeni / istemci bileşeni**: `page.tsx` sunucuda çalışır, diğer iki dosya tarayıcıda (`"use client"`).
- **Debounce**: yazarken duraklama bekleyip (250 ms) ondan sonra aramak.
- **AbortController**: eski isteği iptal eder; yavaş gelen eski cevap yenisinin üstüne yazamaz.
- **version sayacı**: `DataBrowser` içindeki bir sayı; düzenlemeden sonra artırılınca key'ler yeniden çekilir.

## Yeni gelen için okuma sırası

1. Bu README.
2. Büyük resim için [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/data/ARCHITECTURE.tr.md).
3. `page.tsx` (küçük), sonra `data-settings.tsx` (küçük).
4. `data-browser.tsx`, yanında [part-1](part-1.md) açık.
5. Sonra kullandığı kardeşler: `../value-editor`, `../access-rules`, `../module-settings`.
