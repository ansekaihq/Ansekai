# backend-oauth: modül dizini

## Nedir

Ansekai bir oyun backend'idir: oyunlara hesap, veri, oda, eklenti gibi şeyler veren bir servis. Web paneli, giriş yapmış bir sahibin oyunlarını yönetmesini sağlar. Bazen bir *program* bu sahip adına iş yapmalıdır. İlk örnek MCP sunucusudur (MCP, yapay zeka asistanlarının araç çağırmak için kullandığı bir protokol; `/mcp` adresinde durur).

`backend-oauth`, böyle bir programın sahipten izin istemesini sağlayan ve ona sınırlı bir token veren OAuth 2.1 sunucusudur. Token yalnızca sahibin izin verdiği "scope"lara (`games:read` gibi isimli izinler) uyan panel route'larına ve sahibin seçtiği oyunlara ulaşır. Kodun hepsi tek dosyada: `Ansekai/backend/src/oauth/oauth.cpp`, ve küçük bir başlık dosyası `Ansekai/backend/include/ansekai/oauth/oauth.hpp`.

Yalnızca **main** üzerinde çalışır (merkezi Ansekai sunucusu). **node** (ek bölgesel sunucu) OAuth token'ı hiç kabul etmez.

## Sistemdeki yeri

- `Ansekai/backend/src/main.cpp` çağırır: başlangıçta bir kez `add_routes`.
- `Ansekai/backend/src/auth/routes.cpp` çağırır: istekte oturum cookie'si yoksa `oauth_user`. Parola ya da e-posta değişince `end_all` fonksiyonunu `auth/accounts.cpp` içindeki `auth::close_access` çağırır.
- `Ansekai/backend/src/mcp/mcp.cpp` çağırır: `route_scope`, `bearer_access`, `reaches_game`, `token_routes`, `issuer`.
- Kendisi çağırır: `auth/crypto` (hash, rastgele token, güvenli karşılaştırma), `auth/routes` (`request_user`, panel cookie'si için), `db` (PostgreSQL), `network/homes` (`request_game`), `site` (bu sunucu node mu).
- Tarayıcı tarafı: onay sayfası `frontend/src/app/connect/` ve hesap sayfası `frontend/src/app/dashboard/account/connected-apps.tsx`.
- Tablolar `095_oauth.sql` ve `097_oauth_logos.sql` migration'larından gelir.

## Dosyalar

| Dosya | Ne içerir | Rehberde nerede |
|---|---|---|
| `Ansekai/backend/include/ansekai/oauth/oauth.hpp` | `Access`, `TokenRoute` ve 8 genel fonksiyon | [part-1.md, Dosyalar](part-1.md#dosyalar) |
| `Ansekai/backend/src/oauth/oauth.cpp` | sabitler, 70 route'luk izin listesi `kRoutes`, yardımcılar, tüm endpoint'ler, genel fonksiyonlar, `add_routes` | [part-1.md, Dosyalar](part-1.md#dosyalar) |
| Sabitler ve sınırlar | ömürler, boyut sınırları, önekler | [part-1.md, Ayarlar](part-1.md#ayarlar-sabitler-ve-sınırlar) |
| Tuzaklar | izin listesi, asla admin değil, tek kullanımlık kod, refresh rotasyonu | [part-1.md, Isıran şeyler](part-1.md#isıran-şeyler) |
| Tarifler | route ekle, scope ekle, ömür değiştir | [part-1.md, Nasıl değiştirilir](part-1.md#nasıl-değiştirilir) |
| Mimari | akışlar, durum, kilitler, güvenlik, testler | [ARCHITECTURE.tr.md](../../../backend/src/oauth/ARCHITECTURE.tr.md) |

## Ana kavramlar

- **Client**: erişim isteyen program. Kendini kaydeder (`register_client`).
- **Consent (onay)**: giriş yapmış sahibin İzin Ver ya da Reddet'e bastığı sayfa.
- **Grant**: bir kullanıcının bir client'a verdiği izin (scope'lar ve oyunlar). Kullanıcı ve client başına bir tane.
- **Code**: programın token ile değiştirdiği, tek kullanımlık, 60 saniyelik değer.
- **PKCE (S256)**: program bir sır (verifier) uydurur, önce yalnızca hash'ini (challenge) gönderir. Akışı yalnızca gerçek başlatan bitirebilir.
- **Access token** (`ansekai_at_`, 1 saat) ve **refresh token** (`ansekai_rt_`, 30 gün). Yalnızca SHA-256 hash'leri saklanır.
- **Family (aile)**: tek bir code'dan doğan tüm token'lar. Çalınma tespit edilirse tüm aile silinir.
- **Scope**: bir izin. `kScopes` içinde 12 tane var.
- **İzin listesi**: `kRoutes`. İçinde olmayan bir panel route'una token ile asla ulaşılamaz.

## Yeni gelen için okuma sırası

1. [part-1.md](part-1.md) içinde "Bu bölüm nedir" ve akış çizimini oku.
2. Sabitleri ve `kRoutes`'u oku.
3. Endpoint'leri sırayla oku: `register_client`, `authorize`, `request_detail`, `approve`, `token`, sonra `bearer_access` ve `oauth_user`.
4. "Isıran şeyler"i oku.
5. [ARCHITECTURE.tr.md](../../../backend/src/oauth/ARCHITECTURE.tr.md), sonra `backend/tests/e2e/oauth.py` testini oku.
