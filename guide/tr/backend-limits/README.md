# backend-limits: modül dizini

## Bu modül nedir

Ansekai bir oyun arka ucudur (game backend). Oyun geliştiricileri oyunları için "modül" açar (modül = oyunun tek bir özelliği; oyuncular, odalar, depolama gibi). `limits` modülü bu modüllerin önündeki küçük kapıdır. Her istek için tek soruyu cevaplar: "Bu istemci şu an içeri girebilir mi?"

Üç iş yapar:
- İstemcinin IP adresini izin listesi (allow) ve engel listesi (block) ile kontrol eder.
- İstekleri sayar ve istemci çok hızlıysa "çok fazla" der (rate limiter).
- Hesapların yanlış şifrelerini ve kodlarını sayar (`Guesses`): panel, bir oyunun oyuncuları ve adminin ikinci adımı için.

Her şey bellekte durur. Veritabanına ya da diske hiçbir şey yazılmaz; sunucu yeniden başlayınca sayaçlar sıfırlanır. Birçok thread aynı anda çağırabilir.

Kelimeler:
- **Ansekai**: tüm oyun arka ucu ürünü.
- **module**: oyun sahibinin açtığı tek bir özellik.
- **policy**: bir modülün kuralları (hız kuralları, izin/engel ağları), JSON olarak saklanır.
- **Verdict**: kontrolün cevabı: status 0 devam et; 403 veya 429 reddet.

## Sistemdeki yeri

```
oyun sahibi limitleri kaydeder (games/routes.cpp -> games/modules.cpp: set_module_limits)
        |  parse_policy kabul etmeli, yoksa 400 invalid_limits
        v
 veritabanı: game_modules.limits (JSON metin)
        |
 players/routes.cpp  (players/players.cpp / games/modules.cpp ile okur)
        |  parse_policy, sonra Limiter::check
 auth/routes.cpp     (kayıtlar: sabit policy; yanlış şifreler: Guesses)
 auth/second_factor.cpp, players/routes.cpp  (yanlış kodlar ve şifreler: Guesses)
 site/site.cpp       (tüm site limiti, sabit policy)
 mcp/mcp.cpp         (bir adresin /mcp/docs çağrıları, sabit policy)
        v
 limits::Limiter  ->  address_allowed, counted_source, check_rule
```

Onu kim çağırır: `players/routes.cpp`, `auth/routes.cpp`, `auth/second_factor.cpp`, `site/site.cpp`, `mcp/mcp.cpp`, `worlds/routes.cpp`, `billing/billing.cpp`, `games/routes.cpp`; `core/places.cpp`, `http/server.cpp`, `link/` ve `webtransport/server.cpp` yalnızca `source_of`'u sorar. O ne çağırır: sadece C kütüphanesi (`inet_pton`, `inet_ntop`) ve nlohmann json. Başka bir Ansekai modülünü çağırmaz.

## Dosyalar

| Dosya | Ne içerir | Nerede okunur |
|---|---|---|
| `backend/include/ansekai/limits/limits.hpp` | `Clock`, `Scope`, `Rule`, `Policy`, `Verdict`, public fonksiyonlar, `Limiter`, `Guesses`, `source_of`, `line_of` | [part-1](part-1.md) (başlık dosyası bölümü) |
| `backend/src/limits/limits.cpp` | sabitler, IP ve ağ ayrıştırma, `parse_policy`, `address_allowed`, sayaçlar (`check_rule`, `make_room`), `Limiter::check`, `Limiter::give_back`, `Guesses`, `source_of`, `line_of` | [part-1](part-1.md) (uygulama bölümü) |
| `backend/tests/limits_test.cpp` | 10 test fonksiyonu | [ARCHITECTURE.tr](../../../backend/src/limits/ARCHITECTURE.tr.md#nasıl-test-edilir) |

## Temel kavramlar

- **Rule**: "`window_seconds` içinde `max_requests` değerini aşarsa `block_seconds` kadar engelle".
- **Scope**: `SameIp` her adresi ayrı sayar; `AnyIp` tüm adresleri birlikte sayar.
- **Kayan pencere**: iki zaman kovası; eski kova zaman geçtikçe daha az sayılır.
- **Block**: limite çarpınca anahtar `block_seconds` boyunca reddedilir.
- **IPv6 /64**: `SameIp` kuralı aynı /64 içindeki tüm adresleri birlikte sayar; bağlantılar, oturumlar ve şeritler için `source_of` da öyle.
- **Guesses**: bir hesabın yanlış denemeleri. Deneme kontrolden önce alınır, doğru olan geri verilir. Bir adres kendi yanlış denemelerinden sonra bekler; hesap her yerden çok sayıda yanlış aldığında her adresin yalnızca birkaç denemesi olur.
- **Hat (line)**: sağlayıcının bir müşterisinin alabileceği en geniş alan, IPv6'nın bir /48'i (`line_of`).
- **Shard**: her birinin kendi kilidi olan 16 ayrı tablo.
- **İzin/engel listeleri**: engel kazanır; boş izin listesi herkese izin verir.

## Yeni gelen için okuma sırası

1. Bu dosya.
2. [part-1](part-1.md): "Bu bölüm nedir" ve baştan sona işleyiş.
3. [ARCHITECTURE.tr](../../../backend/src/limits/ARCHITECTURE.tr.md): durum, kilitler, hatalar.
4. `limits_test.cpp`: testler gerçek örnekler verir.
5. Ayrıntı lazım olunca part-1 içindeki fonksiyon girişleri.
