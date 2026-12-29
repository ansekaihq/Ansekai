# frontend-dashboard-account (dizin)

## Nedir
Ansekai bir oyun backend platformudur. Web paneli ("dashboard"), `Ansekai/frontend` içindeki bir Next.js uygulamasıdır. Bu modül `/dashboard/account` sayfasıdır. Giriş yapmış kişinin kendi hesabını (tek bir oyunu değil) yönettiği yerdir. Profil (ad ve resim), E-posta, Telegram, Bildirimler, Bağlı uygulamalar, Plan ve fatura açıksa harcama limitini gösterir.

Sayfa bir sunucu bileşenidir (server component): kullanıcıyı sunucuda yükler. Tıklama ve form gereken kartlar istemci bileşenidir (client component, `"use client"` ile başlar). Backend'i göreli `/api/...` adresleriyle çağırırlar. Next uygulaması bunları Ansekai sunucusuna yönlendirir (proxy, bu modülün dışında).

## Sistemde nerede durur
- Kim çağırır: Next'in yönlendiricisi, `/dashboard/account` adresi için. Buraya `dashboard/dashboard-nav.tsx`, `dashboard/layout.tsx` (avatar bağlantısı) ve `components/billing/spend-limit.tsx` bağlantı verir.
- Ne çağırır: `@/lib/auth` içinden `getCurrentUser`, `getBilling`, `getGames`; `@/lib/site` içinden `siteOrigin`; ortak `Notifications` ve `SpendLimit` bileşenleri; `@/lib/plans` içinden `ownPlan` ve `freePlan`; `@/lib/initials` içinden `initials`; `@/components/ui/app-mark` içinden `AppMark`; ve backend rotaları `/api/account/*` ile `/api/oauth/apps*`.

## Dosyalar
| Dosya | Ne içerir | Nerede okunur |
|---|---|---|
| `page.tsx` | Sunucu sayfası, `metadata`, `Account`, `AccountPage` | [part-1](part-1.md#ansekaifrontendsrcappdashboardaccountpagetsx--kartları-bir-araya-getiren-sunucu-sayfası) |
| `profile-card.tsx` | `kSide`, `problems`, `square`, `ProfileCard` (ad ve avatar) | [part-1](part-1.md#ansekaifrontendsrcappdashboardaccountprofile-cardtsx--ad-ve-resim) |
| `email-card.tsx` | `problems`, `EmailCard` (iki adımlı e-posta değişimi) | [part-1](part-1.md#ansekaifrontendsrcappdashboardaccountemail-cardtsx--e-postayı-kodlarla-değiştirme) |
| `telegram-card.tsx` | `Telegram` tipi, `TelegramCard` (bağla, kopar, yoklama) | [part-1](part-1.md#ansekaifrontendsrcappdashboardaccounttelegram-cardtsx--hesabı-telegrama-bağlama) |
| `connected-apps.tsx` | `App` tipi, `ConnectedApps` (OAuth uygulamalarını listele ve geri al) | [part-1](part-1.md#ansekaifrontendsrcappdashboardaccountconnected-appstsx--hesabın-izin-verdiği-oauth-uygulamaları) |
| `docs-address.tsx` | `DocsAddress` (yapay zekâ asistanları için dokümanların adresi, kopyalama düğmesiyle) | [part-1](part-1.md#ansekaifrontendsrcappdashboardaccountdocs-addresstsx--bir-yapay-zekâ-asistanı-için-dokümanlar) |
| `account.module.css` | Tüm kartların stilleri | [part-1](part-1.md#ansekaifrontendsrcappdashboardaccountaccountmodulecss--stiller-parçada-yok-tek-satır) |

Ayarlar, sabitler ve tuzaklar [part-1](part-1.md#ayarlar-sabitler-ve-sınırlar) sonunda.

## Ana kavramlar
- Sunucu bileşeni ve istemci bileşeni: sayfa veriyi sunucuda okur, kartlar tarayıcıda iş yapar.
- Ticket: sunucunun bir kod mailledikten sonra verdiği kısa ömürlü, anlamsız belirteç. Tarayıcı bunu yazılan kodla geri gönderir.
- `hasPassword`: e-posta akışını belirler. Parola yoksa mevcut e-postaya da kod gider.
- `problems` eşlemeleri: sunucu hata kodlarını mesaja çevirir. Bilinmeyen kod genel metin gösterir.
- `router.refresh()`: sunucu bileşenini yeniden çalıştırır; üstteki ad ve avatar güncellenir.
- OAuth uygulaması: hesabın kendi adına işlem yapmasına izin verdiği program (örneğin `/mcp` adresindeki MCP sunucusunu kullanan bir asistan).
- Telegram bağlantısı: kart, tek kullanımlık kodlu bir bot sohbeti açar ve bağlanana kadar yoklar.

## Okuma sırası
1. [part-1](part-1.md) içinde "Baştan sona nasıl çalışır".
2. `page.tsx`, sonra `profile-card.tsx`.
3. `email-card.tsx` (en zor akış).
4. `telegram-card.tsx`, sonra `connected-apps.tsx`.
5. part-1 sonundaki "Isıran şeyler" ve "Nasıl değiştirilir".
6. Mimari özet: [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/account/ARCHITECTURE.tr.md).
