# frontend-app-admin: modül dizini

## Bu nedir

Ansekai oyunlar için bir backend (hesaplar, odalar, script'ler, veri). Bir web sitesi var ve sitenin gizli bir admin alanı var. Bu modül o admin alanıdır. Yeri: `Ansekai/frontend/src/app/[admin]`.

`[admin]` bir Next.js dinamik klasör adıdır. URL'nin ilk parçası kurulumda seçilen gizli bir kelimedir, kodda `adminPath` denir. Doğru yol ve giriş yapmış admin yoksa ziyaretçi normal bir 404 sayfası görür.

Kod React (Next.js). Çoğu dosya istemci bileşenidir (`"use client"`): her biri bir sekmeyi ya da kartı çizer, verisini kendisi alır ve değişiklikleri geri gönderir, ikisini de `useAdmin()` ile. Küçük sunucu bileşenleri (`page.tsx`, hepsi `AdminPage` üzerinden) sadece admin'i kontrol eder ve ilk durumu verir.

Kullanılan kelimeler: **main** = hesapları ve ayarları tutan tek sunucu. **node** = main için oda çalıştıran ek sunucu. **member** = main ya da bir node. **room** = çalışan tek bir maç. **Paddle** = ödeme şirketi. **landing** = herkese açık ön sayfa. **plan** = abonelik seviyesi. **Tsunagi** = sunucuların altındaki io_uring ağ motoru (bu modül ona hiç dokunmaz). **Kura** = nesne deposu. **Kumi** = görsel/Luau script sistemi.

## Sistemdeki yeri

```
tarayıcı
  |  GET /<adminPath>/<tab>
  v
frontend/src/proxy.ts  --backend /api/admin/state'e sorar--> admin değilse 404
  v
[admin]/<tab>/page.tsx (sunucu) --adminState / adminNetwork (src/lib/site-fetch.ts)--> backend
  v
AdminPanel (istemci) --useAdmin() /api/admin/... + X-Ansekai-Admin başlığı--> Next rewrite /api/* --> backend (C++, src/site/site.cpp ve diğerleri)
```

- Onu kim çağırır: `src/proxy.ts` isteği geçirdikten sonra Next.js yönlendiricisi.
- O neyi çağırır: `@/lib/site-fetch` içindeki `adminState` ve `adminNetwork`, `@/lib/i18n` sözlüğü, `@/lib/metrics` yardımcıları, `@/components/ui` ortak arayüz ve backend'de `/api/admin/...` altındaki altmıştan çok route.

Mimari: [ARCHITECTURE.tr.md](../../../frontend/src/app/%5Badmin%5D/ARCHITECTURE.tr.md). Bu sayfanın İngilizcesi: [README.md](../../en/frontend-app-admin/README.md).

## Dosya tablosu

| dosya | ne içerir | nerede |
|---|---|---|
| `[admin]/admin-panel.tsx` | Kabuk: yan menü, sekmeler, `Network`, `Users`, `Observe`, `Field` | [bölüm](part-1.md#ansekaifrontendsrcappadminadmin-paneltsx--tüm-yönetim-alanının-kabuğu) |
| `[admin]/admin-alerts.tsx` | Uyarı kanalları (e-posta, Telegram, Discord) kartı | [bölüm](part-1.md#ansekaifrontendsrcappadminadmin-alertstsx--sunucu-sorunlarının-nereye-gönderileceği-e-posta-telegram-discord) |
| `[admin]/admin-email.tsx` | E-postayla gelen kodla admin e-postası değiştirme; e-posta yokken her sekmede `AdminEmailMissing` | [bölüm](part-1.md#ansekaifrontendsrcappadminadmin-emailtsx--adminin-kendi-e-postası-e-postayla-gelen-kodla-değiştirilir) |
| `[admin]/admin-hero.tsx` | Açılış sayfasının başlığının arkasındaki videolar: hangileri gösterilir, sıraları, yenileri | [bölüm](part-1.md#ansekaifrontendsrcappadminadmin-herotsx-açılış-sayfasının-başlığının-arkasındaki-videolar) |
| `[admin]/admin-legal.tsx` | Yasal satıcı bilgisi kartı | [bölüm](part-1.md#ansekaifrontendsrcappadminadmin-legaltsx--bu-site-üzerinden-kimin-sattığı) |
| `[admin]/admin-metrics.tsx` | Tek sunucunun grafikleri (`kRanges`, 60 sn yoklama) | [bölüm](part-1.md#ansekaifrontendsrcappadminadmin-metricstsx--tek-bir-sunucunun-grafikleri) |
| `[admin]/admin-payments.tsx` | Paddle aç/kapa, sandbox ya da production | [bölüm](part-1.md#ansekaifrontendsrcappadminadmin-paymentstsx--paddle-açkapa-sandbox-ya-da-production) |
| `[admin]/admin-rollout.tsx` | İmzalı sürümü node'lara dağıtma | [bölüm](part-1.md#ansekaifrontendsrcappadminadmin-rollouttsx--imzalı-bir-sürümü-nodelara-kademeli-dağıtmak) |
| `[admin]/admin-servers.tsx` | Katılım kodları, her sunucunun veritabanları, ScyllaDB girişi | [bölüm](part-1.md#ansekaifrontendsrcappadminadmin-serverstsx--katılım-kodları-her-sunucunun-veritabanları-ve-scylladb-girişi) |
| `[admin]/admin-use.tsx` | Hesapların sunuculardaki kullanımı: her biri ne zamandan beri sayılıyor, ne bekliyor, kim planını aşıyor | [bölüm](part-1.md#ansekaifrontendsrcappadminadmin-usetsx--hesapların-sunucularda-ne-kullandığı) |
| `[admin]/admin-office.tsx` | Geri yüklemeden sonra: main neye bakıyor, ne bekliyor, admin neye karar veriyor | [bölüm](part-1.md#ansekaifrontendsrcappadminadmin-officetsx--geri-yüklemeden-sonra) |
| `[admin]/admin-security.tsx` | Admin girişi için ikinci adım (authenticator uygulaması) | [bölüm](part-1.md#ansekaifrontendsrcappadminadmin-securitytsx--admin-girişi-için-ikinci-adım-authenticator-uygulaması) |
| `[admin]/second-step-gate.tsx` | İkinci adımı olmayan adminin sayfası: `AdminSecurity` artı devam düğmesi | [bölüm](part-1.md) |
| `[admin]/video-file.ts` | Bir videoyu gönderilmeden önce okur (`readVideo`) | [bölüm](part-1.md#ansekaifrontendsrcappadminvideo-filets-gönderilmeden-önce-panelin-bir-video-hakkında-öğrendikleri) |
| `[admin]/docs-editor.tsx` | Herkese açık docs sayfaları için editör | [bölüm](part-2.md#ansekaifrontendsrcappadmindocs-editortsx--herkese-açık-docs-sitesinin-sayfaları-için-editör) |
| `[admin]/game-picker.tsx` | Açılış sayfası için oyun seçici | [bölüm](part-2.md#ansekaifrontendsrcappadmingame-pickertsx--açılış-sayfasında-gösterilen-oyunlar-için-seçici) |
| `[admin]/incidents.tsx` | Herkese açık durum için kesinti, bakım, duyuru | [bölüm](part-2.md#ansekaifrontendsrcappadminincidentstsx--herkese-açık-durum-status-için-kesintiler-bakımlar-ve-duyurular) |
| `[admin]/operations.tsx` | SDK mağaza sürümleri, AWS maliyetleri, ücretli sunucular, `StoresBehind` | [bölüm](part-2.md#ansekaifrontendsrcappadminoperationstsx--sdk-mağaza-sürümleri-aws-maliyetleri-ve-ücretli-sunucular) |
| `[admin]/plan-requests.tsx` | Plan isteklerine karar verme | [bölüm](part-2.md#ansekaifrontendsrcappadminplan-requeststsx--bir-plan-isteğine-karar-ver) |
| `[admin]/jams.tsx`, `jam-details.tsx`, `jam-editor.tsx`, `jam-give.tsx`, `jam-gifts.tsx`, `jam-parts.tsx`, `jam-tools.ts`, `copy-button.tsx` | Game Jams sayfası: ekleme, düzenleme, link, üyeler, hediyeler | [frontend-jams](../frontend-jams/part-1.md#adminin-sayfası) |
| `[admin]/pre-registrations.tsx` | Kayıt kapalıyken insanları içeri alma | [bölüm](part-2.md#ansekaifrontendsrcappadminpre-registrationstsx--kayıt-kapalıyken-insanları-içeri-al) |
| `[admin]/revenue.tsx` | Paddle ile alınan para | [bölüm](part-2.md#ansekaifrontendsrcappadminrevenuetsx--paddle-ile-alınan-para) |
| `[admin]/admin-mail.tsx` | Mail sayfası: oyunların mailleri için bizim adreslerimiz, kontrolleri, kimin gönderdiği ve kimin fazlasını istediği | [bölüm](part-2.md#ansekaifrontendsrcappadminadmin-mailtsx--oyunların-mailleri-için-bizim-adreslerimiz) |
| `[admin]/admin-page.tsx` | Klasördeki her sayfanın gösterdiği: 404, kilit ekranı, ikinci adımın kurulumu ya da panel | [bölüm](part-3.md#admin-pagetsx--her-sayfanın-gösterdiği) |
| `[admin]/admin-calls.tsx`, `change.ts` | `useAdmin()`: admin tarafının her isteği ve aradaki kod soruları | [bölüm](part-3.md#admin-callstsx--admin-tarafındaki-her-değişiklik) |
| `[admin]/confirm-change.tsx`, `email-first.tsx`, `gate-parts.tsx` | Kritik bir değişiklikten önceki diyalog: parola, uygulama, e-posta | [bölüm](part-3.md#confirm-changetsx--kritik-bir-değişiklikten-önceki-soru) |
| `[admin]/unlock.tsx` | `UnlockScreen` ve `UnlockDialog`: admin tarafını açmak | [bölüm](part-3.md#unlocktsx--admin-tarafını-açmak) |
| `[admin]/forms.tsx` | Kartların `Tag`, `Mark`, `Said`, `WaitingCard` parçaları | [bölüm](part-3.md#formstsx--kartların-küçük-parçaları) |
| `[admin]/plans.tsx`, `plan-editor.tsx`, `plan-codes.tsx`, `plan-draft.ts` | Planlar sayfası: liste, tek bir planın editörü, Paddle kodları | [bölüm](part-3.md#planstsx--planlar-sayfası) |
| `[admin]/plan-cards.tsx` | Adminin açılış sayfasındaki kartlara yazdığı sözler | [bölüm](part-3.md#plan-cardstsx--açılış-sayfasındaki-kartların-metinleri) |
| `[admin]/plans-context.tsx`, `plan-choice.tsx` | Her sayfanın bildiği planlar ve verilecek birini seçen alan | [bölüm](part-3.md#plans-contexttsx-ve-plan-choicetsx) |
| `[admin]/*/page.tsx` | On beş ince `page.tsx` dosyası (sekme başına bir URL) | [bölüm](part-2.md#ince-sekme-sayfaları-pagetsx) |
| `*.module.css` | Bu klasörün CSS modülleri | [bölüm](part-2.md#css-modülleri-bu-klasörde-yukarıdaki-dosyalar-tarafından-kullanılır) |

## Temel kavramlar

- **Admin path**: gizli URL parçası. Her admin çağrısında `X-Ansekai-Admin` başlığıyla da gönderilir.
- **Sekme (tab)**: bir admin sayfası (`site`, `setup`, `landing`, `network`, `users`, `observe`, `stats`, `docs`, `incidents`, `operations`, `plans`, `plan-requests`, `pre-registrations`, `mail`, `jams`). `AdminPanel`, aldığı `tab` değerine göre doğru bileşeni gösterir.
- **Words**: çeviri sözlüğünün dilimi `dictionaries[language].admin`, `words` prop'u olarak verilir. Diller: en ve tr.
- **Kart**: setup sekmesindeki (alerts, email, legal, payments, security) ya da landing sekmesindeki (hero) küçük bileşen.
- **Kapı (gate)**: bir oturum admin tarafını parola, uygulamanın kodu ve e-postayla gelen bir kodla, sekiz saatliğine açar.
- **Kritik değişiklik**: üçünü de yeniden isteyen değişiklik. Hangileri olduğuna sunucu karar verir.
- **Sahne**: açılış sayfasının başlığının arkasındaki bir resim ve videosu.
- **Yazılır ama okunmaz sırlar**: token ve webhook'lar geri gösterilmez; boş bırakmak "değiştirme" demektir.
- **Yoklama (polling)**: bazı sekmeler zamanlayıcıyla yenilenir (network 3 sn, observe 5 sn, stats 60 sn), mail yalnızca bir kontrol sürerken (2 sn).
- **İyimser güncelleme**: ekranı önce değiştir, sunucu hayır derse geri al (`pickTransport`, `openRequests`).

## Yeni gelen için okuma sırası

1. [Bölüm 1 girişi](part-1.md#bu-bölüm-nedir) ve "baştan sona nasıl çalışır" kısmı.
2. Bir ince `page.tsx` ([bölüm 2, ince sekme sayfaları](part-2.md#ince-sekme-sayfaları-pagetsx)).
3. Bölüm 1'de `AdminPanel`, sonra `AdminLegal` gibi küçük bir kart, sonra [bölüm 3](part-3.md#admin-callstsx--admin-tarafındaki-her-değişiklik) içinde `useAdmin()`.
4. Bölüm 2'de `PlanRequests` gibi sayfalı bir liste.
5. Her bölümün sonundaki [Dikkat edilecek şeyler](part-1.md#dikkat-edilecek-şeyler) ve [Nasıl değiştirilir](part-1.md#nasıl-değiştirilir) kısımları.
6. ARCHITECTURE sayfası.
