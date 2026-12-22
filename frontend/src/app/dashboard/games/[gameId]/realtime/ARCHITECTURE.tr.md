# Mimari: panelde Realtime Database sayfası

Fonksiyon fonksiyon ayrıntılar: `Ansekai/guide/tr/frontend-dashboard-game-realtime/part-1.md`. Dizin: `Ansekai/guide/tr/frontend-dashboard-game-realtime/README.md`.

## Amaç
Oyun sahibinin bir oyunun Realtime Database'ini gezdiği ve düzenlediği panel sayfası: yola göre anahtarlanmış paylaşılan değerler ağacı. Ansekai oyun backend'idir; panel onun Next.js arayüzüdür.

## Parçalar ve nasıl konuşurlar
```
page.tsx (sunucu bileşeni)
  |-- getGame(gameId)  @/lib/auth      (null ise redirect /dashboard)
  |-- RealtimeSettings (istemci)
  |      '-- ModuleSettings (ek sekme "Paths") -> AccessRules
  '-- RealtimeBrowser (istemci)
         |-- ValueEditor (diyalog)  ConfirmDialog
         '-- fetch /api/game/realtime...   -> C++ backend (backend/src/realtime/routes.cpp)
```
Veri sadece aşağı akar: `page.tsx`, `gameId`, `config` (`game.modules.realtime`) ve `webSdk` verir. İki istemci bileşen birbiriyle konuşmaz; sadece backend üzerinden ortak durumu görürler.

## Ana veri akışları
Yükleme ve yoklama:
```
mount -> refresh()
   GET /api/game/realtime?id&path   "" ve açık her yol için (paralel)
   -> levels = map(yol -> çocuklar)   (kapalı seviyeler atılır)
her 10 sn -> refresh() yine
```
Basit değer düzenleme:
```
değere tıkla -> startEdit -> satır içi giriş (JSON metni)
Enter -> JSON.parse -> POST /api/game/realtime/set {gameId,path,value,version}
   ok -> inline temizlenir, refresh()
   hata -> version_conflict | storage_full | diğer -> satırın altında mesaj
```
Silme:
```
x -> ConfirmDialog -> remove()
   değer : POST .../delete
   klasör: POST .../delete-tree  ok ve "more" olduğu sürece tekrar
   -> refresh()
```
Kurallar: `AccessRules` -> `POST /api/game/realtime/rules`, alan `paths` -> `onSaved`.

## Durum nerede yaşar
- Sadece bellekte, `RealtimeBrowser` içinde: `levels`, `open`, `openRef`, `failed`, `editing`, `inline`, `asking`, `problem`, `goal`, `busy`. Sayfa yenilenince kaybolur.
- Gerçek veri (değerler, sürümler, erişim, kurallar) backend veritabanındadır. Frontend bu dosyalarda dosya, çerez ya da localStorage kullanmaz.
- Sunucu tarafı: `getGame` oyunu ve `modules.realtime` ayarlarını okur.

## Thread'ler ve kilitler
Tarayıcı tek thread'lidir, kilit yoktur. Eşzamanlılık async çağrılar arasındadır: önce başlayan bir `refresh`, sonraki bir `toggle`'ın `levels` güncellemesinin üstüne yazabilir. `openRef`, `open`'ın aynasıdır; böylece zamanlayıcının `refresh`'i en yeni kümeyi görür. Backend yazmaları `version` ile sıralar.

## Hata ve toparlanma
- `refresh` sırasında tek seviye düşerse boş liste olur. Tüm refresh düşerse `failed` set edilir ve sonraki turda yeniden denenir.
- Kayıt: ayrıştırma hatası `bad` verir; backend hataları mesaj verir. Sürüm çakışmasında Esc ve yeniden deneme gerekir (birleştirme yok).
- Silme hataları sessizdir. Döngü durur, sonraki `refresh` gerçeği gösterir.
- `toggle`, `expandAll`, `goTo` okuma hatalarını yakalamaz (unclear: yakalanmamış promise reddi olabilir; `expandAll` içinde `busy` true kalabilir).
- Oyun yoksa: `redirect("/dashboard")`.

## Güvenlik sınırları
- Sayfa, `getGame`'in sadece kullanıcının sahip olduğu oyunu döndürdüğüne güvenir. Kendisi kontrol etmez.
- Gerçek yetkilendirme, erişim seviyeleri, plan sınırları (`storage_full`) ve doğrulama C++ route'larındadır. Frontend sadece yazılan metnin geçerli JSON olduğunu kontrol eder.
- Erişim seviyeleri: `public`, `players`, `shared`, `server`. Panel her zaman yazabilir; istemciler sadece `shared` yollarda yazar.
- Değerler React ile metin olarak basılır, yani kaçırılır (escape).

## Performans sınırları
- `refreshMs` 10000: açık seviyelerin yeniden yüklenmesi.
- `maxChildren` 200: sunucu sayfa boyutu (`kMaxPage`); arayüz sadece uyarır.
- `maxExpanded` 100: "Expand all" burada durur.
- `delete-tree` 200'lük parçalarla siler (`kTreePart`); döngünün kendi üst sınırı yoktur.
- Sadece açılan seviyeler yüklenir, dev ağaç hiç bütün yüklenmez.

## Testler
Bu üç dosyayı kapsayan test dosyası yok (`frontend` içinde grep ile bakıldı). Backend tarafını `Ansekai/backend/tests/e2e/realtime.py` dener (ayrıca `soak.py`, `latency.py`, `network.py`, `native.py`).

## Nasıl eklenir veya değiştirilir
1. Yenileme hızı: `realtime-browser.tsx` içinde `refreshMs`.
2. Yeni erişim seviyesi: `RealtimeAccess` (`@/lib/auth`), `realtimeAccess` (`@/lib/modules`) ve `realtime-browser.tsx` içinde `accessStyle`'a ekle; backend de kabul etmeli.
3. Yeni satır eylemi: `renderLevel` içinde `treeActions` span'ine düğme ekle, `startEdit` yanına yöneticisini yaz.
4. 200'den fazla çocuk: önce sunucuda sınırı yükselt, sonra `maxChildren`.
5. Sayfa metni veya başlığı: `page.tsx` içinde `metadata` ve alt başlık.
6. Ayar sekmesi içeriği: `realtime-settings.tsx` içinde `extra`.
