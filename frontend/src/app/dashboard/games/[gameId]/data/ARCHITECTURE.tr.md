# Mimari: Player Data sayfası

Sembol sembol ayrıntı: `Ansekai/guide/tr/frontend-dashboard-game-data/part-1.md`. İndeks: `Ansekai/guide/tr/frontend-dashboard-game-data/README.md`. İngilizcesi: `ARCHITECTURE.md`.

## 1. Parçalar ve nasıl konuşurlar

| Parça | Nerede çalışır | İşi |
|---|---|---|
| `page.tsx` (`DataPage`, `Data`) | sunucu | `getGame` ile oyunu yükler, yoksa `/dashboard`'a yönlendirir, sayfayı çizer |
| `data-settings.tsx` (`DataSettings`) | tarayıcı | `ModuleSettings`'i sarar, `AccessRules` içeren "Keys" sekmesini ekler |
| `data-browser.tsx` (`DataBrowser`, `Search`) | tarayıcı | Oyuncu listesi, key tablosu, tüm veri çekme, `ValueEditor`'ı açar |
| `../value-editor`, `../access-rules`, `../module-settings` | tarayıcı | Bu klasörün dışındaki ortak kardeşler |
| `@/components/ui/empty` içindeki `Empty` | tarayıcı | Oyuncusu olmayan oyun, key'i olmayan oyuncu |
| backend route'ları | sunucu (C++) | `backend/src/games/routes.cpp` içinde `player_list`; `backend/src/data/routes.cpp` içinde `panel_list` ve `change_rules` |

```
page.tsx  --props(game.id, modules.data, webSdk)-->  DataSettings --> ModuleSettings --extra sekme--> AccessRules
          --props(game.id)------------------------>  DataBrowser --> ValueEditor --onChanged--> DataBrowser
```

Veri aşağı props ile iner; yukarı tek yol callback'tir (`onSaved`, `onClose`, `onChanged`). Ortak bir store yoktur.

## 2. Ana veri akışları

Sayfayı açmak:
```
URL -> Next.js -> DataPage -> Suspense -> Data
   getGame(gameId) --yok--> redirect /dashboard
   --> DataSettings + DataBrowser içeren HTML
DataBrowser açılır:
   GET /api/game/players?id&search&page -> {players,total,perPage}
   playerName() email'i yeniden yazar (misafir adı) -> page state
   oyuncu yok ve arama yok -> SDK sayfasına bağlantı veren tek bir Empty kartı, iki yarı çizilmez
   player = chosen ?? ilk oyuncu
   GET /api/game/data?id&playerId -> {entries} -> loaded {playerId, entries}
```

Arama:
```
tuş -> typed -- 250 ms sessizlik --> search=trim(typed), pageNumber=1
    -> oyuncu effect'i yeniden çalışır (eski istek iptal) -> yeni sayfa
```

Key düzenlemek:
```
satıra tık / "+ Add key" -> editing -> ValueEditor
   ValueEditor POST /api/game/data/set veya /delete (version gönderir)
   başarı -> onChanged -> version+1 -> key effect'i yeniden çalışır -> tablo yenilenir
```

Key kurallarını değiştirmek:
```
Ayarlar "Keys" sekmesi -> AccessRules -> POST /api/game/data/rules {keys}
   -> onSaved -> ModuleSettings haberdar olur
```

## 3. State ve nerede durur

- Sadece bellekte, `DataBrowser` içindeki React state'inde: `typed`, `search`, `pageNumber`, `page`, `chosen`, `loaded`, `filter`, `failed`, `editing`, `version`.
- Her çizimde hesaplananlar (saklanmaz): `player`, `playerId`, `entries`, `shown`, `lastPage`.
- Bu klasörde veritabanı, dosya, localStorage veya URL state'i yok. Oyuncuları, key'leri ve kuralları backend saklar. Sayfa yenilenince seçim, filtre ve sayfa numarası unutulur.

## 4. Thread ve kilitler

Tarayıcı kodu tek thread'lidir. Kilit yoktur. Dikkat edilecek yarış, üst üste binen isteklerdir: her effect bir `AbortController` açar ve temizlikte iptal eder. Ayrıca `entries`, `loaded.playerId` ile şu anki `playerId` karşılaştırılarak korunur; böylece A oyuncusunun key'leri B'nin altında görünmez.

## 5. Hata ve toparlanma

- OK olmayan her cevap hata fırlatır; `failed` true olur ve "Couldn't load that. Try again." görünür. Sonraki başarılı oyuncu veya key isteği bunu temizler (bayrak ikisi için ortaktır).
- `AbortError` bilerek yok sayılır.
- Yeniden deneme zamanlayıcısı yok. Kullanıcı arayarak, sayfa değiştirerek, başka oyuncu seçerek veya düzenleyerek yeniden dener.
- Eski yazma: `ValueEditor` entry'nin `version`'ını yollar, backend çakışma ile reddedebilir (bu klasörün dışında, `ValueEditor` içinde).
- Oyun yoksa: `/dashboard`'a yönlendirme ("bulunamadı" sayfası yok).

## 6. Güvenlik sınırları

- Giriş ve sahiplik sunucuda kontrol edilir: `page.tsx` içinde `getGame` ve backend route'ları (panel bir oyun istemcisi değildir, bu yüzden key kurallarını yok sayar; bkz. `backend/tests/e2e/connections.py`).
- Tarayıcı cevapların JSON şekline güvenir (`Page` / `{ entries }` cast'i, doğrulama yok).
- React gösterilen tüm metni (ad, key, değer) kaçırır, yani değerler HTML olarak eklenmez.
- Burada kaydedilen access kuralları sadece oyun istemcilerini etkiler; panel ve plugin'ler her şeye ulaşır.
- (unclear: bu `fetch` çağrılarında çerez/oturum `/api/game/*`'a nasıl gidiyor; burada açık bir header yok, yani tarayıcının aynı-kaynak çerezi olmalı.)

## 7. Performans sınırları

- Oyuncu sayfa boyutu 25 (backend'de `kPlayersPerPage`); arama 250 ms ile bekletilir.
- Bir oyuncuda en fazla 100 key olur (`kMaxKeysPerPlayer`), bu yüzden tablo sayfalanmaz, süzme bellekte yapılır. "of 100" yazısı elle yazılmıştır.
- Her key satırı `JSON.stringify(value)` değerini tam gösterir; çok büyük değerler geniş satır yapar (unclear: CSS kısaltıyor mu).

## 8. Testler

Frontend klasöründe test dosyası yok. Backend uçtan uca testleri aynı route'ları çağırır: `backend/tests/e2e/players.py` ve `backend/tests/e2e/games.py` (`/api/game/players`), `backend/tests/e2e/connections.py` (panelden `/api/game/data/set`), `backend/tests/e2e/server_code.py`.

## 9. Nasıl eklenir veya değiştirilir

- **Key tablosuna yeni sütun**: `data-browser.tsx` içinde `keyHead` bloğuna bir span, `keyRow` düğmesine karşılığını ekle; `../game.module.css` içindeki grid'i düzelt; alanı `Entry` tipine ve `/api/game/data` cevabına ekle.
- **Yeni access seviyesi**: `@/lib/auth` içinde `DataAccess`'e ve `@/lib/modules` içinde `dataAccess`'e ekle; `accessStyle`'a bir satır (TypeScript zorlar) ve CSS ekle; backend de kabul etmeli.
- **Arama gecikmesi veya sayfalama**: `searchDelayMs` ve debounce effect'i. Sayfa boyutu sunucudan gelir.
- **İkinci ek ayar sekmesi**: `ModuleSettings` tek bir `extra` alır; önce `../module-settings.tsx`'i genişlet.
- **Key sınırını değiştirmek**: backend'de `kMaxKeysPerPlayer`'ı ve "of 100" yazısını elle güncelle.
- Abort temizliklerini ve `onChanged` içindeki `setVersion` çağrısını her zaman koru.
