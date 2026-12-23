# frontend-dashboard-game-rooms: modül dizini

## Bu nedir

Ansekai bir oyun backend platformudur. Oyun sahibi oyununu bir web panelinden (`Ansekai/frontend` içindeki Next.js uygulaması) yönetir. Bu modül, panelin **Rooms** (odalar) bölümüdür: `/dashboard/games/[gameId]/rooms`.

**Room** (oda), oyuncuların katıldığı çalışan bir maç, lobi veya dünyadır. **Template** (şablon) odaların tarifidir: Luau kodu, tick hızı, oyuncu sınırı, ömür, bağlantı ayarları ve isteğe bağlı bir **world** (Unity veya Godot'tan gelen fizik sahnesi). **Node**, odaları çalıştıran sunucu makinesidir. **Region** (bölge), node'ların bulunduğu yerdir.

Modül sadece ön yüzdür. Odaları gösterir, şablonları düzenler, hile raporlarını gösterir. Oyun mantığı burada yoktur.

## Sistemdeki yeri

- Kim çağırır: tarayıcı. Next.js, `/dashboard/games/[gameId]/rooms` ve `.../rooms/[templateId]` adreslerini iki `page.tsx` dosyasına yönlendirir.
- Neyi çağırır: `/api/game/rooms...` ve `/api/game/room-template` rotalarını. `next.config.ts`, `/api/:path*` isteklerini C++ backend'e yönlendirir (oda rotaları `Ansekai/backend/src/rooms/routes.cpp` içinde). Ayrıca `/api/game/worlds` rotasını, `@/lib/auth` içindeki `getGame`'i, `@/lib/modules`, `@/lib/starter-code` ve ortak `ScriptArea`, `ConfirmDialog`, `Select` bileşenlerini kullanır.
- Testler: bu modül için bulunamadı (belirsiz: başka yerde test ediliyor olabilir, örneğin uçtan uca testler).

## Dosyalar

| Dosya | Ne tutar | Nerede |
|---|---|---|
| `rooms/page.tsx` | sunucu sayfası: oyunu kontrol eder, `RoomList`'i çizer | [part-1](part-1.md#roomspagetsx--oda-listesi-için-sunucu-sayfası) |
| `rooms/room-state.tsx` | `RoomConnection`, `RoomTemplate`, `RoomRecord`, `RoomPlan` tipleri; `duration`, `timeLeft`, `nodeName`, `closeReason` yardımcıları | [part-1](part-1.md#roomsroom-statetsx--ortak-tipler-ve-küçük-biçimlendirme-yardımcıları) |
| `rooms/room-list.tsx` | liste sayfası gövdesi: 2 sn'de bir yoklama, şablon oluşturma, oda açma ve kapatma, loglar | [part-1](part-1.md#roomsroom-listtsx--rooms-sayfasının-gövdesi-client) |
| `rooms/cheat-list.tsx` | hile raporlarından şüpheliler | [part-1](part-1.md#roomscheat-listtsx--hile-şüphelileri-client) |
| `rooms/[templateId]/page.tsx` | editör için sunucu sayfası | [part-1](part-1.md#roomstemplateidpagetsx--editör-için-sunucu-sayfası) |
| `rooms/[templateId]/template-editor.tsx` | kod editörü ve yan kartlar: kaydet, yayınla, geri al, sil | [part-1](part-1.md#roomstemplateidtemplate-editortsx--ide-benzeri-şablon-ekranı-client) |
| `rooms/[templateId]/connection-settings.tsx` | bağlantı modu, teslimat, şifreleme diyaloğu | [part-1](part-1.md#roomstemplateidconnection-settingstsx--bağlantı-diyaloğu) |
| `rooms/[templateId]/world-settings.tsx` | dünya seçimi, atma şüphesi, ilgi yarıçapı | [part-1](part-1.md#roomstemplateidworld-settingstsx--dünya-atma-ve-ilgi-ayarları) |
| `rooms/[templateId]/synced-objects.tsx` | senkronlanan her prefab'ın şekli ve hızı | [part-1](part-1.md#roomstemplateidsynced-objectstsx--sunucunun-senkronlanan-her-prefabı-neyle-denetlediği-client) |

Tüm ayrıntı [part-1.md](part-1.md) içindedir. Tasarım görünümü: [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/rooms/ARCHITECTURE.tr.md).

## Temel kavramlar

- **Taslak ve yayın.** Kaydet taslağı saklar. Yayınla, numaralı bir sürümü canlı yapar. Yeni odalar onu kullanır; açık odalar eski kodla devam eder. `liveVersion === null` hiç yayınlanmadı demektir.
- **Yoklama.** Liste 2 saniyede bir yenilenir (`refreshMs`). Hile raporları bir kez yüklenir.
- **Anında ve kodla kaydedilen ayarlar.** Connection ve World kartları hemen kaydeder, Synced objects'in kendi düğmesi vardır. Room ve Matching kartları Save draft veya Publish ile kaydedilir.
- **Hata kodları.** Backend kod döner. Her sayfa bunları `problems` tablosunda metne çevirir.
- **Plan sınırları.** `RoomPlan`, tick hızını ve açık oda sayısını sınırlar.

## Yeni başlayan için okuma sırası

1. Bu README.
2. `room-state.tsx` (tipler, küçük yardımcılar).
3. `rooms/page.tsx`, sonra `room-list.tsx`.
4. `cheat-list.tsx`.
5. `[templateId]/page.tsx`, sonra `template-editor.tsx`.
6. `connection-settings.tsx`, `world-settings.tsx` ve `synced-objects.tsx`.
7. [part-1.md](part-1.md#tuzaklar) içindeki "Tuzaklar" bölümü.
