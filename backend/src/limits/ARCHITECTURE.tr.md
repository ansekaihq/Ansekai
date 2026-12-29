# limits: mimari

Ansekai bir oyun arka ucudur. Oyun sahipleri oyunları için "modül" (özellik) açar. Bu modül (`ansekai::limits`) bir isteğin modülden geçip geçemeyeceğine karar verir: IP izin/engel listeleri ve istek hız sınırlayıcı. Fonksiyon ayrıntıları: [part-1](../../../guide/tr/backend-limits/part-1.md). Dizin: [README](../../../guide/tr/backend-limits/README.md).

## Parçalar ve nasıl konuşurlar

```
 parse_policy --(read_number, read_networks)--> Policy
                                   |
 Limiter::check(owner, policy, ip, now)
     |-- address_allowed --> network_contains --> parse_network, parse_address, same_prefix
     |-- counted_source  --> parse_address
     '-- her kural için: check_rule(key, rule, now) --> make_room (sadece shard dolunca)
 Limiter::give_back(owner, policy, ip, now)   (sayılmış bir isteği geri alır)

 Guesses::take(account, ip) --> Limiter::check: one_, sonra all_, sonra few_
 Guesses::give_back(account, ip, try) --> Limiter::give_back
```

- Public başlık: `backend/include/ansekai/limits/limits.hpp` (`Clock`, `Scope`, `Rule`, `Policy`, `Verdict`, `parse_policy`, `valid_network`, `network_contains`, `address_allowed`, `Limiter`, `Guesses`, `source_of`, `line_of`).
- Uygulama: `limits.cpp` (özel yardımcılar isimsiz namespace içinde).
- Çağıranlar: `players/routes.cpp` (modül kapısı, e-posta kontrolü, oyuncuların yanlış şifreleri), `auth/routes.cpp` (`too_many_sign_ups`, yanlış şifreler `guesses` içinde), `auth/second_factor.cpp` (adminin yanlış kodları `admin_guesses` içinde), `site/site.cpp` (site limiti), `mcp/mcp.cpp` (bir adresin `/mcp/docs` çağrıları), `worlds/routes.cpp` (bir oyunun bir saatteki yüklemeleri), `billing/billing.cpp` (bir hesabın bir saatte Paddle'a yaptığı çağrılar), `games/routes.cpp` (kaydederken `parse_policy` ile doğrular). `games/modules.cpp` (`set_module_limits`) JSON metni `game_modules.limits` alanına yazar; `players/players.cpp` okur. `core/places.cpp`, `http/server.cpp`, `link/server.cpp`, `link/sessions.cpp` ve `webtransport/server.cpp` bir bağlantının, oturumun ya da işin kime sayılacağını `source_of`'a sorar.

## Ana veri akışları

Policy kaydetme:
```
sahip limitleri gönderir -> parse_policy(json) -> nullopt? -> 400 invalid_limits
                                               -> tamam   -> set_module_limits (veritabanı)
```

Bir oyuncu isteği:
```
istek(ip) -> parse_policy(saklı metin) -> Limiter::check
  address_allowed? hayır -> {403, ip_blocked}   (sayılmaz)
  source = counted_source(ip)  (IPv6 -> /64)
  her kural: anahtar "owner|source-ya-da-*|window|max|block" -> check_rule
       blocked_until gelecekte -> 429
       kova değişimi, seen = previous*(1-into) + current
       seen+1 > max -> 429 (block_seconds>0 ise blocked_until kurulur)
       değilse current++ -> tamam
  sonuç = en büyük retry_after'lı reddeden verdict, yoksa status 0
```

Bir hesabın tek bir şifre denemesi (`Guesses`):
```
take(account, ip)   şifre kontrol edilmeden önce
  one_ (bu adresin denemeleri) doldu mu?     -> bekle
  all_ (tüm adreslerin denemeleri) yer var mı? -> devam
  few_ (all_ dolunca her adrese kalan)       -> devam ya da bekle
şifre doğru -> give_back(account, ip, try)   yalnızca yanlışlar sayılı kalır
```

## Durum ve nerede durur

- Sadece bellek: `Limiter::shards_` (16 shard; her biri bir mutex ve `unordered_map<string, Counter>`) ve `seed_` (rastgele tuz).
- Her çağıran kendi `static Limiter` ya da (içinde bir `Limiter` tutan) `static Guesses` nesnesini tutar, yani çağıranların sayaçları karışmaz.
- Veritabanı: sadece policy metni (`game_modules.limits`); bunun sahibi `games`, bu modül değil.
- Dosya: yok. Yeniden başlatmada her şey kaybolur.

## Thread'ler ve kilitler

- `check_rule`, sayaç güncellemesi boyunca tek bir shard mutex'i tutar (`std::scoped_lock`). Shard = `seed_ + key` hash'i mod 16.
- `check` kendisi kilit tutmaz; kuralları sırayla çalıştırır, yani iki kural birlikte atomik değildir.
- `make_room` ve eski sayaç temizliği shard kilidi altında çalışır ve o shard için O(n) maliyetlidir.
- `Limiter` kopyalanamaz ve taşınamaz (mutex içerir).
- Policy ayrıştırma ve ağ eşleştirme saf fonksiyonlardır, paylaşılan durum yok.

## Nasıl bozulur, nasıl toparlanır

- Kötü policy JSON: `parse_policy` `nullopt` döner; kaydetme rotası 400 verir. `players/routes.cpp` ayrıştırma başarısız olursa boş `Policy{}` kullanır (limit yok).
- Bellek saldırısı: bir shard en fazla `kMaxCounters` sayaç tutar. Dolunca `kCounterLife`'tan eski sayaçlar silinir; hâlâ doluysa `make_room`, `kMadeRoom` kadar kaydı (önce engelsiz ve en eski olanları) atar; böylece engelli anahtarlar saldırıdan sağ çıkar.
- Yeniden başlatma: sayaçlar sıfırlanır, toparlama gerekmez.
- Saat: `steady_clock`, tarih değişimi etkilemez.
- Çöp IP metni: ayrıştırılamayan IP kendi metniyle sayılır; izin listesi doluysa reddedilir.

## Güvenlik sınırları

- Güvenir: çağıranın verdiği `ip` metnine (çağıran gerçek eş adresini vermelidir) ve `owner` metnine.
- Kontrol eder: policy içindeki her sayı aralık kontrolünden geçer (`kMaxRules`, `kMaxNetworks`, `kMaxWindow`, `kMaxBlock`, `kMaxRequests`); ağlar ayrıştırılabilmeli.
- IPv6 /64 olarak gruplanır, bot adres değiştirerek sayılmaktan kaçamaz; `line_of`, daha genişini isteyen limitler için bütün hattın /48'ini verir; `seed_` saldırganın anahtarları tek shard'a yöneltmesini engeller.

## Performans sınırları

- İstek başına: bir hash ve kural başına kısa bir kilit; temizlik sadece shard dolunca.
- En kötü bellek: 16 x `kMaxCounters` = 3,2 milyon sayaç.
- Policy başına en fazla 10 kural; liste başına 100 ağ, doğrusal taranır.

## Nasıl test edilir

`backend/tests/limits_test.cpp` (`backend/tests/CMakeLists.txt` içinde `limits_test` olarak kayıtlı). `main` içinden çalışan fonksiyonlar: `networks_match`, `bad_policies_are_refused`, `block_time_is_kept`, `scopes_count_differently`, `games_do_not_share_counts`, `the_window_slides`, `lists_win_over_rules`, `a_flood_keeps_blocks`, `guesses_count_the_wrong_ones`, `lines_are_wide`. Testler zamanı kontrol etmek için sahte `now` verir.

## Nasıl eklenir veya değiştirilir

1. Yeni kural alanı: `Rule` sonuna varsayılanla ekle, `parse_policy` içinde `read_number` ile oku, `check_rule` içinde kullan, `counter_key` içindeki anahtara ekle. Çağıranlar `Rule` nesnesini süslü parantez sırasıyla kurar.
2. Limit değiştirmek: `limits.cpp` içindeki `k...` sabitini değiştir; panel ve dokümandaki sayıyı güncelle.
3. Yeni scope: `Scope`'a ekle, `parse_policy` içinde metnini kabul et, anahtar kurmada ele al.
4. Yeni rotayı sınırlamak: `static ansekai::limits::Limiter` tut, `Policy` kur, `check(owner, policy, ip)` çağır; status 0 değilse `status`, `code`, `retry_after` ile cevap ver.
5. IPv6 gruplama: `counted_source` değiştirilir.
6. Yanlış denemeleri saymak: `static ansekai::limits::Guesses` tut, kontrolden önce `take`, doğruysa `give_back` çağır.
7. `limits_test.cpp` içine test fonksiyonu ekle ve `main` içinden çağır.
