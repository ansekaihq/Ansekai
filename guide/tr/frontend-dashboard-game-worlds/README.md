# frontend-dashboard-game-worlds

## Bu modül nedir

Ansekai oyunlar için bir backend'dir. Geliştirici oyununu **dashboard** (panel) üzerinden yönetir; bu, `Ansekai/frontend` içindeki bir Next.js web uygulamasıdır. Bir oyunun **room**'ları (canlı maçlar) vardır ve bir room, bir **room template**'ten açılır. **World** (dünya), bir seviyenin hareketsiz çarpışma verisidir: zemin, duvar, arazi, rampa. Bir room template, room'larını bir world ile açabilir; sunucu da senkronize bir nesnenin (AnsekaiSync, isteğe bağlı sync özelliği) her hareketini bu world'e karşı kontrol eder.

Bu modül panelin Worlds bölümüdür: `/dashboard/games/[gameId]/worlds` altındaki sayfalar. Geliştirici şunları yapabilir:

- oyunun tüm world'lerini görür ve yeni boş bir world oluşturur,
- panelde yapılmış bir world'ü 3B olarak düzenler (kutu, küre, kapsül, silindir, rampa) ve yeni bir **version** olarak kaydeder,
- Unity ya da Godot'tan export edilmiş bir world'ü salt okunur 3B görür (bu world "locked" yani kilitlidir),
- hangi room template'lerin bu world'ü kullandığını ve sürüm geçmişini görür, world'ü siler.

## Sistemde nerede durur

```
tarayıcı
  |  sayfa istekleri
  v
Next.js frontend (Ansekai/frontend)
  worlds/page.tsx, worlds/[worldId]/page.tsx   <- bu modül (sunucu sayfaları)
  world-list, world-viewer, world-editor, ...  <- bu modül (istemci bileşenleri)
  |  fetch("/api/game/world...")  (next.config.ts /api/* isteklerini backend'e yönlendirir)
  v
backend: Ansekai/backend/src/worlds/routes.cpp   (bu modülün parçası değil)
```

- Kim çağırır: Next.js yönlendirmesi (iki `page.tsx`). Başka dosyalar da buradan küçük şeyler alır: `rooms/[templateId]/world-settings.tsx`, `world-list.tsx` içindeki `World` tipini import eder.
- Ne çağırır: `@/lib/auth` içinden `getGame`, `@/lib/world-file` içinden `readWorld` / `writeWorld` (ikili world formatı), ortak arayüz (`ConfirmDialog`, `Arrow`, `timeAgo`), `../game.module.css` stil dosyası ve HTTP API: `/api/game/worlds`, `/api/game/worlds/create`, `/api/game/world`, `/api/game/world/file`, `/api/game/worlds/save`, `/api/game/worlds/delete`. Ayrıca `three` (3B kütüphane) tembel yüklenir.

## Dosyalar

| Dosya | Ne içerir | Nerede okunur |
|---|---|---|
| `worlds/page.tsx` | Liste için sunucu sayfası: başlık, `getGame` kontrolü, `WorldList` | [part-1](part-1.md#worldspagetsx--liste-için-sunucu-sayfası) |
| `worlds/world-list.tsx` | Liste kartları, "New world" penceresi, ortak `World`, `engineLabels`, `bytes` | [part-1](part-1.md#worldsworld-listtsx--dünyaların-istemci-listesi-ve-new-world-penceresi) |
| `worlds/[worldId]/page.tsx` | Tek world sayfası, `WorldViewer` çizer | [part-1](part-1.md#worldsworldidpagetsx--tek-bir-dünyanın-sunucu-sayfası) |
| `worlds/[worldId]/shapes.ts` | Şekil modeli, `toBody` / `fromBody`, `presets`, sınırlar | [part-1](part-1.md#worldsworldidshapests--düzenleyicinin-şekil-modeli-ve-dosya-gövdesiyle-dönüşümü) |
| `worlds/[worldId]/editor-scene.tsx` | Düzenleyicinin three.js sahnesi: çizim, seçme, gizmo | [part-1](part-1.md#worldsworldideditor-scenetsx--düzenleyicinin-3b-sahnesi-threejs) |
| `worlds/[worldId]/world-scene.tsx` | World dosyasının salt okunur three.js görünümü | [part-1](part-1.md#worldsworldidworld-scenetsx--bir-dünya-dosyasının-salt-okunur-3b-görünümü) |
| `worlds/[worldId]/world-editor.tsx` | Düzenleyici ekranı: araç çubuğu, yan panel, geçmiş, kısayollar, kaydetme | [part-1](part-1.md#worldsworldidworld-editortsx--düzenleyici-ekranı-araç-çubuğu-yan-panel-geçmiş-kaydetme) |
| `worlds/[worldId]/world-viewer.tsx` | Bir world'ü yükler, düzenleyici ya da salt okunur görünümü seçer, sürümler, silme | [part-1](part-1.md#worldsworldidworld-viewertsx--bir-dünyayı-yükler-ve-düzenleyici-ya-da-salt-okunur-görünümü-seçer) |

Sınırlar, "ısıran şeyler" ve "nasıl değiştirilir" bölümün sonundadır: [sabitler](part-1.md#ayarlar-sabitler-ve-sınırlar), [tuzaklar](part-1.md#isıran-şeyler), [tarifler](part-1.md#nasıl-değiştirilir). Modülün kendi CSS dosyası yoktur (`../game.module.css` kullanır) ve test dosyası yoktur (belirsiz: bu klasör için test bulunamadı; ARCHITECTURE'a bak).

Mimari görünüm: [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/worlds/ARCHITECTURE.tr.md).

## Temel kavramlar

- **World**: bir seviyenin hareketsiz çarpışması; her version için ikili bir dosya.
- **Version**: her kayıt (ya da export) yeni bir tane yapar: v1, v2, ... En yenisi canlı olandır.
- **Locked world**: Unity ya da Godot export'uyla gelir (`engine` değeri `unity` ya da `godot`). Panelde salt okunur.
- **Panel world**: burada yapılır (`engine` değeri `panel`). Düzenlenebilir.
- **Shape**: düzenleyicideki bir nesne (`Shape`); `kind` (box, sphere, capsule, cylinder) ve `motion` (still, dynamic, kinematic) alanları var.
- **Key**: hareketli bir şeklin adı; room kodu onu `world:object("key")` ile bulur.
- **Gizmo**: 3B görünümde seçili şekli taşıyan, döndüren, ölçekleyen küçük oklar.
- **History**: düzenleyicide geri al / yinele listesi, 200 adım.

## Yeni gelen için okuma sırası

1. [Bu bölüm nedir](part-1.md#bu-bölüm-nedir) ve [nasıl çalışır](part-1.md#baştan-sona-nasıl-çalışır).
2. `world-list.tsx` ve iki `page.tsx` (küçükler).
3. `shapes.ts` (saf mantık, takip etmesi kolay).
4. `world-viewer.tsx`, sonra `world-editor.tsx`.
5. `editor-scene.tsx` ve `world-scene.tsx` (three.js ayrıntıları).
6. [Isıran şeyler](part-1.md#isıran-şeyler) ve ARCHITECTURE dosyası.
