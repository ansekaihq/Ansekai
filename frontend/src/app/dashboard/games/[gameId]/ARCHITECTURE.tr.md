# Mimari: panel oyun kökü (ortak parçalar)

Klasör: `Ansekai/frontend/src/app/dashboard/games/[gameId]` (yalnızca üst seviye, alt klasörler değil). Fonksiyon ayrıntıları: [part-1](../../../../../../guide/tr/frontend-dashboard-game-root/part-1.md). Dizin: [README](../../../../../../guide/tr/frontend-dashboard-game-root/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

Sözlük: **Ansekai** = oyun backend ürünü. **main** = paneli ve yönetim API'sini sunan merkezi sunucu. **modül** = oyunun bir özellik alanı (Player Data, Realtime, Storage, Cache, Plugins, Loops, Rooms, Mail...). **plugin / loop / room** = sunucu Luau betikleri (çağrıda / saniyede çok kez / maç başına). **Kumi** = Luau yazan görsel betik aracı. **kilitli oyun** = planın oyun sınırını aşan oyun.

## Parçalar ve nasıl konuşurlar

```
layout.tsx (sunucu)
  |- Menu --> GameMenu (istemci) <-- gameModules, moduleGroups (lib/modules)
  |- Content --> getSite + getGame
        |- kilitli değil: children
        |- kilitli: uyarı + KeepOpen + DeleteGame ; children <fieldset disabled> içinde
page.tsx (sunucu) --> UsagePanel (istemci)
stats/page.tsx (alt klasör) --> ActivityPanel (istemci)
<module>/*-settings.tsx --> ModuleSettings --> ExclusiveSwitch
                                          \--> ModuleLimitsEditor
                                          \--> extra sekme (AccessRules, TokenSettings...)
data / realtime tarayıcıları --> ValueEditor
plugin / loop / room düzenleyicileri --> ScriptArea --> CodeArea --> completions.ts
                                                   \--> KumiArea --> lib/kumi/* (compile, import, layout, nodes)
                                                                \--> /api/game/mail, /mail/templates (yalnızca Send mail düğümleri için)
```

Sunucu bileşenleri oyunu `getGame` ile okur ve düz prop geçirir. İstemci bileşenleri aynı sitenin `/api/game/...` ve `/api/games/keep` yollarını çağırır; `frontend/next.config.ts` içindeki `rewrites()` `/api/:path*` yolunu backend'e iletir. Route'lar: `POST /api/game/module`, `/api/game/limits`, `/api/game/delete`, `/api/games/keep` `backend/src/games/routes.cpp` içinde; `GET /api/game/usage` `backend/src/usage/usage.cpp` içinde; `GET /api/game/metrics` `backend/src/metrics/metrics.cpp` içinde; `GET /api/game/mail` ve `/api/game/mail/templates` `backend/src/game_mail/routes.cpp` içinde.

## Ana veri akışları

Modül ayarı kaydetme (`ModuleSettings.save`):
```
tıklama --> setSelected(yeni) hemen
        --> saving = saving.then(POST /api/game/module {gameId, module, mode, delivery, encryption, keyExchange, sdkAccess, browser})
        --> tamam: changed = true
        --> hata: selected = saved.current (geri alma), mesaj "Couldn't save that. Try again."
pencere kapanır --> changed ise: router.refresh()  (sunucu bileşenleri getGame'i yeniden okur)
```

Özel kilit (`ExclusiveSwitch.send`):
```
tıklama --> POST /api/game/module (tüm ayar + exclusive, exclusiveIn) --> onSaved({exclusive, exclusiveFrom})
```

Değer düzenleme (`ValueEditor`):
```
açılış --> showModal --> metin = güzel yazılmış JSON
Save --> JSON.parse (kötü: "json" sorunu, hiçbir şey gönderilmez)
     --> POST <endpoint>/set {...target, key|path, value, version}
         200: onChanged + kapat ; 409 conflict ; 400 name ; storage_full ; yoksa failed
Delete --> ConfirmDialog --> POST <endpoint>/delete
```

Betik düzenleme (`ScriptArea`):
```
CodeArea'da yazma --> onChange(metin) --> latest ref --> üst onChange(source, null)
Kumi açma: boş kod --> firstGraph(kind) ; değilse importCode(code, kind) (hata: sorar, boş başlatabilir)
KumiArea'da graf değişimi --> compile(graph, kind) --> onChange(graph, compiled) --> üst kaynak + graf alır
Kumi kapama: ConfirmDialog --> Kumi'nin yazdığı Luau kalır, graf atılır
```

Grafta bir e-posta (`KumiArea`):
```
grafta bir mail.send düğümü var --> GET /api/game/mail + /api/game/mail/templates --> shared.mail (adresler, dilleri ve parametreleriyle şablonlar)
şablon seçme --> values.template ve gizli values.params --> her parametre için bir giriş
şablon sonradan değişti --> düğümdeki bir düğme yeni parametreleri alır
```

Yoklama: `UsagePanel` hemen ve her 2 sn `GET /api/game/usage?id=` (`AbortController` ile); `ActivityPanel` hemen ve her 60 sn `GET /api/game/metrics?id=&range=` (`cache: "no-store"`).

Silme / açık tutma: `DeleteGame` `POST /api/game/delete {gameId, name}` sonra `router.push("/dashboard")`; `KeepOpen` `POST /api/games/keep {gameId}` sonra `router.refresh()`.

## Durum ve nerede yaşar

- Gerçek veri: backend veritabanı (oyun, modül ayarı, limitler, kullanım, metrikler). Bu klasör diske hiçbir şey yazmaz.
- Tarayıcı belleği: `useState` ve ref'ler. `ModuleSettings` `selected` (gösterilen) ve `saved` (son iyi) ile `saving` promise zincirini tutar. `ScriptArea` `latest` (en yeni kod ve graf) tutar. `CodeArea` CodeMirror görünümünü tutar. `KumiArea` düğümleri, kenarları ve değişkenleri React Flow durumunda, bir düğüm e-posta gönderiyorsa oyunun adreslerini ve şablonlarını da tutar.
- Yalnızca ilk prop: `AccessRules`, `ModuleLimitsEditor`, `ValueEditor`, `ScriptArea`, `KumiArea`, `CodeArea` prop'ları bir kez okur. Sıfırlamak için `key` ile yeniden bağlayın.
- URL: yol sayfayı ve menü vurgusunu seçer. Burada localStorage yok (dosyalarda grep bulmadı).

## İş parçacıkları ve kilitler

Tek iş parçacıklı tarayıcı kodu. Yarışlar şunlarla çözülür:
- `ModuleSettings` içindeki `saving` promise zinciri (son tıklama kazanır);
- `UsagePanel` içinde `AbortController`, `ActivityPanel` içinde `active` bayrağı;
- kayıt sırasında düğmeleri kapatan `pending` bayrakları;
- `ScriptArea.swap` içindeki zamanlayıcı (ikinci swap birincisini siler).
Aynı modülü iki tarayıcı sekmesinde kaydederseniz biri ötekinin üstüne yazar (her seferinde tüm ayar gönderilir).

## Nasıl bozulur ve nasıl toparlar

- Oyun yok: `page.tsx` `/dashboard`'a yönlendirir; `layout.tsx` sadece children'ı gösterir.
- Kilitli oyun: `layout.tsx` sayfayı kapatır; backend de silme dışındaki her `/api/game/*` çağrısını HTTP 423 `game_locked` ile reddeder (`backend/src/auth/routes.cpp`).
- Kayıt hatası: mesaj, durum geri alınır (`ModuleSettings`) veya `failed` durumu (diğer düzenleyiciler); yeniden denemek için tekrar tıklayın.
- Yoklama hatası: `UsagePanel` hata metni gösterir ve 2 sn sonra dener; `ActivityPanel` eski veriyi tutar ve 60 sn sonra dener.
- `ValueEditor` 409: oyun değeri değiştirmiş; yeniden açın.
- Kumi mevcut kodu çizemez: bir pencere söyler; kişi boş graf başlatabilir (eski kod kaydedilince değişir).
- Kumi'de oyunun şablonları yüklenmezse: Send mail düğümleri ellerindeki adları korur ve onlar hakkında bir şey söylemez.
- `ValueEditor` ve diğerleri yerel `<dialog>` kullanır; `onClose` kapanma olayından tetiklenir.

## Güvenlik sınırları

- Güvenir: backend'in geliştiriciyi doğrulamasına ve oyun sahibini kontrol etmesine (unclear: burada okunmadı). Sayfanın kendisi sadece kolaylık katmanıdır.
- Ön yüz kontrolleri yalnızca kolaylıktır: isim `maxLength` 256, kural sınırları (200 erişim kuralı, 10 hız kuralı), özel bekleme 0-30 gün, JSON geçerliliği, silmeden önce oyun adını tam yazma. Backend zorlamalıdır (400, 409, 423 döner).
- `<fieldset disabled>` güvenlik değildir; güvenlik backend kilididir (423).
- Tarayıcıda sır saklanmaz. `completions.ts` yalnızca herkese açık sandbox adlarını listeler. Send mail düğümü bir şablonun adını, bir dili ve oyunun bir adresini tutar, parolayı ya da e-postanın metnini asla.

## Başarım sınırları

- Yoklama: kullanım 2 sn, etkinlik 60 sn; bileşen kaldırılınca ikisi de durur.
- Kumi her değişimde tüm grafı yeniden derler; graf JSON'u değişmediyse `onChange` atlanır. Büyük graflar tarayıcıda CPU harcar (ölçülmüş sayı yok).
- `AccessRules` 200 kuralda, `ModuleLimitsEditor` 10 kuralda durur.
- `completions.ts` her tuşta tüm metni regex ile tarar (`namesIn`).
- `game.module.css` ve `kumi.module.css` büyüktür; ikisi de onları import eden sayfalarla yüklenir.

## Testler

Bu klasörde test dosyası yok. Frontend test betiği (`npm test`) `src/lib/kumi/*.test.ts` dosyalarını (`compile.test.ts`, `import.test.ts`, `layout.test.ts`) çalıştırır; `KumiArea` ve `ScriptArea`'nın kullandığı kütüphaneyi sınar, bu bileşenleri değil. Backend route'ları `Ansekai/backend/tests/e2e` içindeki `games.py`, `usage.py`, `metrics.py`, `realtime.py`, `storage.py`, `content.py`, `kumi.py` gibi e2e dosyalarıyla denenir (unclear: hangi senaryonun hangi route'u kapsadığı kontrol edilmedi).

## Nasıl eklenir / değiştirilir

1. Önerilere yeni Luau fonksiyonu: `completions.ts` içinde doğru üye listesine bir `call(...)` ekleyin; yeni isim alanı `sharedMembers` ve `shared` içine girer (yalnızca room için: `kinds.room.members` de). Gerçek sandbox ile aynı tutun.
2. Yeni modül ayar sekmesi: o modülün ayar dosyasında `ModuleSettings`'e `extra={{ label, panel }}` verin; panelin aldığı `onSaved`'i çağırın.
3. Modül ayarına yeni alan: `ModuleSettings.save` ve `ExclusiveSwitch.send` içine ekleyin, yoksa öteki çağrı sıfırlar; backend `change_module` kabul etmelidir.
4. Yeni erişim kuralı formu: `AccessRules`'ı `endpoint`, `field`, `options`, metinler ve `onSaved` ile çizin.
5. Yeni grafik: `ActivityPanel` içine `chart(title, lines, format)` çağrısı ekleyin; anahtar `/api/game/metrics` noktalarında bulunmalıdır.
6. Yeni yan menü öğesi: modülü `lib/modules` içine ekleyin (`gameModules`, `group`, `path`, `id`, `label`); sabit öğe için `game-menu.tsx`'i düzenleyin.
7. Yeni Kumi başlangıç düğümü: `starters` `script-area.tsx` ve `kumi-area.tsx` içinde aynı kalmalı; adlar `lib/kumi/nodes` içinde bulunmalı.
Async sunucu bileşenlerinin etrafında `Suspense` tutun. Kilitli oyunda çalışması gereken her şey `<fieldset>`'in dışında olmalıdır. Her değişiklik için CHANGELOG.md'de Unreleased altına bir satır ekleyin.
